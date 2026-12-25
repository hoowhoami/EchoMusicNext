//! Account-independent POST through the application's loopback CONNECT bridge.
//! No API credentials, plugin interceptors, redirects or transport-level retries.
use crate::{EchoResult, EchoRuntime, Request};
use base64::{Engine, engine::general_purpose::STANDARD};
use rustls::{
    ClientConfig, PeerIncompatible,
    client::{EchConfig, EchMode},
    crypto::aws_lc_rs,
};
use rustls_platform_verifier::BuilderVerifierExt;
use std::{
    error::Error,
    ffi::c_void,
    panic::{AssertUnwindSafe, catch_unwind},
    time::Duration,
};

const LIMIT: usize = 1024 * 1024;

#[derive(serde::Deserialize)]
pub(super) struct Post {
    url: String,
    port: u16,
    timeout_ms: u32,
    config: String,
    body_base64: String,
    content_type: Option<String>,
    user_agent: String,
}

// Only an authenticated TLS rejection before HTTP may trigger a new DNS lookup.
// Never replay an ambiguous timeout, disconnect or HTTP failure.
fn rejected(mut err: &(dyn Error + 'static)) -> bool {
    loop {
        if matches!(
            err.downcast_ref::<rustls::Error>(),
            Some(rustls::Error::PeerIncompatible(
                PeerIncompatible::ServerRejectedEncryptedClientHello(_)
            ))
        ) {
            return true;
        }
        if let Some(inner) = err
            .downcast_ref::<std::io::Error>()
            .and_then(|e| e.get_ref())
        {
            err = inner;
        } else if let Some(inner) = err.source() {
            err = inner;
        } else {
            return false;
        }
    }
}

fn build_post(
    client: &reqwest::Client,
    url: reqwest::Url,
    body: Vec<u8>,
    content_type: Option<String>,
) -> Result<reqwest::Request, &'static str> {
    let mut request = client.post(url).body(body);
    if let Some(value) = content_type {
        request = request.header(reqwest::header::CONTENT_TYPE, value);
    }
    request.build().map_err(|_| "invalid")
}

fn parse_config(list: Vec<u8>) -> Result<EchConfig, &'static str> {
    EchConfig::new(list.into(), aws_lc_rs::hpke::ALL_SUPPORTED_SUITES).map_err(|_| "config")
}

/// Check a DNS candidate before it wins the resolver race. No I/O or runtime needed.
/// # Safety
/// The caller lends a readable buffer of `len` bytes for the duration of this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn echo_ech_config_supported(input: *const u8, len: usize) -> bool {
    if input.is_null() || len == 0 || len > u16::MAX as usize {
        return false;
    }
    catch_unwind(|| {
        // SAFETY: the caller guarantees a readable buffer until return.
        parse_config(unsafe { std::slice::from_raw_parts(input, len) }.to_vec()).is_ok()
    })
    .unwrap_or(false)
}

impl Post {
    async fn send(self) -> Result<Vec<u8>, &'static str> {
        let url = reqwest::Url::parse(&self.url).map_err(|_| "invalid")?;
        if url.scheme() != "https"
            || url.domain().is_none()
            || url.port().is_some()
            || !url.username().is_empty()
            || url.password().is_some()
            || url.fragment().is_some()
            || self.port == 0
            || !(1..=30000).contains(&self.timeout_ms)
            || self.config.len() > 90_000
        {
            return Err("invalid");
        }
        let body = STANDARD.decode(self.body_base64).map_err(|_| "invalid")?;
        if body.len() > LIMIT {
            return Err("limit");
        }
        let list = STANDARD.decode(self.config).map_err(|_| "config")?;
        let ech = parse_config(list)?;
        let mut tls = ClientConfig::builder_with_provider(aws_lc_rs::default_provider().into())
            .with_ech(EchMode::Enable(ech))
            .map_err(|_| "config")?
            .with_platform_verifier()
            .map_err(|_| "verifier")?
            .with_no_client_auth();
        tls.alpn_protocols = vec![b"http/1.1".to_vec()];
        let proxy = reqwest::Proxy::https(format!("http://127.0.0.1:{}", self.port))
            .map_err(|_| "proxy")?;
        let client = reqwest::Client::builder()
            .https_only(true)
            .no_proxy()
            .proxy(proxy)
            .tls_backend_preconfigured(tls)
            .redirect(reqwest::redirect::Policy::none())
            .retry(reqwest::retry::never())
            .timeout(Duration::from_millis(self.timeout_ms.into()))
            .user_agent(self.user_agent)
            .build()
            .map_err(|_| "client")?;
        let request = build_post(&client, url, body, self.content_type)?;
        let mut response = client.execute(request).await.map_err(|e| {
            if e.is_connect() && rejected(&e) {
                "rejected"
            } else if e.is_timeout() {
                "timeout"
            } else {
                "transport"
            }
        })?;
        let mut result = response.status().as_u16().to_be_bytes().to_vec();
        while let Some(chunk) = response.chunk().await.map_err(|_| "read")? {
            if result.len() + chunk.len() > LIMIT + 2 {
                return Err("limit");
            }
            result.extend_from_slice(&chunk);
        }
        Ok(result)
    }

    // Two-byte big-endian HTTP status, or zero followed by a fixed diagnostic.
    pub(super) async fn execute(self) -> Vec<u8> {
        self.send().await.unwrap_or_else(|code| {
            let mut bytes = vec![0, 0];
            bytes.extend_from_slice(code.as_bytes());
            bytes
        })
    }
}

