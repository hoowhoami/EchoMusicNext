//! Concept favorites. POST credentials are body-only. CDN requests sign the
//! already escaped data string and must not pass it through form encoding twice.
use crate::{
    error::ApiError,
    util::{
        relation,
        request::{self, ApiClient, Endpoint, Identity, Origin},
        signature, youth_history,
    },
};
use serde_json::Value;
use std::collections::BTreeMap;

pub async fn post(
    client: &ApiClient,
    identity: &Identity,
    tag: &str,
    hash: &str,
    body: Vec<u8>,
) -> Result<Vec<u8>, ApiError> {
    relation::require_account(identity)?;
    let mut params = youth_history::common(identity, request::unix_seconds()?);
    params.insert("signature".into(), signature::android(&params, &body));
    send(
        client,
        identity,
        Origin::Gateway,
        &format!("/recentcollect/classification_youth/v1/{tag}"),
        (tag, hash),
        params,
        body,
    )
    .await
}

pub fn signed_query(fields: &[(&str, String)]) -> String {
    let mut params = BTreeMap::from([
        ("appid".into(), "3116".into()),
        ("clientver".into(), "11621".into()),
    ]);
    for (key, value) in fields {
        params.insert((*key).into(), value.clone());
    }
    let signature = signature::android(&params, &[]);
    let query = params
        .iter()
        .map(|(k, v)| format!("{k}={v}"))
        .collect::<Vec<_>>()
        .join("&");
    format!("{query}&signature={signature}")
}

pub async fn send(
    client: &ApiClient,
    identity: &Identity,
    origin: Origin,
    path: &str,
    (tag, hash): (&str, &str),
    params: BTreeMap<String, String>,
    body: Vec<u8>,
) -> Result<Vec<u8>, ApiError> {
    let ua = format!("Android16-1070-11621-130-0-{tag}");
    let user = identity.userid.to_string();
    let mut headers = vec![
        ("User-Agent", ua.as_str()),
        ("KG-THash", hash),
        ("KG-RC", "1"),
        ("KG-Rec", "1"),
        ("KG-RFB", "0"),
    ];
    if identity.userid != 0 {
        headers.push(("KG-FAKE", &user));
    }
    let time = request::unix_seconds()?.to_string();
    let method = if body.is_empty() {
        headers.extend([("clienttime", time.as_str()), ("uuid", "-")]);
        if matches!(origin, Origin::AudioExtend) {
            headers.push(("KG-TID", "700"));
        }
        reqwest::Method::GET
    } else {
        headers.push(("Content-Type", "application/json;charset=utf-8"));
        reqwest::Method::POST
    };
    client
        .request_discovery(
            identity,
            Endpoint {
                origin,
                path,
                method,
                params,
                body,
                headers: &headers,
                router: None,
            },
        )
        .await
}

pub fn data(bytes: &[u8]) -> Result<Value, ApiError> {
    let wire: crate::util::response::ErrcodeEnvelope<Value> = request::decode(bytes)?;
    request::success(wire.status, wire.errcode)?;
    if wire.data["downgrade"].as_i64().is_some_and(|v| v != 0) {
        return Err(ApiError::new("business", "智能分类暂不可用，请稍后重试"));
    }
    Ok(wire.data)
}
pub fn id(value: &Value) -> Option<String> {
    value
        .as_str()
        .map(str::to_owned)
        .or_else(|| value.as_u64().map(|n| n.to_string()))
}
