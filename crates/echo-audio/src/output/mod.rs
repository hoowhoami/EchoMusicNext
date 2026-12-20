pub(crate) mod airplay_tap;
pub use airplay_tap::{get_airplay_tap_stats, set_airplay_epoch, set_airplay_tap};
pub(crate) mod cpal_shared;
#[cfg(any(target_os = "macos", test))]
pub(crate) mod diagnostics;

#[cfg(not(target_os = "windows"))]
pub(crate) const MIN_REALTIME_BUFFER_FRAMES: usize = 32_768;

#[cfg(not(target_os = "windows"))]
use crate::events::PlayerErrorCode;
use crate::events::PlayerEvent;
use crate::shared::{AudioOutputStats, AudioSampleFormat, SharedAudio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::SyncSender;
use std::sync::{Arc, Mutex};
use std::thread::JoinHandle;

#[cfg(target_os = "linux")]
pub(crate) mod alsa_exclusive;

#[cfg(target_os = "macos")]
mod coreaudio_exclusive;

#[cfg(target_os = "windows")]
mod wasapi;

#[cfg(any(target_os = "linux", target_os = "macos"))]
pub(crate) use cpal_shared::fill_output_reusing;

pub(crate) type OutputStartSender = SyncSender<Result<(), String>>;

// An unconfirmed backend may still be inside a native call after cancellation.
// Its resources must retire before any successor touches the audio device.
pub(crate) static OUTPUT_OWNER: Mutex<()> = Mutex::new(());

/// Keep the old native owner alive until its backend calls and COM clients have
/// retired. A cancelled successor leaves the gate without opening another stream.
pub(crate) fn acquire_output_owner(
    gate: &Mutex<()>,
    cancelled: impl Fn() -> bool,
) -> Option<std::sync::MutexGuard<'_, ()>> {
    loop {
        if cancelled() {
            return None;
        }
        match gate.try_lock() {
            Ok(owner) => return Some(owner),
            Err(std::sync::TryLockError::Poisoned(error)) => return Some(error.into_inner()),
            Err(std::sync::TryLockError::WouldBlock) => {
                std::thread::sleep(std::time::Duration::from_millis(10));
            }
        }
    }
}

#[derive(Clone, Debug)]
pub(crate) struct OutputStopToken {
    stopped: Arc<AtomicBool>,
}

impl OutputStopToken {
    fn new() -> Self {
        Self {
            stopped: Arc::new(AtomicBool::new(false)),
        }
    }

    pub(crate) fn request_stop(&self) {
        self.stopped.store(true, Ordering::Release);
    }

    pub(crate) fn should_stop(&self, shared: &SharedAudio) -> bool {
        self.stopped.load(Ordering::Acquire)
            || shared.stop.load(Ordering::Acquire)
            || shared.pending_output_was_cancelled()
    }
}

pub(crate) struct AudioOutputHandle {
    stop: OutputStopToken,
    thread: Option<JoinHandle<()>>,
}

impl AudioOutputHandle {
    #[cfg(test)]
    pub(crate) fn for_test(thread: JoinHandle<()>) -> Self {
        Self::new(OutputStopToken::new(), thread)
    }

    #[cfg(test)]
    pub(crate) fn for_test_with_stop(run: impl FnOnce(Arc<AtomicBool>) + Send + 'static) -> Self {
        let stop = OutputStopToken::new();
        let observed_stop = stop.stopped.clone();
        Self::new(stop, std::thread::spawn(move || run(observed_stop)))
    }

    fn new(stop: OutputStopToken, thread: JoinHandle<()>) -> Self {
        Self {
            stop,
            thread: Some(thread),
        }
    }

    pub(crate) fn shutdown(mut self) {
        self.stop.request_stop();
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }

    pub(crate) fn has_exited(&self) -> bool {
        self.thread
            .as_ref()
            .is_none_or(std::thread::JoinHandle::is_finished)
    }

    /// Stops an output that never confirmed startup without blocking the core dispatcher on a
    /// backend call that may itself be stuck. Successfully started outputs must still use
    /// `shutdown()` so AO generations cannot overlap.
    pub(crate) fn shutdown_in_background(mut self, reason: &'static str) {
        self.stop.request_stop();
        let Some(thread) = self.thread.take() else {
            return;
        };
        let pending = Arc::new(Mutex::new(Some(thread)));
        let worker_pending = pending.clone();
        let spawned = std::thread::Builder::new()
            .name(format!("player-output-reaper-{reason}"))
            .spawn(move || {
                if let Some(thread) = take_pending_thread(&worker_pending) {
                    let _ = thread.join();
                }
            });
        if spawned.is_err() {
            if let Some(thread) = take_pending_thread(&pending) {
                let _ = thread.join();
            }
        }
    }
}

