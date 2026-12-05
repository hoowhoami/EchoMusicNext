//! Positive scene tags use the client's GetSceneRadioRecommendProtocol.
//! Red-heart/niche scenes use personal_fm normal/small at the host boundary.
use crate::{
    domain::discovery::DiscoverySong,
    error::ApiError,
    module::ai_recommend_song,
    util::request::{self, ApiClient, Identity},
};
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::collections::BTreeMap;
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    pub tagid: u32,
    #[serde(default)]
    pub filter_list: Vec<String>,
}
#[derive(Serialize)]
pub struct Songs {
    pub songs: Vec<SceneSong>,
    pub is_end: Option<u32>,
    pub cur_mark: Option<String>,
}
#[derive(Serialize)]
pub struct SceneSong {
    #[serde(flatten)]
    pub song: DiscoverySong,
    pub alg_path: Option<String>,
}
#[derive(Deserialize)]
struct Wire {
    #[serde(default, deserialize_with = "crate::util::response::object")]
    data: Data,
}
#[derive(Default, Deserialize)]
struct Data {
    #[serde(default, deserialize_with = "crate::util::response::list")]
    list: Vec<Value>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    is_end: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    cur_mark: Option<String>,
}
pub fn convert(bytes: &[u8]) -> Result<Songs, ApiError> {
    crate::util::ai_free_listen::accept(bytes)?;
    let wire: Wire = request::decode(bytes)?;
    let songs = wire
        .data
        .list
        .into_iter()
        .map(|raw| {
            let alg_path = raw["alg_path"].as_str().map(str::to_owned);
            Ok(SceneSong {
                song: ai_recommend_song::convert_song(raw)?,
                alg_path,
            })
        })
        .collect::<Result<_, ApiError>>()?;
    Ok(Songs {
        songs,
        is_end: wire.data.is_end,
        cur_mark: wire.data.cur_mark,
    })
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    query: Query,
) -> Result<Vec<u8>, ApiError> {
    if query.tagid == 0 {
        return Err(ApiError::new("input", "场景标签不能为空"));
    }
    let body = serde_json::to_vec(
        &serde_json::json!({"recall_type":"song","pagesize":30,"filter_list":query.filter_list}),
    )
    .map_err(|_| ApiError::encoding())?;
    let params = BTreeMap::from([
        ("tagid".into(), query.tagid.to_string()),
        ("clientver".into(), "11621".into()),
    ]);
    let bytes = client
        .request(
            identity,
            "/concepts/v1/scene/concept_scene_song",
            None,
            reqwest::Method::POST,
            params,
            body,
        )
        .await?;
    request::encode(&convert(&bytes)?)
}