/// Submit a required-ECH HTTPS POST. The result begins with a big-endian u16
/// HTTP status. Zero indicates a transport error followed by a diagnostic code.
/// # Safety
/// Input is copied before return. Runtime, callback and context have the same
/// lifetime and drain requirements as echo_runtime_submit.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn echo_runtime_ech_post(
    runtime: *const EchoRuntime,
    input: *const u8,
    len: usize,
    callback: Option<unsafe extern "C" fn(*mut c_void, *const EchoResult)>,
    context: *mut c_void,
) -> u64 {
    catch_unwind(AssertUnwindSafe(|| {
        if runtime.is_null() || input.is_null() || len == 0 || len > 2 * LIMIT {
            return 0;
        }
        let Some(callback) = callback else { return 0 };
        // SAFETY: the caller supplies a live runtime and a readable input.
        let Ok(post) = serde_json::from_slice(unsafe { std::slice::from_raw_parts(input, len) })
        else {
            return 0;
        };
        unsafe { &*runtime }.enqueue(Request::Ech(post), 0, callback, context as usize, None)
    }))
    .unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unusable_dns_candidates_cannot_win() {
        let unknown = [0u8, 5, 0xff, 0xff, 0, 1, 0];
        // SAFETY: invalid lengths and null pointers are rejected before reading.
        unsafe {
            assert!(!echo_ech_config_supported(std::ptr::null(), 0));
            assert!(!echo_ech_config_supported(unknown.as_ptr(), unknown.len()));
            assert!(!echo_ech_config_supported(unknown.as_ptr(), 1));
        }
    }

    #[tokio::test]
    async fn request_preserves_content_type_and_opaque_body() {
        let client = reqwest::Client::builder().no_proxy().build().unwrap();
        let url = reqwest::Url::parse("https://example.invalid/").unwrap();
        let body = vec![0, 255, 0, 128];
        for value in [
            None,
            Some("application/json"),
            Some("text/plain; charset=utf-8"),
            Some("application/octet-stream"),
        ] {
            let request =
                build_post(&client, url.clone(), body.clone(), value.map(str::to_owned)).unwrap();
            assert_eq!(
                request
                    .headers()
                    .get(reqwest::header::CONTENT_TYPE)
                    .map(|v| v.to_str().unwrap()),
                value
            );
            assert_eq!(request.body().unwrap().as_bytes(), Some(body.as_slice()));
        }
        assert!(
            build_post(
                &client,
                url,
                body,
                Some("invalid\r\nX-Foo: value".to_string())
            )
            .is_err()
        );
    }

    #[test]
    fn only_explicit_ech_rejection_permits_refresh() {
        let rejection = rustls::Error::PeerIncompatible(
            PeerIncompatible::ServerRejectedEncryptedClientHello(None),
        );
        assert!(rejected(&std::io::Error::other(rejection)));
        assert!(!rejected(&std::io::Error::from(
            std::io::ErrorKind::UnexpectedEof
        )));
        assert!(!rejected(&rustls::Error::General("rejected".into())));
    }
}
