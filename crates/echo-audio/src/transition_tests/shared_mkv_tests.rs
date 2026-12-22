use super::*;
use crate::shared::lanes::Auxiliary;
use std::collections::BTreeMap;
use std::io::{Read, Seek, SeekFrom, Write};
use std::net::{SocketAddr, TcpListener, TcpStream};
use std::sync::Condvar;

const RATE: u32 = 8_000;
const BLOCK_FRAMES: usize = 160;
const BLOCKS: usize = 60;

fn ebml(id: &[u8], payload: &[u8]) -> Vec<u8> {
    // 使用已知长度的 EBML 元素，保留全一值给未知长度标记。
    let size = payload.len() as u64;
    let width = (1..=8).find(|n| size < (1u64 << (7 * n)) - 1).unwrap();
    let encoded = (size | (1u64 << (7 * width))).to_be_bytes();
    let mut bytes = id.to_vec();
    bytes.extend_from_slice(&encoded[8 - width..]);
    bytes.extend_from_slice(payload);
    bytes
}

fn uint(id: &[u8], value: u64) -> Vec<u8> {
    let bytes = value.to_be_bytes();
    let start = bytes.iter().position(|byte| *byte != 0).unwrap_or(7);
    ebml(id, &bytes[start..])
}

/// 内联生成约 80 KiB、1.2 秒的双 PCM 音轨 MKV，不依赖外部程序或未入库文件。
/// 第一轨是 200 Hz 伴奏，第二轨是 600 Hz 人声；false 表示声明音轨但不给首帧。
fn mkv_fixture(playable: &[bool]) -> Vec<u8> {
    let mut header = Vec::new();
    for (id, value) in [
        (&[0x42, 0x86][..], 1),
        (&[0x42, 0xf7][..], 1),
        (&[0x42, 0xf2][..], 4),
        (&[0x42, 0xf3][..], 8),
    ] {
        header.extend(uint(id, value));
    }
    header.extend(ebml(&[0x42, 0x82], b"matroska"));
    header.extend(uint(&[0x42, 0x87], 4));
    header.extend(uint(&[0x42, 0x85], 2));
    let mut file = ebml(&[0x1a, 0x45, 0xdf, 0xa3], &header);

    let mut info = uint(&[0x2a, 0xd7, 0xb1], 1_000_000);
    info.extend(ebml(&[0x4d, 0x80], b"echo-test"));
    info.extend(ebml(&[0x57, 0x41], b"echo-test"));
    info.extend(ebml(&[0x44, 0x89], &1200f64.to_be_bytes()));
    let mut segment = ebml(&[0x15, 0x49, 0xa9, 0x66], &info);
    let mut tracks = Vec::new();
    for index in 0..playable.len() {
        let track = index as u64 + 1;
        let mut entry = uint(&[0xd7], track);
        entry.extend(uint(&[0x73, 0xc5], track));
        entry.extend(uint(&[0x83], 2));
        entry.extend(uint(&[0x88], u64::from(index == 0)));
        entry.extend(ebml(&[0x86], b"A_PCM/INT/LIT"));
        let mut audio = ebml(&[0xb5], &f64::from(RATE).to_be_bytes());
        audio.extend(uint(&[0x9f], 2));
        audio.extend(uint(&[0x62, 0x64], 16));
        entry.extend(ebml(&[0xe1], &audio));
        tracks.extend(ebml(&[0xae], &entry));
    }
    segment.extend(ebml(&[0x16, 0x54, 0xae, 0x6b], &tracks));
    let mut cues = Vec::new();
    for block_index in 0..BLOCKS {
        let timestamp = block_index as u64 * 20;
        let cluster_position = segment.len() as u64;
        let mut cluster = uint(&[0xe7], timestamp);
        let mut cue = uint(&[0xb3], timestamp);
        for (index, has_pcm) in playable.iter().enumerate() {
            if !has_pcm {
                continue;
            }
            // SimpleBlock：音轨 VINT、相对时间戳、关键帧标志、双声道小端 PCM。
            let mut block = vec![0x81 + index as u8, 0, 0, 0x80];
            let hz = if index == 0 { 200.0 } else { 600.0 };
            for frame in 0..BLOCK_FRAMES {
                let t = (block_index * BLOCK_FRAMES + frame) as f64 / f64::from(RATE);
                let sample =
                    (0.25 * i16::MAX as f64 * (2.0 * std::f64::consts::PI * hz * t).sin()) as i16;
                block.extend_from_slice(&sample.to_le_bytes());
                block.extend_from_slice(&sample.to_le_bytes());
            }
            cluster.extend(ebml(&[0xa3], &block));
            let mut position = uint(&[0xf7], index as u64 + 1);
            position.extend(uint(&[0xf1], cluster_position));
            cue.extend(ebml(&[0xb7], &position));
        }
        segment.extend(ebml(&[0x1f, 0x43, 0xb6, 0x75], &cluster));
        cues.extend(ebml(&[0xbb], &cue));
    }
    // 为缓存解码器的 seek/reopen 路径提供真实的每轨定位索引。
    segment.extend(ebml(&[0x1c, 0x53, 0xbb, 0x6b], &cues));
    file.extend(ebml(&[0x18, 0x53, 0x80, 0x67], &segment));
    file
}

