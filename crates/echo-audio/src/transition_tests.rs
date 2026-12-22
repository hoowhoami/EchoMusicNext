//! End-to-end tests for song transitions: two synthetic WAV files run through the real
//! decode worker, filter thread and `SharedAudio` output ring (no audio device).

use super::*;
use crate::control::{
    PreparationCancellation, PreparedTransitionInputs, armed_transition_from_prepared,
    prepare_transition_audio,
};
use crate::decoder::{DecodeCommand, DecoderData, spawn_decode_worker};
use crate::dsp::DspSettings;
use crate::filter::spawn_filter_thread;
use crate::shared::{MixFormat, PlaybackSignal, SharedAudio, TrackSwitchInfo};
use crate::transition::{TransitionMode, TransitionSettings};
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::mpsc::{Receiver, sync_channel};
use std::time::{Duration, Instant};

static TEST_FILE_ID: AtomicU64 = AtomicU64::new(0);
const SR: u32 = 44_100;

struct TestWav(std::path::PathBuf);

impl TestWav {
    /// Stereo 16-bit WAV with `secs` seconds of a tone, optional leading/trailing silence
    /// and a kick on every beat at `bpm` (so the analyzer finds a grid).
    fn new(secs: f64, tone_hz: f32, bpm: f32, lead_silence: f64, tail_silence: f64) -> Self {
        let frames = (secs * f64::from(SR)) as usize;
        let beat = 60.0 / f64::from(bpm);
        let mut samples = Vec::with_capacity(frames * 2);
        for frame in 0..frames {
            let t = frame as f64 / f64::from(SR);
            let mut value = 0.0f32;
            if t >= lead_silence && t < secs - tail_silence {
                value =
                    (2.0 * std::f32::consts::PI * tone_hz * frame as f32 / SR as f32).sin() * 0.25;
                let beat_pos = ((t - lead_silence) / beat).fract() * beat;
                if beat_pos < 0.05 {
                    let env = (-(beat_pos as f32) / 0.01).exp();
                    let beat_index = ((t - lead_silence) / beat) as usize;
                    let accent = if beat_index % 4 == 0 { 0.6 } else { 0.3 };
                    value +=
                        accent * env * (2.0 * std::f32::consts::PI * 60.0 * beat_pos as f32).sin();
                }
            }
            let sample = (value.clamp(-1.0, 1.0) * i16::MAX as f32) as i16;
            samples.push(sample);
            samples.push(sample);
        }
        let mut wav = Vec::with_capacity(44 + samples.len() * 2);
        let data_len = (samples.len() * 2) as u32;
        wav.extend_from_slice(b"RIFF");
        wav.extend_from_slice(&(36 + data_len).to_le_bytes());
        wav.extend_from_slice(b"WAVEfmt ");
        wav.extend_from_slice(&16u32.to_le_bytes());
        wav.extend_from_slice(&1u16.to_le_bytes());
        wav.extend_from_slice(&2u16.to_le_bytes());
        wav.extend_from_slice(&SR.to_le_bytes());
        wav.extend_from_slice(&(SR * 4).to_le_bytes());
        wav.extend_from_slice(&4u16.to_le_bytes());
        wav.extend_from_slice(&16u16.to_le_bytes());
        wav.extend_from_slice(b"data");
        wav.extend_from_slice(&data_len.to_le_bytes());
        for sample in samples {
            wav.extend_from_slice(&sample.to_le_bytes());
        }
        let path = std::env::temp_dir().join(format!(
            "echo-transition-{}-{}.wav",
            std::process::id(),
            TEST_FILE_ID.fetch_add(1, Ordering::Relaxed)
        ));
        std::fs::write(&path, wav).expect("write WAV fixture");
        Self(path)
    }

    fn url(&self) -> String {
        self.0.to_string_lossy().into_owned()
    }
}

impl Drop for TestWav {
    fn drop(&mut self) {
        let _ = std::fs::remove_file(&self.0);
    }
}

fn open(url: &str) -> DecoderData {
    DecoderData::open(
        url.to_string(),
        None,
        Arc::new(AtomicBool::new(false)),
        ffmpeg_audio::PacketCacheOptions::default(),
        &crate::stream::StreamOptions::default(),
    )
    .expect("open test wav")
}

#[test]
fn cancelled_analysis_seek_preserves_the_decoder_position() {
    let wav = TestWav::new(8.0, 440.0, 120.0, 0.0, 0.0);
    let mut decoder = open(&wav.url());
    let cancellation = PreparationCancellation::default();
    cancellation.cancel();
    let err = decoder
        .prepare_cancellable_seek(4.0, || cancellation.is_cancelled())
        .expect_err("cancelled seek");
    assert!(err.contains("cancelled"));
    let first = decoder
        .decode_next_chunk()
        .expect("decode")
        .expect("first chunk");
    assert!(first.pts_secs.unwrap_or(0.0).abs() < 0.01);
}

struct Rig {
    shared: Arc<SharedAudio>,
    commands: SyncSender<DecodeCommand>,
    control_rx: Receiver<()>,
    _telemetry_rx: Receiver<PlaybackSignal>,
    decode_thread: Option<std::thread::JoinHandle<Option<DecoderData>>>,
    filter_thread: Option<std::thread::JoinHandle<()>>,
}

impl Rig {
    fn start(a_url: &str) -> Self {
        Self::start_with_settings(a_url, &DspSettings::default())
    }

    fn start_with_settings(a_url: &str, settings: &DspSettings) -> Self {
        let shared = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(SR),
            0.5,
            8.0,
            settings,
        ));
        let (control_tx, control_rx) = sync_channel(64);
        let (telemetry_tx, telemetry_rx) = sync_channel(64);
        shared
            .bind_signal_senders(control_tx, telemetry_tx)
            .expect("bind");
        shared.paused.store(false, Ordering::Release);
        shared.set_track_seq(1);
        let filter_thread = spawn_filter_thread(shared.clone());
        let decoder = open(a_url);
        let generation = shared.current_decode_generation();
        let (decode_thread, commands) =
            spawn_decode_worker(decoder, shared.clone(), generation).expect("spawn worker");
        Self {
            shared,
            commands,
            control_rx,
            _telemetry_rx: telemetry_rx,
            decode_thread: Some(decode_thread),
            filter_thread: Some(filter_thread),
        }
    }

    /// Pull everything through the output ring until EOF; records the track-switch signal.
    fn drain(&mut self, max_secs: f64) -> (Vec<f32>, Option<(TrackSwitchInfo, usize)>) {
        let mut out = Vec::new();
        let mut buffer = vec![0.0f32; 1_024];
        let mut switch = None;
        let started = Instant::now();
        let max_samples = (max_secs * f64::from(SR)) as usize * 2;
        loop {
            let frames = self.shared.pop_into(&mut buffer);
            if frames > 0 {
                out.extend_from_slice(&buffer[..frames * 2]);
            } else if self.shared.is_drained_for_output() {
                break;
            } else {
                std::thread::sleep(Duration::from_millis(1));
            }
            if switch.is_none() {
                while let Ok(()) = self.control_rx.try_recv() {}
                if let Some(PlaybackSignal::TrackSwitch(info)) =
                    self.shared.take_pending_control_signal()
                {
                    switch = Some((info, out.len()));
                }
            }
            if out.len() >= max_samples || started.elapsed() > Duration::from_secs(60) {
                break;
            }
        }
        (out, switch)
    }

    fn stop(mut self) {
        self.shared.request_stop();
        let _ = self.commands.send(DecodeCommand::Stop);
        if let Some(handle) = self.decode_thread.take() {
            handle.join().expect("decode worker must not panic");
        }
        if let Some(handle) = self.filter_thread.take() {
            handle.join().expect("filter worker must not panic");
        }
    }
}

fn rms(samples: &[f32]) -> f32 {
    if samples.is_empty() {
        return 0.0;
    }
    (samples.iter().map(|s| s * s).sum::<f32>() / samples.len() as f32).sqrt()
}

#[test]
fn plain_eof_handoff_accepts_source_switch_for_the_adopted_track() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    set_mode(TransitionMode::None, 0.0);
    let a = TestWav::new(30.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(30.0, 880.0, 120.0, 0.0, 0.0);
    let rig = Rig::start(&a.url());
    let shared = rig.shared.clone();
    let installed = shared.clone();
    let commands = rig.commands.clone();
    let url = a.url();
    call_core_command("test-eof-handoff-session", move |runtime| {
        runtime.session = Some(PlaybackSession {
            gapless_format: installed.mix_format,
            shared: installed.clone(),
            output_thread: None,
            filter_thread: None,
            decode_thread: None,
            decode_commands: Some(commands),
            position_thread: None,
        });
        runtime.current_url = Some(url);
        runtime.current_seq = 1;
        runtime.state.playing = true;
        runtime.state.paused = false;
        set_current_shared(Some(installed));
        Ok(())
    })
    .unwrap();
    let request = begin_next_source_preparation().unwrap() as u64;
    let prepared = prepare_next_source_task_for_test(b.url(), 2, request, 0.0)
        .compute()
        .unwrap();
    assert!(prepared);
    let deadline = Instant::now() + Duration::from_secs(5);
    let mut adopted = false;
    while Instant::now() < deadline {
        shared.pop_into(&mut [0.0; 1024]);
        while rig.control_rx.try_recv().is_ok() {}
        if let Some(PlaybackSignal::TrackSwitch(info)) = shared.take_pending_control_signal() {
            assert_eq!(info.seq, 2);
            apply_track_switch(info, shared.clone());
            adopted = true;
            break;
        }
        thread::sleep(Duration::from_micros(50));
    }
    let current =
        call_core_command("test-read-adopted-track", |runtime| Ok(runtime.current_seq)).unwrap();
    let generation = shared.current_decode_generation();
    let incoming = prepare_source_switch_worker(
        &shared,
        &rig.commands,
        generation,
        2,
        Arc::new(AtomicBool::new(false)),
    );
    let outgoing = prepare_source_switch_worker(
        &shared,
        &rig.commands,
        generation,
        1,
        Arc::new(AtomicBool::new(false)),
    );
    rig.stop();
    destroy().unwrap();
    assert!(
        adopted,
        "real PCM output must cross the prepared EOF boundary"
    );
    assert_eq!(current, 2);
    assert!(incoming.is_ok(), "adopted track rejected: {incoming:?}");
    assert!(outgoing.unwrap_err().contains("track changed"));
}

