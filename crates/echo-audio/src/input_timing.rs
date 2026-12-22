//! Per-input correlation and a pre-PCM network budget; no source URLs or IDs.
use ffmpeg_audio::core::http_startup::HttpStartupBudget;
use std::{
    sync::{
        Arc,
        atomic::{AtomicBool, AtomicU64, Ordering},
    },
    time::{Duration, Instant},
};
static NEXT_INPUT: AtomicU64 = AtomicU64::new(1);

pub(crate) struct InputTiming {
    id: u64,
    sequence: u64,
    started: Instant,
    first_pcm: AtomicBool,
    pub budget: Arc<HttpStartupBudget>,
}
impl InputTiming {
    pub fn new(sequence: Option<u64>, timeout: Duration) -> Self {
        let id = NEXT_INPUT.fetch_add(1, Ordering::Relaxed);
        let sequence = sequence.unwrap_or(0);
        let started = Instant::now();
        let budget = HttpStartupBudget::new(
            timeout,
            Some(Arc::new(move |stage, elapsed, waited| {
                echo_log::write(
                    2,
                    "native.playback.input",
                    format!(
                        "input={id} sequence={sequence} stage={stage} elapsed_ms={elapsed} network_wait_ms={waited}"
                    ),
                );
            })),
        );
        let result = Self {
            id,
            sequence,
            started,
            first_pcm: AtomicBool::new(false),
            budget,
        };
        result.stage("input_open");
        result
    }
    pub fn stage(&self, stage: &'static str) {
        self.write(2, stage, "");
    }

    pub fn transport_stage(&self, level: u32, stage: &'static str, detail: &str) {
        self.write(
            level,
            stage,
            &format!(" {}{detail}", self.budget.diagnostic()),
        );
    }

    fn write(&self, level: u32, stage: &'static str, detail: &str) {
        echo_log::write(
            level,
            "native.playback.input",
            format!(
                "input={} sequence={} stage={} elapsed_ms={}{detail}",
                self.id,
                self.sequence,
                stage,
                self.started.elapsed().as_millis()
            ),
        );
    }
    /// FFmpeg 探测可能吞掉底层超时并返回成功或 EOF，不能据此认领一个死亡读者。
    pub(crate) fn check_startup_budget(&self) -> Result<(), String> {
        if self.budget.active() && self.budget.remaining().is_zero() {
            Err("audio input startup network budget exhausted before first PCM".to_string())
        } else {
            Ok(())
        }
    }

    pub fn first_pcm(&self) {
        if !self.first_pcm.swap(true, Ordering::AcqRel) {
            self.budget.complete();
            self.stage("first_pcm");
        }
    }
}
impl Drop for InputTiming {
    fn drop(&mut self) {
        if !self.first_pcm.load(Ordering::Acquire) {
            self.stage("input_retired_before_pcm");
        }
    }
}