fn take_pending_thread(pending: &Mutex<Option<JoinHandle<()>>>) -> Option<JoinHandle<()>> {
    pending
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner())
        .take()
}

impl Drop for AudioOutputHandle {
    fn drop(&mut self) {
        self.stop.request_stop();
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AudioOutputCapability {
    pub backend: &'static str,
    pub exclusive: bool,
    pub sample_rate: u32,
    pub channels: usize,
    pub negotiated_format: &'static str,
    pub sample_formats: Vec<&'static str>,
}

pub trait AudioOutputBackend: Send {
    fn backend_name(&self) -> &'static str;
    fn exclusive(&self) -> bool;

    /// The sample format the backend will use for its audio stream.
    /// Returns `F32` by default; most backends prefer float internally.
    /// Override to report a different negotiated format (e.g. when the device
    /// does not support float).
    fn negotiated_format(&self, _shared: &SharedAudio) -> AudioSampleFormat {
        AudioSampleFormat::F32
    }

    fn capability(&self, shared: &SharedAudio) -> AudioOutputCapability;
    fn spawn(
        self: Box<Self>,
        shared: Arc<SharedAudio>,
        stop: OutputStopToken,
        emit: fn(PlayerEvent),
        start_notify: Option<OutputStartSender>,
    ) -> JoinHandle<()>;
}

#[derive(Clone, Debug)]
pub struct SelectedAudioOutputBackend {
    device_name: String,
    exclusive: bool,
}

impl SelectedAudioOutputBackend {
    pub fn new(device_name: String, exclusive: bool) -> Self {
        Self {
            device_name,
            exclusive,
        }
    }
}

impl AudioOutputBackend for SelectedAudioOutputBackend {
    fn backend_name(&self) -> &'static str {
        selected_backend_name(self.exclusive)
    }

    fn exclusive(&self) -> bool {
        self.exclusive
    }

    fn capability(&self, shared: &SharedAudio) -> AudioOutputCapability {
        AudioOutputCapability {
            backend: self.backend_name(),
            exclusive: self.exclusive,
            sample_rate: shared.mix_format.sample_rate,
            channels: shared.mix_format.channels,
            negotiated_format: sample_format_name(self.negotiated_format(shared)),
            sample_formats: shared
                .preferred_output_sample_format()
                .best_output_formats()
                .into_iter()
                .map(sample_format_name)
                .collect(),
        }
    }

    fn spawn(
        self: Box<Self>,
        shared: Arc<SharedAudio>,
        stop: OutputStopToken,
        emit: fn(PlayerEvent),
        start_notify: Option<OutputStartSender>,
    ) -> JoinHandle<()> {
        spawn_selected_backend(
            self.device_name,
            self.exclusive,
            shared,
            stop,
            emit,
            start_notify,
        )
    }
}

pub(crate) fn spawn_output_backend(
    device_name: String,
    exclusive: bool,
    shared: Arc<SharedAudio>,
    emit: fn(PlayerEvent),
    start_notify: Option<OutputStartSender>,
) -> AudioOutputHandle {
    let backend: Box<dyn AudioOutputBackend> =
        Box::new(SelectedAudioOutputBackend::new(device_name, exclusive));
    let selected_exclusive = backend.exclusive();
    let capability = backend.capability(&shared);
    emit(PlayerEvent::log(
        "info",
        format!(
            "audio output backend selected: backend={}, exclusive={}, engine_mix_sample_rate_hz={}, engine_channels={}, format_hint={}, candidate_formats={}",
            capability.backend,
            selected_exclusive,
            capability.sample_rate,
            capability.channels,
            capability.negotiated_format,
            capability.sample_formats.join(",")
        ),
    ));
    let stop = OutputStopToken::new();
    let thread = backend.spawn(shared, stop.clone(), emit, start_notify);
    AudioOutputHandle::new(stop, thread)
}

pub(crate) fn build_output_stats(
    backend: &str,
    shared: &SharedAudio,
    sample_rate: u32,
    channels: usize,
    format: String,
    buffer_mode: String,
    buffer_frames: f64,
    device_buffer_secs: f64,
) -> AudioOutputStats {
    shared.register_output_device_buffer(buffer_frames.max(0.0).round() as u32, sample_rate);
    let requested_buffer_secs = shared.requested_output_buffer_secs().max(0.0);
    let device_buffer_secs = device_buffer_secs.max(0.0);
    let ao_buffer_target_secs = shared.output_buffer_target_secs();
    let software_buffer_secs = (ao_buffer_target_secs - device_buffer_secs).max(0.0);
    AudioOutputStats {
        backend: backend.to_string(),
        sample_rate: f64::from(sample_rate.max(1)),
        engine_sample_rate: f64::from(shared.mix_format.sample_rate),
        channels: channels.max(1) as f64,
        format,
        buffer_mode,
        buffer_frames,
        buffer_secs: device_buffer_secs,
        requested_buffer_secs,
        device_buffer_secs,
        software_buffer_secs,
        ao_buffer_target_secs,
        ao_buffer_capacity_secs: shared.output_ring_capacity_secs(),
        ao_request_frames: shared.max_output_request_frames() as f64,
        delay_secs: ao_buffer_target_secs.max(device_buffer_secs),
        underruns: 0.0,
    }
}

pub(crate) fn output_buffer_mode_for_frames(frames: u32) -> String {
    if frames == 0 {
        "host_controlled".to_string()
    } else {
        format!("fixed({frames})")
    }
}

#[cfg(any(not(target_os = "windows"), test))]
pub(crate) fn is_disconnect_recovery_reason(reason: &str) -> bool {
    reason == "device-not-available" || reason == "stream-invalidated"
}

#[cfg(not(target_os = "windows"))]
pub(crate) fn emit_output_runtime_error(
    shared: &SharedAudio,
    stop: &OutputStopToken,
    emit: fn(PlayerEvent),
    error_code: PlayerErrorCode,
    message: String,
) {
    stop.request_stop();
    if shared.should_pause_on_device_disconnect() {
        emit(PlayerEvent::error_with_reason(
            PlayerErrorCode::OutputRuntime,
            message,
            "device-not-available",
        ));
    } else {
        emit(PlayerEvent::error(error_code, message));
    }
}

fn selected_backend_name(exclusive: bool) -> &'static str {
    #[cfg(target_os = "windows")]
    {
        let _ = exclusive;
        "wasapi"
    }
    #[cfg(target_os = "linux")]
    {
        if exclusive { "alsa" } else { "cpal" }
    }
    #[cfg(target_os = "macos")]
    {
        if exclusive { "coreaudio" } else { "cpal" }
    }
    #[cfg(not(any(target_os = "windows", target_os = "linux", target_os = "macos")))]
    {
        let _ = exclusive;
        "cpal"
    }
}