#[test]
fn source_switch_catchup_handoff_keeps_output_samples_continuous() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let wav = TestWav::new(6.0, 440.0, 120.0, 0.0, 0.0);
    let mut reference = Rig::start(&wav.url());
    let (expected, _) = reference.drain(8.0);
    reference.stop();

    let mut replacement = open(&wav.url());
    replacement.prepare_cancellable_seek(0.0, || false).unwrap();
    let (switch_at_secs, predecoded) = replacement
        .prepare_source_switch_chunks(0.0, 1.5, || 0.0, || false)
        .unwrap();
    let mut rig = Rig::start(&wav.url());
    let (reply, received) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::SwitchSource {
            decoder: Box::new(replacement),
            predecoded,
            switch_at_secs,
            generation: rig.shared.current_decode_generation(),
            track_seq: Some(1),
            reply,
        })
        .unwrap();
    let (actual, _) = rig.drain(8.0);
    rig.stop();
    assert!(
        received
            .recv_timeout(Duration::from_secs(1))
            .unwrap()
            .is_ok()
    );
    assert_eq!(
        actual.len(),
        expected.len(),
        "no repeated or skipped frames"
    );
    let max_error = actual
        .iter()
        .zip(&expected)
        .map(|(a, b)| (a - b).abs())
        .fold(0.0f32, f32::max);
    assert!(max_error < 1e-6, "switch changed samples: {max_error}");
}

#[test]
fn source_switch_empty_buffer_falls_back_to_uninterrupted_old_source() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let wav = TestWav::new(6.0, 440.0, 120.0, 0.0, 0.0);
    let mut reference = Rig::start(&wav.url());
    let (expected, _) = reference.drain(8.0);
    reference.stop();
    let mut rig = Rig::start(&wav.url());
    let (reply, received) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::SwitchSource {
            decoder: Box::new(open(&wav.url())),
            predecoded: Vec::new(),
            switch_at_secs: 0.0,
            generation: rig.shared.current_decode_generation(),
            track_seq: Some(1),
            reply,
        })
        .unwrap();
    let (actual, _) = rig.drain(8.0);
    rig.stop();
    assert!(
        received
            .recv_timeout(Duration::from_secs(1))
            .unwrap()
            .unwrap_err()
            .contains("insufficient prepared audio")
    );
    assert_eq!(
        actual, expected,
        "rejected switch must not alter the old source output"
    );
}

#[test]
fn source_switch_after_decoder_eof_preserves_the_still_audible_tail() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let wav = TestWav::new(0.1, 440.0, 120.0, 0.0, 0.0);
    let mut reference = Rig::start(&wav.url());
    let (expected, _) = reference.drain(1.0);
    reference.stop();
    let mut rig = Rig::start(&wav.url());
    let deadline = Instant::now() + Duration::from_secs(2);
    while !rig.shared.has_decoded_eof() && Instant::now() < deadline {
        thread::sleep(Duration::from_millis(1));
    }
    assert!(rig.shared.has_decoded_eof());
    assert!(!rig.shared.is_drained_for_output());
    let error = prepare_source_switch_worker(
        &rig.shared,
        &rig.commands,
        rig.shared.current_decode_generation(),
        1,
        Arc::new(AtomicBool::new(false)),
    )
    .unwrap_err();
    assert_eq!(error, SOURCE_SWITCH_TRACK_ENDED);
    let (actual, _) = rig.drain(1.0);
    rig.stop();
    assert_eq!(
        actual, expected,
        "deferral must leave all queued audio untouched"
    );
}

fn set_mode(mode: TransitionMode, fade_secs: f32) {
    let mut settings = crate::control::transition::TRANSITION_SETTINGS
        .lock()
        .expect("settings");
    *settings = TransitionSettings {
        mode,
        fade_secs,
        match_tempo: false,
    };
}

/// Prepare B exactly like `PrepareNextSourceTask` does and arm it on the worker.
fn prepare_and_arm(rig: &Rig, a_url: &str, b_url: &str, request_id: u64) -> f64 {
    let config = PlayerConfig::default();
    let interrupt = PreparationCancellation::default();
    let audio = prepare_transition_audio(
        SR,
        PreparedTransitionInputs {
            next_url: b_url,
            next_audio_stream_ordinal: None,
            current_url: Some(a_url),
            current_audio_stream_ordinal: None,
            current_duration_secs: None,
            config: &config,
            interrupt: &interrupt,
        },
    )
    .expect("prepare");
    let plan = audio.plan.expect("mode produces a plan");
    let decoder = audio.decoder;
    let predecoded = audio.predecoded;
    let b_start = plan.b_start_secs;
    let duration = decoder.duration_secs();
    let armed = armed_transition_from_prepared(
        plan,
        decoder,
        predecoded,
        TrackSwitchInfo::new(b_url.to_string(), None, 2, duration),
        shared::AudioSampleFormat::S16,
        0.0,
        -3.0,
        request_id,
        1,
    );
    rig.commands
        .send(DecodeCommand::ArmTransition {
            armed: Box::new(armed),
            generation: rig.shared.current_decode_generation(),
        })
        .expect("arm");
    b_start
}

#[test]
fn same_source_repeat_runs_every_selected_transition_mode() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let wav = TestWav::new(36.0, 440.0, 120.0, 1.0, 1.0);
    for mode in [
        TransitionMode::Gapless,
        TransitionMode::Fade,
        TransitionMode::AutomixBasic,
        TransitionMode::AutomixPro,
    ] {
        set_mode(mode, 3.0);
        let mut rig = Rig::start(&wav.url());
        let start = prepare_and_arm(&rig, &wav.url(), &wav.url(), 1);
        let (out, switch) = rig.drain(90.0);
        let (info, at_samples) = switch.expect("same-source playback boundary");
        assert_eq!(info.seq, 2);
        assert_eq!(info.url, wav.url());
        assert!((info.start_position_secs - start).abs() < 0.05);
        let transition = info.transition.expect("selected repeat mode");
        assert_eq!(transition.mode, mode.as_str());
        assert_eq!(
            transition.overlap_secs > 0.0,
            mode != TransitionMode::Gapless
        );
        assert!(at_samples > 0 && at_samples < out.len());
        assert!(out.iter().all(|sample| sample.is_finite()));
        assert!(rms(&out) > 0.01, "repeat must produce audio for {mode:?}");
        assert_eq!(rig.shared.current_track_seq(), 2);
        rig.stop();
    }
}

#[test]
fn gapless_mode_trims_silence_and_switches_track_seq_continuously() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Gapless, 0.0);
    // 12 s track with 1.5 s of trailing silence (within the 20 % trim cap).
    let a = TestWav::new(12.0, 440.0, 120.0, 0.0, 1.5);
    let b = TestWav::new(8.0, 660.0, 120.0, 1.0, 0.0);
    let mut rig = Rig::start(&a.url());
    let b_start = prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    assert!((b_start - 1.0).abs() < 0.05, "b_start {b_start}");
    let (out, switch) = rig.drain(30.0);
    let (info, at_samples) = switch.expect("track switch signalled");
    assert_eq!(info.seq, 2);
    assert!((info.start_position_secs - 1.0).abs() < 0.05);
    let notice = info.transition.as_ref().expect("gapless playback notice");
    assert_eq!(notice.mode, "gapless");
    assert_eq!(notice.overlap_secs, 0.0);
    // A direct hand-off switches straight to B's own loudness gain at the boundary.
    assert!((info.normalization_gain_db.unwrap() - (-3.0)).abs() < 1e-5);
    let expected_b_gain = 10.0f32.powf(-3.0 / 20.0);
    assert!(
        (rig.shared.normalization_gain() - expected_b_gain).abs() < 1e-4,
        "final normalization gain {} expected {expected_b_gain}",
        rig.shared.normalization_gain()
    );
    // A's 1.5 s trailing silence was skipped: the switch happens around 10.5 s of output.
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    assert!((switch_secs - 10.5).abs() < 0.3, "switch at {switch_secs}s");
    // Total output ≈ 10.5 s (A audible) + 7 s (B from 1 s) = 17.5 s, with no silent gap.
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((total_secs - 17.5).abs() < 0.3, "total {total_secs}s");
    let window = (0.1 * f64::from(SR)) as usize * 2;
    for start in (0..out.len().saturating_sub(window)).step_by(window) {
        assert!(
            rms(&out[start..start + window]) > 0.01,
            "silent gap at {}s",
            start as f64 / 2.0 / f64::from(SR)
        );
    }
    assert_eq!(rig.shared.current_track_seq(), 2);
    rig.stop();
}

#[test]
fn fade_keeps_silent_boundaries_through_decode_and_handoff() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 2.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 1.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.5, 0.0);
    let mut rig = Rig::start(&a.url());
    let b_start = prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    assert_eq!(b_start, 0.0, "plain fade must not skip B's silent head");
    let (output, boundary) = rig.drain(90.0);
    let (info, at_samples) = boundary.expect("fade boundary");
    assert_eq!(info.start_position_secs, 0.0);
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    assert!((switch_secs - 30.0).abs() < 0.3, "switch at {switch_secs}");
    let total_secs = output.len() as f64 / 2.0 / f64::from(SR);
    assert!(
        (total_secs - 62.0).abs() < 0.3,
        "full untrimmed duration: {total_secs}"
    );
    rig.stop();
}

