use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    Ok(json!({
        "id": text(&d["mixsongid"]),
        "date": d["date"],
        "rank": number(&d["rank"]),
        "rank_change": d["rank_diff"],
        "index": d["exponent"],
        "index_change": text(&d["exponent_diff"]),
        "listeners": number(&d["listener_num"]),
        "new_listeners": d["listener_num_incr"],
        "provider_extension": d
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let params = BTreeMap::from([
        ("mixsongid".into(), id.to_string()),
        ("scid".into(), "0".into()),
    ]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::Gateway,
            "/count/v1/rank_audio/exponent",
            params,
            None,
        )
        .await?,
    )?)
}
pub(super) fn web_params(identity: &Identity) -> BTreeMap<String, String> {
    let mut params = BTreeMap::new();
    if identity.userid != 0 {
        params.insert("user_id".into(), identity.userid.to_string());
    }
    params
}
