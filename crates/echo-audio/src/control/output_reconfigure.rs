//! A user-requested mode change may change the filter/output rate. Ordinary
//! decoder handoffs and device recovery continue to use output_lifecycle.
use super::output_lifecycle::{
    OutputPlaybackSnapshot, output_open_config, restore_output_restart_playback_state,
    restore_previous_output_with, spawn_output_thread_confirmed,
};
use super::*;

static PREPARING: Mutex<Option<Arc<AtomicBool>>> = Mutex::new(None);

pub(crate) fn cancel_pending() {
    if let Some(interrupt) = PREPARING.lock().unwrap_or_else(|p| p.into_inner()).as_ref() {
        interrupt.store(true, Ordering::Release);
    }
}

struct PreparationGuard(Arc<AtomicBool>);
impl Drop for PreparationGuard {
    fn drop(&mut self) {
        let mut preparing = PREPARING.lock().unwrap_or_else(|p| p.into_inner());
        if preparing
            .as_ref()
            .is_some_and(|flag| Arc::ptr_eq(flag, &self.0))
        {
            preparing.take();
        }
    }
}

#[derive(Clone)]
struct RateSwitchPlan {
    shared: Arc<SharedAudio>,
    url: String,
    ordinal: Option<usize>,
    track_seq: u64,
    generation: u64,
    request_seq: u64,
    previous_config: PlayerConfig,
    previous_open_config: PlayerConfig,
    next_config: PlayerConfig,
    next_open_config: PlayerConfig,
    playback: Option<OutputPlaybackSnapshot>,
    previous_output_released: bool,
    graph_revision: u64,
    effect_revision: u64,
}

impl RateSwitchPlan {
    fn is_current(&self, runtime: &PlayerRuntime) -> bool {
        OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire) == self.request_seq
            && runtime.current_seq == self.track_seq
            && runtime.current_url.as_ref() == Some(&self.url)
            && runtime.session.as_ref().is_some_and(|session| {
                Arc::ptr_eq(&session.shared, &self.shared)
                    && session.shared.is_decode_generation_current(self.generation)
                    && session.shared.current_track_seq() == self.track_seq
                    && !session.shared.stop.load(Ordering::Acquire)
            })
    }
}

// A staged source owns workers even before it owns an output. All stale/error
// paths must retire it, rather than detach its workers by dropping JoinHandles.
struct Candidate(Option<PreparedSource>);
impl Drop for Candidate {
    fn drop(&mut self) {
        if let Some(prepared) = self.0.take() {
            prepared.session.stop_background();
        }
    }
}

fn needs_source_rate_check(previous: &PlayerConfig, next: &PlayerConfig) -> bool {
    previous.exclusive_output != next.exclusive_output
        && next.audio_samplerate == config::AudioSampleratePolicy::Auto
}

pub(super) fn switch_output(
    device: String,
    exclusive: bool,
    request_seq: u64,
) -> crate::Result<()> {
    let interrupt = Arc::new(AtomicBool::new(false));
    let interrupt_for_plan = interrupt.clone();
    let plan = call_core_command_blocking("plan-audio-output", move |runtime| {
        if OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire) != request_seq {
            return Err(crate::EngineError::output_start_cancelled());
        }
        let mut next = runtime.config.clone();
        next.set_audio_device(&device);
        next.exclusive_output = exclusive;
        if !needs_source_rate_check(&runtime.config, &next)
            || runtime.session.is_none()
            || runtime.current_url.is_none()
            || matches!(
                runtime.core_state,
                PlaybackCoreState::Loading | PlaybackCoreState::Seeking
            )
        {
            let mode_changed = runtime.config.exclusive_output != next.exclusive_output;
            output_lifecycle::restart_output_for_runtime_with_sequence(
                runtime,
                next,
                true,
                request_seq,
            )?;
            if mode_changed {
                invalidate_prepared_output(runtime);
            }
            return Ok(None);
        }
        let shared = runtime
            .session
            .as_ref()
            .expect("checked session")
            .shared
            .clone();
        let mut preparing = PREPARING.lock().unwrap_or_else(|p| p.into_inner());
        if OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire) != request_seq {
            return Err(crate::EngineError::output_start_cancelled());
        }
        *preparing = Some(interrupt_for_plan);
        Ok(Some(RateSwitchPlan {
            previous_open_config: output_open_config(&runtime.config, true, Some(&shared)),
            next_open_config: output_open_config(&next, false, Some(&shared)),
            generation: shared.current_decode_generation(),
            shared,
            url: runtime.current_url.clone().expect("checked URL"),
            ordinal: runtime.current_audio_stream_ordinal,
            track_seq: runtime.current_seq,
            request_seq,
            previous_config: runtime.config.clone(),
            next_config: next,
            playback: None,
            previous_output_released: false,
            graph_revision: runtime.audio_graph_revision,
            effect_revision: runtime.spatial_request_seq,
        }))
    })?;
    let Some(mut plan) = plan else {
        return Ok(());
    };
    let _guard = PreparationGuard(interrupt.clone());
    // Network/decoder/Provider work never runs on the core dispatcher. Leaving
    // exclusive releases its AO before reading the shared route; retain the old
    // decoder/PCM session until commit so preparation failures can restore it.
    let result = prepare_and_commit(&mut plan, interrupt.clone());
    let result = if result.is_err() && interrupt.load(Ordering::Acquire) {
        Err(crate::EngineError::output_start_cancelled())
    } else {
        result
    };
    if result.is_err() {
        let rollback_plan = plan.clone();
        call_core_command_blocking("restore-output-preparation", move |runtime| {
            restore_preparation_failure(runtime, &rollback_plan, spawn_output_thread_confirmed)
        })?;
    }
    result
}