#[test]
fn fade_mode_overlaps_tracks_for_the_configured_duration() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 2.0);
    // Tracks must be at least 30 seconds long to support overlapping playback.
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let (out, switch) = rig.drain(90.0);
    let (info, at_samples) = switch.expect("track switch signalled");
    assert_eq!(info.seq, 2);
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    // The boundary (UI switch) sits where the overlap starts: 32 − 2 = 30 s.
    let notice = info.transition.as_ref().expect("fade playback notice");
    assert_eq!(notice.mode, "fade");
    assert!((notice.overlap_secs - 2.0).abs() < 1e-6);
    assert!((switch_secs - 30.0).abs() < 0.3, "switch at {switch_secs}s");
    // Total = 30 s of A alone + 2 s overlap + 30 s of B alone = 62 s.
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((total_secs - 62.0).abs() < 0.3, "total {total_secs}s");
    // Energy stays continuous through the crossover (no dip below half, no overshoot).
    let sr2 = f64::from(SR) * 2.0;
    let before = rms(&out[(29.0 * sr2) as usize..(29.5 * sr2) as usize]);
    let middle = rms(&out[(30.8 * sr2) as usize..(31.2 * sr2) as usize]);
    let after = rms(&out[(32.5 * sr2) as usize..(33.0 * sr2) as usize]);
    assert!(
        middle > before * 0.5 && middle < before * 1.6,
        "before {before} middle {middle}"
    );
    assert!(after > before * 0.5, "after {after} before {before}");
    rig.stop();
}

#[test]
fn per_deck_dsp_transition_preserves_duration_at_non_unit_speed() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 2.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    for speed in [0.75, 1.25] {
        let settings = DspSettings {
            speed,
            ..DspSettings::default()
        };
        let mut rig = Rig::start_with_settings(&a.url(), &settings);
        prepare_and_arm(&rig, &a.url(), &b.url(), 1);
        let (output, switch) = rig.drain(100.0);
        let (_, at) = switch.expect("track switch");
        let actual_cut = at as f64 / (f64::from(SR) * 2.0);
        let actual_duration = output.len() as f64 / (f64::from(SR) * 2.0);
        assert!(
            (actual_cut - 30.0 / f64::from(speed)).abs() < 0.3,
            "cut={actual_cut} speed={speed}"
        );
        assert!(
            (actual_duration - 62.0 / f64::from(speed)).abs() < 0.3,
            "duration={actual_duration} speed={speed}"
        );
        assert!(rig.shared.is_drained_for_output());
        rig.stop();
    }
}

#[test]
fn speed_change_releases_blend_without_seek_or_decoder_reset() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 8.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let generation = rig.shared.current_decode_generation();
    let mut buffer = [0.0; 1024];
    let started = Instant::now();
    while rig.shared.current_track_seq() != 2 && started.elapsed() < Duration::from_secs(5) {
        if rig.shared.pop_into(&mut buffer) == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        while rig.shared.take_pending_control_signal().is_some() {}
    }
    assert_eq!(rig.shared.current_track_seq(), 2);
    let mut settings = rig.shared.dsp_settings();
    settings.speed = 1.25;
    rig.shared.reset_filter_for_dsp_change(&settings);
    let b_gain = 10.0f32.powf(-3.0 / 20.0);
    let mut frames = 0;
    let started = Instant::now();
    while (rig.shared.normalization_gain() - b_gain).abs() > 1e-5
        && started.elapsed() < Duration::from_secs(5)
    {
        let consumed = rig.shared.pop_into(&mut buffer);
        frames += consumed;
        if consumed == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        while rig.shared.take_pending_control_signal().is_some() {}
    }
    assert!(
        (rig.shared.normalization_gain() - b_gain).abs() < 1e-5,
        "blend must release"
    );
    assert!(
        frames < SR as usize * 2,
        "release cannot wait for the remaining eight-second blend"
    );
    assert_eq!(rig.shared.current_decode_generation(), generation);
    let (output, _) = rig.drain(100.0);
    assert!(!output.is_empty());
    assert!(rig.shared.is_drained_for_output());
    assert_eq!(rig.shared.current_track_seq(), 2);
    rig.stop();
}

#[test]
fn explicit_transition_reset_disarms_active_runner() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 2.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);

    let mut buffer = vec![0.0f32; 1_024];
    let mut drained = 0usize;
    let target = (29.8 * f64::from(SR)) as usize * 2;
    let started = Instant::now();
    while drained < target && started.elapsed() < Duration::from_secs(20) {
        let frames = rig.shared.pop_into(&mut buffer);
        if frames == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        drained += frames * 2;
    }

    let reset_position_secs = rig.shared.position_secs();
    let old_generation = rig.shared.current_decode_generation();
    rig.commands
        .send(DecodeCommand::DisarmTransition {
            request_id: None,
            reset_position_secs: Some(reset_position_secs),
        })
        .expect("disarm");
    let disarm_started = Instant::now();
    while rig.shared.current_decode_generation() == old_generation
        && disarm_started.elapsed() < Duration::from_secs(5)
    {
        std::thread::sleep(Duration::from_millis(1));
    }
    assert_ne!(
        rig.shared.current_decode_generation(),
        old_generation,
        "disarm command was not processed"
    );

    let (out, switch) = rig.drain(10.0);
    assert!(switch.is_none(), "old transition still switched tracks");
    assert_eq!(rig.shared.current_track_seq(), 1);
    let remaining_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!(
        remaining_secs < 3.0,
        "disarm should resume near {reset_position_secs:.2}s, got {remaining_secs:.2}s remaining"
    );
    rig.stop();
}

#[test]
fn automix_pro_mode_blends_on_the_beat_grid_and_hands_off_cleanly() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::AutomixPro, 5.0);
    // 40 s tracks at 120 / 123 bpm: close enough for a tempo-matched blend.
    let a = TestWav::new(40.0, 330.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(40.0, 550.0, 123.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let diagnostics = crate::control::get_transition_diagnostics()
        .expect("diagnostics")
        .expect("plan recorded");
    assert!(
        diagnostics.contains("\"mode\":\"automix-pro\""),
        "{diagnostics}"
    );
    let (out, switch) = rig.drain(120.0);
    let (info, at_samples) = switch.expect("track switch signalled");
    assert_eq!(info.seq, 2);
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    assert!(
        switch_secs > 20.0 && switch_secs < 40.0,
        "switch at {switch_secs}s"
    );
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    // A up to its cut (< 40 s) + the whole of B from its entry (≈ 40 s − b_start).
    assert!(
        total_secs > 50.0 && total_secs < 82.0,
        "total {total_secs}s"
    );
    // Nothing clips and there is no silent hole around the hand-off.
    assert!(out.iter().all(|s| s.abs() <= 1.0));
    let sr2 = f64::from(SR) * 2.0;
    let window = (0.25 * sr2) as usize;
    for start in ((switch_secs - 1.0) * sr2) as usize..((switch_secs + 8.0) * sr2) as usize {
        if start % window != 0 || start + window > out.len() {
            continue;
        }
        assert!(
            rms(&out[start..start + window]) > 0.01,
            "hole at {}s",
            start as f64 / sr2
        );
    }
    rig.stop();
}

#[test]
fn automix_pro_layered_filter_survives_host_json_features_and_switches_tracks() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::AutomixPro, 5.0);
    // Distant tempos choose LayeredFilter through the actual analyzer/decision
    // path, rather than constructing a plan or injecting a playback position.
    let a = TestWav::new(40.0, 330.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(40.0, 550.0, 150.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let diagnostics = crate::control::get_transition_diagnostics()
        .expect("diagnostics")
        .expect("plan recorded");
    assert!(
        diagnostics.contains("\"template\":\"layered-filter\""),
        "{diagnostics}"
    );
    let (out, switch) = rig.drain(90.0);
    let (info, at_samples) = switch.expect("incoming track must become audible");
    assert_eq!(info.seq, 2);
    assert_eq!(info.transition.as_ref().unwrap().mode, "automix-pro");
    assert!(info.transition.as_ref().unwrap().overlap_secs > 0.0);
    assert_eq!(rig.shared.current_track_seq(), 2);
    assert!(
        out.iter()
            .all(|sample| sample.is_finite() && sample.abs() <= 1.0)
    );
    let second = SR as usize * 2;
    assert!(at_samples > second && out.len() > at_samples + second * 2);
    assert!(rms(&out[at_samples - second..at_samples]) > 0.01);
    assert!(rms(&out[at_samples..at_samples + second]) > 0.01);
    assert!(rms(&out[out.len() - second..]) > 0.01);
    rig.stop();
}

#[test]
fn automix_basic_mode_uses_simple_exchange_on_the_grid() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::AutomixBasic, 5.0);
    // 40 s tracks at 120 / 121 bpm: within the 4 % basic tolerance → 4-bar simple exchange.
    let a = TestWav::new(40.0, 330.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(40.0, 550.0, 121.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let diagnostics = crate::control::get_transition_diagnostics()
        .expect("diagnostics")
        .expect("plan recorded");
    assert!(
        diagnostics.contains("\"mode\":\"automix-basic\""),
        "{diagnostics}"
    );
    assert!(
        diagnostics.contains("\"template\":\"simple-exchange\""),
        "{diagnostics}"
    );
    assert!(diagnostics.contains("\"bars\":4"), "{diagnostics}");
    let (out, switch) = rig.drain(120.0);
    let (info, at_samples) = switch.expect("track switch signalled");
    assert_eq!(info.seq, 2);
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    // 4 bars at 120 bpm = 8 s before A's last downbeat (≈ 38 s).
    assert!(
        switch_secs > 28.0 && switch_secs < 34.0,
        "switch at {switch_secs}s"
    );
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!(
        total_secs > 60.0 && total_secs < 80.0,
        "total {total_secs}s"
    );
    assert!(out.iter().all(|s| s.abs() <= 1.0));
    let sr2 = f64::from(SR) * 2.0;
    let window = (0.25 * sr2) as usize;
    for start in ((switch_secs - 1.0) * sr2) as usize..((switch_secs + 10.0) * sr2) as usize {
        if start % window != 0 || start + window > out.len() {
            continue;
        }
        assert!(
            rms(&out[start..start + window]) > 0.01,
            "hole at {}s",
            start as f64 / sr2
        );
    }
    rig.stop();
}

#[test]
fn seek_during_overlap_abandons_deck_a_and_continues_on_b() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 3.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    // Consume until the boundary is crossed (overlap started).
    let mut buffer = vec![0.0f32; 1_024];
    let started = Instant::now();
    let mut switched = false;
    while started.elapsed() < Duration::from_secs(30) {
        let frames = rig.shared.pop_into(&mut buffer);
        if frames == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        while let Ok(()) = rig.control_rx.try_recv() {}
        if let Some(PlaybackSignal::TrackSwitch(_)) = rig.shared.take_pending_control_signal() {
            switched = true;
            break;
        }
    }
    assert!(switched, "overlap never started");
    // Seek B to 30 s mid-overlap.
    let generation = rig
        .shared
        .reset_for_decode_resume(30.0, &DspSettings::default());
    let (reply_tx, reply_rx) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::Seek {
            position_secs: 30.0,
            generation,
            track_seq: Some(2),
            reply: reply_tx,
        })
        .expect("seek");
    reply_rx
        .recv_timeout(Duration::from_secs(10))
        .expect("seek reply")
        .expect("seek ok");
    let (out, _) = rig.drain(20.0);
    // Only B's last 2 s remain.
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((total_secs - 2.0).abs() < 0.3, "total {total_secs}s");
    assert_eq!(rig.shared.current_track_seq(), 2);
    rig.stop();
}

