//! Real HTTP framing and synthesized audio only; never open an audio device.
use super::*;
use ffmpeg_audio::{HttpAudioSource, HttpAudioSourceOptions};
use std::{
    io::{Read, Seek, SeekFrom, Write},
    net::{TcpListener, TcpStream},
    path::PathBuf,
    sync::Mutex,
    time::Instant,
};

struct Server {
    url: String,
    requests: Arc<Mutex<Vec<String>>>,
    stop: Arc<AtomicBool>,
    thread: Option<thread::JoinHandle<()>>,
}
impl Server {
    fn new(
        handler: impl Fn(&mut TcpStream, &str, usize, &AtomicBool) + Send + Sync + 'static,
    ) -> Self {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        listener.set_nonblocking(true).unwrap();
        let url = format!("http://{}", listener.local_addr().unwrap());
        let requests = Arc::new(Mutex::new(Vec::new()));
        let seen = requests.clone();
        let stop = Arc::new(AtomicBool::new(false));
        let stopped = stop.clone();
        let handler = Arc::new(handler);
        let worker = thread::spawn(move || {
            let mut children = Vec::new();
            while !stopped.load(Ordering::Acquire) {
                let Ok((mut stream, _)) = listener.accept() else {
                    thread::sleep(Duration::from_millis(2));
                    continue;
                };
                let seen = seen.clone();
                let stopped = stopped.clone();
                let handler = handler.clone();
                children.push(thread::spawn(move || {
                    stream.set_nonblocking(false).unwrap();
                    stream
                        .set_read_timeout(Some(Duration::from_millis(200)))
                        .unwrap();
                    stream
                        .set_write_timeout(Some(Duration::from_secs(1)))
                        .unwrap();
                    let mut bytes = Vec::new();
                    while bytes.len() < 8192 && !bytes.ends_with(b"\r\n\r\n") {
                        let mut buffer = [0; 1024];
                        match stream.read(&mut buffer) {
                            Ok(0) | Err(_) => return,
                            Ok(n) => bytes.extend_from_slice(&buffer[..n]),
                        }
                    }
                    let request = String::from_utf8(bytes).unwrap();
                    let index = {
                        let mut seen = seen.lock().unwrap();
                        let i = seen.len();
                        seen.push(request.clone());
                        i
                    };
                    handler(&mut stream, &request, index, &stopped);
                }));
            }
            for child in children {
                child.join().unwrap();
            }
        });
        Self {
            url,
            requests,
            stop,
            thread: Some(worker),
        }
    }
    fn source(&self, flag: Arc<AtomicBool>) -> HttpAudioSource {
        HttpAudioSource::new_with_options_and_cancel_flag(
            &self.url,
            HttpAudioSourceOptions {
                startup_budget: None,
                connect_timeout: Duration::from_secs(1),
                recv_timeout: Duration::from_secs(2),
                proxy_url: None,
                user_agent: Some("EchoIcecastRegression/1".into()),
            },
            flag,
        )
        .unwrap()
    }
    fn decoder(
        &self,
        cache: ffmpeg_audio::PacketCacheOptions,
        flag: Arc<AtomicBool>,
    ) -> decoder::DecoderData {
        decoder::DecoderData::open(
            self.url.clone(),
            None,
            flag,
            cache,
            &stream::StreamOptions {
                network_timeout: Duration::from_secs(2),
                user_agent: "EchoIcecastRegression/1".into(),
                ..Default::default()
            },
        )
        .unwrap()
    }
}
impl Drop for Server {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        self.thread.take().unwrap().join().unwrap();
    }
}
fn chunks(stream: &mut TcpStream, headers: &str, bytes: &[u8], complete: bool) {
    let _ = write!(
        stream,
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n{headers}\r\n"
    );
    for chunk in bytes.chunks(113) {
        if write!(stream, "{:x}\r\n", chunk.len()).is_err()
            || stream.write_all(chunk).is_err()
            || stream.write_all(b"\r\n").is_err()
        {
            return;
        }
    }
    if complete {
        let _ = stream.write_all(b"0\r\n\r\n");
    }
}
fn interleave(audio: &[u8], interval: usize) -> Vec<u8> {
    let mut wire = Vec::new();
    for (i, audio) in audio.chunks(interval).enumerate() {
        wire.extend_from_slice(audio);
        if audio.len() == interval {
            let length = [0u8, 1, 255][i % 3];
            wire.push(length);
            wire.extend(std::iter::repeat_n(b'X', usize::from(length) * 16));
        }
    }
    wire
}
fn fixture(extension: &str) -> Vec<u8> {
    std::fs::read(
        PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join(format!("../../tests/fixtures/audio/hls/direct.{extension}")),
    )
    .unwrap()
}
fn decode_all(decoder: &mut decoder::DecoderData) -> Vec<shared::DecodedAudioChunk> {
    let mut chunks = Vec::new();
    while let Some(chunk) = decoder.decode_next_chunk().unwrap() {
        chunks.push(chunk);
    }
    chunks
}
#[test]
fn icecast_mp3_aac_decode_identical_pcm_with_icy_metadata_and_live_policy() {
    for extension in ["mp3", "aac"] {
        let audio = fixture(extension);
        let plain = audio.clone();
        let server = Server::new(move |socket, _, _, _| {
            chunks(socket, "Content-Type: audio/mpeg\r\n", &plain, true)
        });
        let flag = Arc::new(AtomicBool::new(false));
        let mut finite = server.decoder(ffmpeg_audio::PacketCacheOptions::default(), flag.clone());
        assert!(
            !finite.is_live(),
            "chunked/no length is not a live declaration"
        );
        assert!(finite.capabilities().seekable);
        let expected = decode_all(&mut finite);
        assert!(expected.iter().map(|c| c.frames).sum::<usize>() > 80_000);
        drop(finite);
        flag.store(true, Ordering::Release);
        let wire = interleave(&audio, 137);
        let radio = Server::new(move |socket, request, _, _| {
            if request.starts_with("GET / ") {
                let _ = socket.write_all(b"HTTP/1.1 302 Found\r\nLocation: /radio\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            } else {
                chunks(
                    socket,
                    "Content-Type: audio/mpeg\r\nIcY-MeTaDaTa: 1\r\nIcY-MeTaInT: 137\r\n",
                    &wire,
                    true,
                );
            }
        });
        let flag = Arc::new(AtomicBool::new(false));
        let cache_dir =
            std::env::temp_dir().join(format!("echo-icy-cache-{}-{extension}", std::process::id()));
        assert!(!cache_dir.exists());
        let cache = ffmpeg_audio::PacketCacheOptions::default()
            .with_disk_cache(true, Some(cache_dir.clone()));
        let mut decoder = radio.decoder(cache, flag.clone());
        assert!(decoder.is_live());
        assert_eq!(decoder.capabilities().timeline_kind, "live");
        assert!(!decoder.capabilities().seekable);
        assert_eq!(decoder.duration_secs(), 0.0);
        assert!(decoder.seek(1.0).is_err());
        let actual = decode_all(&mut decoder);
        assert_eq!(actual.len(), expected.len());
        let mut end = 0.0;
        for (a, b) in actual.iter().zip(&expected) {
            assert_eq!(a.frames, b.frames);
            assert_eq!(a.data, b.data, "metadata must not corrupt or lose PCM");
            assert!((a.pts_secs.unwrap() - end).abs() < 1e-8);
            end += a.frames as f64 / f64::from(a.format.sample_rate);
        }
        assert!(
            !cache_dir.exists(),
            "live policy must disable disk cache before its worker starts"
        );
        flag.store(true, Ordering::Release);
        drop(decoder);
        for request in radio.requests.lock().unwrap().iter() {
            assert!(
                !request.to_ascii_lowercase().contains("icy-metadata:"),
                "do not opt into new framing on ordinary requests"
            );
            assert!(request.contains("EchoIcecastRegression/1"));
        }
    }
}
#[test]
fn icecast_headers_without_interval_preserve_every_audio_byte() {
    let body: Vec<_> = (0..32_000).map(|n| n as u8).collect();
    let expected = body.clone();
    let server = Server::new(move |socket, _, _, _| {
        chunks(
            socket,
            "icy-name: Synthetic station\r\nicy-pub: 0\r\n",
            &body,
            true,
        )
    });
    let mut source = server.source(Arc::new(AtomicBool::new(false)));
    assert!(source.is_live());
    assert!(source.seek(SeekFrom::Start(1)).is_err());
    let mut actual = Vec::new();
    source.read_to_end(&mut actual).unwrap();
    assert_eq!(actual, expected);
}
#[test]
fn icecast_reconnect_resets_interval_and_never_resumes_a_byte_range() {
    let server = Server::new(|socket, _, index, _| {
        if index == 0 {
            chunks(socket, "icy-metaint: 3\r\n", b"abc\x01partial", false);
        } else {
            let body = interleave(b"defgh", 2);
            chunks(socket, "icy-metaint: 2\r\n", &body, true);
        }
    });
    let mut source = server.source(Arc::new(AtomicBool::new(false)));
    let mut actual = Vec::new();
    source.read_to_end(&mut actual).unwrap();
    assert_eq!(actual, b"abcdefgh");
    let requests = server.requests.lock().unwrap();
    assert_eq!(requests.len(), 2);
    assert!(!requests[1].to_ascii_lowercase().contains("range:"));
    assert!(requests[1].contains("EchoIcecastRegression/1"));
}
#[test]
fn icecast_rejects_malformed_or_truncated_metadata_promptly() {
    for interval in ["0", "-1", "abc", "18446744073709551616"] {
        let header = format!("icy-metaint: {interval}\r\n");
        let server = Server::new(move |socket, _, _, _| chunks(socket, &header, b"abc", true));
        let started = Instant::now();
        assert!(HttpAudioSource::new(&server.url).is_err());
        assert!(started.elapsed() < Duration::from_secs(1));
    }
    let server =
        Server::new(|socket, _, _, _| chunks(socket, "icy-metaint: 3\r\n", b"abc\x01short", true));
    let mut source = server.source(Arc::new(AtomicBool::new(false)));
    let mut audio = Vec::new();
    let error = source.read_to_end(&mut audio).unwrap_err();
    assert_eq!(error.kind(), std::io::ErrorKind::InvalidData);
    assert_eq!(audio, b"abc");
    assert_eq!(server.requests.lock().unwrap().len(), 1);
}
#[test]
fn icecast_cancellation_interrupts_a_blocked_metadata_read_and_stops_requests() {
    let disconnected = Arc::new(AtomicBool::new(false));
    let closed = disconnected.clone();
    let server = Server::new(move |socket, _, _, stop| {
        chunks(socket, "icy-metaint: 4\r\n", b"abcd\xffx", false);
        let mut byte = [0];
        while !stop.load(Ordering::Acquire) {
            match socket.read(&mut byte) {
                Ok(0) => {
                    closed.store(true, Ordering::Release);
                    break;
                }
                Ok(_) => {}
                Err(e)
                    if matches!(
                        e.kind(),
                        std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut
                    ) => {}
                Err(_) => break,
            }
        }
    });
    let flag = Arc::new(AtomicBool::new(false));
    let mut source = server.source(flag.clone());
    let mut audio = [0; 4];
    source.read_exact(&mut audio).unwrap();
    assert_eq!(&audio, b"abcd");
    let read = thread::spawn(move || source.read(&mut [0; 1]));
    thread::sleep(Duration::from_millis(80));
    let started = Instant::now();
    flag.store(true, Ordering::Release);
    assert_eq!(
        read.join().unwrap().unwrap_err().kind(),
        std::io::ErrorKind::Interrupted
    );
    assert!(started.elapsed() < Duration::from_secs(1));
    let count = server.requests.lock().unwrap().len();
    thread::sleep(Duration::from_millis(250));
    assert!(disconnected.load(Ordering::Acquire));
    assert_eq!(server.requests.lock().unwrap().len(), count);
}
#[test]
fn icecast_reopening_starts_a_new_live_input_instead_of_seeking_old_bytes() {
    let server = Server::new(|socket, _, index, _| {
        let audio = [b'0' + index as u8; 16];
        chunks(socket, "icy-metaint: 5\r\n", &interleave(&audio, 5), true);
    });
    for index in 0..2 {
        let mut source = server.source(Arc::new(AtomicBool::new(false)));
        let mut actual = Vec::new();
        source.read_to_end(&mut actual).unwrap();
        assert_eq!(actual, vec![b'0' + index; 16]);
    }
}

#[test]
fn icecast_reader_applies_bounded_live_cache_before_decoding() {
    let audio = fixture("aac").repeat(60);
    let server = Server::new(move |socket, _, _, _| {
        chunks(socket, "icy-name: Cache policy fixture\r\n", &audio, true)
    });
    let flag = Arc::new(AtomicBool::new(false));
    let source = server.source(flag.clone());
    let live = source.is_live();
    let cache = ffmpeg_audio::PacketCacheOptions::default().with_disk_cache(true, None);
    let mut reader = ffmpeg_audio::AudioReader::new_input(
        source,
        None,
        cache,
        flag.clone(),
        ffmpeg_audio::InputOptions { live },
    )
    .unwrap();
    assert!(reader.is_live());
    assert!(reader.duration().is_none());
    assert!(
        reader
            .seek(Duration::from_secs(1), ffmpeg_audio::SeekMode::Coarse)
            .is_err()
    );
    assert!(reader.receive_frame().unwrap().is_some());
    let started = Instant::now();
    loop {
        let stats = reader.packet_cache_stats();
        if stats
            .forward_duration
            .is_some_and(|value| value > Duration::from_secs(11))
        {
            assert!(stats.forward_duration.unwrap() < Duration::from_millis(12_100));
            assert!(stats.total_bytes <= 8 * 1024 * 1024);
            assert_eq!(stats.back_bytes, 0);
            assert!(stats.file_cache_bytes.is_none());
            break;
        }
        assert!(started.elapsed() < Duration::from_secs(2), "{stats:?}");
        thread::sleep(Duration::from_millis(10));
    }
    flag.store(true, Ordering::Release);
    drop(reader);
}

#[test]
#[ignore = "Explicit public radio probe; deterministic local fixtures cover the protocol by default"]
fn icecast_public_station_has_live_capabilities_and_decodes_pcm() {
    let flag = Arc::new(AtomicBool::new(false));
    let worker_flag = flag.clone();
    let (send, receive) = std::sync::mpsc::sync_channel(1);
    let worker = thread::spawn(move || {
        let result = decoder::DecoderData::open(
            "https://lhttp.qtfm.cn/live/5022551/64k.mp3".into(),
            None,
            worker_flag,
            ffmpeg_audio::PacketCacheOptions::default(),
            &stream::StreamOptions {
                network_timeout: Duration::from_secs(3),
                ..Default::default()
            },
        )
        .and_then(|mut decoder| {
            assert!(decoder.is_live());
            assert!(!decoder.capabilities().seekable);
            assert_eq!(decoder.duration_secs(), 0.0);
            let chunks = decoder.predecode_chunks(1.0)?;
            assert!(chunks.iter().map(|v| v.frames).sum::<usize>() > 20_000);
            assert!(chunks.iter().any(|v| match &v.data {
                shared::DecodedAudioData::F32(samples) => samples.iter().any(|v| v.abs() > 0.00001),
                shared::DecodedAudioData::I16(samples) => samples.iter().any(|v| *v != 0),
                _ => false,
            }));
            Ok(())
        });
        let _ = send.send(result);
    });
    let result = receive.recv_timeout(Duration::from_secs(15));
    flag.store(true, Ordering::Release);
    worker.join().unwrap();
    result.expect("public radio probe deadline").unwrap();
}