fn prepare_and_commit(plan: &mut RateSwitchPlan, interrupt: Arc<AtomicBool>) -> crate::Result<()> {
    let mut decoder = open_decoder_with_interrupt(
        plan.url.clone(),
        plan.ordinal,
        interrupt.clone(),
        plan.next_config.packet_cache_options_for_url(&plan.url),
        &plan.next_config.stream_options(),
    )
    .map_err(crate::EngineError::from_reason)?;
    let source_rate = decoder.source_sample_rate();
    let output_hint = if plan.previous_config.exclusive_output && !plan.next_config.exclusive_output
    {
        let device = plan.next_config.audio_device.clone();
        prepare_shared_rate_after_release(plan, &mut decoder, &interrupt, || {
            device::preferred_output_sample_rate(&device, false)
        })?
    } else {
        None
    };
    let target_rate = plan
        .next_config
        .resolve_initial_mix_sample_rate(source_rate, output_hint);
    if target_rate == plan.shared.mix_format.sample_rate && !plan.previous_output_released {
        let plan = plan.clone();
        return call_core_command_blocking("switch-output-same-rate", move |runtime| {
            if !plan.is_current(runtime) {
                return Err(crate::EngineError::output_start_cancelled());
            }
            let mut next = runtime.config.clone();
            next.set_audio_device(&plan.next_config.audio_device);
            next.exclusive_output = plan.next_config.exclusive_output;
            output_lifecycle::restart_output_for_runtime_with_sequence(
                runtime,
                next,
                true,
                plan.request_seq,
            )?;
            invalidate_prepared_output(runtime);
            Ok(())
        });
    }
    let shared = plan.shared.clone();
    let request = plan.request_seq;
    let track = plan.track_seq;
    let generation = plan.generation;
    let saved_playback = plan.playback.clone();
    let (playback, settings, spatial_path, pause_on_disconnect, graph_revision, effect_revision) =
        call_core_command("freeze-output-rate-switch", move |runtime| {
            if OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire) != request
                || runtime.current_seq != track
                || !runtime.session.as_ref().is_some_and(|session| {
                    Arc::ptr_eq(&session.shared, &shared)
                        && session.shared.is_decode_generation_current(generation)
                        && session.shared.current_track_seq() == track
                })
            {
                return Err(crate::EngineError::output_start_cancelled());
            }
            runtime.cancel_idle_output_release();
            let already_frozen = saved_playback.is_some();
            let mut playback = saved_playback.unwrap_or_else(|| {
                OutputPlaybackSnapshot::capture(runtime.state.clone(), runtime.core_state, &shared)
            });
            shared.paused.store(true, Ordering::Release);
            if !already_frozen {
                playback.state.time_pos = shared.position_secs();
            }
            set_runtime_core_state(
                runtime,
                PlaybackCoreState::OutputReconfig,
                "output-rate-switch",
            );
            Ok((
                playback,
                runtime.dsp_settings.clone(),
                runtime.spatial_file_path.clone(),
                runtime.pause_on_device_disconnect,
                runtime.audio_graph_revision,
                runtime.spatial_request_seq,
            ))
        })?;
    let position = if decoder.is_live() {
        0.0
    } else {
        playback.state.time_pos
    };
    plan.playback = Some(playback);
    plan.graph_revision = graph_revision;
    plan.effect_revision = effect_revision;
    crate::log::info(format!(
        "audio output mode sample rate reconfiguration: source_sample_rate_hz={source_rate}, previous_engine_mix_sample_rate_hz={}, requested_engine_mix_sample_rate_hz={target_rate}, exclusive={}, previous_output_released={}, position_secs={position:.3}",
        plan.shared.mix_format.sample_rate,
        plan.next_config.exclusive_output,
        plan.previous_output_released
    ));
    let prepared = prepare_source_with_output(
        plan.shared
            .lanes
            .get()
            .map_or_else(Vec::new, |bus| bus.sources()),
        plan.url.clone(),
        plan.ordinal,
        plan.track_seq,
        position,
        false,
        plan.next_config.clone(),
        settings,
        spatial_path,
        pause_on_disconnect,
        interrupt,
        Some(decoder),
        if plan.previous_output_released {
            SourceOutputStart::DeferredShared {
                generation: plan.generation.wrapping_add(1),
                sample_rate_hint: output_hint,
            }
        } else {
            SourceOutputStart::Deferred {
                generation: plan.generation.wrapping_add(1),
            }
        },
    )
    .map_err(crate::EngineError::from_reason)?;
    if plan.shared.lanes.get().is_some_and(|bus| bus.is_attached())
        && let Some(bus) = prepared.session.shared.lanes.get()
    {
        bus.mark_attached(0);
    }
    let mut candidate = Candidate(Some(prepared));
    let plan = plan.clone();
    call_core_command_blocking("commit-output-rate-switch", move |runtime| {
        commit(
            runtime,
            &plan,
            &mut candidate,
            spawn_output_thread_confirmed,
        )
    })
}

