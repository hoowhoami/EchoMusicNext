//! Accepted-play adds and explicit deletion tombstones use the same signed log.
//! The host owns batching, mutation results and explicit retry; uncertain writes
//! are never automatically replayed.
use crate::{
    error::ApiError,
    util::{
        relation,
        request::{self, ApiClient, Identity},
        youth_history,
    },
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    #[serde(default)]
    pub song_id: u64,
    #[serde(default)]
    pub song_ids: Vec<u64>,
    pub played_at: u64,
    #[serde(default = "add_operation")]
    pub operation: u8,
}
fn add_operation() -> u8 {
    1
}
fn request_body(identity: &Identity, q: Query) -> Result<Vec<u8>, ApiError> {
    if q.played_at == 0 || q.operation > 1 || (q.song_id != 0 && !q.song_ids.is_empty()) {
        return Err(ApiError::new("input", "听歌记录无效"));
    }
    let ids = if q.song_ids.is_empty() {
        vec![q.song_id]
    } else {
        q.song_ids
    };
    if ids.is_empty() || ids.len() > 100 || ids.contains(&0) {
        return Err(ApiError::new("input", "每批听歌记录须为1至100首有效歌曲"));
    }
    let mut seen = std::collections::BTreeSet::new();
    let songs: Vec<_> = ids
        .into_iter()
        .filter(|id| seen.insert(*id))
        .map(|id| json!({"mxid":id,"ot":q.played_at,"pc":1,"op":q.operation}))
        .collect();
    request::encode(
        &json!({"songs":songs,"userid":identity.userid,"token":identity.token,"type":1}),
    )
}
#[derive(Serialize)]
pub struct Acceptance {
    pub accepted: bool,
    pub cursor: Option<String>,
    pub details: Value,
}
pub fn convert(bytes: &[u8]) -> Result<Acceptance, ApiError> {
    let data = youth_history::data(bytes)?;
    Ok(Acceptance {
        accepted: true,
        cursor: data["bp"].as_str().map(str::to_owned),
        details: data,
    })
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    relation::require_account(identity)?;
    let body = request_body(identity, q)?;
    // Adds and tombstones share one upstream log. Keep concurrent HTTP writes
    // from racing while the host submits bounded, sequential delete batches.
    let _write = client.history_writes.lock().await;
    let params = youth_history::common(identity, request::unix_seconds()?);
    let bytes = youth_history::send(
        client,
        identity,
        false,
        "/playhistory/youth/v1/upload_songs",
        reqwest::Method::POST,
        params,
        body,
        "HistoryCloudUploadSongsProtocol",
    )
    .await?;
    request::encode(&convert(&bytes)?)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn deletion_uses_the_same_signed_protocol_and_never_an_add() {
        let identity: Identity = serde_json::from_value(
            json!({"userid":12,"token":"fixture","mid":"test-mid","dfid":"test-dfid"}),
        )
        .unwrap();
        let query: Query = serde_json::from_value(
            json!({"song_ids":[123,456,123],"played_at":1700000000,"operation":0}),
        )
        .unwrap();
        let body: Value = serde_json::from_slice(&request_body(&identity, query).unwrap()).unwrap();
        assert_eq!(
            body["songs"],
            json!([{"mxid":123,"ot":1700000000,"pc":1,"op":0},{"mxid":456,"ot":1700000000,"pc":1,"op":0}])
        );
        let query: Query =
            serde_json::from_value(json!({"song_id":123,"played_at":1700000000})).unwrap();
        let body: Value = serde_json::from_slice(&request_body(&identity, query).unwrap()).unwrap();
        assert_eq!(body["songs"][0]["op"], 1);
    }
    #[test]
    fn business_failure_never_becomes_an_accepted_write() {
        let e = convert(br#"{"status":0,"error_code":20017}"#)
            .err()
            .unwrap();
        assert_eq!(e.code, Some(20017));
        assert_eq!(e.kind, "business"); // no endpoint-specific proof of expiry
    }
}
