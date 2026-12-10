//! Fixed playback stage labels and counters only; never log account or URL data.
use crate::error::ApiError;
use std::{future::Future, time::Instant};

tokio::task_local! {
    static CONTEXT: (u64, u64);
}

pub async fn scope<T>(request: u64, revision: u64, future: impl Future<Output = T>) -> T {
    CONTEXT.scope((request, revision), future).await
}

struct Stage {
    request: u64,
    revision: u64,
    label: &'static str,
    started: Instant,
    outcome: &'static str,
}

impl Drop for Stage {
    fn drop(&mut self) {
        echo_log::write(
            2,
            "native.playback.source",
            format!(
                "request={} revision={} stage={} outcome={} elapsed_ms={}",
                self.request,
                self.revision,
                self.label,
                self.outcome,
                self.started.elapsed().as_millis()
            ),
        );
    }
}

pub(crate) async fn stage<T>(
    label: &'static str,
    future: impl Future<Output = Result<T, ApiError>>,
) -> Result<T, ApiError> {
    let (request, revision) = CONTEXT.try_with(|context| *context).unwrap_or_default();
    echo_log::write(
        2,
        "native.playback.source",
        format!("request={request} revision={revision} stage={label} outcome=started"),
    );
    let mut timer = Stage {
        request,
        revision,
        label,
        started: Instant::now(),
        outcome: "cancelled",
    };
    let result = future.await;
    timer.outcome = if result.is_ok() { "success" } else { "failed" };
    result
}

#[cfg(test)]
mod tests {
    use super::*;
    #[tokio::test]
    async fn stages_keep_request_context_and_report_cancel_without_sensitive_errors() {
        assert!(echo_log::start(2));
        let result = scope(
            73001,
            19,
            stage("user_authorization", async {
                Err::<(), _>(ApiError::new(
                    "authentication",
                    "token=private-token https://private.invalid/secret",
                ))
            }),
        )
        .await;
        assert!(result.is_err());
        let cancelled = tokio::time::timeout(
            std::time::Duration::from_millis(5),
            scope(
                73001,
                19,
                stage("tracker", std::future::pending::<Result<(), ApiError>>()),
            ),
        )
        .await;
        assert!(cancelled.is_err());
        let messages: Vec<_> = echo_log::drain()
            .into_iter()
            .filter(|entry| entry.target == "native.playback.source")
            .map(|entry| entry.message)
            .collect();
        echo_log::stop();
        assert!(
            messages
                .iter()
                .any(|m| m.contains("stage=user_authorization outcome=failed")
                    && m.contains("request=73001 revision=19"))
        );
        assert!(messages.iter().any(|m| m.contains("stage=tracker outcome=cancelled") && m.contains("elapsed_ms=")));
        assert!(
            messages
                .iter()
                .all(|m| !m.contains("private-token") && !m.contains("https://"))
        );
    }
}