fn prepare_shared_rate_after_release(
    plan: &mut RateSwitchPlan,
    decoder: &mut decoder::DecoderData,
    interrupt: &Arc<AtomicBool>,
    read_hint: impl FnOnce() -> Option<u32>,
) -> crate::Result<Option<u32>> {
    let release_plan = plan.clone();
    plan.playback = Some(call_core_command_blocking(
        "release-exclusive-before-shared-rate",
        move |runtime| release_exclusive_before_shared_rate(runtime, &release_plan),
    )?);
    plan.previous_output_released = true;
    let position = if decoder.is_live() {
        0.0
    } else {
        plan.playback
            .as_ref()
            .expect("frozen playback")
            .state
            .time_pos
    };
    if position > 0.0 {
        decoder
            .seek(position)
            .map_err(crate::EngineError::from_reason)?;
    }
    // Wait for an unconfirmed old backend too. No successor opens while a native
    // owner is retiring, and no fixed delay is used to guess that it has retired.
    let _retired_owner = crate::output::acquire_output_owner(&crate::output::OUTPUT_OWNER, || {
        interrupt.load(Ordering::Acquire)
            || OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire) != plan.request_seq
    })
    .ok_or_else(crate::EngineError::output_start_cancelled)?;
    Ok(read_hint())
}

fn release_exclusive_before_shared_rate(
    runtime: &mut PlayerRuntime,
    plan: &RateSwitchPlan,
) -> crate::Result<OutputPlaybackSnapshot> {
    if !plan.is_current(runtime) {
        return Err(crate::EngineError::output_start_cancelled());
    }
    runtime.cancel_idle_output_release();
    let already_frozen = plan.playback.is_some();
    let mut playback = plan.playback.clone().unwrap_or_else(|| {
        OutputPlaybackSnapshot::capture(runtime.state.clone(), runtime.core_state, &plan.shared)
    });
    plan.shared.paused.store(true, Ordering::Release);
    if !already_frozen {
        playback.state.time_pos = plan.shared.position_secs();
    }
    set_runtime_core_state(
        runtime,
        PlaybackCoreState::OutputReconfig,
        "release-exclusive-before-shared-rate",
    );
    if let Some(output) = runtime
        .session
        .as_mut()
        .expect("checked session")
        .output_thread
        .take()
    {
        if plan.shared.output_has_started() {
            output.shutdown();
        } else {
            output.shutdown_in_background("release-exclusive-before-shared-rate");
        }
    }
    Ok(playback)
}

