//! Synchronized stems. Only slot zero has a PlaybackSession and an AO.
use super::*;
use shared::lanes::{Auxiliary, LaneDecoder, MAX_LANES, MultiBus};

/// Keep the audio ordinal with its source through seek and device changes.
/// KTV accompaniment and vocals may share a single Matroska URL.
#[derive(Clone, Default, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct LaneSource {
    pub url: String,
    #[serde(default)]
    pub audio_track_id: u16,
    /// Alternate locations for the same container, in source priority order.
    #[serde(default)]
    pub candidate_urls: Vec<String>,
    #[serde(skip)]
    pub(crate) shared_input: Option<Arc<stream::shared_input::SharedInput>>,
}

// A retained download is an implementation detail of the selected source.
impl PartialEq for LaneSource {
    fn eq(&self, other: &Self) -> bool {
        self.url == other.url && self.audio_track_id == other.audio_track_id
    }
}
impl Eq for LaneSource {}

impl From<String> for LaneSource {
    fn from(url: String) -> Self {
        Self {
            url,
            ..Default::default()
        }
    }
}

pub fn load_lanes(urls: Vec<String>, sequence: u64) -> crate::Result<Work<LoadFileTask>> {
    load_lane_sources(urls.into_iter().map(Into::into).collect(), sequence)
}

pub fn load_lane_sources(
    mut urls: Vec<LaneSource>,
    sequence: u64,
) -> crate::Result<Work<LoadFileTask>> {
    if !(2..=MAX_LANES).contains(&urls.len())
        || urls
            .iter()
            .any(|s| s.url.trim().is_empty() || s.audio_track_id > 256)
    {
        return Err(EngineError::from_reason(
            "expected two or three audio sources",
        ));
    }
    if output::airplay_tap::is_enabled() {
        return Err(EngineError::from_reason(
            "multi-source playback does not support AirPlay",
        ));
    }
    cancel_source_replacement()?;
    invalidate_seek_requests();
    cancel_runtime_fade();
    let main = urls.remove(0);
    Ok(Work::new(LoadFileTask {
        url: main.url,
        auxiliaries: urls,
        seq: sequence,
        audio_stream_ordinal: audio_stream_ordinal_from_track_id(main.audio_track_id.into()),
        open_request_seq: next_source_open_request_seq(),
        interrupt: Arc::new(AtomicBool::new(false)),
    }))
}

/// 每次请求独立分配 token。cancelled 不交给 reader，seek 不能将其复活。
pub(crate) struct LaneAttachmentRequest {
    sequence: u64,
    main: Arc<SharedAudio>,
    generation: u64,
    cancelled: AtomicBool,
    interrupts: Mutex<Vec<Arc<AtomicBool>>>,
}

impl LaneAttachmentRequest {
    pub(crate) fn cancel(&self) {
        self.cancelled.store(true, Ordering::Release);
        for io in self
            .interrupts
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .iter()
        {
            io.store(true, Ordering::Release);
        }
    }

    fn reader_interrupt(&self) -> Arc<AtomicBool> {
        let mut interrupts = self.interrupts.lock().unwrap_or_else(|e| e.into_inner());
        let io = Arc::new(AtomicBool::new(!self.valid()));
        interrupts.push(io.clone());
        io
    }

    fn valid(&self) -> bool {
        !self.cancelled.load(Ordering::Acquire)
            && self.main.current_track_seq() == self.sequence
            && self.main.is_decode_generation_current(self.generation)
            && !self.main.should_stop_decoding()
    }

    fn current(&self, runtime: &PlayerRuntime) -> bool {
        self.valid()
            && runtime
                .session
                .as_ref()
                .is_some_and(|s| Arc::ptr_eq(&s.shared, &self.main))
            && runtime
                .lane_attachment
                .as_ref()
                .is_some_and(|r| std::ptr::eq(r.as_ref(), self))
    }
}

/// 确认请求正是当前已驻留的两条分轨。关闭/重新开启或迟到确认不能要求重载主轨。
fn matches_attached_sources(main: &SharedAudio, sources: &[LaneSource]) -> bool {
    let lanes = main.auxiliaries();
    lanes.len() == sources.len()
        && lanes.iter().zip(sources).all(|(lane, source)| {
            let decoder = lane.decoder.lock().unwrap_or_else(|e| e.into_inner());
            decoder.source.audio_track_id == source.audio_track_id
                && (decoder.source.url == source.url
                    || source.candidate_urls.contains(&decoder.source.url))
        })
}

pub struct AttachLanesTask {
    sources: Result<Vec<LaneSource>, String>,
    request: Option<Arc<LaneAttachmentRequest>>,
    config: PlayerConfig,
    balance: Option<f64>,
}

pub(super) fn valid_stems(sources: &[LaneSource]) -> bool {
    sources.len() == 2
        && sources[0] != sources[1]
        && sources.iter().all(|s| {
            !s.url.trim().is_empty()
                && s.url.len() <= 16_384
                && s.audio_track_id <= 256
                && s.candidate_urls.len() < 32
                && s.candidate_urls.iter().all(|url| {
                    !url.trim().is_empty()
                        && url.len() <= 16_384
                        && stream::is_network_url(url) == stream::is_network_url(&s.url)
                })
        })
        && (sources[0].url != sources[1].url || sources.iter().all(|s| s.audio_track_id > 0))
}

