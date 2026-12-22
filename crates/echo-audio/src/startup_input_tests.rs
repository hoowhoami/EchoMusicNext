//! Real demux/decode of a local HTTP input, with no output device or public URL.
use super::*;
use std::{
    io::{Read, Write},
    net::TcpListener,
};

fn wav() -> Vec<u8> {
    let samples = 4096u32;
    let mut out = Vec::new();
    out.extend_from_slice(b"RIFF");
    out.extend_from_slice(&(36 + samples * 2).to_le_bytes());
    out.extend_from_slice(b"WAVEfmt ");
    out.extend_from_slice(&16u32.to_le_bytes());
    out.extend_from_slice(&1u16.to_le_bytes());
    out.extend_from_slice(&1u16.to_le_bytes());
    out.extend_from_slice(&48000u32.to_le_bytes());
    out.extend_from_slice(&96000u32.to_le_bytes());
    out.extend_from_slice(&2u16.to_le_bytes());
    out.extend_from_slice(&16u16.to_le_bytes());
    out.extend_from_slice(b"data");
    out.extend_from_slice(&(samples * 2).to_le_bytes());
    for n in 0..samples {
        out.extend_from_slice(&((n % 1000) as i16).to_le_bytes());
    }
    out
}
#[test]
fn startup_first_pcm_disables_budget_without_dropping_audio() {
    for ranges in [false, true] {
        let pcm = read_fixture(wav(), ranges, None);
        assert_eq!(pcm.iter().map(|c| c.frames).sum::<usize>(), 4096);
    }
}

#[test]
fn cached_seek_during_partial_flac_packet_preserves_every_sample() {
    let bytes = include_bytes!("../tests/fixtures/embedded-metadata.flac");
    let uninterrupted = read_fixture(bytes.to_vec(), true, None);
    assert_eq!(
        uninterrupted.iter().map(|c| c.frames).sum::<usize>(),
        882_000
    );
    // Byte 270001 is inside a FLAC frame. Keep the HTTP body open across
    // the seek so a transport interrupt would leave a partial frame in AVIO.
    let replay = read_fixture(bytes.to_vec(), true, Some(270_001));
    assert!(
        replay == uninterrupted,
        "cached seek changed decoded FLAC samples or timestamps"
    );
}