fn restore_preparation_failure(
    runtime: &mut PlayerRuntime,
    plan: &RateSwitchPlan,
    mut open: impl FnMut(
        Arc<SharedAudio>,
        &PlayerConfig,
        u64,
    ) -> crate::Result<crate::output::AudioOutputHandle>,
) -> crate::Result<()> {
    let Some(playback) = plan.playback.as_ref() else {
        return Ok(());
    };
    // A newer pause/source/mode command owns its state even when it still uses
    // the same session. Never unpause or open an old request's output for it.
    if !plan.is_current(runtime) || runtime.core_state != PlaybackCoreState::OutputReconfig {
        return Ok(());
    }
    if runtime
        .session
        .as_ref()
        .expect("checked session")
        .output_thread
        .is_none()
    {
        let mut previous_config = runtime.config.clone();
        previous_config.set_audio_device(&plan.previous_config.audio_device);
        previous_config.exclusive_output = plan.previous_config.exclusive_output;
        restore_previous_output_with(
            runtime,
            plan.shared.clone(),
            previous_config,
            &plan.previous_open_config,
            playback,
            plan.request_seq,
            &mut open,
        )?;
    }
    plan.shared.set_position_secs(playback.state.time_pos);
    restore_output_restart_playback_state(runtime, &plan.shared, playback);
    if playback.should_release_when_idle() {
        schedule_idle_output_release_for_runtime(runtime);
    }
    Ok(())
}

fn commit(
    runtime: &mut PlayerRuntime,
    plan: &RateSwitchPlan,
    candidate: &mut Candidate,
    mut open: impl FnMut(
        Arc<SharedAudio>,
        &PlayerConfig,
        u64,
    ) -> crate::Result<crate::output::AudioOutputHandle>,
) -> crate::Result<()> {
    if !plan.is_current(runtime) {
        return Err(crate::EngineError::output_start_cancelled());
    }
    if runtime.audio_graph_revision != plan.graph_revision
        || runtime.spatial_request_seq != plan.effect_revision
        || runtime.config.audio_samplerate != plan.next_config.audio_samplerate
    {
        return Err(crate::EngineError::from_output_reason(
            "audio settings changed while preparing output; retry output switch",
        ));
    }
    let playback = plan.playback.as_ref().expect("frozen playback");
    if candidate
        .0
        .as_ref()
        .expect("candidate consumed once")
        .session
        .shared
        .has_decode_failed()
    {
        return Err(crate::EngineError::from_output_reason(
            "current source failed while preparing output reconfiguration",
        ));
    }
    if let Some(output) = runtime
        .session
        .as_mut()
        .expect("checked session")
        .output_thread
        .take()
    {
        if plan.shared.output_has_started() {
            output.shutdown();
        } else {
            output.shutdown_in_background("rate-switch-unconfirmed");
        }
    }
    let prepared = candidate.0.as_mut().expect("candidate consumed once");
    let next_shared = prepared.session.shared.clone();
    let opened = open(
        next_shared.clone(),
        &plan.next_open_config,
        plan.request_seq,
    )
    .and_then(|output| {
        if next_shared.has_decode_failed() {
            output.shutdown();
            Err(crate::EngineError::from_output_reason(
                "current source failed while starting reconfigured output",
            ))
        } else {
            Ok(output)
        }
    });
    match opened {
        Ok(output) => {
            if !plan.is_current(runtime) {
                output.shutdown();
                return Err(crate::EngineError::output_start_cancelled());
            }
            prepared.session.output_thread = Some(output);
        }
        Err(error) => {
            if !error.cancelled {
                restore_preparation_failure(runtime, plan, &mut open)?;
            }
            return Err(error);
        }
    }
    // No file-loaded or track-switch event: this is the same audible song and
    // queue/history identity. Retire only preparation tied to the old format.
    runtime.cancel_pending_gapless_prepare();
    retire_prepared_next_background(runtime.prepared_next.take(), "output-rate-switch");
    let prepared = candidate.0.take().expect("candidate consumed once");
    runtime.armed_transition_request = None;
    next_shared.set_position_secs(prepared.start_position);
    next_shared.adopt_output();
    next_shared.set_volume(user_volume());
    set_current_shared(Some(next_shared.clone()));
    let previous = runtime.session.replace(prepared.session);
    if let Some(previous) = previous {
        previous.stop_background();
    }
    runtime
        .config
        .set_audio_device(&plan.next_config.audio_device);
    runtime.config.exclusive_output = plan.next_config.exclusive_output;
    update_runtime_audio_graph(runtime);
    if let Some(stats) = next_shared.output_stats() {
        emit_runtime_event(runtime, PlayerEvent::output_stats(stats));
    }
    emit_runtime_event(
        runtime,
        PlayerEvent::output_configuration(
            runtime.config.audio_device.clone(),
            runtime.config.exclusive_output,
        ),
    );
    emit_runtime_event(runtime, PlayerEvent::output_format_changed());
    restore_output_restart_playback_state(runtime, &next_shared, playback);
    if playback.should_release_when_idle() {
        schedule_idle_output_release_for_runtime(runtime);
    }
    Ok(())
}

