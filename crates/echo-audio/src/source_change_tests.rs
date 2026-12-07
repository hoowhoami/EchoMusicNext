//! Deterministic transport races; no physical audio device is required.
use super::*;

fn install_pending_output_for_play_test(starts: bool) -> Arc<SharedAudio> {
    let shared = Arc::new(SharedAudio::new(
        MixFormat::stereo_f32(48_000),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    shared.paused.store(true, Ordering::Release);
    let worker_shared = shared.clone();
    let worker = thread::spawn(move || {
        thread::sleep(Duration::from_millis(150));
        if starts {
            // The Play acknowledgement must not precede actual output startup.
            assert!(worker_shared.paused.load(Ordering::Acquire));
            worker_shared.mark_output_started();
            thread::sleep(Duration::from_millis(100));
        }
    });
    let session_shared = shared.clone();
    call_core_command("test-pending-output", move |runtime| {
        // Any unintended replacement would fail validation; this test must never
        // touch the host's real output or resolve a changing default route.
        runtime.config.audio_device = "missing-pending-start-test-device".to_string();
        runtime.current_url = Some("pending-output-source".to_string());
        runtime.session = Some(PlaybackSession {
            gapless_format: session_shared.mix_format,
            shared: session_shared.clone(),
            output_thread: Some(output::AudioOutputHandle::for_test(worker)),
            filter_thread: None,
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        set_current_shared(Some(session_shared));
        Ok(())
    })
    .unwrap();
    shared
}

#[test]
fn play_waits_for_pending_output_instead_of_reopening() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = install_pending_output_for_play_test(true);
    play().execute().unwrap();
    assert!(shared.output_has_started());
    assert!(!shared.paused.load(Ordering::Acquire));
    assert!(get_state().unwrap().playing);
    destroy().unwrap();
}

#[test]
fn pending_output_exit_does_not_trigger_an_unrequested_reopen() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = install_pending_output_for_play_test(false);
    let error = play().execute().unwrap_err();
    assert!(error.output && !error.cancelled);
    assert!(error.reason.contains("exited before startup"));
    assert!(shared.paused.load(Ordering::Acquire));
    assert!(!get_state().unwrap().playing);
    destroy().unwrap();
}

#[test]
fn pause_cancels_play_waiting_for_the_initial_output() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = install_pending_output_for_play_test(false);
    let pending_play = play();
    let pause = thread::spawn(|| {
        thread::sleep(Duration::from_millis(40));
        pause_task()
    });
    let error = pending_play.execute().unwrap_err();
    assert!(error.cancelled);
    pause.join().unwrap().execute().unwrap();
    assert!(shared.paused.load(Ordering::Acquire));
    assert!(!get_state().unwrap().playing);
    destroy().unwrap();
}

#[test]
fn submitted_pause_retires_an_older_queued_play_before_output_open() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let old_play = play();
    let pause = pause_task();
    // There is no source: an uncancelled old Play would fail rather than become
    // a no-op. The pause intent must apply before the transport worker executes it.
    old_play.execute().unwrap();
    pause.execute().unwrap();
    assert!(!get_state().unwrap().playing);
    destroy().unwrap();
}

#[test]
fn source_switch_eof_during_preflight_is_deferred_but_live_disconnect_and_full_queue_are_errors() {
    for eof in [false, true] {
        let shared = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            8.0,
            &DspSettings::default(),
        ));
        shared.set_track_seq(7);
        let generation = shared.current_decode_generation();
        let (commands, receive) = sync_channel(1);
        let worker_shared = shared.clone();
        let worker = thread::spawn(move || {
            let command = receive.recv().unwrap();
            if eof {
                worker_shared.mark_decoded_eof();
            }
            drop(command);
        });
        let error = prepare_source_switch_worker(
            &shared,
            &commands,
            generation,
            7,
            Arc::new(AtomicBool::new(false)),
        )
        .unwrap_err();
        worker.join().unwrap();
        assert_eq!(
            error,
            if eof {
                SOURCE_SWITCH_TRACK_ENDED
            } else {
                "source switch preparation unavailable: decoder disconnected"
            }
        );
    }

    let shared = SharedAudio::new(
        MixFormat::stereo_f32(48_000),
        0.2,
        8.0,
        &DspSettings::default(),
    );
    shared.set_track_seq(7);
    let generation = shared.current_decode_generation();
    let (commands, receive) = sync_channel(1);
    commands.send(decoder::DecodeCommand::Stop).unwrap();
    assert_eq!(
        prepare_source_switch_worker(
            &shared,
            &commands,
            generation,
            7,
            Arc::new(AtomicBool::new(false))
        )
        .unwrap_err(),
        "source switch preparation unavailable: command queue full"
    );
    drop(receive);
    assert_eq!(
        prepare_source_switch_worker(
            &shared,
            &commands,
            generation,
            7,
            Arc::new(AtomicBool::new(false))
        )
        .unwrap_err(),
        "source switch preparation unavailable: decoder disconnected"
    );
    shared.mark_decoded_eof();
    assert_eq!(
        prepare_source_switch_worker(
            &shared,
            &commands,
            generation,
            7,
            Arc::new(AtomicBool::new(false))
        )
        .unwrap_err(),
        SOURCE_SWITCH_TRACK_ENDED
    );
    assert!(!source_switch_track_ended(&shared, generation, 8));
    assert!(!source_switch_track_ended(&shared, generation + 1, 7));
    shared.mark_decode_failed();
    assert!(!source_switch_track_ended(&shared, generation, 7));
}

