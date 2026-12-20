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
    Ok(json!({"items": super::artist_memory::tracks(&data(bytes)?)}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: PageQuery,
) -> Result<Vec<u8>, ApiError> {
    q.validate()?;
    let params = BTreeMap::from([
        ("singer_id".into(), q.id.to_string()),
        ("page".into(), q.page.to_string()),
        ("page_size".into(), q.page_size.to_string()),
    ]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::Gateway,
            "/lstatistics2/v1/singer_memory/listened",
            params,
            None,
        )
        .await?,
    )?)
}