/// Attach two synchronized stems to an existing original. Registration is
/// synchronous so a later cancellation can never race ahead of registration.
pub fn attach_lanes(
    sources: Vec<LaneSource>,
    sequence: u64,
    balance: f64,
) -> Work<AttachLanesTask> {
    let sources = if valid_stems(&sources) && (-1.0..=1.0).contains(&balance) {
        Ok(sources)
    } else {
        Err("invalid lane attachment".into())
    };
    let balance = Some(balance);
    let expected_sources = sources.as_ref().ok().cloned().unwrap_or_default();
    let registration = if sources.is_ok() && !output::airplay_tap::is_enabled() {
        call_core_command("begin-lane-attachment", move |runtime| {
            let main = runtime
                .session
                .as_ref()
                .map(|s| s.shared.clone())
                .filter(|s| {
                    s.current_track_seq() == sequence
                        && !s.lane_transition_active()
                        && (s.lanes.get().is_none()
                            || matches_attached_sources(s, &expected_sources))
                        && !s.should_stop_decoding()
                        && runtime.seek_restore_paused.is_none()
                });
            let Some(main) = main else {
                return Ok(None);
            };
            runtime.cancel_pending_lane_attachment();
            let request = Arc::new(LaneAttachmentRequest {
                sequence,
                generation: main.current_decode_generation(),
                main,
                cancelled: AtomicBool::new(false),
                interrupts: Mutex::new(Vec::new()),
            });
            runtime.lane_attachment = Some(request.clone());
            Ok(Some((request, runtime.config.clone())))
        })
        .ok()
        .flatten()
    } else {
        None
    };
    let (request, config) =
        registration.map_or((None, PlayerConfig::default()), |(r, c)| (Some(r), c));
    Work::new(AttachLanesTask {
        sources,
        request,
        config,
        balance,
    })
}

pub fn cancel_lane_attachment(sequence: Option<u64>) -> crate::Result<()> {
    call_core_command("cancel-lane-attachment", move |runtime| {
        if runtime
            .lane_attachment
            .as_ref()
            .is_some_and(|r| sequence.is_none_or(|s| s == r.sequence))
        {
            runtime.cancel_pending_lane_attachment();
        }
        Ok(())
    })
}

/// Release idle stems without replacing the master decoder or its device.
pub fn detach_lanes(sequence: u64) -> crate::Result<bool> {
    call_core_command("detach-stems", move |runtime| {
        let Some(main) = runtime.session.as_ref().map(|s| s.shared.clone()) else {
            return Ok(false);
        };
        if main.current_track_seq() != sequence {
            return Ok(false);
        }
        runtime.cancel_pending_lane_attachment();
        Ok(main.lanes.detach())
    })
}

impl AttachLanesTask {
    fn prepare_attachment(
        &self,
        request: &Arc<LaneAttachmentRequest>,
    ) -> Result<Vec<Auxiliary>, String> {
        let main = &request.main;
        let settings = main.dsp_settings();
        let mut lanes = Vec::with_capacity(2);
        let inputs = prepare_stem_inputs(
            self.sources.as_ref().map_err(Clone::clone)?,
            &self.config,
            request.sequence,
            || request.reader_interrupt(),
            || !request.valid(),
        )?;
        for (source, mut data) in inputs {
            if !request.valid() {
                return Err("lane attachment cancelled".into());
            }
            let frame = main.played_sample_count();
            let position = frame as f64 / f64::from(main.mix_format.sample_rate);
            if position > 0. {
                data.prepare_cancellable_seek(position, || !request.valid())?;
                data.set_discard_before_secs(Some(position));
            }
            if !request.valid() {
                return Err("lane attachment cancelled".into());
            }
            let shared = Arc::new(SharedAudio::with_output_buffer(
                main.mix_format,
                self.config.audio_buffer_secs,
                self.config.playback_stall_timeout_secs,
                &settings,
            ));
            shared.set_secondary();
            shared.set_track_seq(request.sequence);
            shared.set_lane_position(position);
            shared.set_lane_duration(data.duration_secs());
            shared.bind_interrupt(data.decoder_interrupt());
            let graph = audio_graph::AudioFilterGraph::new(main.mix_format, &settings)?;
            let filter = filter::spawn_filter_thread_with_graph(shared.clone(), Some(graph))?;
            let mut lane = Auxiliary {
                shared,
                filter: Some(filter),
                decoder: Mutex::new(LaneDecoder {
                    source,
                    thread: None,
                    commands: None,
                }),
            };
            let (worker, commands) = decoder::spawn_decode_worker(
                data,
                lane.shared.clone(),
                lane.shared.current_decode_generation(),
            )?;
            let decoder = lane.decoder.get_mut().unwrap_or_else(|e| e.into_inner());
            decoder.thread = Some(worker);
            decoder.commands = Some(commands);
            lanes.push(lane);
        }
        // 后台持续丢弃已播放 PCM，保持有限缓冲可追上主轨；实时线程不等待解码。
        let deadline = Instant::now() + Duration::from_secs(10);
        // 不能要求超过用户的输出缓冲目标，否则低延迟会话永远无法达到 ready。
        let preroll = (f64::from(main.mix_format.sample_rate)
            * self.config.audio_buffer_secs.clamp(0.05, 0.1)) as usize;
        loop {
            if !request.valid() {
                return Err("lane attachment cancelled".into());
            }
            let cursor = main.played_sample_count();
            let mut ready = true;
            for lane in &lanes {
                lane.shared.discard_lane_before(cursor);
                if lane.shared.lane_decode_failed() {
                    return Err("audio lane decode failed".into());
                }
                ready &= lane.shared.lane_input_frame() >= cursor
                    && lane.shared.buffered_output_samples() >= preroll * main.mix_format.channels;
                if lane.shared.is_drained_for_output() {
                    return Err("audio lane ended before attachment".into());
                }
            }
            if ready {
                return Ok(lanes);
            }
            if Instant::now() >= deadline {
                return Err("audio lane attachment timed out".into());
            }
            thread::park_timeout(Duration::from_millis(2));
        }
    }
}

impl Command for AttachLanesTask {
    type Output = bool;
    fn compute(&mut self) -> crate::Result<bool> {
        let Some(request) = self.request.clone() else {
            return Ok(false);
        };
        if request.main.lanes.get().is_some() {
            let sources = self.sources.as_ref().ok().cloned().unwrap_or_default();
            let balance = self.balance;
            return Ok(call_core_command("reuse-lane-attachment", move |runtime| {
                if !request.current(runtime)
                    || request.main.lane_transition_active()
                    || !matches_attached_sources(&request.main, &sources)
                {
                    if runtime
                        .lane_attachment
                        .as_ref()
                        .is_some_and(|active| Arc::ptr_eq(active, &request))
                    {
                        runtime.cancel_pending_lane_attachment();
                    }
                    return Ok(false);
                }
                runtime.lane_attachment = None;
                shared::lanes::set_stem_balance(balance.unwrap_or(0.))?;
                Ok(true)
            })
            .unwrap_or(false));
        }
        let candidate = self.prepare_attachment(&request);
        self.commit_attachment(request, candidate)
    }
}

