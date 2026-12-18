//! A finite input's pre-PCM network wait budget. CPU and output-device work do
//! not consume it; completion restores the caller's steady-state timeouts.
use crate::error::HttpError;
use std::{
    fmt,
    future::Future,
    sync::{
        Arc, Mutex,
        atomic::{AtomicBool, AtomicU64, Ordering},
    },
    time::{Duration, Instant},
};

pub type StartupObserver = Arc<dyn Fn(&'static str, u128, u128) + Send + Sync>;

/// Retain only bounded transport facts. Never store a signed URL, proxy address,
/// request headers or caller-provided error text in the diagnostic state.
#[derive(Default)]
struct RequestFacts {
    origin: String,
    effective: String,
    operation: &'static str,
    offset: u64,
    requests: u64,
    status: Option<u16>,
    length: Option<u64>,
    proxy: bool,
    last_io_error: Option<&'static str>,
}

fn safe_origin(url: &reqwest::Url) -> String {
    if matches!(url.scheme(), "http" | "https") && url.host_str().is_some_and(|h| h.len() <= 253) {
        return url.origin().ascii_serialization();
    }
    "-".into()
}

pub struct HttpStartupBudget {
    request: Mutex<RequestFacts>,
    bytes_read: AtomicU64,
    remaining_ns: AtomicU64,
    limit: Duration,
    complete: AtomicBool,
    headers: AtomicBool,
    first_byte: AtomicBool,
    timed_out: AtomicBool,
    started: Instant,
    observer: Option<StartupObserver>,
}
impl fmt::Debug for HttpStartupBudget {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("HttpStartupBudget")
            .field("active", &self.active())
            .field("remaining", &self.remaining())
            .finish()
    }
}
impl HttpStartupBudget {
    pub fn new(limit: Duration, observer: Option<StartupObserver>) -> Arc<Self> {
        Arc::new(Self {
            request: Mutex::new(RequestFacts::default()),
            bytes_read: AtomicU64::new(0),
            remaining_ns: AtomicU64::new(limit.as_nanos().min(u64::MAX as u128) as u64),
            limit,
            complete: AtomicBool::new(false),
            headers: AtomicBool::new(false),
            first_byte: AtomicBool::new(false),
            timed_out: AtomicBool::new(false),
            started: Instant::now(),
            observer,
        })
    }
    pub(crate) fn begin_request(
        &self,
        operation: &'static str,
        url: &str,
        offset: u64,
        proxy: Option<bool>,
    ) {
        let origin = reqwest::Url::parse(url).map_or_else(|_| "-".into(), |u| safe_origin(&u));
        let mut facts = self.request.lock().unwrap_or_else(|e| e.into_inner());
        facts.requests += 1;
        facts.operation = operation;
        facts.origin = origin;
        facts.effective.clear();
        facts.offset = offset;
        facts.status = None;
        facts.length = None;
        if let Some(proxy) = proxy {
            facts.proxy = proxy;
        }
    }

    pub(crate) fn response(&self, response: &reqwest::Response) {
        let mut facts = self.request.lock().unwrap_or_else(|e| e.into_inner());
        facts.effective = safe_origin(response.url());
        facts.status = Some(response.status().as_u16());
        facts.length = response.content_length();
    }

    pub(crate) fn transport_error(&self, error: &reqwest::Error) {
        self.record_error(if error.is_timeout() {
            "timeout"
        } else if error.is_connect() {
            "connect"
        } else if error.is_redirect() {
            "redirect"
        } else {
            "transport"
        });
    }

    pub(crate) fn record_error(&self, reason: &'static str) {
        self.request
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .last_io_error = Some(reason);
    }

    pub(crate) fn record_read(&self, bytes: usize) {
        self.bytes_read.fetch_add(bytes as u64, Ordering::Relaxed);
        self.notify("first_byte");
    }

    pub fn bytes_read(&self) -> u64 {
        self.bytes_read.load(Ordering::Relaxed)
    }

    /// Read-ahead may be well ahead of the packet being decoded. Bytes include
    /// repeated transfers and are not a playback position or a file offset.
    pub fn diagnostic(&self) -> String {
        let f = self.request.lock().unwrap_or_else(|e| e.into_inner());
        let value = |v: Option<u64>| v.map_or_else(|| "none".to_string(), |n| n.to_string());
        format!(
            "origin={} effective_origin={} proxy={} request={} requests={} range_start={} http_status={} response_bytes={} read_bytes={} last_io_error={}",
            f.origin,
            if f.effective.is_empty() {
                "-"
            } else {
                &f.effective
            },
            f.proxy,
            f.operation,
            f.requests,
            f.offset,
            value(f.status.map(u64::from)),
            value(f.length),
            self.bytes_read(),
            f.last_io_error.unwrap_or("none")
        )
    }

