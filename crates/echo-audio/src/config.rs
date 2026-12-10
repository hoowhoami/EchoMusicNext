use crate::device::normalize_device_name;
use crate::events::SpectrumOptions;
use crate::shared::{AudioSampleFormat, MixFormat};
use crate::stream::{self, StreamOptions};
use ffmpeg_audio::PacketCacheOptions;
use std::path::PathBuf;
use std::time::Duration;

const PACKET_CACHE_SEEK_REPLY_MARGIN: Duration = Duration::from_millis(500);

const DEFAULT_BUFFER_SECS: f64 = 0.2;
const MAX_BUFFER_SECS: f64 = 10.0;
const DEFAULT_DEMUXER_READAHEAD_SECS: f64 = 1.0;
const DEFAULT_CACHE_SECS: f64 = 3_600_000.0;
const MAX_CACHE_SECS: f64 = 3_600_000.0;
const DEFAULT_CACHE_PAUSE: bool = true;
const DEFAULT_CACHE_PAUSE_WAIT_SECS: f64 = 1.0;
const DEFAULT_DEMUXER_MAX_BYTES: usize = 150 * 1024 * 1024;
const DEFAULT_DEMUXER_MAX_BACK_BYTES: usize = 50 * 1024 * 1024;
const MAX_DEMUXER_BYTES: usize = 4 * 1024 * 1024 * 1024;
const DEFAULT_NETWORK_TIMEOUT_SECS: f64 = 60.0;
const DEFAULT_PLAYBACK_STALL_TIMEOUT_SECS: f64 = 8.0;
const MIN_AUDIO_SAMPLE_RATE: u32 = 8_000;
const MAX_AUDIO_SAMPLE_RATE: u32 = 768_000;
const MIN_FULL_BAND_MIX_SAMPLE_RATE: u32 = 44_100;

#[derive(serde::Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PlayerConfigOptions {
    pub audio_buffer_secs: Option<f64>,
    pub audio_samplerate: Option<String>,
    pub audio_channels: Option<String>,
    pub audio_format: Option<String>,
    pub gapless_audio: Option<String>,
    pub demuxer_readahead_secs: Option<f64>,
    pub cache: Option<String>,
    pub cache_secs: Option<f64>,
    pub cache_pause: Option<bool>,
    pub cache_on_disk: Option<bool>,
    pub demuxer_cache_dir: Option<String>,
    pub cache_pause_wait_secs: Option<f64>,
    pub demuxer_max_bytes: Option<f64>,
    pub demuxer_max_back_bytes: Option<f64>,
    pub network_timeout_secs: Option<f64>,
    pub playback_stall_timeout_secs: Option<f64>,
    pub http_proxy: Option<String>,
    pub http_user_agent: Option<String>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CacheMode {
    Auto,
    Yes,
    No,
}