impl AttachLanesTask {
    fn commit_attachment(
        &self,
        request: Arc<LaneAttachmentRequest>,
        candidate: Result<Vec<Auxiliary>, String>,
    ) -> crate::Result<bool> {
        let balance = self.balance;
        let current = request.clone();
        let result = call_core_command("commit-lane-attachment", move |runtime| {
            if !current.current(runtime) {
                if runtime
                    .lane_attachment
                    .as_ref()
                    .is_some_and(|r| Arc::ptr_eq(r, &current))
                {
                    runtime.cancel_pending_lane_attachment();
                }
                return Ok(false);
            }
            let Ok(lanes) = candidate else {
                runtime.cancel_pending_lane_attachment();
                return Ok(false);
            };
            let main = &current.main;
            // 为 dispatcher 与回调的并发留接入余量；实际 PCM 在输入点才消费。
            let start = main.played_sample_count() + main.mix_format.sample_rate as u64 / 25;
            if lanes.iter().any(|lane| {
                lane.shared.lane_input_frame() > start
                    || lane.shared.buffered_output_samples()
                        < ((start - lane.shared.lane_input_frame()) as f64
                            / f64::from(main.speed())) as usize
                            * main.mix_format.channels
            }) {
                runtime.cancel_pending_lane_attachment();
                return Ok(false);
            }
            // Preparing readers can span multiple loudness changes. Publish both stems
            // with one current gain on the same dispatcher that handles subsequent changes.
            let gain_db = 20. * main.normalization_gain().max(0.000001).log10();
            for lane in &lanes {
                lane.shared.set_normalization_gain_db(gain_db);
            }
            let installed = main.lanes.set(MultiBus::new_attached(lanes, start)).is_ok();
            runtime.lane_attachment = None;
            if installed {
                main.set_lane_duration(runtime.state.duration);
                main.prepare_attached_lane_clock();
                shared::lanes::set_stem_balance(balance.unwrap_or(0.))?;
            }
            Ok(installed)
        });
        if !matches!(result, Ok(true)) {
            request.cancel();
        }
        Ok(result.unwrap_or(false))
    }
}
/// Equal URLs identify one container, not one audio stream. A candidate must
/// satisfy every requested ordinal before either worker can start. Independent
/// files keep their own fallback order. Reopens reuse the adopted snapshot.
fn prepare_stem_inputs(
    sources: &[LaneSource],
    config: &PlayerConfig,
    sequence: u64,
    new_interrupt: impl Fn() -> Arc<AtomicBool>,
    cancelled: impl Fn() -> bool,
) -> Result<Vec<(LaneSource, decoder::DecoderData)>, String> {
    let mut inputs: Vec<(LaneSource, decoder::DecoderData)> = Vec::with_capacity(sources.len());
    for group in sources.chunk_by(|a, b| a.url == b.url) {
        let first = &group[0];
        let mut seen = std::collections::HashSet::new();
        let mut selected = Err("no common stem source".to_string());
        let try_group = |url: &str| -> Result<Vec<_>, String> {
            let shared_input = if stream::is_network_url(url) {
                Some(stream::shared_input::SharedInput::download(
                    url,
                    new_interrupt(),
                    &config.stream_options().for_sequence(sequence),
                )?)
            } else {
                None
            };
            group
                .iter()
                .map(|s| {
                    if cancelled() {
                        return Err("stem preparation cancelled".into());
                    }
                    let source = LaneSource {
                        url: url.to_owned(),
                        audio_track_id: s.audio_track_id,
                        shared_input: shared_input.clone(),
                        ..Default::default()
                    };
                    let mut data = open(&source, config, sequence, new_interrupt())?;
                    data.prime_stem()?;
                    Ok((source, data))
                })
                .collect()
        };
        for url in std::iter::once(&first.url).chain(&first.candidate_urls) {
            if cancelled() {
                return Err("stem preparation cancelled".into());
            }
            if !seen.insert(url)
                || group
                    .iter()
                    .any(|s| s.url != *url && !s.candidate_urls.contains(url))
            {
                continue;
            }
            // Separate files may not silently collapse onto the same fallback.
            if inputs.iter().any(|(s, _)| s.url == *url) {
                continue;
            }
            selected = try_group(url);
            if selected.is_ok() {
                break;
            }
        }
        if cancelled() {
            return Err("stem preparation cancelled".into());
        }
        inputs.extend(selected?);
    }
    Ok(inputs)
}

fn open(
    source: &LaneSource,
    config: &PlayerConfig,
    seq: u64,
    interrupt: Arc<AtomicBool>,
) -> Result<decoder::DecoderData, String> {
    let ordinal = audio_stream_ordinal_from_track_id(source.audio_track_id.into());
    let cache = config.packet_cache_options_for_url(&source.url);
    let decoder = if let Some(input) = &source.shared_input {
        decoder::DecoderData::open_shared_input(input, ordinal, interrupt, cache)?
    } else {
        open_decoder_with_interrupt(
            source.url.clone(),
            ordinal,
            interrupt,
            cache,
            &config.stream_options().for_sequence(seq),
        )?
    };
    if decoder.is_live() {
        return Err("live inputs cannot be aligned to a file timeline".into());
    }
    Ok(decoder)
}

