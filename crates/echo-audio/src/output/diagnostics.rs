//! Read-only diagnostics for CoreAudio's automatically routed shared stream.

#[derive(Clone, Debug, PartialEq, Eq)]
pub(crate) struct SystemDefaultRouteSnapshot {
    pub identity: String,
    pub name: String,
    pub nominal_sample_rate_hz: Option<u32>,
}

pub(crate) fn default_route_fields(route: Option<&SystemDefaultRouteSnapshot>) -> String {
    let name = route.map_or("unknown", |route| route.name.as_str());
    let rate = route
        .and_then(|route| route.nominal_sample_rate_hz)
        .map_or_else(|| "unknown".to_string(), |rate| rate.to_string());
    format!("system_default_device_now={name:?}, device_nominal_sample_rate_hz={rate}")
}

pub(crate) struct DefaultRouteDiagnostics {
    previous: Option<SystemDefaultRouteSnapshot>,
}

impl DefaultRouteDiagnostics {
    pub(crate) fn new(previous: Option<SystemDefaultRouteSnapshot>) -> Self {
        Self { previous }
    }

    /// Coalesce duplicate native notifications. This observer owns no playback
    /// state and cannot stop, reconfigure or restart an output.
    pub(crate) fn observe(
        &mut self,
        current: Option<SystemDefaultRouteSnapshot>,
        stream_sample_rate_hz: u32,
        engine_mix_sample_rate_hz: u32,
    ) -> Option<String> {
        if self.previous == current {
            return None;
        }
        let previous_name = self
            .previous
            .as_ref()
            .map_or("unknown", |route| route.name.as_str());
        let message = format!(
            "audio output route changed: backend=coreaudio-shared, route_mode=system_default, previous_device={previous_name:?}, {}, stream_sample_rate_hz={stream_sample_rate_hz}, engine_mix_sample_rate_hz={engine_mix_sample_rate_hz}, action=observe_only, output_rebuild_requested=false",
            default_route_fields(current.as_ref())
        );
        self.previous = current;
        Some(message)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn route(identity: &str, rate: u32) -> SystemDefaultRouteSnapshot {
        SystemDefaultRouteSnapshot {
            identity: identity.to_string(),
            name: "same display name".to_string(),
            nominal_sample_rate_hz: Some(rate),
        }
    }

    #[test]
    fn route_observer_distinguishes_identity_and_nominal_rate_but_coalesces_duplicates() {
        let mut observer = DefaultRouteDiagnostics::new(Some(route("speaker", 44_100)));
        assert!(
            observer
                .observe(Some(route("speaker", 44_100)), 44_100, 96_000)
                .is_none()
        );
        // Identical display names must not hide a real device change.
        assert!(
            observer
                .observe(Some(route("headphone", 48_000)), 44_100, 96_000)
                .is_some()
        );
        assert!(
            observer
                .observe(Some(route("headphone", 48_000)), 44_100, 96_000)
                .is_none()
        );
        assert!(
            observer
                .observe(Some(route("headphone", 44_100)), 44_100, 96_000)
                .is_some()
        );
    }

    #[test]
    fn unavailable_route_is_not_replaced_by_the_old_device_or_stream_rate() {
        let mut observer = DefaultRouteDiagnostics::new(Some(route("headphone", 48_000)));
        let message = observer.observe(None, 44_100, 96_000).unwrap();
        assert!(message.contains("system_default_device_now=\"unknown\""));
        assert!(message.contains("device_nominal_sample_rate_hz=unknown"));
        assert!(observer.observe(None, 44_100, 96_000).is_none());
        assert!(
            observer
                .observe(Some(route("headphone", 48_000)), 44_100, 96_000)
                .is_some()
        );
    }
}