fn sample_format_name(format: crate::shared::AudioSampleFormat) -> &'static str {
    match format {
        crate::shared::AudioSampleFormat::Unknown => "unknown",
        crate::shared::AudioSampleFormat::U8 => "u8",
        crate::shared::AudioSampleFormat::S16 => "s16",
        crate::shared::AudioSampleFormat::S32 => "s32",
        crate::shared::AudioSampleFormat::F32 => "f32",
        crate::shared::AudioSampleFormat::F64 => "f64",
    }
}

fn spawn_selected_backend(
    device_name: String,
    exclusive: bool,
    shared: Arc<SharedAudio>,
    stop: OutputStopToken,
    emit: fn(PlayerEvent),
    start_notify: Option<OutputStartSender>,
) -> JoinHandle<()> {
    #[cfg(target_os = "windows")]
    {
        wasapi::spawn_output_thread(device_name, exclusive, shared, stop, emit, start_notify)
    }
    #[cfg(target_os = "linux")]
    {
        if exclusive {
            alsa_exclusive::spawn_output_thread(device_name, shared, stop, emit, start_notify)
        } else {
            cpal_shared::spawn_shared_output_thread(
                device_name,
                exclusive,
                shared,
                stop,
                emit,
                start_notify,
            )
        }
    }
    #[cfg(target_os = "macos")]
    {
        if exclusive {
            coreaudio_exclusive::spawn_output_thread(device_name, shared, stop, emit, start_notify)
        } else {
            cpal_shared::spawn_shared_output_thread(
                device_name,
                exclusive,
                shared,
                stop,
                emit,
                start_notify,
            )
        }
    }
    #[cfg(not(any(target_os = "windows", target_os = "linux", target_os = "macos")))]
    {
        cpal_shared::spawn_shared_output_thread(
            device_name,
            exclusive,
            shared,
            stop,
            emit,
            start_notify,
        )
    }
}

