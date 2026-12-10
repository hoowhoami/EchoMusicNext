//! AO notifications run through the production core dispatcher without a device.
use super::*;

fn install_session() -> Arc<SharedAudio> {
    let shared = Arc::new(SharedAudio::new(
        MixFormat::stereo_f32(48_000),
        0.2,
        8.0,
        &DspSettings::default(),
    ));
    shared.set_track_seq(1);
    shared.paused.store(false, Ordering::Release);
    let installed = shared.clone();
    call_core_command("test-ao-session", move |runtime| {
        runtime.session = Some(PlaybackSession {
            gapless_format: installed.mix_format,
            shared: installed.clone(),
            output_thread: None,
            filter_thread: None,
            decode_thread: None,
            decode_commands: None,
            position_thread: None,
        });
        runtime.current_url = Some("retained-source".to_string());
        runtime.state.playing = true;
        runtime.state.paused = false;
        set_current_shared(Some(installed));
        set_runtime_core_state(runtime, PlaybackCoreState::Playing, "test-ao-playing");
        Ok(())
    })
    .unwrap();
    shared
}

fn core_state() -> PlaybackCoreState {
    // A command queued after the AO command is also a deterministic FIFO barrier.
    call_core_command("test-read-core-state", |runtime| Ok(runtime.core_state)).unwrap()
}

#[test]
fn late_ao_notifications_preserve_decode_error() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = install_session();
    shared.mark_decode_failed();
    decoder::emit_decode_error(&shared, "invalid audio input".to_string());
    assert_eq!(core_state(), PlaybackCoreState::Error);
    for paused in [true, false] {
        dispatch_ao_core_state(shared.clone(), paused, "underrun");
        assert_eq!(core_state(), PlaybackCoreState::Error);
    }
    destroy().unwrap();
}

#[test]
fn ao_notifications_preserve_terminal_and_control_states() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let shared = install_session();
    for state in [
        PlaybackCoreState::Idle,
        PlaybackCoreState::Loading,
        PlaybackCoreState::Paused,
        PlaybackCoreState::Seeking,
        PlaybackCoreState::Draining,
        PlaybackCoreState::DeviceLost,
        PlaybackCoreState::OutputReconfig,
    ] {
        call_core_command("test-controlled-state", move |runtime| {
            runtime.state.playing = state != PlaybackCoreState::Paused;
            runtime.state.paused = state == PlaybackCoreState::Paused;
            set_runtime_core_state(runtime, state, "test-control");
            Ok(())
        })
        .unwrap();
        for paused in [true, false] {
            dispatch_ao_core_state(shared.clone(), paused, "preroll");
            assert_eq!(core_state(), state);
        }
    }
    destroy().unwrap();
}

#[test]
fn ao_buffering_resumes_active_playback_and_rejects_retired_sessions() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    initialize(None).unwrap();
    let old = install_session();
    let shared = install_session();
    dispatch_ao_core_state(old.clone(), true, "underrun");
    assert_eq!(core_state(), PlaybackCoreState::Playing);
    for reason in ["preroll", "underrun"] {
        dispatch_ao_core_state(shared.clone(), true, reason);
        assert_eq!(core_state(), PlaybackCoreState::Buffering);
        dispatch_ao_core_state(old.clone(), false, reason);
        assert_eq!(core_state(), PlaybackCoreState::Buffering);
        dispatch_ao_core_state(shared.clone(), false, reason);
        assert_eq!(core_state(), PlaybackCoreState::Playing);
    }
    destroy().unwrap();
}

#[test]
fn failed_continuous_load_returns_error_and_preserves_the_old_source() {
    let _guard = crate::transition_tests::TEST_SERIAL
        .lock()
        .unwrap_or_else(|p| p.into_inner());
    for playing in [true, false] {
        initialize(None).unwrap();
        let shared = install_session();
        let original = shared.clone();
        call_core_command("test-old-source-state", move |runtime| {
            runtime.state.playing = playing;
            runtime.state.paused = !playing;
            runtime.state.time_pos = 42.0;
            original.set_position_secs(42.0);
            original.paused.store(!playing, Ordering::Release);
            Ok(())
        })
        .unwrap();
        let error = load_file(
            "file:///__echo_missing_ao_regression__/missing.wav".to_string(),
            Some(2.0),
        )
        .execute()
        .unwrap_err();
        assert!(!error.cancelled && !error.output);
        assert!(!error.reason.is_empty());
        assert!(Arc::ptr_eq(&shared, &current_shared().unwrap()));
        assert_eq!(
            core_state(),
            if playing {
                PlaybackCoreState::Playing
            } else {
                PlaybackCoreState::Paused
            }
        );
        let state = get_state().unwrap();
        assert_eq!(state.playing, playing);
        assert_eq!(state.paused, !playing);
        assert_eq!(state.time_pos, 42.0);
        assert!(!shared.stop.load(Ordering::Acquire));
        destroy().unwrap();
    }
}