pub(crate) static TEST_SERIAL: Mutex<()> = Mutex::new(());

#[test]
fn seek_on_outgoing_track_drops_the_old_plan_and_keeps_a_live() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 3.0);
    // Seek A while B is armed. User transport wins; the old plan must not cut A short.
    let a = TestWav::new(36.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    // Drain about one second while keeping the transition ahead of the audible position.
    let mut buffer = vec![0.0f32; 1_024];
    let mut drained = 0usize;
    let started = Instant::now();
    while drained < SR as usize * 2 && started.elapsed() < Duration::from_secs(10) {
        let frames = rig.shared.pop_into(&mut buffer);
        if frames == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        drained += frames * 2;
    }
    // Seek A (track_seq 1) to 20 s.
    let generation = rig
        .shared
        .reset_for_decode_resume(20.0, &DspSettings::default());
    let (reply_tx, reply_rx) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::Seek {
            position_secs: 20.0,
            generation,
            track_seq: Some(1),
            reply: reply_tx,
        })
        .expect("seek");
    reply_rx
        .recv_timeout(Duration::from_secs(10))
        .expect("seek reply")
        .expect("seek ok");
    let (out, switch) = rig.drain(90.0);
    assert!(
        switch.is_none(),
        "old transition switched tracks after seek"
    );
    assert_eq!(rig.shared.current_track_seq(), 1);
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((total_secs - 16.0).abs() < 0.4, "total {total_secs}s");
    rig.stop();
}

#[test]
fn seek_near_eof_does_not_wait_for_an_armed_transition_while_paused() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 3.0);
    let a = TestWav::new(36.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    rig.shared.paused.store(true, Ordering::Release);
    let generation = rig
        .shared
        .reset_for_decode_resume(35.0, &DspSettings::default());
    let (reply, result) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::Seek {
            position_secs: 35.0,
            generation,
            track_seq: Some(1),
            reply,
        })
        .expect("seek");
    result
        .recv_timeout(Duration::from_secs(2))
        .expect("bounded seek reply")
        .expect("seek ok");
    assert!(rig.shared.paused.load(Ordering::Acquire));
    rig.shared.paused.store(false, Ordering::Release);
    let (out, switch) = rig.drain(5.0);
    assert!(switch.is_none());
    assert_eq!(rig.shared.current_track_seq(), 1);
    let secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((secs - 1.0).abs() < 0.2, "audio after seek: {secs}s");
    rig.stop();
}

#[test]
fn stale_seek_does_not_disarm_a_newer_transition() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 3.0);
    let a = TestWav::new(36.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    let old_generation = rig.shared.current_decode_generation();
    let generation = rig
        .shared
        .reset_for_decode_resume(20.0, &DspSettings::default());
    let (reply, result) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::Seek {
            position_secs: 20.0,
            generation,
            track_seq: Some(1),
            reply,
        })
        .expect("seek");
    result
        .recv_timeout(Duration::from_secs(2))
        .expect("reply")
        .expect("seek ok");
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    let (reply, result) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::Seek {
            position_secs: 0.0,
            generation: old_generation,
            track_seq: Some(1),
            reply,
        })
        .expect("stale seek");
    // Unlike a real seek, a stale command does not reset the queue. Keep consuming
    // audio so the worker can leave its queue-capacity wait and handle the command.
    let (out, switch) = rig.drain(50.0);
    assert!(
        result
            .recv_timeout(Duration::from_secs(2))
            .expect("stale reply")
            .is_err()
    );
    assert_eq!(switch.expect("new transition survived").0.seq, 2);
    let secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((secs - 45.0).abs() < 0.4, "audio after seek: {secs}s");
    rig.stop();
}

#[test]
fn manual_start_blends_from_the_audible_position_with_the_short_cap() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Fade, 15.0);
    let a = TestWav::new(32.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(32.0, 880.0, 120.0, 0.0, 0.0);
    let mut rig = Rig::start(&a.url());
    prepare_and_arm(&rig, &a.url(), &b.url(), 1);
    // Play 2 s of A.
    let mut buffer = vec![0.0f32; 1_024];
    let mut drained = 0usize;
    let started = Instant::now();
    while drained < SR as usize * 2 * 2 && started.elapsed() < Duration::from_secs(10) {
        let frames = rig.shared.pop_into(&mut buffer);
        if frames == 0 {
            std::thread::sleep(Duration::from_millis(1));
        }
        drained += frames * 2;
    }
    // Manual "next" like CommitPreparedNextSourceTask: reset at the audible position, then
    // StartTransition with the 4 s cap.
    let resume = rig.shared.position_secs();
    let generation = rig
        .shared
        .reset_for_decode_resume(resume, &DspSettings::default());
    let (reply_tx, reply_rx) = sync_channel(1);
    rig.commands
        .send(DecodeCommand::StartTransition {
            max_overlap_secs: crate::transition::decide::MANUAL_MAX_OVERLAP_SECS,
            resume_position_secs: resume,
            generation,
            reply: reply_tx,
        })
        .expect("start");
    reply_rx
        .recv_timeout(Duration::from_secs(10))
        .expect("start reply")
        .expect("start ok");
    let (out, switch) = rig.drain(90.0);
    let (info, at_samples) = switch.expect("track switch signalled");
    assert_eq!(info.seq, 2);
    // The blend starts immediately (boundary within the first callbacks after the reset).
    let notice = info.transition.as_ref().expect("manual transition notice");
    assert_eq!(notice.mode, "fade");
    assert!(
        (notice.overlap_secs - 4.0).abs() < 1e-6,
        "notice must use the executed cap"
    );
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    assert!(
        switch_secs < 0.3,
        "switch at {switch_secs}s after the manual start"
    );
    // Output = 4 s overlap + 28 s of B alone (32 s track).
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!((total_secs - 32.0).abs() < 0.4, "total {total_secs}s");
    rig.stop();
}

/// Test-only sink for engine log events (the event dispatcher needs a JS callback in
/// production; here we intercept `emit_event` through the hook in `lib.rs`).
pub(crate) static TEST_EVENT_SINK: Mutex<Option<std::sync::mpsc::Sender<PlayerEvent>>> =
    Mutex::new(None);

/// Drive the real native runtime (`initialize` → `LoadFileTask` → `PrepareNextSourceTask` →
/// natural EOF) exactly as the app does, and check that a Fade transition is actually
/// rendered. The output device cannot be opened in CI, so the audio callback is emulated
/// by draining `SharedAudio` ourselves.
#[test]
fn runtime_fade_transition_is_rendered_through_the_real_prepare_path() {
    run_runtime_transition_settings_test(SettingsChangeTiming::Unchanged);
}

#[test]
fn runtime_settings_change_reprepares_without_resetting_current_audio() {
    run_runtime_transition_settings_test(SettingsChangeTiming::Prepared);
}

#[test]
fn runtime_settings_change_preserves_the_playing_transition() {
    run_runtime_transition_settings_test(SettingsChangeTiming::Playing);
}

#[derive(Clone, Copy, PartialEq)]
enum SettingsChangeTiming {
    Unchanged,
    Prepared,
    Playing,
}

#[test]
fn cancelling_a_completed_prepare_only_retires_its_own_source() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    crate::initialize(None).expect("initialize");
    crate::set_transition_settings(Some(crate::control::TransitionSettingsOptions {
        mode: Some("none".to_string()),
        fade_secs: None,
        match_tempo: None,
    }))
    .expect("settings");
    let a = TestWav::new(8.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(8.0, 880.0, 120.0, 0.0, 0.0);
    crate::load_file_task_for_test(a.url(), 1)
        .compute()
        .expect("load");
    crate::stop_output_for_test();
    let shared = crate::current_shared().expect("session");
    let generation = shared.current_decode_generation();
    let old_id = crate::begin_next_source_preparation().expect("old request");
    let new_id = crate::begin_next_source_preparation().expect("new request");
    let mut prepare = crate::prepare_next_source_task_for_test(b.url(), 2, new_id as u64, 0.0);
    assert!(prepare.compute().expect("prepare"));
    assert!(
        !shared.gapless_prepare_is_pending(),
        "preparation has completed"
    );
    crate::cancel_next_source_preparation(old_id).expect("cancel old");
    let retained_id = call_core_command("test-prepared-id", |runtime| {
        Ok(runtime
            .prepared_next
            .as_ref()
            .map(|source| source.request_id))
    })
    .expect("prepared id");
    crate::cancel_next_source_preparation(new_id).expect("cancel completed");
    let cleared = call_core_command("test-prepared-cleared", |runtime| {
        Ok(runtime.prepared_next.is_none())
    })
    .expect("prepared cleared");
    let final_generation = shared.current_decode_generation();
    crate::destroy().ok();
    assert_eq!(retained_id, Some(new_id as u64));
    assert!(cleared, "completed source was not retired");
    assert_eq!(final_generation, generation);
}

