use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;
// The preview and the paginated list carry the same per-version listening fact.
// The queried artist is not a complete credit list. Let metadata supply credits.
pub(super) fn tracks(list: &Value) -> Vec<Value> {
    rows(list)
        .iter()
        .map(|v| {
            json!({
                "id": text(&v["mixsongid"]),
                "title": v["name"],
                "hash": v["hash"],
                "metadata": {
                    "artist_listened": v["listened"].as_bool(),
                    "provider_extension": v
                }
            })
        })
        .collect()
}

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let mut d = data(bytes)?;
    let list = d
        .get_mut("listened_song_infos")
        .map(Value::take)
        .unwrap_or_default();
    Ok(json!({
        "items": tracks(&list),
        "stats": {
            "plays": number(&d["listen_total"]),
            "duration": number(&d["listen_duration"]),
            "percent": d["listen_percent"],
            "follow_days": number(&d["follow_day"]),
            "total": number(&d["song_total"]),
            "fans": number(&d["fans_num"]),
            "first_listen": d["milestone"]["first_listen_ts"],
            "followed_at": d["milestone"]["follow_ts"]
        },
        "provider_extension": d
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let params = BTreeMap::from([
        ("singer_id".into(), id.to_string()),
        ("page_size".into(), "50".into()),
    ]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::Gateway,
            "/lstatistics2/v1/singer_memory",
            params,
            None,
        )
        .await?,
    )?)
}