enum Response {
    Media(Vec<u8>),
    Missing,
    Stalled(Vec<u8>),
}

/// 每个连接只处理一个请求，计数在写响应前完成；退出时唤醒并回收所有线程。
struct CountingServer {
    address: SocketAddr,
    counts: Arc<Mutex<BTreeMap<(String, String), usize>>>,
    stop: Arc<AtomicBool>,
    release: Arc<(Mutex<bool>, Condvar)>,
    stalled: Receiver<()>,
    thread: Option<std::thread::JoinHandle<()>>,
}

impl CountingServer {
    fn start(routes: Vec<(&str, Response)>) -> Self {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let routes: BTreeMap<String, Response> = routes
            .into_iter()
            .map(|(path, response)| (format!("/{path}"), response))
            .collect();
        let routes = Arc::new(routes);
        let counts = Arc::new(Mutex::new(BTreeMap::new()));
        let stop = Arc::new(AtomicBool::new(false));
        let release = Arc::new((Mutex::new(false), Condvar::new()));
        let (stalled_tx, stalled) = std::sync::mpsc::channel();
        let worker_counts = counts.clone();
        let worker_stop = stop.clone();
        let worker_release = release.clone();
        let thread = std::thread::spawn(move || {
            let mut workers = Vec::new();
            while let Ok((mut socket, _)) = listener.accept() {
                if worker_stop.load(Ordering::Acquire) {
                    break;
                }
                let routes = routes.clone();
                let counts = worker_counts.clone();
                let release = worker_release.clone();
                let stalled = stalled_tx.clone();
                workers.push(std::thread::spawn(move || {
                        socket.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
                        socket.set_write_timeout(Some(Duration::from_secs(2))).unwrap();
                        let mut request = Vec::new();
                        let mut byte = [0; 1];
                        while !request.ends_with(b"\r\n\r\n") {
                            if request.len() >= 16 * 1024 || socket.read(&mut byte).ok() != Some(1) {
                                return;
                            }
                            request.push(byte[0]);
                        }
                        let request = String::from_utf8_lossy(&request);
                        let mut parts = request.split_whitespace();
                        let method = parts.next().unwrap().to_string();
                        let path = parts.next().unwrap().to_string();
                        *counts.lock().unwrap().entry((method.clone(), path.clone())).or_insert(0) += 1;
                        let response = routes.get(&path).unwrap_or(&Response::Missing);
                        let (status, body) = match response {
                            Response::Media(bytes) | Response::Stalled(bytes) => ("200 OK", bytes.as_slice()),
                            Response::Missing => ("404 Not Found", &[][..]),
                        };
                        let header = format!(
                            "HTTP/1.1 {status}\r\nContent-Type: audio/x-matroska\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                            body.len()
                        );
                        if socket.write_all(header.as_bytes()).is_err() || method == "HEAD" {
                            return;
                        }
                        if matches!(response, Response::Stalled(_)) {
                            // 响应头和部分实体已交付后才通知测试，确保取消发生在下载中。
                            if socket.write_all(&body[..body.len().min(8)]).is_err() {
                                return;
                            }
                            let _ = stalled.send(());
                            let (lock, wake) = &*release;
                            drop(wake.wait_timeout_while(
                                lock.lock().unwrap(), Duration::from_secs(10), |released| !*released,
                            ).unwrap());
                            return;
                        }
                        let _ = socket.write_all(body);
                    }));
            }
            for worker in workers {
                worker.join().unwrap();
            }
        });
        Self {
            address,
            counts,
            stop,
            release,
            stalled,
            thread: Some(thread),
        }
    }