fn run_runtime_transition_settings_test(timing: SettingsChangeTiming) {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let (event_tx, event_rx) = std::sync::mpsc::channel::<PlayerEvent>();
    *TEST_EVENT_SINK.lock().unwrap() = Some(event_tx);
    crate::initialize(None).expect("initialize");
    crate::set_transition_settings(Some(crate::control::TransitionSettingsOptions {
        mode: Some("fade".to_string()),
        fade_secs: Some(3.0),
        match_tempo: None,
    }))
    .expect("settings");
    // Realistic lengths: the fade mode refuses to overlap tracks shorter than 30 s.
    let a = TestWav::new(40.0, 440.0, 120.0, 0.0, 0.0);
    let b = TestWav::new(40.0, 880.0, 120.0, 0.0, 0.0);

    // load A (seq 1) the way `loadFile` does.
    let mut load = crate::load_file_task_for_test(a.url(), 1);
    load.compute().expect("load A");
    let shared = crate::current_shared().expect("session");
    crate::stop_output_for_test();
    shared.paused.store(false, Ordering::Release);
    // Pull a little audio so the clock advances (emulating the audio callback).
    let mut buffer = vec![0.0f32; 2_048];
    let mut out = Vec::<f32>::new();
    let pull = |shared: &SharedAudio, out: &mut Vec<f32>, buffer: &mut Vec<f32>, secs: f64| {
        let target = out.len() + (secs * f64::from(shared.mix_format.sample_rate)) as usize * 2;
        let started = Instant::now();
        while out.len() < target && started.elapsed() < Duration::from_secs(20) {
            let frames = shared.pop_into(buffer);
            if frames == 0 {
                std::thread::sleep(Duration::from_millis(1));
            } else {
                out.extend_from_slice(&buffer[..frames * 2]);
            }
        }
    };
    pull(&shared, &mut out, &mut buffer, 1.0);

    // prepare B (seq 2) the way `prepareGaplessNext` does.
    let request_id = crate::begin_next_source_preparation().expect("begin") as u64;
    assert!(request_id > 0);
    let generation = shared.current_decode_generation();
    // Renderer reloads reapply the same settings while playback/preparation continues.
    crate::set_transition_settings(Some(crate::control::TransitionSettingsOptions {
        mode: Some("fade".to_string()),
        fade_secs: Some(3.0),
        match_tempo: None,
    }))
    .expect("reapply settings");
    assert!(
        shared.gapless_prepare_request_is_current(request_id),
        "unchanged settings cancelled the pending preparation"
    );
    let mut prepare = crate::prepare_next_source_task_for_test(b.url(), 2, request_id, -3.0);
    let prepared = prepare.compute().expect("prepare B");
    assert!(prepared, "prepareNextSource returned false");
    let diag = crate::get_transition_diagnostics().unwrap();
    eprintln!("diag = {diag:?}");

    let change_settings = || {
        crate::set_transition_settings(Some(crate::control::TransitionSettingsOptions {
            mode: Some("gapless".to_string()),
            fade_secs: Some(3.0),
            match_tempo: None,
        }))
        .expect("change settings");
    };
    let target_seq = if timing == SettingsChangeTiming::Prepared {
        change_settings();
        assert!(!shared.gapless_prepare_request_is_current(request_id));
        let replacement_id = crate::begin_next_source_preparation().expect("reprepare") as u64;
        let mut replacement =
            crate::prepare_next_source_task_for_test(b.url(), 3, replacement_id, -3.0);
        assert!(replacement.compute().expect("prepare with new settings"));
        3
    } else {
        2
    };

    // Drain to the end of both tracks, recording the boundary.
    let started = Instant::now();
    let mut switch_at = None;
    loop {
        let frames = shared.pop_into(&mut buffer);
        if frames > 0 {
            out.extend_from_slice(&buffer[..frames * 2]);
        } else if shared.is_drained_for_output() {
            break;
        } else {
            std::thread::sleep(Duration::from_millis(1));
        }
        if switch_at.is_none() && shared.current_track_seq() == target_seq {
            switch_at = Some(out.len());
            if timing == SettingsChangeTiming::Playing {
                change_settings();
            }
        }
        if started.elapsed() > Duration::from_secs(60) {
            break;
        }
    }
    let logs: Vec<String> = event_rx
        .try_iter()
        .filter_map(|event| event.message)
        .collect();
    for line in &logs {
        eprintln!("LOG {line}");
    }
    let output_rate = f64::from(shared.mix_format.sample_rate);
    let total_secs = out.len() as f64 / 2.0 / output_rate;
    let switch_secs = switch_at.map(|s| s as f64 / 2.0 / output_rate);
    let final_generation = shared.current_decode_generation();
    let final_track_gain = crate::call_core_command("check-track-gain", |runtime| {
        Ok(runtime.dsp_settings.normalization_gain_db)
    })
    .expect("track gain");
    let final_output_gain = shared.normalization_gain();
    eprintln!("total = {total_secs:.2}s switch = {switch_secs:?}");
    crate::destroy().ok();
    *TEST_EVENT_SINK.lock().unwrap() = None;
    assert!(
        (final_track_gain + 3.0).abs() < 1e-6,
        "next prepare/seek must use B's own gain"
    );
    assert!((final_output_gain - 10.0f32.powf(-3.0 / 20.0)).abs() < 1e-5);
    assert_eq!(
        final_generation, generation,
        "transition settings reset decoding"
    );
    assert!(
        logs.iter()
            .any(|l| l.contains("transition planned: mode=fade")),
        "no plan logged"
    );
    assert!(
        !logs
            .iter()
            .any(|l| l.contains("transition head analysis started: mode=fade")),
        "timed fades must not decode a silence-analysis window"
    );
    assert!(
        switch_at.is_some(),
        "prepared source never reached playback"
    );
    if timing != SettingsChangeTiming::Prepared {
        assert!(
            logs.iter()
                .any(|l| l.contains("transition finished; incoming track continues")),
            "the original fade did not finish"
        );
    }
    let expected_secs = if timing == SettingsChangeTiming::Prepared {
        80.0
    } else {
        77.0
    };
    assert!(
        (total_secs - expected_secs).abs() < 0.5,
        "expected {expected_secs}s of audio, got {total_secs}"
    );
}

/// Minimal HTTP/1.1 range server on a background thread (std only), serving files from a
/// directory. Mirrors what a CDN does for FLAC streaming: `Accept-Ranges: bytes` + 206.
pub(super) struct RangeServer {
    port: u16,
    stop: Arc<AtomicBool>,
    thread: Option<std::thread::JoinHandle<()>>,
}

impl RangeServer {
    pub(super) fn start(root: std::path::PathBuf) -> Self {
        Self::start_chunked(root, usize::MAX)
    }