pub(crate) fn report_output_start(
    start_notify: &mut Option<OutputStartSender>,
    result: Result<(), String>,
) {
    if let Some(sender) = start_notify.take() {
        let _ = sender.send(result);
    }
}

pub(crate) fn report_output_start_failure(
    start_notify: &mut Option<OutputStartSender>,
    message: String,
) -> bool {
    let was_starting = start_notify.is_some();
    report_output_start(start_notify, Err(message));
    was_starting
}

pub(crate) fn output_start_was_cancelled(
    stop: &OutputStopToken,
    shared: &SharedAudio,
    start_notify: &mut Option<OutputStartSender>,
) -> bool {
    if !stop.should_stop(shared) {
        return false;
    }
    report_output_start(
        start_notify,
        Err("audio output startup was cancelled".to_string()),
    );
    true
}

/// Start may return after cancellation retired this AO. Check its own stop
/// token before publishing readiness into the surviving session.
fn confirm_output_start(
    stop: &OutputStopToken,
    shared: &SharedAudio,
    start_notify: &mut Option<OutputStartSender>,
) -> bool {
    if output_start_was_cancelled(stop, shared, start_notify) {
        return false;
    }
    shared.mark_output_started();
    report_output_start(start_notify, Ok(()));
    true
}

/// Service exactly one signalled WASAPI buffer. Exclusive event streams hand
/// over a whole packet per event; padding is only meaningful for shared streams.
/// Keep this protocol independent of COM so it can be tested on every platform.
#[cfg(any(target_os = "windows", test))]
fn service_wasapi_event<E>(
    exclusive: bool,
    buffer_frames: u32,
    query_padding: impl FnOnce() -> Result<u32, E>,
    write: impl FnOnce(u32) -> Result<(), E>,
) -> Result<u32, E> {
    if buffer_frames == 0 {
        return Ok(0);
    }
    let padding = if exclusive {
        0
    } else {
        query_padding()?.min(buffer_frames)
    };
    let frames = buffer_frames - padding;
    if frames > 0 {
        write(frames)?;
    }
    Ok(buffer_frames)
}