    fn url(&self, path: &str) -> String {
        format!("http://{}/{path}", self.address)
    }

    fn gets(&self, path: &str) -> usize {
        self.counts
            .lock()
            .unwrap()
            .get(&("GET".into(), format!("/{path}")))
            .copied()
            .unwrap_or(0)
    }

    fn release_stalls(&self) {
        let (lock, wake) = &*self.release;
        *lock.lock().unwrap() = true;
        wake.notify_all();
    }
}

impl Drop for CountingServer {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        self.release_stalls();
        // 唤醒阻塞的 accept，不用轮询或固定等待。
        let _ = TcpStream::connect_timeout(&self.address, Duration::from_secs(1));
        if let Some(thread) = self.thread.take() {
            thread.join().unwrap();
        }
    }
}

fn main_audio() -> Arc<SharedAudio> {
    let main = Arc::new(SharedAudio::new(
        MixFormat::stereo_f32(RATE),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    main.set_track_seq(71);
    main.paused.store(false, Ordering::Release);
    main.set_normalization_gain_db(-3.0);
    main.push_samples(&[0.125; 512]);
    main
}

fn sources(primary: &str, backups: &[String]) -> Vec<multitrack::LaneSource> {
    // 候选故意重复主地址和备用，验证槽内去重不会合并两条音轨。
    let mut candidates = vec![primary.to_string()];
    candidates.extend_from_slice(backups);
    candidates.extend_from_slice(backups);
    [2, 1]
        .into_iter()
        .map(|audio_track_id| LaneSource {
            url: primary.to_string(),
            audio_track_id,
            candidate_urls: candidates.clone(),
            ..Default::default()
        })
        .collect()
}

fn prepare(
    main: &Arc<SharedAudio>,
    sources: Vec<multitrack::LaneSource>,
    cancellation: &PreparationCancellation,
) -> Result<Vec<Auxiliary>, String> {
    multitrack::prepare_transition_aux(
        main,
        sources,
        &PlayerConfig::default(),
        0.0,
        cancellation,
        0.0,
    )
}

fn drain_lane(lane: &Auxiliary) -> Vec<f32> {
    lane.shared.paused.store(false, Ordering::Release);
    let mut samples = Vec::new();
    let mut buffer = [0.0; 512];
    let started = Instant::now();
    while started.elapsed() < Duration::from_secs(3) {
        let frames = lane.shared.pop_into(&mut buffer);
        samples.extend_from_slice(&buffer[..frames * 2]);
        if lane.shared.is_drained_for_output() {
            break;
        }
        if frames == 0 {
            std::thread::park_timeout(Duration::from_millis(1));
        }
    }
    assert!(lane.shared.is_drained_for_output(), "分轨未持续解码至 EOF");
    assert!(!lane.shared.lane_decode_failed());
    assert!(
        samples.len() >= RATE as usize * 2,
        "必须消费超过准备缓冲的一秒 PCM"
    );
    samples
}

fn assert_tone(samples: &[f32], wanted_hz: f64, other_hz: f64) {
    assert!(samples.iter().all(|sample| sample.is_finite()));
    assert!(rms(samples) > 0.05, "不能把两路静音视为不同音轨");
    let power = |hz: f64| {
        let (mut real, mut imag) = (0.0, 0.0);
        for (frame, sample) in samples.iter().step_by(2).enumerate() {
            let phase = 2.0 * std::f64::consts::PI * hz * frame as f64 / f64::from(RATE);
            real += f64::from(*sample) * phase.cos();
            imag += f64::from(*sample) * phase.sin();
        }
        real * real + imag * imag
    };
    assert!(
        power(wanted_hz) > 100.0 * power(other_hz),
        "音轨频率选择错误：期望 {wanted_hz} Hz"
    );
}

#[test]
fn same_mkv_downloads_once_and_real_lane_pipelines_decode_distinct_tracks() {
    let server = CountingServer::start(vec![(
        "stems.mkv",
        Response::Media(mkv_fixture(&[true, true])),
    )]);
    let main = main_audio();
    let aux = prepare(
        &main,
        sources(&server.url("stems.mkv"), &[]),
        &PreparationCancellation::default(),
    )
    .unwrap();
    assert_eq!(aux.len(), 2);
    let vocal_source = aux[0].decoder.lock().unwrap().source.clone();
    let backing_source = aux[1].decoder.lock().unwrap().source.clone();
    assert_eq!(vocal_source.audio_track_id, 2);
    assert_eq!(backing_source.audio_track_id, 1);
    assert!(Arc::ptr_eq(
        vocal_source.shared_input.as_ref().unwrap(),
        backing_source.shared_input.as_ref().unwrap()
    ));
    let vocal = drain_lane(&aux[0]);
    let backing = drain_lane(&aux[1]);
    assert_tone(&vocal, 600.0, 200.0);
    assert_tone(&backing, 200.0, 600.0);
    assert_eq!(vocal.len(), backing.len());
    let difference: Vec<f32> = vocal.iter().zip(&backing).map(|(a, b)| a - b).collect();
    assert!(rms(&difference) > 0.1, "同一轨重复解码不能冒充人声/伴奏");
    drop(aux);
    assert_eq!(server.gets("stems.mkv"), 1, "完整容器只能 GET 一次");
    assert!(main.lanes.get().is_none(), "准备不能提前接入主总线");
}

#[test]
fn missing_corrupt_or_incomplete_mkv_falls_back_once_for_the_whole_group() {
    for failed in [
        Response::Missing,
        Response::Media(b"not a media container".to_vec()),
        Response::Media(mkv_fixture(&[true])),
        Response::Media(mkv_fixture(&[true, false])),
    ] {
        let server = CountingServer::start(vec![
            ("primary.mkv", failed),
            ("backup.mkv", Response::Media(mkv_fixture(&[true, true]))),
            ("unused.mkv", Response::Media(mkv_fixture(&[true, true]))),
        ]);
        let backups = vec![server.url("backup.mkv"), server.url("unused.mkv")];
        let main = main_audio();
        let aux = prepare(
            &main,
            sources(&server.url("primary.mkv"), &backups),
            &PreparationCancellation::default(),
        )
        .unwrap();
        assert_eq!(aux.len(), 2);
        for lane in &aux {
            assert_eq!(
                lane.decoder.lock().unwrap().source.url,
                backups[0],
                "两轨必须认领同一备用地址"
            );
        }
        assert_tone(&drain_lane(&aux[0]), 600.0, 200.0);
        assert_tone(&drain_lane(&aux[1]), 200.0, 600.0);
        drop(aux);
        assert_eq!(server.gets("primary.mkv"), 1);
        assert_eq!(server.gets("backup.mkv"), 1);
        assert_eq!(server.gets("unused.mkv"), 0, "成功后不再访问其余候选");
    }
}

#[test]
fn all_candidates_failing_rejects_even_a_partially_valid_group_without_touching_main() {
    let server = CountingServer::start(vec![
        ("primary.mkv", Response::Media(mkv_fixture(&[true, false]))),
        ("backup.mkv", Response::Media(b"invalid MKV".to_vec())),
        ("missing.mkv", Response::Missing),
    ]);
    let main = main_audio();
    let before = (
        main.current_decode_generation(),
        main.played_sample_count(),
        main.buffered_output_samples(),
        main.normalization_gain(),
    );
    let mut sources = sources(
        &server.url("primary.mkv"),
        &[server.url("backup.mkv"), server.url("missing.mkv")],
    );
    // 第一条能解码、第二条没有首帧，也必须整组拒绝，不能提交半组。
    sources[0].audio_track_id = 1;
    sources[1].audio_track_id = 2;
    let result = prepare(&main, sources, &PreparationCancellation::default());
    assert!(result.is_err());
    assert!(main.lanes.get().is_none());
    assert_eq!(main.current_track_seq(), 71);
    assert!(!main.paused.load(Ordering::Acquire));
    assert!(!main.should_stop_decoding());
    assert_eq!(
        before,
        (
            main.current_decode_generation(),
            main.played_sample_count(),
            main.buffered_output_samples(),
            main.normalization_gain(),
        )
    );
    let mut original = [0.0; 512];
    assert_eq!(main.pop_into(&mut original), 256);
    // pop_into 会应用主轨原有的 -3 dB 归一化，不能把正常增益误判为分轨改动。
    let expected = 0.125 * before.3;
    assert!(
        original
            .iter()
            .all(|sample| (*sample - expected).abs() < 1e-6),
        "失败不能清空或改变原声 PCM"
    );
    for path in ["primary.mkv", "backup.mkv", "missing.mkv"] {
        assert_eq!(server.gets(path), 1);
    }
}

#[test]
fn already_cancelled_group_never_visits_any_candidate() {
    let server = CountingServer::start(vec![
        ("primary.mkv", Response::Media(mkv_fixture(&[true, true]))),
        ("backup.mkv", Response::Media(mkv_fixture(&[true, true]))),
    ]);
    let cancellation = PreparationCancellation::default();
    cancellation.cancel();
    let main = main_audio();
    let result = prepare(
        &main,
        sources(&server.url("primary.mkv"), &[server.url("backup.mkv")]),
        &cancellation,
    );
    assert!(result.err().unwrap().contains("cancelled"));
    assert!(
        server.counts.lock().unwrap().is_empty(),
        "取消后连 HEAD 都不应发送"
    );
    assert!(main.lanes.get().is_none());
    assert_eq!(main.buffered_output_samples(), 512);
}

#[test]
fn cancelling_a_blocked_download_returns_before_release_and_never_tries_backup() {
    let server = CountingServer::start(vec![
        ("primary.mkv", Response::Stalled(mkv_fixture(&[true, true]))),
        ("backup.mkv", Response::Media(mkv_fixture(&[true, true]))),
    ]);
    let cancellation = Arc::new(PreparationCancellation::default());
    let pending = cancellation.clone();
    let main = main_audio();
    let pending_main = main.clone();
    let sources = sources(&server.url("primary.mkv"), &[server.url("backup.mkv")]);
    let (finished, result) = std::sync::mpsc::channel();
    let worker = std::thread::spawn(move || {
        let prepared = prepare(&pending_main, sources, &pending).map(drop);
        let _ = finished.send(prepared);
    });
    server
        .stalled
        .recv_timeout(Duration::from_secs(3))
        .expect("已收到响应头和部分下载实体");
    let started = Instant::now();
    cancellation.cancel();
    let completed = result.recv_timeout(Duration::from_secs(2));
    let elapsed = started.elapsed();
    // 无论断言结果如何都先释放服务器，避免失败用例遗留阻塞线程。
    server.release_stalls();
    worker.join().unwrap();
    assert!(
        completed
            .expect("取消必须在服务器释放前返回")
            .unwrap_err()
            .contains("cancelled")
    );
    assert!(
        elapsed < Duration::from_secs(2),
        "取消不能等满每地址八秒预算"
    );
    assert_eq!(server.gets("primary.mkv"), 1);
    assert_eq!(server.gets("backup.mkv"), 0);
    assert!(main.lanes.get().is_none());
    assert_eq!(main.current_track_seq(), 71);
    assert_eq!(main.buffered_output_samples(), 512);
    assert!(!main.should_stop_decoding());
}

#[test]
fn shared_cache_survives_one_lane_cancellation_and_sibling_seek_and_reopen_without_gets() {
    let fixture = mkv_fixture(&[true, true]);
    let server = CountingServer::start(vec![("stems.mkv", Response::Media(fixture.clone()))]);
    let cancellation = PreparationCancellation::default();
    let main = main_audio();
    let mut aux = prepare(&main, sources(&server.url("stems.mkv"), &[]), &cancellation).unwrap();
    let source = aux[1].decoder.lock().unwrap().source.clone();
    let cache = source.shared_input.as_ref().unwrap().clone();
    let cancelled = Arc::new(AtomicBool::new(false));
    let sibling_interrupt = Arc::new(AtomicBool::new(false));
    let mut first = cache.reader(cancelled.clone());
    let mut sibling = cache.reader(sibling_interrupt.clone());
    let mut prefix = [0; 4];
    first.read_exact(&mut prefix).unwrap();
    cancelled.store(true, Ordering::Release);
    assert_eq!(
        first.read(&mut prefix).unwrap_err().kind(),
        std::io::ErrorKind::Interrupted
    );
    assert_eq!(
        first.seek(SeekFrom::Start(0)).unwrap_err().kind(),
        std::io::ErrorKind::Interrupted
    );
    drop(first);
    let first_lane = aux.remove(0);
    first_lane.shared.request_stop();
    drop(first_lane);
    assert!(!cancellation.is_cancelled());
    assert!(!sibling_interrupt.load(Ordering::Acquire));
    sibling.seek(SeekFrom::End(-4)).unwrap();
    sibling.read_exact(&mut prefix).unwrap();
    assert_eq!(&prefix, &fixture[fixture.len() - 4..]);
    sibling.seek(SeekFrom::Start(0)).unwrap();
    sibling.read_exact(&mut prefix).unwrap();
    assert_eq!(&prefix, &fixture[..4]);
    assert_tone(&drain_lane(&aux[0]), 200.0, 600.0);
    drop(aux);

    // 与 EOF 后重启分轨相同，从音源快照中的缓存重新创建解码器并定位。
    let mut reopened = DecoderData::open_shared_input(
        &cache,
        audio_stream_ordinal_from_track_id(source.audio_track_id.into()),
        Arc::new(AtomicBool::new(false)),
        PlayerConfig::default().packet_cache_options_for_url(&source.url),
    )
    .unwrap();
    reopened.prepare_seamless_seek(0.4).unwrap();
    reopened.set_discard_before_secs(Some(0.4));
    let mut frames = 0;
    while let Some(chunk) = reopened.decode_next_chunk().expect("缓存定位后解码到 EOF") {
        let expected = 0.4 + frames as f64 / f64::from(RATE);
        assert!((chunk.pts_secs.unwrap() - expected).abs() < 1.0 / f64::from(RATE) + 1e-6);
        frames += chunk.frames;
    }
    assert_eq!(frames, RATE as usize * 4 / 5);
    assert_eq!(server.gets("stems.mkv"), 1, "取消、定位和重启都只能读缓存");
    assert!(!cancellation.is_cancelled());
}
