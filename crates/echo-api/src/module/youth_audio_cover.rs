//! Fallback for first tracks with no usable favorite artwork.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity, Origin},
        youth_classify, youth_history,
    },
};
use serde::Deserialize;
use serde_json::{Value, json};
#[derive(Deserialize)]
pub struct Query {
    pub id: u64,
}
fn query(id: u64) -> String {
    youth_classify::signed_query(&[("album_audio_id", id.to_string()), ("isCdn", "1".into())])
}
pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let data = youth_history::data(bytes)?;
    let url = data["album"]["cover"]
        .as_str()
        .filter(|s| !s.is_empty())
        .or_else(|| {
            data["authors"]
                .as_array()?
                .iter()
                .find_map(|a| a["avatar"].as_str().filter(|s| !s.is_empty()))
        });
    Ok(json!({"cover_url":url,"provider_extension":data}))
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    let path = format!("/v3/album_audio/cover?{}", query(q.id));
    let bytes = youth_classify::send(
        client,
        identity,
        Origin::Climax,
        &path,
        ("album_audio_cover", "20afee4"),
        Default::default(),
        vec![],
    )
    .await?;
    request::encode(&convert(&bytes)?)
}
#[test]
fn youth_cover_order() {
    assert_eq!(
        query(32155307),
        "album_audio_id=32155307&appid=3116&clientver=11621&isCdn=1&signature=04f903862ac3b8b968d3d152de3ad070"
    );
}