pub(super) fn prepare(
    main: &Arc<SharedAudio>,
    urls: Vec<LaneSource>,
    config: &PlayerConfig,
    position: f64,
    duration: f64,
    interrupt: Arc<AtomicBool>,
) -> Result<(), String> {
    if urls.is_empty() {
        return Ok(());
    }
    let settings = main.dsp_settings();
    let mut aux = Vec::with_capacity(urls.len());
    main.set_lane_duration(duration);
    main.set_lane_position(position);
    for (index, url) in urls.into_iter().enumerate() {
        // A reader can toggle its I/O interrupt for a seek, shutdown or EOF.
        // Share cancellation ownership during open, never the reader flag.
        let lane_interrupt = Arc::new(AtomicBool::new(false));
        if let Some(runtime) = runtime_guard().as_mut().filter(|runtime| {
            runtime
                .source_open_interrupt
                .as_ref()
                .is_some_and(|(_, flag)| Arc::ptr_eq(flag, &interrupt))
        }) {
            runtime.lane_open_interrupts.push(lane_interrupt.clone());
        }
        if interrupt.load(Ordering::Acquire) {
            return Err("source open cancelled".into());
        }
        let mut data = open(&url, config, main.current_track_seq(), lane_interrupt)
            .map_err(|e| format!("audio lane {} open failed: {e}", index + 1))?;
        if position > 0. {
            data.seek(position)?;
            data.set_discard_before_secs(Some(position));
        }
        let graph = audio_graph::AudioFilterGraph::new(main.mix_format, &settings)
            .map_err(|e| format!("audio lane {} DSP initialization failed: {e}", index + 1))?;
        let shared = Arc::new(SharedAudio::with_output_buffer(
            main.mix_format,
            config.audio_buffer_secs,
            config.playback_stall_timeout_secs,
            &settings,
        ));
        shared.set_secondary();
        shared.initialize_decode_generation(main.current_decode_generation());
        shared.set_track_seq(main.current_track_seq());
        shared.set_lane_duration(data.duration_secs());
        shared.bind_interrupt(data.decoder_interrupt());
        let filter = filter::spawn_filter_thread_with_graph(shared.clone(), Some(graph))?;
        let mut lane = Auxiliary {
            shared,
            filter: Some(filter),
            decoder: Mutex::new(LaneDecoder {
                source: url,
                thread: None,
                commands: None,
            }),
        };
        if data.duration_secs() > 0. && position >= data.duration_secs() {
            lane.shared.mark_eof();
            aux.push(lane);
            continue;
        }
        let (handle, commands) = decoder::spawn_decode_worker(
            data,
            lane.shared.clone(),
            lane.shared.current_decode_generation(),
        )?;
        let worker = lane.decoder.get_mut().unwrap_or_else(|e| e.into_inner());
        worker.thread = Some(handle);
        worker.commands = Some(commands);
        aux.push(lane);
    }
    main.lanes
        .set(MultiBus::new(aux))
        .map_err(|_| "audio lanes already initialized".to_string())
}

/// 为过渡期间的下一首准备一组分轨通道（人声/伴奏）。通道从 `position` 开始解码，
/// 与下一首主轨的过渡入点对齐；由调用方在过渡开始时挂接到 lanes 总线。
/// 通道自身的响度归一化设为 `normalization_gain_db`（下一首的响度增益）。
pub(super) fn prepare_transition_aux(
    main: &Arc<SharedAudio>,
    urls: Vec<LaneSource>,
    config: &PlayerConfig,
    position: f64,
    interrupt: &PreparationCancellation,
    normalization_gain_db: f32,
) -> Result<Vec<Auxiliary>, String> {
    if urls.is_empty() {
        return Ok(Vec::new());
    }
    let settings = main.dsp_settings();
    let mut aux = Vec::with_capacity(urls.len());
    let inputs = prepare_stem_inputs(
        &urls,
        config,
        main.current_track_seq(),
        || interrupt.reader_interrupt(),
        || interrupt.is_cancelled(),
    )?;
    for (index, (url, mut data)) in inputs.into_iter().enumerate() {
        if interrupt.is_cancelled() {
            return Err("next source preparation cancelled".into());
        }
        if position > 0. {
            data.prepare_cancellable_seek(position, || interrupt.is_cancelled())?;
            data.set_discard_before_secs(Some(position));
        }
        let graph =
            audio_graph::AudioFilterGraph::new(main.mix_format, &settings).map_err(|e| {
                format!(
                    "transition audio lane {} DSP initialization failed: {e}",
                    index + 1
                )
            })?;
        let shared = Arc::new(SharedAudio::with_output_buffer(
            main.mix_format,
            config.audio_buffer_secs,
            config.playback_stall_timeout_secs,
            &settings,
        ));
        shared.set_secondary();
        shared.set_normalization_gain_db(normalization_gain_db);
        shared.set_lane_position(position);
        shared.set_track_seq(main.current_track_seq());
        shared.set_lane_duration(data.duration_secs());
        shared.bind_interrupt(data.decoder_interrupt());
        let filter = filter::spawn_filter_thread_with_graph(shared.clone(), Some(graph))?;
        let mut lane = Auxiliary {
            shared,
            filter: Some(filter),
            decoder: Mutex::new(LaneDecoder {
                source: url,
                thread: None,
                commands: None,
            }),
        };
        if data.duration_secs() > 0. && position >= data.duration_secs() {
            lane.shared.mark_eof();
            aux.push(lane);
            continue;
        }
        let (handle, commands) = decoder::spawn_decode_worker(
            data,
            lane.shared.clone(),
            lane.shared.current_decode_generation(),
        )?;
        let worker = lane.decoder.get_mut().unwrap_or_else(|e| e.into_inner());
        worker.thread = Some(handle);
        worker.commands = Some(commands);
        aux.push(lane);
    }
    wait_for_transition_aux(&aux, main, config, interrupt)?;
    Ok(aux)
}