/// 输出设备被其他程序占用时按固定间隔重试，其余结果原样返回。
///
/// Linux 上 PipeWire / PulseAudio 在最后一个流断开后要空闲数秒才会挂起并释放声卡，
/// 刚停掉共享输出就切独占时设备多半还是 busy。等待由调用方注入、错误类型泛型，
/// 不依赖 ALSA，便于在全平台钉住重试语义。
#[cfg(any(target_os = "linux", test))]
fn retry_while_busy<T, E>(
    max_attempts: u32,
    mut attempt: impl FnMut() -> Result<T, E>,
    mut is_busy: impl FnMut(&E) -> bool,
    mut wait: impl FnMut(),
) -> Result<T, E> {
    let mut remaining = max_attempts.max(1);
    loop {
        let err = match attempt() {
            Ok(value) => return Ok(value),
            Err(err) => err,
        };
        remaining -= 1;
        if remaining == 0 || !is_busy(&err) {
            return Err(err);
        }
        wait();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dsp::DspSettings;
    use crate::shared::MixFormat;

    #[test]
    fn source_cancellation_retires_only_an_unadopted_output() {
        let shared = SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            8.0,
            &DspSettings::default(),
        );
        let interrupt = Arc::new(AtomicBool::new(false));
        shared.bind_pending_output_interrupt(interrupt.clone());
        let stop = OutputStopToken::new();
        interrupt.store(true, Ordering::Release);
        assert!(stop.should_stop(&shared));
        // Once adopted, the same source interrupt means a decoder/source change:
        // Bluetooth-friendly reuse must keep the existing device alive.
        interrupt.store(false, Ordering::Release);
        shared.adopt_output();
        interrupt.store(true, Ordering::Release);
        assert!(!stop.should_stop(&shared));
    }

    #[test]
    fn successor_waits_for_native_owner_and_can_cancel_before_opening() {
        let gate = Arc::new(Mutex::new(()));
        let owner = gate.lock().unwrap();
        let cancelled = Arc::new(AtomicBool::new(false));
        let next_gate = gate.clone();
        let next_cancelled = cancelled.clone();
        let (entered, waiting) = std::sync::mpsc::sync_channel(1);
        let worker = std::thread::spawn(move || {
            entered.send(()).unwrap();
            acquire_output_owner(&next_gate, || next_cancelled.load(Ordering::Acquire)).is_some()
        });
        waiting.recv().unwrap();
        cancelled.store(true, Ordering::Release);
        assert!(!worker.join().unwrap());
        drop(owner);
        assert!(acquire_output_owner(&gate, || false).is_some());
    }

    #[test]
    fn exclusive_events_consume_one_packet_without_querying_padding() {
        let mut consumed_frames = 0;
        for event in 1..=20 {
            let queued = service_wasapi_event(
                true,
                2400,
                || -> Result<u32, &str> { panic!("exclusive events must not query padding") },
                |frames| {
                    consumed_frames += frames;
                    Ok(())
                },
            )
            .unwrap();
            assert_eq!(queued, 2400);
            assert_eq!(consumed_frames, event * 2400);
        }
        // Twenty 50 ms events at 48 kHz consume one second, not two.
        assert_eq!(consumed_frames, 48_000);
    }

    #[test]
    fn shared_events_only_write_available_space() {
        for (padding, expected) in [(0, 960), (480, 480), (960, 0), (1920, 0)] {
            let mut written = 0;
            service_wasapi_event::<()>(
                false,
                960,
                || Ok(padding),
                |frames| {
                    written += frames;
                    Ok(())
                },
            )
            .unwrap();
            assert_eq!(written, expected);
        }
        let result = service_wasapi_event(
            false,
            960,
            || Err("device lost"),
            |_| panic!("failed padding queries must not consume audio"),
        );
        assert_eq!(result, Err("device lost"));
    }

    #[test]
    fn failed_exclusive_write_waits_for_another_event() {
        let mut writes = 0;
        let result = service_wasapi_event(
            true,
            960,
            || Ok(0),
            |_| {
                writes += 1;
                Err("buffer unavailable")
            },
        );
        assert_eq!(result, Err("buffer unavailable"));
        assert_eq!(writes, 1);
    }

    #[test]
    fn busy_device_is_retried_until_it_is_released() {
        let mut attempts = 0;
        let mut waits = 0;
        // 模拟 PipeWire 默认约 5 s 的空闲挂起：前 52 次都 busy，第 53 次才拿到设备
        let opened = retry_while_busy(
            60,
            || {
                attempts += 1;
                if attempts < 53 { Err("busy") } else { Ok(()) }
            },
            |err| *err == "busy",
            || waits += 1,
        );

        assert_eq!(opened, Ok(()));
        assert_eq!(attempts, 53);
        assert_eq!(waits, 52);
    }

    #[test]
    fn busy_device_gives_up_with_the_busy_error() {
        let mut attempts = 0;
        let mut waits = 0;
        let result = retry_while_busy(
            3,
            || {
                attempts += 1;
                Err::<(), _>("busy")
            },
            |err| *err == "busy",
            || waits += 1,
        );

        assert_eq!(result, Err("busy"));
        assert_eq!(attempts, 3);
        assert_eq!(waits, 2);
    }

    #[test]
    fn device_errors_other_than_busy_are_not_retried() {
        for attempts_allowed in [1, 60] {
            let mut attempts = 0;
            let mut waits = 0;
            let result = retry_while_busy(
                attempts_allowed,
                || {
                    attempts += 1;
                    Err::<(), _>("no such device")
                },
                |err| *err == "busy",
                || waits += 1,
            );

            assert_eq!(result, Err("no such device"));
            assert_eq!(attempts, 1);
            assert_eq!(waits, 0);
        }
    }

    #[test]
    fn busy_retry_still_attempts_once_without_a_budget() {
        let mut attempts = 0;
        let result = retry_while_busy(
            0,
            || {
                attempts += 1;
                Err::<(), _>("busy")
            },
            |err| *err == "busy",
            || panic!("没有等待预算时不应等待"),
        );

        assert_eq!(result, Err("busy"));
        assert_eq!(attempts, 1);
    }

    #[test]
    fn cancellation_during_busy_wait_stops_before_another_device_open() {
        let cancelled = std::cell::Cell::new(false);
        let opens = std::cell::Cell::new(0);
        let result = retry_while_busy(
            61,
            || {
                if cancelled.get() {
                    return Err("cancelled");
                }
                opens.set(opens.get() + 1);
                Err::<(), _>("busy")
            },
            |error| *error == "busy",
            || cancelled.set(true),
        );
        assert_eq!(result, Err("cancelled"));
        assert_eq!(opens.get(), 1);
    }

    #[test]
    fn selected_backend_reports_engine_capability_through_trait() {
        let shared = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            1.0,
            &DspSettings::default(),
        ));
        let backend = SelectedAudioOutputBackend::new("auto".to_string(), false);
        let capability = backend.capability(&shared);

        assert_eq!(capability.backend, selected_backend_name(false));
        assert!(!capability.exclusive);
        assert_eq!(capability.sample_rate, 48_000);
        assert_eq!(capability.channels, 2);
        assert_eq!(capability.negotiated_format, "f32");
        assert_eq!(capability.sample_formats[0], "s16");
    }

    #[test]
    fn output_stats_split_device_and_software_buffer_delay() {
        let shared = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            1.0,
            &DspSettings::default(),
        ));

        let stats = build_output_stats(
            "test",
            &shared,
            48_000,
            2,
            "f32".to_string(),
            "fixed(2400)".to_string(),
            2400.0,
            0.05,
        );

        assert_eq!(stats.requested_buffer_secs, 0.2);
        assert_eq!(stats.buffer_mode, "fixed(2400)");
        assert_eq!(stats.device_buffer_secs, 0.05);
        assert!((stats.software_buffer_secs - 0.15).abs() < f64::EPSILON);
        assert_eq!(stats.delay_secs, 0.2);
    }

    #[test]
    fn output_stop_tokens_are_isolated_between_ao_instances() {
        let shared = SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            1.0,
            &DspSettings::default(),
        );
        let old = OutputStopToken::new();
        let next = OutputStopToken::new();

        old.request_stop();
        shared.prepare_output_start();

        assert!(old.should_stop(&shared));
        assert!(!next.should_stop(&shared));
    }

    #[test]
    fn retired_output_cannot_confirm_startup_after_replacement() {
        let shared = SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            1.0,
            &DspSettings::default(),
        );
        let retired = OutputStopToken::new();
        let replacement = OutputStopToken::new();
        let (old_sender, old_receiver) = std::sync::mpsc::sync_channel(1);
        let (new_sender, new_receiver) = std::sync::mpsc::sync_channel(1);
        retired.request_stop();
        shared.prepare_output_start();
        assert!(!confirm_output_start(
            &retired,
            &shared,
            &mut Some(old_sender)
        ));
        assert!(!shared.output_has_started());
        assert!(old_receiver.recv().unwrap().is_err());
        assert!(confirm_output_start(
            &replacement,
            &shared,
            &mut Some(new_sender)
        ));
        assert!(shared.output_has_started());
        assert_eq!(new_receiver.recv().unwrap(), Ok(()));
    }

    #[test]
    fn output_handle_shutdown_waits_for_owner_thread() {
        let shared = Arc::new(SharedAudio::new(
            MixFormat::stereo_f32(48_000),
            0.2,
            1.0,
            &DspSettings::default(),
        ));
        let stop = OutputStopToken::new();
        let thread_stop = stop.clone();
        let thread_shared = shared.clone();
        let (done_tx, done_rx) = std::sync::mpsc::sync_channel(1);
        let thread = std::thread::spawn(move || {
            while !thread_stop.should_stop(&thread_shared) {
                std::thread::yield_now();
            }
            let _ = done_tx.send(());
        });

        AudioOutputHandle::new(stop, thread).shutdown();

        assert_eq!(done_rx.try_recv(), Ok(()));
    }

    #[test]
    fn output_handle_reports_when_owner_thread_has_exited() {
        let stop = OutputStopToken::new();
        let thread = std::thread::spawn(|| {});
        let handle = AudioOutputHandle::new(stop, thread);

        for _ in 0..100 {
            if handle.has_exited() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(1));
        }

        assert!(handle.has_exited());
        handle.shutdown();
    }
}
