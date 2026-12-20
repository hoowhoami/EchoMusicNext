use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;
#[derive(serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    pub id: u64,
    pub word: String,
    pub page: u32,
    pub page_size: u32,
}

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    let items = rows(&d["list"])
        .iter()
        .map(|s| {
            let resources = [
                ("128", "hash", "filesize", "privilege_128"),
                ("320", "hash_320", "filesize_320", "privilege_320"),
                ("flac", "hash_flac", "filesize_flac", "privilege_flac"),
            ]
            .map(|(quality, hash, size, privilege)| {
                json!({
                    "quality": quality,
                    "hash": s[hash],
                    "size_bytes": number(&s[size]),
                    "privilege": number(&s[privilege])
                })
            });
            json!({
                "id": text(&s["album_audio_id"]),
                "title": s["songname"],
                "hash": s["hash"],
                "artists": [{
                    "name": s["author_name"],
                    "id": null
                }],
                "album_id": text(&s["album_id"]),
                "duration_ms": number(&s["timelength"]),
                "metadata": {
                    "source_file_name": s["filename"],
                    "resources": resources,
                    "provider_extension": s
                }
            })
        })
        .collect::<Vec<_>>();
    Ok(json!({"items": items, "total": number(&d["total"])}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    if q.word.trim().is_empty() || q.page == 0 || q.page_size == 0 {
        return Err(ApiError::new("input", "热词或分页参数无效"));
    }
    let params = BTreeMap::from([
        ("singer_id".into(), q.id.to_string()),
        ("word".into(), q.word),
        ("page".into(), q.page.to_string()),
        ("pagesize".into(), q.page_size.min(100).to_string()),
    ]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::MiniYueku,
            "/v1/singer/word_song",
            params,
            Some(vec![]),
        )
        .await?,
    )?)
}