    fn start_chunked(root: std::path::PathBuf, response_bytes: usize) -> Self {
        use std::io::{Read, Write};
        let listener = std::net::TcpListener::bind("127.0.0.1:0").expect("bind");
        listener.set_nonblocking(true).expect("nonblocking");
        let port = listener.local_addr().unwrap().port();
        let stop = Arc::new(AtomicBool::new(false));
        let stop_flag = stop.clone();
        let thread = std::thread::spawn(move || {
            while !stop_flag.load(Ordering::Acquire) {
                let (mut stream, _) = match listener.accept() {
                    Ok(pair) => pair,
                    Err(err) if err.kind() == std::io::ErrorKind::WouldBlock => {
                        std::thread::sleep(Duration::from_millis(5));
                        continue;
                    }
                    Err(_) => break,
                };
                let root = root.clone();
                std::thread::spawn(move || {
                    // macOS inherits O_NONBLOCK from the listener. Header reads
                    // must wait for bytes instead of treating WouldBlock as EOF.
                    stream.set_nonblocking(false).expect("blocking client");
                    let _ = stream.set_read_timeout(Some(Duration::from_secs(5)));
                    loop {
                        let mut buf = Vec::new();
                        let mut byte = [0u8; 1];
                        while !buf.ends_with(b"\r\n\r\n") {
                            match stream.read(&mut byte) {
                                Ok(1) => buf.push(byte[0]),
                                _ => return,
                            }
                        }
                        let request = String::from_utf8_lossy(&buf).to_string();
                        let mut lines = request.lines();
                        let first = lines.next().unwrap_or_default();
                        let mut parts = first.split_whitespace();
                        let method = parts.next().unwrap_or("GET");
                        let path = parts.next().unwrap_or("/");
                        let file = root.join(path.trim_start_matches('/'));
                        let Ok(data) = std::fs::read(&file) else {
                            let _ = stream
                                .write_all(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
                            return;
                        };
                        let size = data.len();
                        let mut range = None;
                        for line in lines {
                            if let Some(value) = line
                                .strip_prefix("Range: bytes=")
                                .or_else(|| line.strip_prefix("range: bytes="))
                            {
                                let mut ends = value.split('-');
                                let start = ends.next().unwrap_or("").parse::<usize>().ok();
                                let end = ends.next().unwrap_or("").parse::<usize>().ok();
                                range = Some((
                                    start.unwrap_or(0),
                                    end.unwrap_or(size - 1)
                                        .min(size - 1)
                                        .min(start.unwrap_or(0).saturating_add(response_bytes - 1)),
                                ));
                            }
                        }
                        let (status, start, end) = match range {
                            Some((s, e)) => ("206 Partial Content", s, e),
                            None => ("200 OK", 0, size - 1),
                        };
                        if start >= size || start > end {
                            let _ = stream.write_all(
                                b"HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\n\r\n",
                            );
                            return;
                        }
                        let body = &data[start..=end];
                        let mut header = format!(
                            "HTTP/1.1 {status}\r\nContent-Type: audio/flac\r\nAccept-Ranges: bytes\r\nConnection: close\r\nContent-Length: {}\r\n",
                            body.len()
                        );
                        if range.is_some() {
                            header.push_str(&format!(
                                "Content-Range: bytes {start}-{end}/{size}\r\n"
                            ));
                        }
                        header.push_str("\r\n");
                        if stream.write_all(header.as_bytes()).is_err() {
                            return;
                        }
                        if method != "HEAD" && stream.write_all(body).is_err() {
                            return;
                        }
                    }
                });
            }
        });
        Self {
            port,
            stop,
            thread: Some(thread),
        }
    }

    pub(super) fn url(&self, name: &str) -> String {
        format!("http://127.0.0.1:{}/{name}", self.port)
    }
}

impl Drop for RangeServer {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

#[test]
fn http_gapless_flac_skips_head_and_plays_to_end() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Gapless, 0.0);
    let root = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    // Force multiple Range responses even during B's head analysis and predecode.
    let server = RangeServer::start_chunked(root, 4093);
    let url = server.url("gapless-silence.flac");
    let mut rig = Rig::start(&url);
    let b_start = prepare_and_arm(&rig, &url, &url, 1);
    assert!((b_start - 1.0).abs() < 0.05, "b_start {b_start}");
    let (out, switch) = rig.drain(40.0);
    let (info, at_samples) = switch.expect("FLAC track switch");
    assert_eq!(info.seq, 2);
    assert!((info.start_position_secs - b_start).abs() < 1.0 / f64::from(SR));
    let switch_secs = at_samples as f64 / 2.0 / f64::from(SR);
    assert!((switch_secs - 14.5).abs() < 0.15, "switch at {switch_secs}");
    let total_secs = out.len() as f64 / 2.0 / f64::from(SR);
    assert!(
        (total_secs - 29.5).abs() < 0.15,
        "output ended at {total_secs}"
    );
    assert!(
        (rig.shared.position_secs() - 16.0).abs() < 0.15,
        "B clock ended at {}",
        rig.shared.position_secs()
    );
    let window = SR as usize / 10 * 2;
    for start in
        ((14.0 * f64::from(SR)) as usize * 2..(27.0 * f64::from(SR)) as usize * 2).step_by(window)
    {
        assert!(
            rms(&out[start..start + window]) > 0.01,
            "silent gap at {}",
            start as f64 / 2.0 / f64::from(SR)
        );
    }
    rig.stop();
}

#[test]
fn http_flac_reader_replacement_keeps_frames_and_timestamps() {
    let root = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let server = RangeServer::start_chunked(root, 4093);
    let url = server.url("gapless-silence.flac");
    let cancellation = PreparationCancellation::default();
    let config = PlayerConfig::default();
    let open = || {
        DecoderData::open(
            url.clone(),
            None,
            cancellation.reader_interrupt(),
            config.packet_cache_options_for_url(&url),
            &config.stream_options(),
        )
        .unwrap()
    };
    let mut decoder = open();
    decoder.predecode_chunks(6.0).unwrap();
    let mut tail = open();
    tail.prepare_seamless_seek(4.0).unwrap();
    tail.predecode_chunks(12.0).unwrap();
    drop(tail);
    // Replacing the analysed reader used to cancel the newly opened reader here,
    // truncating a FLAC packet and producing AVERROR_INVALIDDATA after the hand-off.
    decoder = open();
    decoder.set_discard_before_secs(Some(1.0));
    let mut frames = 0;
    while let Some(chunk) = decoder.decode_next_chunk().expect("decode B through EOF") {
        let expected_pts = 1.0 + frames as f64 / f64::from(SR);
        let pts = chunk.pts_secs.expect("B timestamp");
        // Frame PTS is rounded to microseconds; trimming rounds up to a whole sample.
        assert!(
            (pts - expected_pts).abs() < 1.0 / f64::from(SR) + 1.0e-6,
            "B timestamp {pts} expected {expected_pts} after {frames} frames"
        );
        frames += chunk.frames;
    }
    assert!(
        frames.abs_diff(15 * SR as usize) <= 1,
        "decoded {frames} frames"
    );
    assert!(!cancellation.is_cancelled());
}

#[test]
fn ordinary_preparation_preserves_every_sample_including_authored_silence() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::None, 0.0);
    let wav = TestWav::new(6.0, 660.0, 120.0, 1.0, 1.0);
    let config = PlayerConfig::default();
    let cancellation = PreparationCancellation::default();
    let audio = prepare_transition_audio(
        SR,
        PreparedTransitionInputs {
            next_url: &wav.url(),
            next_audio_stream_ordinal: None,
            // Ordinary playback must never open or analyse the outgoing track.
            current_url: Some("/nonexistent/outgoing.wav"),
            current_audio_stream_ordinal: None,
            current_duration_secs: Some(6.0),
            config: &config,
            interrupt: &cancellation,
        },
    )
    .unwrap();
    assert!(audio.plan.is_none());
    let mut actual = audio.predecoded;
    let mut decoder = audio.decoder;
    while let Some(chunk) = decoder.decode_next_chunk().unwrap() {
        actual.push(chunk);
    }
    let mut reference = open(&wav.url());
    let mut expected = Vec::new();
    while let Some(chunk) = reference.decode_next_chunk().unwrap() {
        expected.push(chunk);
    }
    assert_eq!(actual, expected);
    assert_eq!(
        actual.iter().map(|chunk| chunk.frames).sum::<usize>(),
        6 * SR as usize
    );
    assert!(!cancellation.is_cancelled());
}

#[test]
fn failed_tail_analysis_reopens_b_at_zero() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    set_mode(TransitionMode::Gapless, 0.0);
    let b = TestWav::new(8.0, 660.0, 120.0, 1.0, 0.0);
    let config = PlayerConfig::default();
    let interrupt = PreparationCancellation::default();
    let audio = prepare_transition_audio(
        SR,
        PreparedTransitionInputs {
            next_url: &b.url(),
            next_audio_stream_ordinal: None,
            current_url: Some("/nonexistent/echo-transition-outgoing.wav"),
            current_audio_stream_ordinal: None,
            current_duration_secs: None,
            config: &config,
            interrupt: &interrupt,
        },
    )
    .expect("fallback prepare");
    assert!(audio.plan.is_none());
    assert_eq!(audio.predecoded[0].pts_secs, Some(0.0));
    let mut frames: usize = audio.predecoded.iter().map(|chunk| chunk.frames).sum();
    let mut decoder = audio.decoder;
    while let Some(chunk) = decoder.decode_next_chunk().expect("fallback decode") {
        frames += chunk.frames;
    }
    assert_eq!(
        frames,
        8 * SR as usize,
        "fallback must retain the entire B track"
    );
}

#[test]
fn analysis_reader_teardown_does_not_cancel_playback_or_the_request() {
    let wav = TestWav::new(8.0, 660.0, 120.0, 1.0, 0.0);
    let cancellation = PreparationCancellation::default();
    let analysis_interrupt = cancellation.reader_interrupt();
    let playback_interrupt = cancellation.reader_interrupt();
    let mut analysis = DecoderData::open(
        wav.url(),
        None,
        analysis_interrupt.clone(),
        ffmpeg_audio::PacketCacheOptions::default(),
        &crate::stream::StreamOptions::default(),
    )
    .expect("analysis reader");
    analysis.prepare_seamless_seek(2.0).expect("analysis seek");
    drop(analysis);
    assert!(
        analysis_interrupt.load(Ordering::Acquire),
        "reader shutdown sets its own flag"
    );
    assert!(
        !playback_interrupt.load(Ordering::Acquire),
        "sibling must remain readable"
    );
    assert!(!cancellation.is_cancelled());
    cancellation.cancel();
    assert!(playback_interrupt.load(Ordering::Acquire));
    assert!(
        cancellation.reader_interrupt().load(Ordering::Acquire),
        "readers registered after cancellation must also be cancelled"
    );
}