#[test]
fn source_change_retains_output_session_but_drains_and_invalidates_old_audio() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = Arc::new(SharedAudio::new(
        shared::MixFormat::stereo_f32(44_100),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    shared.paused.store(false, Ordering::Release);
    shared.set_track_seq(1);
    shared.set_position_secs(90.0);
    let old_generation = shared.current_decode_generation();
    assert!(shared.push_samples(&[0.5; 256]));
    let session_shared = shared.clone();
    let pending_interrupt = Arc::new(AtomicBool::new(false));
    let interrupt = pending_interrupt.clone();
    let old_request = next_source_open_request_seq();
    call_core_command("test-source-change-session", move |runtime| {
        runtime.session = Some(PlaybackSession {
            gapless_format: session_shared.mix_format,
            shared: session_shared.clone(),
            output_thread: None,
            filter_thread: None,
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        set_current_shared(Some(session_shared));
        runtime.current_url = Some("old-source".to_string());
        runtime.state.playing = true;
        runtime.state.paused = false;
        runtime.begin_source_open(old_request, interrupt);
        Ok(())
    })
    .unwrap();
    let mut old_play = PlayTask {
        output_request_seq: OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire),
        source_request_seq: old_request,
    };
    let mut old_load = load_file_task_for_test("must-not-be-opened".to_string(), 2);

    for _ in 0..12 {
        begin_source_change().unwrap();
    }
    old_play.compute().unwrap();
    old_load.compute().unwrap();

    assert!(Arc::ptr_eq(&shared, &current_shared().unwrap()));
    assert!(pending_interrupt.load(Ordering::Acquire));
    assert!(shared.paused.load(Ordering::Acquire));
    assert!(shared.current_decode_generation() > old_generation);
    assert!(
        !shared.push_output_samples_with_source_frames_for_decode_generation(
            &[0.5; 256],
            128,
            old_generation
        )
    );
    let mut output = [1.0; 256];
    assert_eq!(shared.pop_into(&mut output), 0);
    assert_eq!(output, [0.0; 256]);
    assert_eq!(shared.position_secs(), 0.0);
    assert!(!get_state().unwrap().playing);
    let mut current_play = PlayTask {
        output_request_seq: OUTPUT_START_INTERRUPT_SEQ.load(Ordering::Acquire),
        source_request_seq: LATEST_SOURCE_OPEN_REQUEST_SEQ.load(Ordering::Acquire),
    };
    assert!(
        current_play
            .compute()
            .unwrap_err()
            .reason
            .contains("no audio source loaded")
    );
    destroy().unwrap();
}

#[test]
fn latest_load_produces_new_audio_and_an_advancing_clock_after_rapid_skips() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = Arc::new(SharedAudio::new(
        shared::MixFormat::stereo_f32(44_100),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    assert!(shared.push_samples(&[0.5; 512]));
    let session_shared = shared.clone();
    call_core_command("test-latest-load-session", move |runtime| {
        runtime.session = Some(PlaybackSession {
            gapless_format: session_shared.mix_format,
            shared: session_shared.clone(),
            output_thread: None,
            filter_thread: Some(filter::spawn_filter_thread(session_shared.clone())),
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        set_current_shared(Some(session_shared));
        runtime.current_url = Some("old-source".to_string());
        Ok(())
    })
    .unwrap();

    // The replacement is a negative constant; any positive PCM is stale old audio.
    let samples = 44_100u32 * 2;
    let mut wav = Vec::new();
    wav.extend_from_slice(b"RIFF");
    wav.extend_from_slice(&(36 + samples * 2).to_le_bytes());
    wav.extend_from_slice(b"WAVEfmt ");
    wav.extend_from_slice(&16u32.to_le_bytes());
    wav.extend_from_slice(&1u16.to_le_bytes());
    wav.extend_from_slice(&2u16.to_le_bytes());
    wav.extend_from_slice(&44_100u32.to_le_bytes());
    wav.extend_from_slice(&(44_100u32 * 4).to_le_bytes());
    wav.extend_from_slice(&4u16.to_le_bytes());
    wav.extend_from_slice(&16u16.to_le_bytes());
    wav.extend_from_slice(b"data");
    wav.extend_from_slice(&(samples * 2).to_le_bytes());
    for _ in 0..samples {
        wav.extend_from_slice(&(-8192i16).to_le_bytes());
    }
    let path = std::env::temp_dir().join(format!("echo-latest-source-{}.wav", std::process::id()));
    std::fs::write(&path, wav).unwrap();

    let mut stale = Vec::new();
    for seq in 1..12 {
        begin_source_change().unwrap();
        stale.push(load_file_task_for_test(
            "must-not-be-opened".to_string(),
            seq,
        ));
    }
    begin_source_change().unwrap();
    let mut latest = load_file_task_for_test(path.to_string_lossy().into_owned(), 12);
    latest.compute().expect("latest source loads");
    for mut task in stale.into_iter().rev() {
        task.compute().unwrap();
    }
    assert_eq!(shared.current_track_seq(), 12);
    shared.paused.store(false, Ordering::Release);
    let mut output = [0.0; 512];
    let deadline = std::time::Instant::now() + Duration::from_secs(5);
    let frames = loop {
        let frames = shared.pop_into(&mut output);
        if frames > 0 {
            break frames;
        }
        assert!(
            std::time::Instant::now() < deadline,
            "new decoder must feed retained output"
        );
        thread::sleep(Duration::from_millis(1));
    };
    assert!(output[..frames * 2].iter().any(|sample| *sample < -0.1));
    assert!(output[..frames * 2].iter().all(|sample| *sample <= 0.001));
    assert!(shared.position_secs() > 0.0);
    destroy().unwrap();
    std::fs::remove_file(path).unwrap();
}

struct GaplessTestWav(std::path::PathBuf);

impl GaplessTestWav {
    fn new(sample_rate: u32, channels: u16, float: bool) -> Self {
        static NEXT_FILE: AtomicU64 = AtomicU64::new(0);
        let bits = if float { 32u16 } else { 16u16 };
        let align = channels * bits / 8;
        let data_len = sample_rate * u32::from(align) * 2;
        let mut wav = Vec::with_capacity(44 + data_len as usize);
        wav.extend_from_slice(b"RIFF");
        wav.extend_from_slice(&(36 + data_len).to_le_bytes());
        wav.extend_from_slice(b"WAVEfmt ");
        wav.extend_from_slice(&16u32.to_le_bytes());
        wav.extend_from_slice(&(if float { 3u16 } else { 1u16 }).to_le_bytes());
        wav.extend_from_slice(&channels.to_le_bytes());
        wav.extend_from_slice(&sample_rate.to_le_bytes());
        wav.extend_from_slice(&(sample_rate * u32::from(align)).to_le_bytes());
        wav.extend_from_slice(&align.to_le_bytes());
        wav.extend_from_slice(&bits.to_le_bytes());
        wav.extend_from_slice(b"data");
        wav.extend_from_slice(&data_len.to_le_bytes());
        wav.resize(44 + data_len as usize, 0);
        let path = std::env::temp_dir().join(format!(
            "echo-gapless-policy-{}-{}.wav",
            std::process::id(),
            NEXT_FILE.fetch_add(1, Ordering::Relaxed)
        ));
        std::fs::write(&path, wav).unwrap();
        Self(path)
    }

    fn url(&self) -> String {
        self.0.to_string_lossy().into_owned()
    }
}

impl Drop for GaplessTestWav {
    fn drop(&mut self) {
        let _ = std::fs::remove_file(&self.0);
    }
}

#[test]
fn gapless_policy_controls_real_load_and_prepared_handoffs() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    let a = GaplessTestWav::new(44_100, 2, false);
    // Same PCM format, rate change, channel change, convertible sample format,
    // and explicit output overrides: exercise both manual load and EOF preparation.
    for (policy, next_rate, channels, float, fixed_rate, fixed_channels, reuse) in [
        ("weak", 44_100, 2, false, "auto", "auto-safe", true),
        ("weak", 48_000, 2, false, "auto", "auto-safe", true),
        ("weak", 44_100, 1, false, "auto", "auto-safe", false),
        ("weak", 44_100, 2, true, "auto", "auto-safe", true),
        ("weak", 48_000, 1, false, "48000", "stereo", true),
        ("yes", 48_000, 1, false, "auto", "auto-safe", true),
        ("no", 44_100, 2, false, "auto", "auto-safe", false),
    ] {
        let b = GaplessTestWav::new(next_rate, channels, float);
        let options = serde_json::from_value(serde_json::json!({
            "gapless_audio": policy, "audio_samplerate": fixed_rate, "audio_channels": fixed_channels
        })).unwrap();
        initialize(Some(options)).unwrap();
        set_transition_settings(Some(TransitionSettingsOptions {
            mode: Some("none".to_string()),
            fade_secs: None,
            match_tempo: None,
        }))
        .unwrap();
        load_file_task_for_test(a.url(), 1).compute().unwrap();
        stop_output_for_test();
        let previous = current_shared().unwrap();
        let generation = previous.current_decode_generation();
        let request = begin_next_source_preparation().unwrap() as u64;
        let prepared = prepare_next_source_task_for_test(b.url(), 2, request, 0.0)
            .compute()
            .unwrap();
        assert_eq!(
            prepared, reuse,
            "prepare {policy}, {next_rate}, {channels}, float={float}"
        );
        assert!(Arc::ptr_eq(&previous, &current_shared().unwrap()));
        assert_eq!(previous.current_decode_generation(), generation);
        begin_source_change().unwrap();
        load_file_task_for_test(b.url(), 2).compute().unwrap();
        stop_output_for_test();
        let current = current_shared().unwrap();
        assert_eq!(
            Arc::ptr_eq(&previous, &current),
            reuse,
            "load {policy}, {next_rate}, {channels}"
        );
        assert_eq!(current.current_track_seq(), 2);
        assert!(with_runtime(|runtime| Ok(runtime.source_open_interrupt.is_none())).unwrap());
        destroy().unwrap();
    }
}

#[test]
fn local_and_http_exclusive_auto_follow_source_without_overriding_strong_continuity() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    let a = GaplessTestWav::new(44_100, 2, false);
    let b = GaplessTestWav::new(96_000, 2, false);
    let server = crate::transition_tests::RangeServer::start(std::env::temp_dir());
    for network in [false, true] {
        for policy in ["weak", "yes", "no"] {
            let options =
                serde_json::from_value(serde_json::json!({"gapless_audio":policy})).unwrap();
            initialize(Some(options)).unwrap();
            with_runtime(|runtime| {
                runtime.config.exclusive_output = true;
                runtime
                    .config
                    .set_audio_device("__echo_test_missing_output__");
                Ok(())
            })
            .unwrap();
            let mut previous = None;
            for (index, wav) in [&a, &b, &a].into_iter().enumerate() {
                let url = if network {
                    server.url(wav.0.file_name().unwrap().to_str().unwrap())
                } else {
                    wav.url()
                };
                if index > 0 {
                    begin_source_change().unwrap();
                }
                load_file_task_for_test(url, index as u64 + 1)
                    .compute()
                    .unwrap();
                stop_output_for_test();
                let shared = current_shared().unwrap();
                let expected = if policy == "yes" || index != 1 {
                    44_100
                } else {
                    96_000
                };
                assert_eq!(
                    shared.mix_format.sample_rate, expected,
                    "http={network}, policy={policy}, track={index}"
                );
                if let Some(previous) = previous {
                    assert_eq!(Arc::ptr_eq(&previous, &shared), policy == "yes");
                }
                assert!(!shared.stop.load(Ordering::Acquire));
                previous = Some(shared);
            }
            destroy().unwrap();
        }
    }
}

#[test]
fn prepared_rate_changes_keep_shared_output_and_respect_exclusive_continuity() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    let a = GaplessTestWav::new(48_000, 2, false);
    let b = GaplessTestWav::new(96_000, 2, false);
    for mode in ["none", "fade"] {
        for (exclusive, policy, expected) in [
            (false, "weak", true),
            (true, "weak", false),
            (true, "yes", true),
            (false, "no", false),
        ] {
            initialize(Some(
                serde_json::from_value(serde_json::json!({"gapless_audio":policy})).unwrap(),
            ))
            .unwrap();
            with_runtime(|runtime| {
                runtime.config.exclusive_output = exclusive;
                runtime
                    .config
                    .set_audio_device("__echo_test_missing_output__");
                Ok(())
            })
            .unwrap();
            set_transition_settings(Some(TransitionSettingsOptions {
                mode: Some(mode.to_string()),
                fade_secs: Some(0.1),
                match_tempo: None,
            }))
            .unwrap();
            load_file_task_for_test(a.url(), 1).compute().unwrap();
            stop_output_for_test();
            let original = current_shared().unwrap();
            let request = begin_next_source_preparation().unwrap() as u64;
            assert_eq!(
                prepare_next_source_task_for_test(b.url(), 2, request, 0.0)
                    .compute()
                    .unwrap(),
                expected,
                "mode={mode}, exclusive={exclusive}, policy={policy}"
            );
            assert!(Arc::ptr_eq(&original, &current_shared().unwrap()));
            assert_eq!(original.current_track_seq(), 1);
            destroy().unwrap();
        }
    }
}
