use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    let points = rows(&d["lists"])
        .iter()
        .map(|v| json!({"timestamp": number(&v["date"]), "index": v["exponent"]}))
        .collect::<Vec<_>>();
    Ok(json!({"points": points, "count": number(&d["count"])}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let mut params = super::song_exponent::web_params(identity);
    params.insert("mixsongid".into(), id.to_string());
    params.insert("lastday".into(), "30".into());
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::WebGateway,
            "/count/v1/audio/exponent",
            params,
            None,
        )
        .await?,
    )?)
}