/// Two FLAC files served over HTTP (like the CDN in production). Reproduces the failure
/// seen in the field: preparing the next track analysed both streams via seeks into a
/// partially cached network FLAC and returned `nativeSeq: null`, so no transition ran.
#[test]
#[ignore = "manual test requiring /tmp/track_a.flac and /tmp/track_b.flac"]
fn http_flac_prepare_survives_network_seek_errors_and_blends() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let root = std::env::temp_dir();
    let a_path = root.join("track_a.flac");
    let b_path = root.join("track_b.flac");
    if !a_path.exists() || !b_path.exists() {
        eprintln!("skipping: /tmp/track_a.flac + track_b.flac not present (generate with ffmpeg)");
        return;
    }
    let server = RangeServer::start(root);
    let (event_tx, event_rx) = std::sync::mpsc::channel::<PlayerEvent>();
    *TEST_EVENT_SINK.lock().unwrap() = Some(event_tx);
    crate::initialize(None).expect("initialize");
    crate::set_transition_settings(Some(crate::control::TransitionSettingsOptions {
        mode: Some("automix-pro".to_string()),
        fade_secs: Some(5.0),
        match_tempo: None,
    }))
    .expect("settings");

    let mut load = crate::load_file_task_for_test(server.url("track_a.flac"), 1);
    load.compute().expect("load A");
    let shared = crate::current_shared().expect("session");
    shared.paused.store(false, Ordering::Release);
    let mut buffer = vec![0.0f32; 4_096];
    let mut out = Vec::<f32>::new();
    // Play ~2 s, then prepare B like the renderer does 75 s before the end.
    let started = Instant::now();
    while out.len() < 2 * 2 * SR as usize && started.elapsed() < Duration::from_secs(20) {
        let frames = shared.pop_into(&mut buffer);
        if frames == 0 {
            std::thread::sleep(Duration::from_millis(1));
        } else {
            out.extend_from_slice(&buffer[..frames * 2]);
        }
    }
    let request_id = crate::begin_next_source_preparation().expect("begin") as u64;
    let mut prepare =
        crate::prepare_next_source_task_for_test(server.url("track_b.flac"), 2, request_id, -3.0);
    let prepare_started = Instant::now();
    let prepared = prepare.compute();
    eprintln!(
        "prepare took {:?} → {:?}",
        prepare_started.elapsed(),
        prepared.as_ref().map(|_| ())
    );
    let logs: Vec<String> = event_rx.try_iter().filter_map(|e| e.message).collect();
    for line in &logs {
        eprintln!("LOG {line}");
    }
    crate::destroy().ok();
    *TEST_EVENT_SINK.lock().unwrap() = None;
    assert!(
        prepared.expect("prepare must not error"),
        "prepare returned false"
    );
    assert!(
        logs.iter()
            .any(|l| l.contains("transition planned: mode=automix-pro")),
        "no plan logged"
    );
    assert!(
        logs.iter()
            .any(|l| l.contains("gapless prepared next source") && l.contains("transition=true")),
        "prepared source not armed"
    );
}

#[test]
#[ignore = "manual seek probe requiring /tmp/track_a.flac"]
fn probe_http_flac_seek_behaviour() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let root = std::env::temp_dir();
    if !root.join("track_a.flac").exists() {
        return;
    }
    let server = RangeServer::start(root);
    let config = PlayerConfig::default();
    let interrupt = Arc::new(AtomicBool::new(false));
    let url = server.url("track_a.flac");
    let mut decoder = DecoderData::open(
        url.clone(),
        None,
        interrupt.clone(),
        config.packet_cache_options_for_url(&url),
        &config.stream_options(),
    )
    .expect("open http flac");
    eprintln!("duration = {}", decoder.duration_secs());
    for target in [1.0, 60.0, 110.0, 150.0, 190.0] {
        let started = Instant::now();
        let r = decoder.prepare_seamless_seek(target);
        eprintln!(
            "seek {target}: {:?} in {:?}",
            r.as_ref().map(|_| ()),
            started.elapsed()
        );
        if r.is_ok() {
            match decoder.decode_next_chunk() {
                Ok(Some(c)) => eprintln!("   first chunk pts {:?} frames {}", c.pts_secs, c.frames),
                other => eprintln!("   decode: {:?}", other.map(|c| c.map(|c| c.frames))),
            }
        }
    }
    // Local file for comparison.
    let local = std::env::temp_dir()
        .join("track_a.flac")
        .to_string_lossy()
        .into_owned();
    let mut local_decoder = DecoderData::open(
        local.clone(),
        None,
        Arc::new(AtomicBool::new(false)),
        config.packet_cache_options_for_url(&local),
        &config.stream_options(),
    )
    .expect("open local");
    let r = local_decoder.prepare_seamless_seek(110.0);
    eprintln!("LOCAL seek 110: {:?}", r.as_ref().map(|_| ()));
}

#[test]
fn multi_source_transport_restarts_every_lane_and_retires_transitions() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let a = TestWav::new(3., 440., 120., 0., 0.);
    let b = TestWav::new(1., 220., 120., 0., 0.);
    let c = TestWav::new(5., 330., 120., 0., 0.);
    assert!(load_lanes(vec![a.url()], 1).is_err());
    load_file(a.url(), Some(1.)).execute().unwrap();
    stop_output_for_test();
    let epoch = begin_next_source_preparation().unwrap();
    assert!(epoch > 0.);
    load_lanes(vec![a.url(), b.url(), c.url()], 2)
        .unwrap()
        .execute()
        .unwrap();
    stop_output_for_test();
    let main = current_shared().unwrap();
    assert_eq!(get_state().unwrap().duration, 3.);
    assert_eq!(begin_next_source_preparation().unwrap(), 0.);
    assert!(
        !prepare_next_source(c.url(), None, Some(3.), epoch, None)
            .execute()
            .unwrap()
    );
    assert!(set_airplay_tap(1, true).is_err());
    assert!(lane_state(1).unwrap().paused);
    set_lane_volume(1, 125.).unwrap();
    let prior = main.auxiliaries()[0].shared.current_decode_generation();
    set_speed(1.25).execute().unwrap();
    for lane in main.auxiliaries().iter() {
        assert!(lane.shared.current_decode_generation() > prior);
        assert_eq!(lane.shared.dsp_settings().speed, 1.25);
    }
    seek(1.5).execute().unwrap();
    assert!(lane_state(0).unwrap().paused);
    let deadline = Instant::now() + Duration::from_secs(3);
    while !lane_state(1).unwrap().ended && Instant::now() < deadline {
        thread::sleep(Duration::from_millis(2));
    }
    assert!(lane_state(1).unwrap().ended);
    assert!(!lane_state(2).unwrap().ended);
    replace_lane(1, c.url(), 2).execute().unwrap();
    assert_eq!(lane_state(1).unwrap().duration, 5.);
    assert_eq!(lane_volume(1), Some(125.));
    assert!(Arc::ptr_eq(&main, &current_shared().unwrap()));
    set_loop_file(true).unwrap();
    let generation = main.current_decode_generation();
    assert!(restart_loop_if_enabled(main.clone()));
    let deadline = Instant::now() + Duration::from_secs(3);
    while main.paused.load(Ordering::Acquire) && Instant::now() < deadline {
        thread::sleep(Duration::from_millis(2));
    }
    assert!(!main.paused.load(Ordering::Acquire));
    assert!(main.current_decode_generation() > generation);
    assert!(main.position_secs() < 0.01);
    for slot in 0..3 {
        assert!(!lane_state(slot).unwrap().ended);
    }
    set_loop_file(false).unwrap();
    load_file(c.url(), Some(4.)).execute().unwrap();
    stop_output_for_test();
    assert!(lane_state(0).is_none());
    assert!(begin_next_source_preparation().unwrap() > 0.);
    destroy().unwrap();
}

#[test]
#[ignore = "set ECHO_LANE_TEST_DSP to the ABI2 DspTestProvider library"]
fn multi_source_provider_instances_are_transactional_and_process_independently() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    let path = std::env::var("ECHO_LANE_TEST_DSP").unwrap();
    let library = unsafe { libloading::Library::new(&path) }.unwrap();
    let metric =
        unsafe { library.get::<extern "C" fn(i32) -> i32>(b"echo_test_instance_count\0") }.unwrap();
    let effect = |gain: f64, limit: bool| {
        let preset = serde_json::json!({"presetId":"gain","limitToTwo":limit,"controls":{"gain":{"value":gain}}});
        set_audio_effect(
            serde_json::json!({"providerPath":path,"providerPresetJson":preset.to_string()}),
        )
        .execute()
    };
    let wav = TestWav::new(10., 440., 120., 0., 0.);
    initialize(None).unwrap();
    effect(1., true).unwrap();
    let error = load_lanes(vec![wav.url(); 3], 1)
        .unwrap()
        .execute()
        .unwrap_err();
    assert!(error.reason.contains("lane 2 DSP"), "{error}");
    assert!(current_shared().is_none());
    assert_eq!(metric(0), 0);
    effect(1., false).unwrap();
    let initial = metric(1);
    load_lanes(vec![wav.url(); 3], 2)
        .unwrap()
        .execute()
        .unwrap();
    stop_output_for_test();
    let main = current_shared().unwrap();
    let deadline = Instant::now() + Duration::from_secs(3);
    while metric(1) < initial + 3 && Instant::now() < deadline {
        thread::sleep(Duration::from_millis(2));
    }
    assert_eq!(metric(0), 3);
    assert_eq!(metric(1), initial + 3);
    assert!(effect(2., true).is_err());
    let configured = metric(2);
    effect(1.5, false).unwrap();
    set_audio_graph_parameter(audio_graph::AudioGraphParameterPatch {
        kind: "normalization".into(),
        name: "gain".into(),
        value: -6.,
    })
    .execute()
    .unwrap();
    for slot in 0..3 {
        let group = main.auxiliaries();
        let lane = if slot == 0 {
            &main
        } else {
            &group[slot - 1].shared
        };
        assert!((lane.normalization_gain() - 0.5011872).abs() < 1e-5);
    }
    let deadline = Instant::now() + Duration::from_secs(3);
    let mut out = [0.; 4096];
    while metric(2) < configured + 3 && Instant::now() < deadline {
        main.mix_lanes(&mut out, main.lanes.get().unwrap());
        thread::sleep(Duration::from_millis(2));
    }
    assert!(metric(2) >= configured + 3);
    assert_eq!(metric(0), 3);
    drop(main);
    destroy().unwrap();
    let deadline = Instant::now() + Duration::from_secs(3);
    while metric(0) > 0 && Instant::now() < deadline {
        thread::sleep(Duration::from_millis(2));
    }
    assert_eq!(metric(0), 0);
}