fn read_fixture(
    bytes: Vec<u8>,
    ranges: bool,
    split: Option<usize>,
) -> Vec<shared::DecodedAudioChunk> {
    let (release, go) = std::sync::mpsc::channel();
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let url = format!("http://{}/audio", listener.local_addr().unwrap());
    listener.set_nonblocking(true).unwrap();
    let (stop, wait) = std::sync::mpsc::channel();
    let server = thread::spawn(move || {
        loop {
            if !matches!(wait.try_recv(), Err(std::sync::mpsc::TryRecvError::Empty)) {
                break;
            }
            let (mut socket, _) = match listener.accept() {
                Ok(value) => value,
                Err(error) if error.kind() == std::io::ErrorKind::WouldBlock => {
                    thread::sleep(Duration::from_millis(2));
                    continue;
                }
                Err(error) => panic!("fixture accept: {error}"),
            };
            socket.set_nonblocking(false).unwrap();
            socket
                .set_read_timeout(Some(Duration::from_secs(1)))
                .unwrap();
            let mut header = Vec::new();
            while !header.ends_with(b"\r\n\r\n") {
                let mut byte = [0];
                if socket.read(&mut byte).unwrap_or(0) == 0 {
                    break;
                }
                header.extend_from_slice(&byte);
            }
            let request = String::from_utf8_lossy(&header).to_ascii_lowercase();
            let range = request
                .lines()
                .find_map(|l| l.strip_prefix("range: bytes="))
                .filter(|_| ranges);
            let (start, end) = range
                .map(|v| {
                    let (start, end) = v.split_once('-').unwrap();
                    (
                        start.parse::<usize>().unwrap(),
                        if end.is_empty() {
                            bytes.len() - 1
                        } else {
                            end.parse::<usize>().unwrap().min(bytes.len() - 1)
                        },
                    )
                })
                .unwrap_or((0, bytes.len() - 1));
            assert!(start <= end);
            let body = &bytes[start..=end];
            if ranges {
                let _ = write!(
                    socket,
                    "HTTP/1.1 206 Partial Content\r\nContent-Length: {}\r\nContent-Range: bytes {start}-{end}/{}\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n",
                    body.len(),
                    bytes.len()
                );
            } else {
                let _ = write!(
                    socket,
                    "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                    body.len()
                );
            }
            if let Some(offset) = split.filter(|_| start == 0) {
                let (first, second) = body.split_at(offset);
                socket.write_all(first).unwrap();
                go.recv_timeout(Duration::from_secs(5)).unwrap();
                socket.write_all(second).unwrap();
            } else {
                let _ = socket.write_all(body);
            }
        }
    });
    let mut decoder = decoder::open_decoder(
        url,
        None,
        if split.is_some() {
            ffmpeg_audio::PacketCacheOptions::new(1_000_000, 500_000, Duration::from_secs(30))
                .with_disk_cache(true, None)
        } else {
            Default::default()
        },
        &stream::StreamOptions::default(),
    )
    .unwrap();
    if let Some(offset) = split {
        decoder.decode_next_chunk().unwrap().unwrap();
        let deadline = Instant::now() + Duration::from_secs(3);
        while decoder.input_bytes_for_test() < offset as u64 {
            assert!(
                Instant::now() < deadline,
                "demux did not reach partial packet"
            );
            thread::sleep(Duration::from_millis(2));
        }
        decoder.decoder_interrupt().request_seek();
        assert!(!decoder.interrupt_handle().load(Ordering::Acquire));
        decoder.seek(0.0).unwrap();
        assert!(!decoder.interrupt_handle().load(Ordering::Acquire));
        release.send(()).unwrap();
    }
    let mut chunks = Vec::new();
    while let Some(chunk) = decoder.decode_next_chunk().unwrap() {
        chunks.push(chunk);
    }
    let active = decoder.startup_budget_active_for_test();
    drop(decoder);
    let _ = stop.send(());
    server.join().unwrap();

    assert!(!active);
    chunks
}
#[test]
fn startup_partial_header_stall_returns_network_failure_before_backoff() {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let url = format!("http://{}/audio.wav", listener.local_addr().unwrap());
    let (stop, wait) = std::sync::mpsc::channel();
    let server = thread::spawn(move || {
        let (mut socket, _) = listener.accept().unwrap();
        let mut header = [0; 4096];
        let _ = socket.read(&mut header);
        socket.write_all(b"HTTP/1.1 206 Partial Content\r\nContent-Length: 4096\r\nContent-Range: bytes 0-4095/4096\r\nConnection: close\r\n\r\nRIFF0000").unwrap();
        let _ = wait.recv_timeout(Duration::from_secs(3));
    });
    let started = Instant::now();
    let result = decoder::open_decoder(
        url,
        None,
        Default::default(),
        &stream::StreamOptions {
            network_timeout: Duration::from_millis(100),
            ..Default::default()
        },
    );
    assert!(result.is_err());
    assert!(started.elapsed() >= Duration::from_millis(50));
    assert!(started.elapsed() < Duration::from_secs(1));
    let _ = stop.send(());
    server.join().unwrap();
}

#[test]
fn startup_exhausted_budget_is_not_success_or_normal_eof() {
    let timing = input_timing::InputTiming::new(None, Duration::ZERO);
    assert!(timing.check_startup_budget().is_err());
    timing.first_pcm();
    assert!(timing.check_startup_budget().is_ok());

    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let url = format!("http://{}/empty-body.wav", listener.local_addr().unwrap());
    let (stop, wait) = std::sync::mpsc::channel();
    let server = thread::spawn(move || {
        let (mut socket, _) = listener.accept().unwrap();
        let mut request = [0; 4096];
        let _ = socket.read(&mut request);
        let bytes = wav();
        write!(
            socket,
            "HTTP/1.1 206 Partial Content\r\nContent-Length: {}\r\nContent-Range: bytes 0-{}/{}\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n",
            bytes.len(), bytes.len() - 1, bytes.len()
        ).unwrap();
        // 完整 WAV 头可让 FFmpeg 完成探测，PCM 正文却一直没有到达。
        socket.write_all(&bytes[..44]).unwrap();
        let _ = wait.recv_timeout(Duration::from_secs(3));
    });
    let started = Instant::now();
    let result = decoder::open_decoder(
        url,
        None,
        ffmpeg_audio::PacketCacheOptions::default(),
        &stream::StreamOptions {
            network_timeout: Duration::from_millis(100),
            ..stream::StreamOptions::default()
        },
    )
    .and_then(|mut data| data.decode_next_chunk());
    let _ = stop.send(());
    server.join().unwrap();
    assert!(result.is_err(), "没有首帧的网络超时不能折叠成正常 EOF");
    assert!(started.elapsed() < Duration::from_secs(1));
}
