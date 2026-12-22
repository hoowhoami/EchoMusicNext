//! Classification facts only. Keep bitmap integers exact across the JSON bridge.
use super::youth_listen_rank::number;
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity, Origin},
        youth_classify::{self, id},
        youth_history,
    },
};
use serde::Deserialize;
use serde_json::{Value, json};
#[derive(Deserialize)]
pub struct Query {
    pub ids: Vec<u64>,
}
fn query(ids: &[u64]) -> String {
    // Only decimal digits vary inside this fixed percent-encoded JSON array.
    let rows = ids
        .iter()
        .map(|n| format!("%7B%22entity_id%22%3A%22{n}%22%7D"))
        .collect::<Vec<_>>()
        .join("%2C");
    youth_classify::signed_query(&[
        ("data", format!("%5B{rows}%5D")),
        ("fields", "base,tagmap,extra,ipmap,authors.base".into()),
        ("source", "6".into()),
        ("show_privilege", "1".into()),
    ])
}
fn song_facts(row: &Value) -> Value {
    let base = &row["base"];
    let authors = row["authors"].as_array().map(|list| {
        list.iter()
            .map(|author| {
                let artist = &author["base"];
                json!({"id": id(&artist["author_id"]), "name": artist["author_name"]})
            })
            .collect::<Vec<_>>()
    });
    let year = base["publish_date"]
        .as_str()
        .and_then(|date| date.split('-').next()?.parse::<u32>().ok());
    json!({
        "id": id(&base["album_audio_id"]),
        "published": number(&base["is_publish"]),
        "language": base["language"],
        "year": year,
        "genre": id(&row["tagmap"]["genre0"]),
        "attributes": id(&row["ipmap"]["attr0"]),
        "bpm": number(&row["extra"]["bpm"]),
        "artists": authors,
        "status": number(&row["__status"]),
        "provider_extension": row
    })
}

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let data = youth_history::data(bytes)?;
    let items = data
        .as_array()
        .map(|rows| rows.iter().map(song_facts).collect::<Vec<_>>());
    Ok(json!({"items": items}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    if q.ids.is_empty() || q.ids.len() > 50 || q.ids.contains(&0) {
        return Err(ApiError::new(
            "input",
            "歌曲扩展信息每次需要 1 至 50 个歌曲 ID",
        ));
    }
    let path = format!("/v1/audio/client_bg?{}", query(&q.ids));
    let bytes = youth_classify::send(
        client,
        identity,
        Origin::AudioExtend,
        &path,
        ("multitrack_hash_completion", "588a841"),
        Default::default(),
        vec![],
    )
    .await?;
    request::encode(&convert(&bytes)?)
}
#[test]
fn youth_extend_query() {
    assert!(query(&[32155307, 302362878]).ends_with("&signature=0ca8c9f721d1380306c1ec881e01e1a8"));
}