fn invalidate_prepared_output(runtime: &mut PlayerRuntime) {
    runtime.cancel_pending_gapless_prepare();
    retire_prepared_next_background(runtime.prepared_next.take(), "output-mode-change");
    disarm_transition(runtime, "output-mode-change");
    emit_runtime_event(runtime, PlayerEvent::output_format_changed());
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::config::{AudioSampleratePolicy, GaplessAudioPolicy};
    use std::path::PathBuf;

    struct Wav(PathBuf);
    impl Wav {
        fn new() -> Self {
            static ID: AtomicU64 = AtomicU64::new(0);
            let path = std::env::temp_dir().join(format!(
                "echo-mode-rate-{}-{}.wav",
                std::process::id(),
                ID.fetch_add(1, Ordering::Relaxed)
            ));
            let mut bytes = Vec::new();
            let rate = 96_000u32;
            let data_len = rate * 4;
            bytes.extend_from_slice(b"RIFF");
            bytes.extend_from_slice(&(36 + data_len).to_le_bytes());
            bytes.extend_from_slice(b"WAVEfmt ");
            bytes.extend_from_slice(&16u32.to_le_bytes());
            bytes.extend_from_slice(&1u16.to_le_bytes());
            bytes.extend_from_slice(&2u16.to_le_bytes());
            bytes.extend_from_slice(&rate.to_le_bytes());
            bytes.extend_from_slice(&(rate * 4).to_le_bytes());
            bytes.extend_from_slice(&4u16.to_le_bytes());
            bytes.extend_from_slice(&16u16.to_le_bytes());
            bytes.extend_from_slice(b"data");
            bytes.extend_from_slice(&data_len.to_le_bytes());
            for n in 0..rate {
                // Above the old 48kHz Nyquist limit: catches a fake fix that
                // merely upsamples the already downsampled shared PCM to 96k.
                let sample = ((n as f32 * 30_000.0 * std::f32::consts::TAU / rate as f32).sin()
                    * 8000.0) as i16;
                bytes.extend_from_slice(&sample.to_le_bytes());
                bytes.extend_from_slice(&sample.to_le_bytes());
            }
            std::fs::write(&path, bytes).unwrap();
            Self(path)
        }
    }
    impl Drop for Wav {
        fn drop(&mut self) {
            let _ = std::fs::remove_file(&self.0);
        }
    }

    fn fixture(
        paused: bool,
        gapless: GaplessAudioPolicy,
    ) -> (Wav, PlayerRuntime, RateSwitchPlan, Candidate) {
        let wav = Wav::new();
        let url = wav.0.to_string_lossy().into_owned();
        let mut runtime = PlayerRuntime::new(PlayerConfig::default());
        runtime.config.audio_device = "missing-mode-rate-test-device".to_string();
        runtime.config.gapless_audio = gapless;
        let old = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            8.0,
            &DspSettings::default(),
        ));
        old.set_track_seq(7);
        old.set_position_secs(0.125);
        old.paused.store(paused, Ordering::Release);
        old.mark_output_started();
        old.adopt_output();
        runtime.state = PlayerState {
            playing: !paused,
            paused,
            duration: 1.0,
            time_pos: 0.125,
        };
        runtime.core_state = if paused {
            PlaybackCoreState::Paused
        } else {
            PlaybackCoreState::Playing
        };
        let playback =
            OutputPlaybackSnapshot::capture(runtime.state.clone(), runtime.core_state, &old);
        runtime.current_url = Some(url.clone());
        runtime.current_seq = 7;
        runtime.session = Some(PlaybackSession {
            shared: old.clone(),
            gapless_format: old.mix_format,
            output_thread: None,
            filter_thread: None,
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        let mut next = runtime.config.clone();
        next.exclusive_output = true;
        let plan = RateSwitchPlan {
            shared: old.clone(),
            url: url.clone(),
            ordinal: None,
            track_seq: 7,
            generation: old.current_decode_generation(),
            request_seq: OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire),
            previous_config: runtime.config.clone(),
            previous_open_config: runtime.config.clone(),
            next_config: next.clone(),
            next_open_config: next.clone(),
            playback: Some(playback),
            previous_output_released: false,
            graph_revision: runtime.audio_graph_revision,
            effect_revision: runtime.spatial_request_seq,
        };
        old.paused.store(true, Ordering::Release);
        runtime.core_state = PlaybackCoreState::OutputReconfig;
        let prepared = prepare_source_with_output(
            Vec::new(),
            url,
            None,
            7,
            0.125,
            false,
            next,
            DspSettings::default(),
            None,
            false,
            Arc::new(AtomicBool::new(false)),
            None,
            SourceOutputStart::Deferred {
                generation: old.current_decode_generation().wrapping_add(1),
            },
        )
        .unwrap();
        assert!(
            prepared.session.output_thread.is_none(),
            "preparation must never open a real device"
        );
        assert_eq!(prepared.session.shared.mix_format.sample_rate, 96_000);
        assert!(!prepared.session.shared.can_publish_events());
        assert!(old.can_publish_events());
        (wav, runtime, plan, Candidate(Some(prepared)))
    }

    fn fake_output(shared: Arc<SharedAudio>, stream_rate: u32) -> crate::output::AudioOutputHandle {
        shared.update_output_stats(crate::output::build_output_stats(
            "test",
            &shared,
            stream_rate,
            2,
            "F32".to_string(),
            "host_controlled".to_string(),
            512.0,
            512.0 / f64::from(stream_rate),
        ));
        shared.mark_output_started();
        crate::output::AudioOutputHandle::for_test(thread::spawn(|| {}))
    }
    fn cleanup(mut runtime: PlayerRuntime) {
        set_current_shared(None);
        if let Some(session) = runtime.session.take() {
            session.stop_blocking();
        }
    }

    #[test]
    fn mode_switch_rebuilds_full_band_96k_pipeline_and_preserves_pause_and_gapless_policy() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        for (paused, policy) in [
            (false, GaplessAudioPolicy::Weak),
            (true, GaplessAudioPolicy::Yes),
            (false, GaplessAudioPolicy::No),
        ] {
            let (_wav, mut runtime, plan, mut candidate) = fixture(paused, policy);
            commit(&mut runtime, &plan, &mut candidate, |shared, config, _| {
                assert!(config.exclusive_output);
                assert_eq!(shared.mix_format.sample_rate, 96_000);
                Ok(fake_output(shared, 96_000))
            })
            .unwrap();
            let shared = runtime.session.as_ref().unwrap().shared.clone();
            assert!(!Arc::ptr_eq(&plan.shared, &shared));
            assert!(shared.can_publish_events());
            assert!(shared.current_decode_generation() > plan.generation);
            assert_eq!(runtime.current_seq, 7);
            assert_eq!(runtime.current_url.as_ref(), Some(&plan.url));
            assert_eq!(runtime.config.gapless_audio, policy);
            assert_eq!(runtime.state.paused, paused);
            assert_eq!(shared.paused.load(Ordering::Acquire), paused);
            assert!(
                (shared.position_secs() - 0.125).abs() < 0.001,
                "position={} raw={} stats={:?}",
                shared.position_secs(),
                shared.played_sample_count(),
                shared.output_stats()
            );
            shared.paused.store(false, Ordering::Release);
            let mut pcm = vec![0.0; 8192];
            let deadline = Instant::now() + Duration::from_secs(2);
            while shared.pop_into(&mut pcm) == 0 && Instant::now() < deadline {
                thread::sleep(Duration::from_millis(5));
            }
            let power = pcm.iter().map(|value| value * value).sum::<f32>() / pcm.len() as f32;
            assert!(
                power > 0.005,
                "30kHz tone must survive the new 96kHz graph: {power}"
            );
            let crossings = pcm
                .chunks_exact(2)
                .map(|frame| frame[0])
                .collect::<Vec<_>>()
                .windows(2)
                .filter(|pair| pair[0].signum() != pair[1].signum())
                .count();
            assert!(
                crossings > 2000,
                "must retain the source high band, crossings={crossings}"
            );
            cleanup(runtime);
        }
    }

    #[test]
    fn negotiated_48k_fallback_does_not_replace_96k_source_mix_or_track_identity() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        let (_wav, mut runtime, plan, mut candidate) = fixture(false, GaplessAudioPolicy::Weak);
        commit(&mut runtime, &plan, &mut candidate, |shared, _, _| {
            Ok(fake_output(shared, 48_000))
        })
        .unwrap();
        let shared = &runtime.session.as_ref().unwrap().shared;
        assert_eq!(shared.mix_format.sample_rate, 96_000);
        let stats = shared.output_stats().unwrap();
        assert_eq!(stats.sample_rate, 48_000.0);
        assert_eq!(runtime.current_seq, 7);
        assert!(!runtime.state.paused);
        cleanup(runtime);
    }

    #[test]
    fn failed_rate_switch_restores_previous_output_and_decoded_session() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        let (_wav, mut runtime, plan, mut candidate) = fixture(false, GaplessAudioPolicy::Weak);
        let mut attempts = Vec::new();
        let result = commit(&mut runtime, &plan, &mut candidate, |shared, _, _| {
            attempts.push(shared.mix_format.sample_rate);
            if shared.mix_format.sample_rate == 96_000 {
                Err(crate::EngineError::from_output_reason("test output busy"))
            } else {
                Ok(fake_output(shared, 48_000))
            }
        });
        assert!(result.is_err());
        assert_eq!(attempts, [96_000, 48_000]);
        assert!(Arc::ptr_eq(
            &runtime.session.as_ref().unwrap().shared,
            &plan.shared
        ));
        assert!(!runtime.config.exclusive_output);
        assert!(runtime.state.playing);
        assert!(!plan.shared.paused.load(Ordering::Acquire));
        assert!(runtime.session.as_ref().unwrap().output_thread.is_some());
        cleanup(runtime);
    }

    #[test]
    fn stale_rate_preparation_never_opens_a_device_or_replaces_newer_state() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        for change in 0..3 {
            let (_wav, mut runtime, plan, mut candidate) = fixture(false, GaplessAudioPolicy::Weak);
            match change {
                0 => runtime.current_seq += 1,
                1 => runtime.audio_graph_revision += 1,
                _ => {
                    interrupt_output_start();
                }
            }
            let result = commit(&mut runtime, &plan, &mut candidate, |_, _, _| {
                panic!("stale request must not touch device")
            });
            let error = result.unwrap_err();
            assert_eq!(error.cancelled, change != 1);
            assert!(Arc::ptr_eq(
                &runtime.session.as_ref().unwrap().shared,
                &plan.shared
            ));
            cleanup(runtime);
        }
    }

    #[test]
    fn failed_prepared_decoder_keeps_the_original_output_and_does_not_publish_a_new_generation() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        let (_wav, mut runtime, plan, mut candidate) = fixture(false, GaplessAudioPolicy::Weak);
        let provisional = candidate.0.as_ref().unwrap().session.shared.clone();
        provisional.mark_decode_failed();
        let error = commit(&mut runtime, &plan, &mut candidate, |_, _, _| {
            panic!("failed preparation must not touch device")
        })
        .unwrap_err();
        assert!(!error.cancelled);
        assert!(!provisional.can_publish_events());
        assert!(Arc::ptr_eq(
            &runtime.session.as_ref().unwrap().shared,
            &plan.shared
        ));
        cleanup(runtime);
    }

    #[test]
    fn shared_hint_is_read_after_exclusive_retirement_and_used_by_the_same_pipeline() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        initialize(None).unwrap();
        struct RuntimeCleanup;
        impl Drop for RuntimeCleanup {
            fn drop(&mut self) {
                let _ = destroy();
            }
        }
        let _runtime_cleanup = RuntimeCleanup;
        let (wav, mut runtime, mut plan, mut candidate) = fixture(false, GaplessAudioPolicy::Weak);
        let route_rate = Arc::new(AtomicU32::new(44_100));
        let retired_rate = route_rate.clone();
        runtime.config.exclusive_output = true;
        runtime.core_state = PlaybackCoreState::Playing;
        plan.previous_config = runtime.config.clone();
        plan.previous_open_config = runtime.config.clone();
        plan.next_config.exclusive_output = false;
        plan.next_open_config.exclusive_output = false;
        plan.playback = None;
        plan.shared.paused.store(false, Ordering::Release);
        runtime.session.as_mut().unwrap().output_thread = Some(
            crate::output::AudioOutputHandle::for_test_with_stop(move |stop| {
                while !stop.load(Ordering::Acquire) {
                    thread::sleep(Duration::from_millis(1));
                }
                retired_rate.store(48_000, Ordering::Release);
            }),
        );
        call_core_command("install-shared-exit-fixture", move |current| {
            *current = runtime;
            Ok(())
        })
        .unwrap();
        let interrupt = Arc::new(AtomicBool::new(false));
        let mut decoder = open_decoder_with_interrupt(
            wav.0.to_string_lossy().into_owned(),
            None,
            interrupt.clone(),
            plan.next_config.packet_cache_options_for_url(&plan.url),
            &plan.next_config.stream_options(),
        )
        .unwrap();
        let hint = prepare_shared_rate_after_release(&mut plan, &mut decoder, &interrupt, || {
            let rate = route_rate.load(Ordering::Acquire);
            assert_eq!(
                rate, 48_000,
                "must not read the temporary 44.1k route while exclusive is held"
            );
            Some(rate)
        })
        .unwrap();
        assert!(plan.previous_output_released);
        assert!(plan.shared.paused.load(Ordering::Acquire));
        assert!(!plan.playback.as_ref().unwrap().output_paused);
        candidate.0.take().unwrap().session.stop_background();
        candidate.0 = Some(
            prepare_source_with_output(
                Vec::new(),
                plan.url.clone(),
                None,
                plan.track_seq,
                0.125,
                false,
                plan.next_config.clone(),
                DspSettings::default(),
                None,
                false,
                interrupt,
                Some(decoder),
                SourceOutputStart::DeferredShared {
                    generation: plan.generation + 1,
                    sample_rate_hint: hint,
                },
            )
            .unwrap(),
        );
        assert_eq!(
            candidate
                .0
                .as_ref()
                .unwrap()
                .session
                .shared
                .mix_format
                .sample_rate,
            48_000
        );
        let old = plan.shared.clone();
        call_core_command_blocking("commit-shared-exit-fixture", move |runtime| {
            let mut opens = 0;
            commit(runtime, &plan, &mut candidate, |shared, config, _| {
                opens += 1;
                assert!(!config.exclusive_output);
                assert_eq!(shared.mix_format.sample_rate, 48_000);
                Ok(fake_output(shared, 48_000))
            })?;
            assert_eq!(opens, 1);
            let shared = &runtime.session.as_ref().unwrap().shared;
            assert!(!Arc::ptr_eq(shared, &old));
            assert!(!shared.paused.load(Ordering::Acquire));
            assert_eq!(runtime.current_seq, 7);
            Ok(())
        })
        .unwrap();
        destroy().unwrap();
    }

    #[test]
    fn preparation_failure_after_early_release_restores_original_reader_clock_and_pause() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        for paused in [false, true] {
            let (_wav, mut runtime, mut plan, _candidate) =
                fixture(paused, GaplessAudioPolicy::Weak);
            runtime.config.exclusive_output = true;
            plan.previous_config = runtime.config.clone();
            plan.previous_open_config = runtime.config.clone();
            plan.next_config.exclusive_output = false;
            plan.next_open_config.exclusive_output = false;
            plan.playback =
                Some(release_exclusive_before_shared_rate(&mut runtime, &plan).unwrap());
            plan.previous_output_released = true;
            let mut restores = 0;
            restore_preparation_failure(&mut runtime, &plan, |shared, config, _| {
                restores += 1;
                assert!(config.exclusive_output);
                assert!(Arc::ptr_eq(&shared, &plan.shared));
                Ok(fake_output(shared, 48_000))
            })
            .unwrap();
            assert_eq!(restores, 1);
            assert_eq!(runtime.state.paused, paused);
            assert_eq!(plan.shared.paused.load(Ordering::Acquire), paused);
            assert!((plan.shared.position_secs() - 0.125).abs() < 0.001);
            assert_eq!(runtime.current_seq, 7);
            cleanup(runtime);
        }
    }

    #[test]
    fn cancelled_early_release_never_reopens_or_unpauses_a_newer_transport_intent() {
        let _guard = crate::transition_tests::TEST_SERIAL
            .lock()
            .unwrap_or_else(|p| p.into_inner());
        let (_wav, mut runtime, mut plan, _candidate) = fixture(false, GaplessAudioPolicy::Weak);
        plan.playback = Some(release_exclusive_before_shared_rate(&mut runtime, &plan).unwrap());
        plan.previous_output_released = true;
        interrupt_output_start();
        runtime.state.playing = false;
        runtime.state.paused = true;
        runtime.core_state = PlaybackCoreState::Paused;
        restore_preparation_failure(&mut runtime, &plan, |_, _, _| {
            panic!("cancelled request must not open output")
        })
        .unwrap();
        assert!(plan.shared.paused.load(Ordering::Acquire));
        assert!(runtime.state.paused);
        assert!(runtime.session.as_ref().unwrap().output_thread.is_none());
        cleanup(runtime);
    }

    #[test]
    fn only_explicit_auto_mode_changes_reselect_the_source_rate() {
        let previous = PlayerConfig::default();
        let mut next = previous.clone();
        next.exclusive_output = true;
        assert!(needs_source_rate_check(&previous, &next));
        assert!(needs_source_rate_check(&next, &previous));
        next.audio_samplerate = AudioSampleratePolicy::Fixed(48_000);
        assert!(!needs_source_rate_check(&previous, &next));
        next = previous.clone();
        next.audio_device = "another DAC".to_string();
        assert!(!needs_source_rate_check(&previous, &next));
    }
}