/// Do not publish a prepared transition until both stems have playable PCM.
fn wait_for_transition_aux(
    aux: &[Auxiliary],
    main: &SharedAudio,
    config: &PlayerConfig,
    cancellation: &PreparationCancellation,
) -> Result<(), String> {
    let preroll = (f64::from(main.mix_format.sample_rate)
        * config.audio_buffer_secs.clamp(0.05, 0.1)) as usize
        * main.mix_format.channels;
    let deadline = Instant::now() + Duration::from_secs(10);
    loop {
        if cancellation.is_cancelled() {
            return Err("next source preparation cancelled".into());
        }
        let mut ready = true;
        for (index, lane) in aux.iter().enumerate() {
            let buffered = lane.shared.buffered_output_samples();
            if lane.shared.lane_decode_failed() {
                return Err(format!("transition audio lane {} decode failed", index + 1));
            }
            if lane.shared.is_drained_for_output() {
                return Err(format!(
                    "transition audio lane {} ended before producing playable PCM",
                    index + 1
                ));
            }
            // 短分轨允许带着不足 preroll 的尾段接入，但空 EOF 绝不能认作就绪。
            ready &= buffered >= preroll || (buffered > 0 && lane.shared.lane_output_ended());
        }
        if ready {
            return Ok(());
        }
        if Instant::now() >= deadline {
            return Err("transition audio lanes timed out before playable PCM".into());
        }
        thread::park_timeout(Duration::from_millis(2));
    }
}

fn restart_auxiliary(
    lane: &Auxiliary,
    data: decoder::DecoderData,
    url: LaneSource,
    position: f64,
    settings: &DspSettings,
) -> crate::Result<()> {
    let mut worker = lane.decoder.lock().unwrap_or_else(|e| e.into_inner());
    lane.shared.request_decode_stop();
    if let Some(tx) = worker.commands.take() {
        let _ = tx.try_send(decoder::DecodeCommand::Stop);
    }
    if let Some(handle) = worker.thread.take() {
        shared::session::join_decode_background(handle, "lane");
    }
    let generation = lane.shared.reset_for_decode_resume(position, settings);
    lane.shared.set_lane_duration(data.duration_secs());
    // Seeking beyond a shorter lane must not flush tempo/filter padding
    // into the mix or leave the paused lane waiting for that tail to drain.
    worker.source = url;
    if data.duration_secs() > 0. && position >= data.duration_secs() {
        lane.shared.mark_eof();
        return Ok(());
    }
    lane.shared.bind_interrupt(data.decoder_interrupt());
    let (handle, commands) = decoder::spawn_decode_worker(data, lane.shared.clone(), generation)
        .map_err(EngineError::from_reason)?;
    worker.thread = Some(handle);
    worker.commands = Some(commands);
    Ok(())
}

// Secondary workers may already have exited at EOF. Reposition those readers
// before the primary seek acknowledgement releases the shared output.
pub(super) fn seek_auxiliaries(plan: &SeekPlan, position: f64) -> crate::Result<()> {
    let Some(bus) = plan.shared.lanes.get() else {
        return Ok(());
    };
    for (index, url) in bus.sources().into_iter().enumerate() {
        let interrupt = Arc::new(AtomicBool::new(false));
        let current = |runtime: &PlayerRuntime| {
            runtime
                .session
                .as_ref()
                .is_some_and(|s| Arc::ptr_eq(&s.shared, &plan.shared))
                && plan.shared.is_decode_generation_current(plan.generation)
                && runtime.is_seek_request_current(plan.request_seq)
        };
        if !with_runtime(|runtime| {
            if !current(runtime) {
                return Ok(false);
            }
            runtime.seek_restart_interrupt = Some(interrupt.clone());
            Ok(true)
        })? {
            return Ok(());
        }
        let candidate =
            open(&url, &plan.config, plan.track_seq, interrupt.clone()).and_then(|mut data| {
                if position > 0. {
                    data.seek(position)?;
                    data.set_discard_before_secs(Some(position));
                }
                Ok(data)
            });
        with_runtime(|runtime| {
            runtime.clear_pending_seek_restart(Some(&interrupt));
            if !current(runtime) {
                return Ok(());
            }
            let data = candidate.map_err(EngineError::from_reason)?;
            restart_auxiliary(
                &plan.shared.auxiliaries()[index],
                data,
                url,
                position,
                &runtime.dsp_settings,
            )
        })?;
    }
    Ok(())
}

/// Replace one reader at the current mix cursor, preserving the other readers,
/// the device and the transport intent. Opening is off the dispatcher.
pub struct ReplaceLaneTask {
    slot: usize,
    url: String,
    sequence: u64,
    request: u64,
}

pub fn replace_lane(slot: usize, url: String, sequence: u64) -> Work<ReplaceLaneTask> {
    Work::new(ReplaceLaneTask {
        slot,
        url,
        sequence,
        request: next_source_open_request_seq(),
    })
}

impl Command for ReplaceLaneTask {
    type Output = ();
    fn compute(&mut self) -> crate::Result<()> {
        let Self {
            slot,
            sequence,
            request,
            ..
        } = *self;
        let url = self.url.clone();
        let interrupt = Arc::new(AtomicBool::new(false));
        let guard = interrupt.clone();
        let (main, config) = call_core_command("begin-replace-lane", move |runtime| {
            let main = runtime
                .session
                .as_ref()
                .map(|s| s.shared.clone())
                .filter(|m| {
                    m.lanes.get().is_some()
                        && slot <= m.auxiliaries().len()
                        && m.current_track_seq() == sequence
                        && is_latest_source_open_request_seq(request)
                })
                .ok_or_else(|| EngineError::from_reason("audio lane is not active"))?;
            runtime.begin_source_open(request, guard);
            Ok((main, runtime.config.clone()))
        })?;
        let source = LaneSource::from(url.clone());
        let mut candidate = open(&source, &config, sequence, interrupt.clone());
        // No callback can advance either queue during positioning. The device
        // continues rendering silence and pause/play intent remains untouched.
        let position = if candidate.is_ok() {
            let bus = main.lanes.get().unwrap();
            bus.replacing.store(true, Ordering::SeqCst);
            bus.wait_for_callback();
            main.lane_position()
        } else {
            0.
        };
        if position > 0. {
            candidate = candidate.and_then(|mut data| {
                data.seek(position)?;
                data.set_discard_before_secs(Some(position));
                Ok(data)
            });
        }
        let active = main.clone();
        let result = call_core_command("replace-lane", move |runtime| {
            if !runtime.clear_source_open_if_current(request, &interrupt) {
                return Ok(());
            }
            let Some(session) = runtime
                .session
                .as_mut()
                .filter(|s| Arc::ptr_eq(&s.shared, &active))
            else {
                return Ok(());
            };
            let data = candidate.map_err(EngineError::from_reason)?;
            if slot > 0 {
                return restart_auxiliary(
                    &active.auxiliaries()[slot - 1],
                    data,
                    source,
                    position,
                    &runtime.dsp_settings,
                );
            }
            let duration = data.duration_secs();
            let metadata = data.embedded_metadata();
            active.request_decode_stop();
            session.stop_decode_background("lane-primary");
            let generation = active.reset_for_decode_resume(position, &runtime.dsp_settings);
            active.set_lane_duration(duration);
            active.set_lane_position(position);
            active.bind_interrupt(data.decoder_interrupt());
            active.set_source_sample_format(data.source_sample_format());
            let (handle, commands) = decoder::spawn_decode_worker(data, active.clone(), generation)
                .map_err(EngineError::from_reason)?;
            session.decode_thread = Some(handle);
            session.decode_commands = Some(commands);
            runtime.current_url = Some(url);
            // The replacement is a plain URL. Never reuse an earlier container track on seek.
            runtime.current_audio_stream_ordinal = None;
            runtime.embedded_metadata = Some(metadata);
            runtime.state.duration = duration;
            emit_runtime_event(runtime, PlayerEvent::duration_change(duration));
            Ok(())
        });
        main.lanes
            .get()
            .unwrap()
            .replacing
            .store(false, Ordering::Release);
        result
    }
}
#[cfg(test)]
mod transition_lane_tests {
    use super::*;

