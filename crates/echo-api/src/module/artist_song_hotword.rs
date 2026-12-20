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
    let words = rows(&d["list"])
        .iter()
        .map(|v| json!({"word": v["word"], "frequency": number(&v["freq"])}))
        .collect::<Vec<_>>();
    Ok(json!({
        "words": words,
        "source_count": number(&d["singer"]["source_cnt"]),
        "provider_extension": d
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let params = BTreeMap::from([("singer_id".into(), id.to_string())]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::MiniYueku,
            "/v1/singer/word_freq",
            params,
            Some(vec![]),
        )
        .await?,
    )?)
}