impl CacheMode {
    fn from_option(value: Option<String>) -> Self {
        match value.as_deref().map(str::trim).map(str::to_ascii_lowercase) {
            Some(value) if value == "yes" || value == "true" || value == "1" => Self::Yes,
            Some(value) if value == "no" || value == "false" || value == "0" => Self::No,
            _ => Self::Auto,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AudioSampleratePolicy {
    Auto,
    Fixed(u32),
}

impl AudioSampleratePolicy {
    fn from_option(value: Option<String>) -> Self {
        let Some(value) = value else {
            return Self::Auto;
        };
        let normalized = value.trim().to_ascii_lowercase();
        if normalized.is_empty() || normalized == "auto" {
            return Self::Auto;
        }
        normalized
            .parse::<u32>()
            .ok()
            .filter(|rate| (MIN_AUDIO_SAMPLE_RATE..=MAX_AUDIO_SAMPLE_RATE).contains(rate))
            .map(Self::Fixed)
            .unwrap_or(Self::Auto)
    }

    pub fn resolve(self, source_sample_rate: u32, output_sample_rate: Option<u32>) -> u32 {
        match self {
            Self::Auto => output_sample_rate
                .filter(|rate| *rate >= MIN_FULL_BAND_MIX_SAMPLE_RATE)
                .unwrap_or(source_sample_rate)
                .max(1),
            Self::Fixed(sample_rate) => sample_rate.max(1),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AudioChannelPolicy {
    AutoSafe,
    Auto,
    Stereo,
    Mono,
    Fixed(usize),
}

impl AudioChannelPolicy {
    fn from_option(value: Option<String>) -> Self {
        let Some(value) = value else {
            return Self::AutoSafe;
        };
        let normalized = value.trim().to_ascii_lowercase();
        match normalized.as_str() {
            "" | "auto-safe" => Self::AutoSafe,
            "auto" => Self::Auto,
            "stereo" | "2" => Self::Stereo,
            "mono" | "1" => Self::Mono,
            _ => normalized
                .parse::<usize>()
                .ok()
                .filter(|channels| (1..=8).contains(channels))
                .map(Self::Fixed)
                .unwrap_or(Self::AutoSafe),
        }
    }

    pub fn resolve_engine_channels(self, source_channels: usize, requires_stereo: bool) -> usize {
        if requires_stereo {
            return 2;
        }
        match self {
            Self::AutoSafe => source_channels.max(1).min(2),
            Self::Auto => source_channels.max(1).min(8),
            Self::Stereo => 2,
            Self::Mono => 1,
            Self::Fixed(channels) => channels.clamp(1, 8),
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AudioFormatPolicy {
    Auto,
    F32,
    S16,
    S32,
}

impl AudioFormatPolicy {
    fn from_option(value: Option<String>) -> Self {
        match value
            .as_deref()
            .map(str::trim)
            .map(str::to_ascii_lowercase)
            .as_deref()
        {
            Some("f32") | Some("float") => Self::F32,
            Some("s16") | Some("i16") => Self::S16,
            Some("s32") | Some("i32") => Self::S32,
            _ => Self::Auto,
        }
    }

    pub fn resolve_output_format(self, source_format: AudioSampleFormat) -> AudioSampleFormat {
        match self {
            Self::Auto => source_format,
            Self::F32 => AudioSampleFormat::F32,
            Self::S16 => AudioSampleFormat::S16,
            Self::S32 => AudioSampleFormat::S32,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GaplessAudioPolicy {
    No,
    Weak,
    Yes,
}

impl GaplessAudioPolicy {
    fn from_option(value: Option<String>) -> Self {
        match value
            .as_deref()
            .map(str::trim)
            .map(str::to_ascii_lowercase)
            .as_deref()
        {
            Some("no") | Some("false") | Some("0") => Self::No,
            Some("yes") | Some("true") | Some("1") => Self::Yes,
            Some("weak") => Self::Weak,
            _ => Self::Weak,
        }
    }

    /// Compare the effective target rate/channels before device negotiation.
    /// Shared auto uses the existing system mix rate; exclusive auto follows the source.
    /// All sample formats in this engine are PCM and
    /// mutually convertible, so a bit-depth change alone does not reopen output.
    pub(crate) fn reuses_output(self, current: MixFormat, next: MixFormat) -> bool {
        match self {
            Self::No => false,
            Self::Weak => {
                current.sample_rate == next.sample_rate && current.channels == next.channels
            }
            Self::Yes => true,
        }
    }
}

#[derive(Clone, Debug)]
pub struct PlayerConfig {
    pub audio_buffer_secs: f64,
    pub audio_samplerate: AudioSampleratePolicy,
    pub audio_channels: AudioChannelPolicy,
    pub audio_format: AudioFormatPolicy,
    pub gapless_audio: GaplessAudioPolicy,
    pub demuxer_readahead_secs: f64,
    pub cache: CacheMode,
    pub cache_secs: f64,
    pub cache_pause: bool,
    pub cache_on_disk: bool,
    pub demuxer_cache_dir: Option<PathBuf>,
    pub cache_pause_wait_secs: f64,
    pub demuxer_max_bytes: usize,
    pub demuxer_max_back_bytes: usize,
    pub network_timeout_secs: f64,
    pub playback_stall_timeout_secs: f64,
    pub http_proxies: Vec<Option<String>>,
    pub http_user_agent: String,
    pub audio_device: String,
    pub exclusive_output: bool,
}

impl Default for PlayerConfig {
    fn default() -> Self {
        Self {
            audio_buffer_secs: DEFAULT_BUFFER_SECS,
            audio_samplerate: AudioSampleratePolicy::Auto,
            audio_channels: AudioChannelPolicy::AutoSafe,
            audio_format: AudioFormatPolicy::Auto,
            gapless_audio: GaplessAudioPolicy::Weak,
            demuxer_readahead_secs: DEFAULT_DEMUXER_READAHEAD_SECS,
            cache: CacheMode::Auto,
            cache_secs: DEFAULT_CACHE_SECS,
            cache_pause: DEFAULT_CACHE_PAUSE,
            cache_on_disk: true,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: DEFAULT_CACHE_PAUSE_WAIT_SECS,
            demuxer_max_bytes: DEFAULT_DEMUXER_MAX_BYTES,
            demuxer_max_back_bytes: DEFAULT_DEMUXER_MAX_BACK_BYTES,
            network_timeout_secs: DEFAULT_NETWORK_TIMEOUT_SECS,
            playback_stall_timeout_secs: DEFAULT_PLAYBACK_STALL_TIMEOUT_SECS,
            http_proxies: vec![None],
            http_user_agent: String::new(),
            audio_device: "auto".to_string(),
            exclusive_output: false,
        }
    }
}

impl PlayerConfig {
    pub fn from_options(options: Option<PlayerConfigOptions>) -> Self {
        let mut config = Self::default();
        if let Some(options) = options {
            if let Some(enabled) = options.cache_on_disk {
                config.cache_on_disk = enabled;
            }
            config.demuxer_cache_dir = options
                .demuxer_cache_dir
                .filter(|path| !path.is_empty())
                .map(PathBuf::from);
            if let Some(value) = options.audio_buffer_secs {
                config.audio_buffer_secs =
                    finite_clamp(value, 0.0, MAX_BUFFER_SECS, DEFAULT_BUFFER_SECS);
            }
            config.audio_samplerate = AudioSampleratePolicy::from_option(options.audio_samplerate);
            config.audio_channels = AudioChannelPolicy::from_option(options.audio_channels);
            config.audio_format = AudioFormatPolicy::from_option(options.audio_format);
            config.gapless_audio = GaplessAudioPolicy::from_option(options.gapless_audio);
            if let Some(value) = options.demuxer_readahead_secs {
                config.demuxer_readahead_secs =
                    finite_clamp(value, 0.0, MAX_CACHE_SECS, DEFAULT_DEMUXER_READAHEAD_SECS);
            }
            config.cache = CacheMode::from_option(options.cache);
            if let Some(value) = options.cache_secs {
                config.cache_secs = finite_clamp(value, 0.0, MAX_CACHE_SECS, DEFAULT_CACHE_SECS);
            }
            if let Some(value) = options.cache_pause {
                config.cache_pause = value;
            }
            if let Some(value) = options.cache_pause_wait_secs {
                config.cache_pause_wait_secs =
                    finite_clamp(value, 0.0, MAX_CACHE_SECS, DEFAULT_CACHE_PAUSE_WAIT_SECS);
            }
            if let Some(value) = options.demuxer_max_bytes {
                config.demuxer_max_bytes = bytes_from_number(value);
            }
            if let Some(value) = options.demuxer_max_back_bytes {
                config.demuxer_max_back_bytes = bytes_from_number(value);
            }
            if let Some(value) = options.network_timeout_secs {
                config.network_timeout_secs =
                    finite_clamp(value, 1.0, 300.0, DEFAULT_NETWORK_TIMEOUT_SECS);
            }
            if let Some(value) = options.playback_stall_timeout_secs {
                let value = finite_or(value, DEFAULT_PLAYBACK_STALL_TIMEOUT_SECS);
                config.playback_stall_timeout_secs = if value <= 0.0 {
                    0.0
                } else {
                    value.clamp(1.0, 60.0)
                };
            }
            if let Some(value) = options.http_proxy {
                let trimmed = value.trim();
                if !trimmed.is_empty() {
                    config.http_proxies = vec![Some(trimmed.to_string())];
                }
            }
            if let Some(value) = options.http_user_agent {
                config.http_user_agent = normalize_http_user_agent(&value).unwrap_or_default();
            }
        }
        config
    }

    pub fn set_audio_device(&mut self, value: &str) {
        self.audio_device = normalize_device_name(value);
    }

    pub fn resolve_initial_mix_sample_rate(
        &self,
        source_sample_rate: u32,
        output_sample_rate: Option<u32>,
    ) -> u32 {
        // Shared streams follow the system mix format. Exclusive streams negotiate
        // from the source (or an explicit fixed rate), not the device's default.
        let output_sample_rate = output_sample_rate.filter(|_| !self.exclusive_output);
        self.audio_samplerate
            .resolve(source_sample_rate, output_sample_rate)
    }

    pub fn resolve_mix_channels(&self, source_channels: usize, requires_stereo: bool) -> usize {
        self.audio_channels
            .resolve_engine_channels(source_channels, requires_stereo)
    }

    pub(crate) fn gapless_filter_format(
        &self,
        source_sample_rate: u32,
        source_channels: usize,
        requires_stereo: bool,
        output_sample_rate: Option<u32>,
    ) -> MixFormat {
        MixFormat::f32(
            self.resolve_initial_mix_sample_rate(source_sample_rate, output_sample_rate),
            self.resolve_mix_channels(source_channels, requires_stereo),
        )
    }

    pub fn resolve_output_sample_format(
        &self,
        source_format: AudioSampleFormat,
    ) -> AudioSampleFormat {
        self.audio_format.resolve_output_format(source_format)
    }

    #[cfg(test)]
    pub fn packet_cache_options(&self) -> PacketCacheOptions {
        self.packet_cache_options_for_duration(
            self.demuxer_readahead_secs,
            false,
            Duration::from_secs(2),
        )
    }

    pub fn packet_cache_options_for_url(&self, url: &str) -> PacketCacheOptions {
        let cache_enabled = self.cache_enabled_for_url(url);
        self.packet_cache_options_for_duration(
            self.readahead_secs_for_url(url),
            cache_enabled,
            self.seek_timeout_for_url(url)
                .saturating_sub(PACKET_CACHE_SEEK_REPLY_MARGIN),
        )
    }

    pub(crate) fn seek_timeout_for_url(&self, url: &str) -> Duration {
        if stream::is_network_url(url) {
            Duration::from_secs_f64(finite_or(self.network_timeout_secs, 15.0).clamp(2.0, 15.0))
        } else {
            Duration::from_secs(2)
        }
    }

    fn readahead_secs_for_url(&self, url: &str) -> f64 {
        if self.cache_enabled_for_url(url) {
            self.cache_secs.max(self.demuxer_readahead_secs)
        } else {
            self.demuxer_readahead_secs
        }
    }

    fn cache_enabled_for_url(&self, url: &str) -> bool {
        match self.cache {
            CacheMode::Auto => stream::is_network_url(url),
            CacheMode::Yes => true,
            CacheMode::No => false,
        }
    }

    fn packet_cache_options_for_duration(
        &self,
        cache_secs: f64,
        cache_enabled: bool,
        seek_timeout: Duration,
    ) -> PacketCacheOptions {
        let max_back_bytes = if cache_enabled {
            self.demuxer_max_back_bytes
        } else {
            0
        };
        PacketCacheOptions::new(
            self.demuxer_max_bytes,
            max_back_bytes,
            Duration::from_secs_f64(cache_secs.max(0.0)),
        )
        .with_donate_forward_budget(cache_enabled)
        .with_disk_cache(
            self.cache_on_disk && cache_enabled,
            self.demuxer_cache_dir.clone(),
        )
        .with_disk_cache_error_handler(|error| crate::log::warn(error))
        .with_seek_timeout(seek_timeout)
        .with_pause_wait(
            (cache_enabled && self.cache_pause)
                .then(|| Duration::from_secs_f64(self.cache_pause_wait_secs.max(0.0))),
        )
    }

    pub fn stream_options(&self) -> StreamOptions {
        StreamOptions {
            network_timeout: Duration::from_secs_f64(finite_clamp(
                self.network_timeout_secs,
                1.0,
                300.0,
                DEFAULT_NETWORK_TIMEOUT_SECS,
            )),
            http_proxies: self.http_proxies.clone(),
            user_agent: self.http_user_agent.clone(),
            startup_budget: None,
            trace_sequence: None,
        }
    }
}

/// A bounded single HTTP header value, shared by startup and runtime configuration.
pub fn normalize_http_user_agent(value: &str) -> Result<String, String> {
    if value.len() > 512 || !value.bytes().all(|byte| (0x20..=0x7e).contains(&byte)) {
        return Err("User-Agent must contain at most 512 printable ASCII characters".to_string());
    }
    Ok(value.trim().to_string())
}

pub(crate) fn finite_or(value: f64, default: f64) -> f64 {
    if value.is_finite() { value } else { default }
}

fn finite_clamp(value: f64, min: f64, max: f64, default: f64) -> f64 {
    finite_or(value, default).clamp(min, max)
}

fn bytes_from_number(value: f64) -> usize {
    if !value.is_finite() {
        return DEFAULT_DEMUXER_MAX_BYTES;
    }
    value.round().clamp(0.0, MAX_DEMUXER_BYTES as f64) as usize
}

#[cfg(test)]
mod tests {
    #[test]
    fn disk_cache_defaults_on_and_follows_cache_mode_and_explicit_disable() {
        let defaults = PlayerConfig::default();
        assert!(defaults.cache_on_disk);
        assert!(
            defaults
                .packet_cache_options_for_url("https://example.test/a.flac")
                .disk_cache
        );
        assert!(
            !defaults
                .packet_cache_options_for_url("file:///tmp/a.flac")
                .disk_cache
        );
        for (cache, disk, expected) in [
            ("no", true, false),
            ("yes", true, true),
            ("yes", false, false),
        ] {
            let options = serde_json::from_value(serde_json::json!({
                "cache": cache, "cache_on_disk": disk, "demuxer_cache_dir": "/tmp/音频缓存"
            }))
            .unwrap();
            let config = PlayerConfig::from_options(Some(options));
            let packet = config.packet_cache_options_for_url("https://example.test/a.flac");
            assert_eq!(packet.disk_cache, expected);
            assert_eq!(
                packet.cache_directory.as_deref(),
                Some(std::path::Path::new("/tmp/音频缓存"))
            );
        }
    }
    use super::*;

    #[test]
    fn http_user_agent_is_bounded_and_included_in_reader_snapshots() {
        for invalid in ["bad\r\nX-Injected: yes", "bad\tvalue", "中文", "\0"] {
            assert!(normalize_http_user_agent(invalid).is_err());
        }
        assert!(normalize_http_user_agent(&"a".repeat(513)).is_err());
        assert!(normalize_http_user_agent(&"a".repeat(512)).is_ok());
        assert!(normalize_http_user_agent(" ").unwrap().is_empty());
        assert!(
            PlayerConfig::default()
                .stream_options()
                .user_agent
                .is_empty()
        );
        let options = serde_json::from_str(r#"{"http_user_agent":" Custom/2.0 "}"#).unwrap();
        let mut config = PlayerConfig::from_options(Some(options));
        let old = config.stream_options();
        assert_eq!(old.user_agent, "Custom/2.0");
        config.http_user_agent = "New/3.0".to_string();
        assert_eq!(old.user_agent, "Custom/2.0");
        assert_eq!(config.stream_options().user_agent, "New/3.0");
    }

    #[test]
    fn qt_startup_options_reach_the_actual_decoder_and_output_config() {
        // Host/native configuration, not an upstream music API sample.
        let options: PlayerConfigOptions = serde_json::from_str(
            r#"{
            "audio_buffer_secs":0.35,"audio_samplerate":"44100",
            "audio_channels":"mono","audio_format":"s16","gapless_audio":"no",
            "cache":"yes","cache_secs":120,"cache_pause":false,
            "demuxer_max_bytes":268959744,"demuxer_max_back_bytes":10485760,
            "cache_pause_wait_secs":0.7,"playback_stall_timeout_secs":0
        }"#,
        )
        .unwrap();
        let config = PlayerConfig::from_options(Some(options));
        assert_eq!(config.audio_buffer_secs, 0.35);
        assert_eq!(config.audio_samplerate, AudioSampleratePolicy::Fixed(44100));
        assert_eq!(config.cache, CacheMode::Yes);
        assert!(!config.cache_pause);
        assert_eq!(config.demuxer_max_bytes, 268959744);
        assert_eq!(config.demuxer_max_back_bytes, 10485760);
        assert_eq!(config.cache_pause_wait_secs, 0.7);
        assert_eq!(config.playback_stall_timeout_secs, 0.0);
        assert!(
            serde_json::from_str::<PlayerConfigOptions>(r#"{"audio_buffer_secs":"bad"}"#).is_err()
        );
        assert!(serde_json::from_str::<PlayerConfigOptions>(r#"{"unknown_setting":1}"#).is_err());
    }

    #[test]
    fn player_config_uses_expected_audio_and_cache_defaults() {
        let config = PlayerConfig::default();
        let packet_cache = config.packet_cache_options();

        assert_eq!(config.audio_buffer_secs, 0.2);
        assert_eq!(config.demuxer_readahead_secs, 1.0);
        assert_eq!(config.cache, CacheMode::Auto);
        assert_eq!(config.cache_secs, 3_600_000.0);
        assert!(config.cache_pause);
        assert_eq!(config.cache_pause_wait_secs, 1.0);
        assert_eq!(config.demuxer_max_bytes, 150 * 1024 * 1024);
        assert_eq!(config.demuxer_max_back_bytes, 50 * 1024 * 1024);
        assert_eq!(packet_cache.max_bytes, 150 * 1024 * 1024);
        assert_eq!(packet_cache.max_back_bytes, 0);
        assert_eq!(packet_cache.max_duration, Duration::from_secs(1));
        assert!(!packet_cache.donate_forward_budget);
        assert_eq!(
            config.stream_options().network_timeout,
            Duration::from_secs(60)
        );
    }

    #[test]
    fn player_config_replaces_non_finite_durations_with_defaults() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: Some(f64::NAN),
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: Some(f64::INFINITY),
            cache: None,
            cache_secs: Some(f64::NEG_INFINITY),
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: Some(f64::NAN),
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: Some(f64::NAN),
            playback_stall_timeout_secs: Some(f64::INFINITY),
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(config.audio_buffer_secs, DEFAULT_BUFFER_SECS);
        assert_eq!(
            config.demuxer_readahead_secs,
            DEFAULT_DEMUXER_READAHEAD_SECS
        );
        assert_eq!(config.cache_secs, DEFAULT_CACHE_SECS);
        assert_eq!(config.cache_pause_wait_secs, DEFAULT_CACHE_PAUSE_WAIT_SECS);
        assert_eq!(config.network_timeout_secs, DEFAULT_NETWORK_TIMEOUT_SECS);
        assert_eq!(
            config.playback_stall_timeout_secs,
            DEFAULT_PLAYBACK_STALL_TIMEOUT_SECS
        );
        assert_eq!(
            config.stream_options().network_timeout,
            Duration::from_secs_f64(DEFAULT_NETWORK_TIMEOUT_SECS)
        );
    }

    #[test]
    fn player_config_uses_larger_packet_cache_for_network_sources() {
        let config = PlayerConfig::default();

        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .max_duration,
            Duration::from_secs(1),
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .max_back_bytes,
            0,
        );
        assert!(
            !config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .donate_forward_budget
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .max_duration,
            Duration::from_secs(3_600_000),
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .max_back_bytes,
            50 * 1024 * 1024,
        );
        assert!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .donate_forward_budget
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .pause_wait,
            Some(Duration::from_secs(1)),
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .pause_wait,
            None,
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .seek_timeout,
            Duration::from_millis(1_500),
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .seek_timeout,
            Duration::from_millis(14_500),
        );
        let mut shorter_network_timeout = config.clone();
        shorter_network_timeout.network_timeout_secs = 5.0;
        assert_eq!(
            shorter_network_timeout.seek_timeout_for_url("https://example.test/music.flac"),
            Duration::from_secs(5),
        );
        assert_eq!(
            shorter_network_timeout
                .packet_cache_options_for_url("https://example.test/music.flac")
                .seek_timeout,
            Duration::from_millis(4_500),
        );

        let disabled = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: None,
            demuxer_readahead_secs: None,
            cache: Some("no".to_string()),
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(
            disabled
                .packet_cache_options_for_url("https://example.test/music.flac")
                .max_duration,
            Duration::from_secs(1),
        );
        assert_eq!(
            disabled
                .packet_cache_options_for_url("https://example.test/music.flac")
                .max_back_bytes,
            0,
        );
        assert_eq!(
            disabled
                .packet_cache_options_for_url("https://example.test/music.flac")
                .pause_wait,
            None,
        );
    }

    #[test]
    fn player_config_cache_yes_applies_cache_secs_to_local_sources() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: None,
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: Some(2.0),
            cache: Some("yes".to_string()),
            cache_secs: Some(30.0),
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .max_duration,
            Duration::from_secs(30),
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .max_back_bytes,
            50 * 1024 * 1024,
        );
        assert!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .donate_forward_budget
        );
        assert_eq!(
            config
                .packet_cache_options_for_url("file:///tmp/music.flac")
                .pause_wait,
            Some(Duration::from_secs(1)),
        );
    }

    #[test]
    fn player_config_accepts_small_output_buffer_and_short_readahead() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: Some(0.01),
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: Some(0.1),
            cache: Some("auto".to_string()),
            cache_secs: Some(0.1),
            cache_pause: Some(false),
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: Some(0.01),
            demuxer_max_bytes: Some(2.0),
            demuxer_max_back_bytes: Some(999.0),
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(config.audio_buffer_secs, 0.01);
        assert_eq!(config.demuxer_readahead_secs, 0.1);
        assert_eq!(config.cache_secs, 0.1);
        assert!(!config.cache_pause);
        assert_eq!(config.cache_pause_wait_secs, 0.01);
        assert_eq!(config.demuxer_max_bytes, 2);
        assert_eq!(config.demuxer_max_back_bytes, 999);
        assert_eq!(config.packet_cache_options().max_back_bytes, 0);
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .pause_wait,
            None,
        );
    }

    #[test]
    fn player_config_allows_zero_audio_buffer_and_readahead() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: Some(0.0),
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: Some(0.0),
            cache: Some("no".to_string()),
            cache_secs: Some(0.0),
            cache_pause: Some(false),
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: Some(0.0),
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(config.audio_buffer_secs, 0.0);
        assert_eq!(config.packet_cache_options().max_duration, Duration::ZERO);
        assert_eq!(
            config
                .packet_cache_options_for_url("https://example.test/music.flac")
                .max_duration,
            Duration::ZERO,
        );
    }

    #[test]
    fn player_config_allows_larger_output_buffer_for_high_latency_devices() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: Some(3.0),
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: None,
            cache: None,
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(config.audio_buffer_secs, 3.0);

        let clamped = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: Some(30.0),
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: None,
            cache: None,
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(clamped.audio_buffer_secs, MAX_BUFFER_SECS);
    }

    #[test]
    fn audio_samplerate_auto_prefers_full_band_output_rate_without_fixed_48000() {
        let config = PlayerConfig::default();

        assert_eq!(config.audio_samplerate, AudioSampleratePolicy::Auto);
        assert_eq!(
            config.resolve_initial_mix_sample_rate(44_100, Some(48_000)),
            48_000
        );
        assert_eq!(config.resolve_initial_mix_sample_rate(96_000, None), 96_000);
        assert_eq!(
            config.resolve_initial_mix_sample_rate(48_000, Some(16_000)),
            48_000
        );
    }

    #[test]
    fn exclusive_auto_follows_source_and_fixed_rate_still_wins() {
        let mut config = PlayerConfig {
            exclusive_output: true,
            ..PlayerConfig::default()
        };
        for source in [16_000, 44_100, 48_000, 96_000, 192_000] {
            for device in [None, Some(48_000), Some(192_000)] {
                assert_eq!(
                    config.resolve_initial_mix_sample_rate(source, device),
                    source
                );
            }
        }
        config.audio_samplerate = AudioSampleratePolicy::Fixed(96_000);
        assert_eq!(
            config.resolve_initial_mix_sample_rate(44_100, Some(48_000)),
            96_000
        );
    }

    #[test]
    fn shared_auto_continuity_compares_system_rate_while_exclusive_compares_source() {
        let mut config = PlayerConfig::default();
        let current = MixFormat::stereo_f32(48_000);
        let shared_next = config.gapless_filter_format(96_000, 2, false, Some(48_000));
        assert!(config.gapless_audio.reuses_output(current, shared_next));
        config.exclusive_output = true;
        let exclusive_next = config.gapless_filter_format(96_000, 2, false, Some(48_000));
        assert!(!config.gapless_audio.reuses_output(current, exclusive_next));
        config.gapless_audio = GaplessAudioPolicy::Yes;
        assert!(config.gapless_audio.reuses_output(current, exclusive_next));
    }

    #[test]
    fn audio_samplerate_can_be_fixed_explicitly() {
        let config = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: None,
            audio_samplerate: Some("48000".to_string()),
            audio_channels: None,
            audio_format: None,
            gapless_audio: None,
            demuxer_readahead_secs: None,
            cache: None,
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(
            config.audio_samplerate,
            AudioSampleratePolicy::Fixed(48_000)
        );
        assert_eq!(
            config.resolve_initial_mix_sample_rate(44_100, Some(96_000)),
            48_000
        );
    }

    #[test]
    fn audio_channels_default_to_auto_safe_but_stereo_dsp_wins() {
        let config = PlayerConfig::default();

        assert_eq!(config.audio_channels, AudioChannelPolicy::AutoSafe);
        assert_eq!(config.resolve_mix_channels(6, false), 2);
        assert_eq!(config.resolve_mix_channels(1, false), 1);
        assert_eq!(config.resolve_mix_channels(1, true), 2);
    }

    #[test]
    fn audio_format_defaults_to_source_format_but_can_be_fixed() {
        let default = PlayerConfig::default();
        assert_eq!(
            default.resolve_output_sample_format(AudioSampleFormat::S16),
            AudioSampleFormat::S16
        );

        let fixed = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: None,
            audio_samplerate: None,
            audio_channels: None,
            audio_format: Some("f32".to_string()),
            gapless_audio: None,
            demuxer_readahead_secs: None,
            cache: None,
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));
        assert_eq!(
            fixed.resolve_output_sample_format(AudioSampleFormat::S16),
            AudioSampleFormat::F32
        );
    }

    #[test]
    fn gapless_audio_policy_defaults_to_weak_and_accepts_no() {
        assert_eq!(
            PlayerConfig::default().gapless_audio,
            GaplessAudioPolicy::Weak
        );

        let disabled = PlayerConfig::from_options(Some(PlayerConfigOptions {
            audio_buffer_secs: None,
            audio_samplerate: None,
            audio_channels: None,
            audio_format: None,
            gapless_audio: Some("no".to_string()),
            demuxer_readahead_secs: None,
            cache: None,
            cache_secs: None,
            cache_pause: None,
            cache_on_disk: None,
            demuxer_cache_dir: None,
            cache_pause_wait_secs: None,
            demuxer_max_bytes: None,
            demuxer_max_back_bytes: None,
            network_timeout_secs: None,
            playback_stall_timeout_secs: None,
            http_proxy: None,
            http_user_agent: None,
        }));

        assert_eq!(disabled.gapless_audio, GaplessAudioPolicy::No);
    }
}

#[derive(Clone, Debug)]
pub struct SpectrumConfig {
    pub fft_size: usize,
    pub scale: String,
    pub bands: usize,
    pub fps: u32,
    pub min_frequency: f64,
    pub max_frequency: f64,
    pub smoothing: f64,
    pub include_waveform: bool,
}

impl Default for SpectrumConfig {
    fn default() -> Self {
        Self {
            fft_size: 2048,
            scale: "log".into(),
            bands: 64,
            fps: 30,
            min_frequency: 40.0,
            max_frequency: 16_000.0,
            smoothing: 0.6,
            include_waveform: false,
        }
    }
}

impl SpectrumConfig {
    pub fn from_options(options: Option<SpectrumOptions>) -> Self {
        let mut config = Self::default();
        if let Some(options) = options {
            if let Some(value) = options.fft_size {
                if [256, 512, 1024, 2048, 4096, 8192].contains(&value) {
                    config.fft_size = value as usize;
                }
            }
            if let Some(value) = options.scale {
                if ["linear", "log", "mel"].contains(&value.as_str()) {
                    config.scale = value;
                }
            }
            if let Some(value) = options.bands {
                config.bands = (value as usize).clamp(8, 512);
            }
            if let Some(value) = options.fps {
                config.fps = value.clamp(1, 120);
            }
            if let Some(value) = options.min_frequency {
                config.min_frequency = value.clamp(1.0, 20_000.0);
            }
            if let Some(value) = options.max_frequency {
                config.max_frequency = value.clamp(config.min_frequency + 1.0, 24_000.0);
            }
            if let Some(value) = options.smoothing {
                config.smoothing = value.clamp(0.0, 0.98);
            }
            if let Some(value) = options.include_waveform {
                config.include_waveform = value;
            }
        }
        config
    }
}