    fn transition_ready_fixture() -> (Arc<SharedAudio>, Vec<Auxiliary>) {
        let make = || {
            Arc::new(SharedAudio::new(
                MixFormat::stereo_f32(48000),
                0.2,
                8.,
                &DspSettings::default(),
            ))
        };
        let main = make();
        let aux = (0..2)
            .map(|_| Auxiliary {
                shared: make(),
                filter: None,
                decoder: Mutex::new(LaneDecoder {
                    source: Default::default(),
                    thread: None,
                    commands: None,
                }),
            })
            .collect();
        (main, aux)
    }

    #[test]
    fn transition_stems_reject_any_dead_lane_instead_of_claiming_ready() {
        for failed in [false, true] {
            for slots in [vec![0], vec![1], vec![0, 1]] {
                let (main, aux) = transition_ready_fixture();
                main.set_track_seq(71);
                main.push_samples(&[0.1; 256]);
                for (index, lane) in aux.iter().enumerate() {
                    if slots.contains(&index) {
                        if failed {
                            lane.shared.mark_decode_failed();
                        } else {
                            lane.shared.mark_eof();
                        }
                    } else {
                        lane.shared.push_samples(&vec![0.2; 9600]);
                    }
                }
                let result = wait_for_transition_aux(
                    &aux,
                    &main,
                    &PlayerConfig::default(),
                    &PreparationCancellation::default(),
                );
                let message = result.unwrap_err();
                assert!(message.contains(&format!("lane {}", slots[0] + 1)));
                assert_eq!(main.current_track_seq(), 71);
                assert_eq!(main.played_sample_count(), 0);
                assert_eq!(main.buffered_output_samples(), 256);
                assert!(main.lanes.get().is_none(), "失败分轨不能改变当前曲总线");
            }
        }
    }

    #[test]
    fn transition_stems_wait_for_both_pcm_without_consuming_their_input() {
        let (main, aux) = transition_ready_fixture();
        let incoming = aux[1].shared.clone();
        aux[0].shared.push_samples(&vec![0.; 4800]);
        let producer = thread::spawn(move || {
            thread::park_timeout(Duration::from_millis(20));
            incoming.push_samples(&vec![0.2; 4800]);
        });
        wait_for_transition_aux(
            &aux,
            &main,
            &PlayerConfig {
                audio_buffer_secs: 0.05,
                ..PlayerConfig::default()
            },
            &PreparationCancellation::default(),
        )
        .unwrap();
        producer.join().unwrap();
        for lane in &aux {
            assert_eq!(lane.shared.buffered_output_samples(), 4800);
            assert_eq!(lane.shared.lane_input_frame(), 0);
        }
    }

    #[test]
    fn transition_stems_allow_short_buffered_tails_but_cancel_empty_waits() {
        let (main, aux) = transition_ready_fixture();
        for lane in &aux {
            lane.shared.push_samples(&[0.; 32]);
            lane.shared.mark_eof();
        }
        let cancellation = PreparationCancellation::default();
        wait_for_transition_aux(&aux, &main, &PlayerConfig::default(), &cancellation).unwrap();
        let (main, aux) = transition_ready_fixture();
        let cancellation = Arc::new(PreparationCancellation::default());
        let pending = cancellation.clone();
        let canceller = thread::spawn(move || {
            thread::park_timeout(Duration::from_millis(20));
            pending.cancel();
        });
        let started = Instant::now();
        assert!(
            wait_for_transition_aux(&aux, &main, &PlayerConfig::default(), &cancellation)
                .unwrap_err()
                .contains("cancelled")
        );
        canceller.join().unwrap();
        assert!(started.elapsed() < Duration::from_secs(1));
    }

    #[test]
    fn transition_real_readers_reject_a_stem_ended_before_the_entry_point() {
        let (main, _) = transition_ready_fixture();
        let path = test_wav(44100);
        let sources = vec![LaneSource::from(path.to_string_lossy().into_owned()); 2];
        let result = prepare_transition_aux(
            &main,
            sources,
            &PlayerConfig::default(),
            3.,
            &PreparationCancellation::default(),
            0.,
        );
        std::fs::remove_file(path).unwrap();
        assert!(
            result
                .err()
                .unwrap()
                .contains("ended before producing playable PCM")
        );
    }