#[test]
fn attached_triplet_prepares_another_triplet_and_releases_without_reloading() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    set_mode(TransitionMode::None, 0.);
    let a = TestWav::new(5., 440., 120., 0., 0.);
    let b = TestWav::new(5., 220., 120., 0., 0.);
    let c = TestWav::new(5., 330., 120., 0., 0.);
    let d = TestWav::new(5., 660., 120., 0., 0.);
    load_file(a.url(), Some(51.)).execute().unwrap();
    stop_output_for_test();
    let main = current_shared().unwrap();
    let generation = main.current_decode_generation();
    let pair = || vec![b.url().into(), c.url().into()];
    assert!(attach_lanes(pair(), 51, 0.4).execute().unwrap());
    let epoch = begin_next_source_preparation().unwrap();
    assert!(epoch > 0.);
    assert!(
        !prepare_next_source(d.url(), None, Some(52.), epoch, None)
            .execute()
            .unwrap()
    );
    let epoch = begin_next_source_preparation().unwrap();
    assert!(
        prepare_next_with_stems(d.url(), None, Some(52.), epoch, None, pair())
            .execute()
            .unwrap()
    );
    assert_eq!(main.auxiliaries().len(), 2);
    assert_eq!(main.current_track_seq(), 51);
    clear_prepared_next_source().unwrap();
    assert!(!detach_lanes(52).unwrap());
    assert!(detach_lanes(51).unwrap());
    assert!(main.lanes.get().is_none());
    assert!(attach_lanes(pair(), 51, -0.4).execute().unwrap());
    assert_eq!(main.auxiliaries().len(), 2);
    assert_eq!(main.current_decode_generation(), generation);
    assert!(Arc::ptr_eq(&main, &current_shared().unwrap()));
    destroy().unwrap();
}

#[test]
fn fade_promotes_the_incoming_stems_with_the_audible_track() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    set_mode(TransitionMode::Fade, 3.);
    let songs =
        [440., 550., 660., 770., 880., 990.].map(|tone| TestWav::new(40., tone, 120., 0., 0.));
    let pair = |index: usize| vec![songs[index + 1].url().into(), songs[index + 2].url().into()];
    load_file(songs[0].url(), Some(1.)).execute().unwrap();
    stop_output_for_test();
    let main = current_shared().unwrap();
    let generation = main.current_decode_generation();
    assert!(attach_lanes(pair(0), 1, -1.).execute().unwrap());
    let request = begin_next_source_preparation().unwrap();
    assert!(
        prepare_next_with_stems(songs[3].url(), None, Some(2.), request, Some(-3.), pair(3))
            .execute()
            .unwrap()
    );
    main.paused.store(false, Ordering::Release);
    let mut pcm = [0.; 2048];
    let mut scratch = Vec::new();
    let mut overlap = false;
    let deadline = Instant::now() + Duration::from_secs(15);
    while Instant::now() < deadline {
        if let Some(incoming) = main.transition_auxiliaries() {
            assert_eq!(incoming.len(), 2);
            overlap = true;
        }
        // The signal worker first retires the envelope, then swaps the groups
        // under the output guard. Observe completion of both steps.
        if main.current_track_seq() == 2
            && !main.lane_transition_active()
            && main.transition_auxiliaries().is_none()
        {
            break;
        }
        if main.buffered_output_samples() >= pcm.len() {
            output::cpal_shared::fill_output_reusing(&mut pcm, 2, &main, &mut scratch);
        } else {
            thread::sleep(Duration::from_millis(1));
        }
    }
    let urls = main.lanes.get().unwrap().sources();
    let seq = main.current_track_seq();
    let active = main.lane_transition_active();
    let final_generation = main.current_decode_generation();
    destroy().unwrap();
    assert!(overlap);
    assert_eq!(seq, 2);
    assert!(!active);
    assert_eq!(final_generation, generation);
    assert!(
        urls == pair(3),
        "outgoing group retained: {}, count: {}",
        urls == pair(0),
        urls.len()
    );
}

#[test]
fn http_flac_cached_seek_keeps_input_intact_and_decodes_through_eof() {
    let root = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let server = RangeServer::start_chunked(root, 4093);
    let url = server.url("gapless-silence.flac");
    let config = PlayerConfig::default();
    let mut decoder = DecoderData::open(
        url.clone(),
        None,
        Arc::new(AtomicBool::new(false)),
        config.packet_cache_options_for_url(&url),
        &config.stream_options(),
    )
    .unwrap();
    decoder.predecode_chunks(6.0).unwrap();
    let input_interrupt = decoder.interrupt_handle();

    // 模拟定位命令发布前唤醒消费者；不能取消正在填充缓存的 HTTP 输入。
    decoder.decoder_interrupt().request_seek();
    // 解码器可以先交付已缓存的帧，下一次取包时才观察到定位唤醒。
    let mut interrupted = false;
    for _ in 0..64 {
        if decoder.decode_next_chunk().is_err() {
            interrupted = true;
            break;
        }
    }
    assert!(interrupted, "定位唤醒必须到达解码消费者");
    assert!(!input_interrupt.load(Ordering::Acquire));
    decoder.prepare_seamless_seek(2.0).unwrap();
    decoder.predecode_chunks(2.0).unwrap();
    decoder.decoder_interrupt().request_seek();
    decoder.prepare_seamless_seek(1.0).unwrap();
    decoder.set_discard_before_secs(Some(1.0));
    assert!(!input_interrupt.load(Ordering::Acquire));

    let mut frames = 0usize;
    while let Some(chunk) = decoder
        .decode_next_chunk()
        .expect("缓存定位后持续解码至结尾")
    {
        let expected_pts = 1.0 + frames as f64 / f64::from(SR);
        assert!(
            (chunk.pts_secs.unwrap() - expected_pts).abs() < 1.0 / f64::from(SR) + 1.0e-6,
            "缓存定位后的时间戳必须连续"
        );
        frames += chunk.frames;
    }
    assert!(
        frames.abs_diff(15 * SR as usize) <= 1,
        "decoded {frames} frames"
    );
}

#[test]
fn http_flac_backup_resumes_through_eof_after_startup_timeout() {
    // 首选地址只接收连接而不返回响应，预算耗尽后打开独立备用输入。
    let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let bad_url = format!("http://{}/silent.flac", listener.local_addr().unwrap());
    let (stop, wait) = std::sync::mpsc::channel();
    let silent_server = std::thread::spawn(move || {
        let (_socket, _) = listener.accept().unwrap();
        let _ = wait.recv_timeout(Duration::from_secs(3));
    });
    let config = PlayerConfig::default();
    let started = Instant::now();
    let failed = DecoderData::open(
        bad_url.clone(),
        None,
        Arc::new(AtomicBool::new(false)),
        config.packet_cache_options_for_url(&bad_url),
        &crate::stream::StreamOptions {
            network_timeout: Duration::from_millis(100),
            ..crate::stream::StreamOptions::default()
        },
    );
    let _ = stop.send(());
    silent_server.join().unwrap();
    assert!(failed.is_err());
    assert!(started.elapsed() < Duration::from_secs(2));

    let root = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let server = RangeServer::start_chunked(root, 4093);
    let url = server.url("gapless-silence.flac");
    let mut decoder = DecoderData::open(
        url.clone(),
        None,
        Arc::new(AtomicBool::new(false)),
        config.packet_cache_options_for_url(&url),
        &config.stream_options(),
    )
    .unwrap();
    // 与备用源的 startPosition 路径一致：先定位，再产出可播放的 PCM。
    decoder.prepare_seamless_seek(1.0).unwrap();
    decoder.set_discard_before_secs(Some(1.0));
    let mut frames = 0usize;
    while let Some(chunk) = decoder.decode_next_chunk().expect("备用源断点续播至结尾") {
        frames += chunk.frames;
    }
    assert!(
        frames.abs_diff(15 * SR as usize) <= 1,
        "decoded {frames} frames"
    );
    assert!(!decoder.startup_budget_active_for_test());
}

#[test]
fn plain_gapless_activation_rebinds_seek_and_stop_to_the_incoming_reader() {
    let _guard = TEST_SERIAL.lock().unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let wav = TestWav::new(3.0, 440.0, 120.0, 0.0, 0.0);
    let old_decoder = open(&wav.url());
    let old_io = old_decoder.interrupt_handle();
    let next_decoder = open(&wav.url());
    let next_io = next_decoder.interrupt_handle();
    let retired = open(&wav.url());
    let retired_io = retired.interrupt_handle();
    let shared = Arc::new(SharedAudio::new(
        MixFormat::stereo_f32(SR),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    shared.set_track_seq(1);
    shared.bind_interrupt(old_decoder.decoder_interrupt());
    shared.bind_secondary_interrupt(Some(retired.decoder_interrupt()));
    let for_core = shared.clone();
    let url = wav.url();
    call_core_command("test-plain-gapless-binding", move |runtime| {
        runtime.session = Some(PlaybackSession {
            gapless_format: for_core.mix_format,
            shared: for_core,
            output_thread: None,
            filter_thread: None,
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        runtime.prepared_next = Some(PreparedNextSource {
            duration: next_decoder.duration_secs(),
            preferred_output_sample_format: next_decoder.source_sample_format(),
            decoder: next_decoder,
            predecoded: Vec::new(),
            url,
            audio_stream_ordinal: None,
            seq: 2,
            normalization_gain_db: 0.0,
            transition: None,
            current_normalization_gain_db: 0.0,
            request_id: 1,
            lane_aux: None,
        });
        Ok(())
    })
    .unwrap();
    let GaplessDecodeResult::Activated(Some(mut activation)) =
        activate_gapless_next_decoder(shared.clone(), shared.current_decode_generation())
    else {
        panic!("无过渡计划也必须接管下一首");
    };
    shared.request_decode_interrupt();
    assert!(!old_io.load(Ordering::Acquire));
    assert!(!next_io.load(Ordering::Acquire));
    assert!(activation.decoder.decode_next_chunk().is_err());
    activation.decoder.prepare_seamless_seek(0.0).unwrap();
    assert!(activation.decoder.decode_next_chunk().unwrap().is_some());
    shared.request_stop();
    assert!(next_io.load(Ordering::Acquire));
    assert!(!old_io.load(Ordering::Acquire));
    assert!(!retired_io.load(Ordering::Acquire));
    destroy().unwrap();
}

mod shared_mkv_tests;