    pub fn active(&self) -> bool {
        !self.complete.load(Ordering::Acquire)
    }
    pub fn complete(&self) {
        self.complete.store(true, Ordering::Release);
    }
    pub fn remaining(&self) -> Duration {
        Duration::from_nanos(self.remaining_ns.load(Ordering::Acquire))
    }
    pub fn notify(&self, stage: &'static str) {
        let seen = match stage {
            "response_headers" => &self.headers,
            "first_byte" => &self.first_byte,
            "network_budget_exhausted" => &self.timed_out,
            _ => return,
        };
        if !seen.swap(true, Ordering::AcqRel) {
            if let Some(observer) = &self.observer {
                observer(
                    stage,
                    self.started.elapsed().as_millis(),
                    self.limit.saturating_sub(self.remaining()).as_millis(),
                );
            }
        }
    }
}
struct Charge<'a> {
    budget: Option<&'a HttpStartupBudget>,
    started: Instant,
}
impl Drop for Charge<'_> {
    fn drop(&mut self) {
        if let Some(budget) = self.budget.filter(|b| b.active()) {
            let elapsed = self.started.elapsed().as_nanos().min(u64::MAX as u128) as u64;
            let _ = budget
                .remaining_ns
                .try_update(Ordering::AcqRel, Ordering::Acquire, |left| {
                    Some(left.saturating_sub(elapsed))
                });
        }
    }
}
pub(crate) async fn network_wait<T>(
    budget: Option<&HttpStartupBudget>,
    normal: Duration,
    future: impl Future<Output = T>,
) -> Result<T, HttpError> {
    let active = budget.filter(|b| b.active());
    let timeout = active.map_or(normal, |b| normal.min(b.remaining()));
    let charge = Charge {
        budget: active,
        started: Instant::now(),
    };
    let result = if timeout.is_zero() {
        None
    } else {
        tokio::time::timeout(timeout, future).await.ok()
    };
    drop(charge);
    result.ok_or_else(|| {
        if let Some(budget) = active {
            budget.record_error("startup_timeout");
            budget.notify("network_budget_exhausted");
        }
        HttpError::Timeout
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn origin_never_includes_credentials_or_request_target() {
        let budget = HttpStartupBudget::new(Duration::from_secs(1), None);
        budget.begin_request(
            "probe",
            "https://user:pass@media.example:8443/private?token=abc#frag",
            0,
            Some(true),
        );
        let line = budget.diagnostic();
        assert!(line.contains("origin=https://media.example:8443 "));
        assert!(line.contains("http_status=none"));
        for secret in ["user", "pass", "private", "token", "abc", "frag"] {
            assert!(!line.contains(secret));
        }
    }

    #[test]
    fn startup_budget_counts_network_waits_not_cpu_or_device_work() {
        let rt = tokio::runtime::Builder::new_current_thread()
            .enable_time()
            .build()
            .unwrap();
        let budget = HttpStartupBudget::new(Duration::from_millis(100), None);
        std::thread::sleep(Duration::from_millis(120));
        assert_eq!(budget.remaining(), Duration::from_millis(100));
        rt.block_on(async {
            network_wait(
                Some(&budget),
                Duration::from_secs(1),
                tokio::time::sleep(Duration::from_millis(10)),
            )
            .await
            .unwrap();
            assert!(budget.remaining() < Duration::from_millis(100));
            assert!(
                network_wait(
                    Some(&budget),
                    Duration::from_secs(1),
                    std::future::pending::<()>()
                )
                .await
                .is_err()
            );
        });
        assert_eq!(budget.remaining(), Duration::ZERO);
    }
    #[test]
    fn startup_completion_restores_steady_state_timeout() {
        let rt = tokio::runtime::Builder::new_current_thread()
            .enable_time()
            .build()
            .unwrap();
        let budget = HttpStartupBudget::new(Duration::from_millis(1), None);
        budget.complete();
        rt.block_on(network_wait(Some(&budget), Duration::from_secs(1), async {
            tokio::time::sleep(Duration::from_millis(30)).await;
        }))
        .unwrap();
        assert_eq!(budget.remaining(), Duration::from_millis(1));
    }
}