    fn test_main() -> Arc<SharedAudio> {
        initialize(None).unwrap();
        let main = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48000),
            0.5,
            8.,
            &DspSettings::default(),
        ));
        main.set_track_seq(71);
        main.paused.store(false, Ordering::Release);
        main.push_samples(&vec![0.1; 40000]);
        main.mark_eof();
        let shared = main.clone();
        call_core_command("test-attach-session", move |runtime| {
            runtime.session = Some(PlaybackSession {
                gapless_format: shared.mix_format,
                shared: shared.clone(),
                output_thread: None,
                filter_thread: None,
                decode_thread: None,
                decode_commands: None,
                position_thread: None,
            });
            runtime.current_seq = 71;
            runtime.current_url = Some("original.wav".into());
            runtime.state.playing = true;
            runtime.state.paused = false;
            set_current_shared(Some(shared));
            Ok(())
        })
        .unwrap();
        main
    }

    fn test_task(main: &Arc<SharedAudio>, urls: Vec<String>) -> AttachLanesTask {
        let request = Arc::new(LaneAttachmentRequest {
            sequence: main.current_track_seq(),
            main: main.clone(),
            generation: main.current_decode_generation(),
            cancelled: AtomicBool::new(false),
            interrupts: Mutex::new(Vec::new()),
        });
        let active = request.clone();
        let config = call_core_command("test-attach-register", move |runtime| {
            runtime.cancel_pending_lane_attachment();
            runtime.lane_attachment = Some(active);
            Ok(runtime.config.clone())
        })
        .unwrap();
        AttachLanesTask {
            sources: Ok(urls.into_iter().map(Into::into).collect()),
            request: Some(request),
            config,
            balance: Some(-1.),
        }
    }

    fn test_wav(rate: u32) -> std::path::PathBuf {
        let samples = rate * 2 * 2;
        let mut bytes = Vec::new();
        bytes.extend_from_slice(b"RIFF");
        bytes.extend_from_slice(&(36 + samples * 2).to_le_bytes());
        bytes.extend_from_slice(b"WAVEfmt ");
        bytes.extend_from_slice(&16u32.to_le_bytes());
        bytes.extend_from_slice(&1u16.to_le_bytes());
        bytes.extend_from_slice(&2u16.to_le_bytes());
        bytes.extend_from_slice(&rate.to_le_bytes());
        bytes.extend_from_slice(&(rate * 4).to_le_bytes());
        bytes.extend_from_slice(&4u16.to_le_bytes());
        bytes.extend_from_slice(&16u16.to_le_bytes());
        bytes.extend_from_slice(b"data");
        bytes.extend_from_slice(&(samples * 2).to_le_bytes());
        for _ in 0..samples {
            bytes.extend_from_slice(&3277i16.to_le_bytes());
        }
        let path =
            std::env::temp_dir().join(format!("echo-attach-{}-{rate}.wav", std::process::id()));
        std::fs::write(&path, bytes).unwrap();
        path
    }

    #[test]
    fn attachment_uses_the_last_gain_changed_during_preparation() {
        let _lock = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let vocal = test_wav(44100);
        let backing = test_wav(32000);
        for rate in [48000, 44100] {
            let main = test_main();
            main.set_volume(1.);
            assert!(set_output_gain_db(3.));
            let task = test_task(
                &main,
                vec![
                    vocal.to_string_lossy().into(),
                    backing.to_string_lossy().into(),
                ],
            );
            let request = task.request.clone().unwrap();
            let candidate = task.prepare_attachment(&request).unwrap();
            // Reproduce the exact window after both readers are ready, before publication.
            set_normalization_gain(2.).execute().unwrap();
            set_normalization_gain(-6.).execute().unwrap();
            assert!(task.commit_attachment(request, Ok(candidate)).unwrap());

            let mut converter =
                output::cpal_shared::OutputResampler::new(48000, rate, 2, 2).unwrap();
            converter.reserve_for_session(256, &main).unwrap();
            let mut scratch = Vec::new();
            let mut pcm = [0.; 512];
            for (gain_db, expected) in [(-6., 0.070795), (0., 0.141254)] {
                if gain_db == 0. {
                    set_normalization_gain(0.).execute().unwrap();
                }
                for lane in main.auxiliaries().iter() {
                    assert!(
                        (lane.shared.normalization_gain() - main.normalization_gain()).abs() < 1e-6
                    );
                }
                // All inputs are 0.1. After attachment and smoothing, each position
                // must have the same net -3 dB (then +3 dB with leveling disabled).
                for balance in [-1., -0.5, 0., 0.5, 1.] {
                    set_stem_balance(balance).unwrap();
                    for _ in 0..if balance == -1. { 18 } else { 2 } {
                        if rate == 48000 {
                            output::cpal_shared::fill_output_reusing(
                                &mut pcm,
                                2,
                                &main,
                                &mut scratch,
                            );
                        } else {
                            converter.fill_output(&mut pcm, 2, &main);
                        }
                    }
                    assert!(
                        pcm.iter().all(|sample| (sample - expected).abs() < 0.0001),
                        "rate={rate} gain={gain_db} balance={balance} sample={}",
                        pcm[0]
                    );
                }
            }
            assert!(set_output_gain_db(0.));
            destroy().unwrap();
        }
        std::fs::remove_file(vocal).unwrap();
        std::fs::remove_file(backing).unwrap();
    }

    #[test]
    fn attachment_real_readers_fail_safely_then_commit_without_changing_main() {
        let _lock = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let main = test_main();
        let mut output = [0.; 400];
        output::cpal_shared::fill_output_reusing(&mut output, 2, &main, &mut Vec::new());
        let cursor = main.played_sample_count();
        let generation = main.current_decode_generation();
        let queued = main.buffered_output_samples();
        let mut failure = test_task(&main, vec!["missing-attach-file.wav".into(); 2]);
        assert!(!failure.compute().unwrap());
        assert!(main.lanes.get().is_none());
        let a = test_wav(44100);
        let b = test_wav(32000);
        let mut task = test_task(
            &main,
            vec![a.to_string_lossy().into(), b.to_string_lossy().into()],
        );
        assert!(task.compute().unwrap());
        assert_eq!(main.current_track_seq(), 71);
        assert_eq!(main.current_decode_generation(), generation);
        assert_eq!(main.played_sample_count(), cursor);
        assert_eq!(main.buffered_output_samples(), queued);
        assert!(!main.paused.load(Ordering::Acquire));
        assert_eq!(main.auxiliaries().len(), 2);
        let installed = main.auxiliaries();
        let mut repeated = test_task(
            &main,
            vec![a.to_string_lossy().into(), b.to_string_lossy().into()],
        );
        assert!(
            repeated.compute().unwrap(),
            "同组已安装但确认迟到时应直接认领"
        );
        assert!(Arc::ptr_eq(&installed, &main.auxiliaries()));
        assert_eq!(main.current_decode_generation(), generation);
        assert_eq!(main.played_sample_count(), cursor);
        assert_eq!(main.buffered_output_samples(), queued);
        drop(installed);
        drop(repeated);
        output::cpal_shared::fill_output_reusing(&mut output, 2, &main, &mut Vec::new());
        assert!(
            output.iter().all(|s| (*s - 0.1).abs() < 1e-6),
            "future attachment cannot change original before its input point"
        );
        destroy().unwrap();
        drop(task);
        drop(failure);
        drop(main);
        std::fs::remove_file(a).unwrap();
        std::fs::remove_file(b).unwrap();
    }

    #[test]
    fn attachment_real_readers_support_low_latency_output_buffers() {
        let _lock = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let main = test_main();
        let path = test_wav(44100);
        let mut task = test_task(&main, vec![path.to_string_lossy().into(); 2]);
        task.config.audio_buffer_secs = 0.05;
        assert!(
            task.compute().unwrap(),
            "ready threshold must fit a 50 ms output target"
        );
        destroy().unwrap();
        drop(task);
        drop(main);
        std::fs::remove_file(path).unwrap();
    }

    #[test]
    fn attachment_tokens_reject_late_jobs_and_stale_sequence_cancellation() {
        let _lock = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let main = test_main();
        let mut old = test_task(&main, vec!["unused.wav".into(); 2]);
        let mut newer = test_task(&main, vec!["unused.wav".into(); 2]);
        cancel_lane_attachment(Some(70)).unwrap();
        assert!(newer.request.as_ref().unwrap().valid());
        assert!(!old.compute().unwrap());
        assert!(
            newer
                .request
                .as_ref()
                .unwrap()
                .current(runtime_guard().as_ref().unwrap())
        );
        cancel_lane_attachment(Some(71)).unwrap();
        assert!(!newer.compute().unwrap());
        let mut seek_job = test_task(&main, vec!["unused.wav".into(); 2]);
        let _seek = seek(0.2);
        assert!(!seek_job.compute().unwrap());
        let mut generation_job = test_task(&main, vec!["unused.wav".into(); 2]);
        main.reset_for_decode_resume(0.3, &DspSettings::default());
        assert!(!generation_job.compute().unwrap());
        let mut source_job = test_task(&main, vec!["unused.wav".into(); 2]);
        cancel_source_replacement().unwrap();
        assert!(!source_job.compute().unwrap());
        assert!(main.lanes.get().is_none());
        let stopped_main = test_main();
        let mut stop_job = test_task(&stopped_main, vec!["unused.wav".into(); 2]);
        stop().execute().unwrap();
        assert!(
            stop_job
                .request
                .as_ref()
                .unwrap()
                .cancelled
                .load(Ordering::Acquire)
        );
        assert!(!stop_job.compute().unwrap());
        let destroyed_main = test_main();
        let mut destroy_job = test_task(&destroyed_main, vec!["unused.wav".into(); 2]);
        destroy().unwrap();
        assert!(
            destroy_job
                .request
                .as_ref()
                .unwrap()
                .cancelled
                .load(Ordering::Acquire)
        );
        assert!(!destroy_job.compute().unwrap());
    }

    #[test]
    fn attachment_cancel_interrupts_blocked_http_without_stopping_original() {
        use std::net::TcpListener;
        let _lock = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let main = test_main();
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let url = format!("http://{}/lane.wav", listener.local_addr().unwrap());
        let (accepted, connected) = std::sync::mpsc::channel();
        let (release, wait) = std::sync::mpsc::channel();
        let server = thread::spawn(move || {
            let (socket, _) = listener.accept().unwrap();
            accepted.send(()).unwrap();
            let _ = wait.recv_timeout(Duration::from_secs(5));
            drop(socket);
        });
        let mut task = test_task(&main, vec![url; 2]);
        let io_request = task.request.as_ref().unwrap().clone();
        let worker = thread::spawn(move || task.compute().unwrap());
        connected.recv_timeout(Duration::from_secs(3)).unwrap();
        set_stem_balance(-1.).unwrap();
        let mut preparing_pcm = [0.; 256];
        output::cpal_shared::fill_output_reusing(&mut preparing_pcm, 2, &main, &mut Vec::new());
        assert!(
            preparing_pcm.iter().all(|s| (*s - 0.1).abs() < 1e-6),
            "pending attachment must not alter the original"
        );
        assert_eq!(main.played_sample_count(), 128);
        let begin = Instant::now();
        cancel_lane_attachment(Some(71)).unwrap();
        assert!(io_request.cancelled.load(Ordering::Acquire));
        assert!(
            io_request
                .interrupts
                .lock()
                .unwrap()
                .iter()
                .all(|i| i.load(Ordering::Acquire))
        );
        let mut pcm = [0.; 256];
        output::cpal_shared::fill_output_reusing(&mut pcm, 2, &main, &mut Vec::new());
        assert!(pcm.iter().all(|s| (*s - 0.1).abs() < 1e-6));
        assert!(!worker.join().unwrap());
        assert!(
            begin.elapsed() < Duration::from_secs(3),
            "cancel should interrupt HTTP before fixture release"
        );
        let _ = release.send(());
        server.join().unwrap();
        assert!(main.lanes.get().is_none());
        assert_eq!(main.current_track_seq(), 71);
        destroy().unwrap();
    }
}
