//! Scene configuration sampled from concepts/v1/scene_radio/config.
//! Tags and display order are provider configuration, never a hard-coded catalog.
use crate::{
    error::ApiError,
    util::{
        ai_free_listen,
        request::{self, ApiClient, Identity},
    },
};
use serde::{Deserialize, Serialize};
use serde_json::Value;
#[derive(Deserialize)]
struct Wire {
    #[serde(deserialize_with = "crate::util::response::scalar")]
    status: u32,
    #[serde(deserialize_with = "crate::util::response::scalar")]
    errcode: i64,
    #[serde(default, deserialize_with = "crate::util::response::object")]
    data: Data,
}
#[derive(Deserialize, Default)]
struct Data {
    #[serde(default, deserialize_with = "crate::util::response::list")]
    scenes: Vec<Scene>,
}
#[derive(Deserialize, Serialize)]
pub struct Scene {
    #[serde(
        rename(deserialize = "scene_id"),
        default,
        deserialize_with = "crate::util::response::text"
    )]
    id: String,
    #[serde(
        rename(deserialize = "scene_name"),
        default,
        deserialize_with = "crate::util::response::text"
    )]
    name: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    tagid: Option<i64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    sort: Option<i64>,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    icon_url: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    home_icon_url: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    home_icon_dark_url: String,
    #[serde(flatten)]
    extensions: std::collections::BTreeMap<String, Value>,
}
pub fn convert(bytes: &[u8]) -> Result<Vec<Scene>, ApiError> {
    ai_free_listen::accept(bytes)?;
    let wire: Wire = request::decode(bytes)?;
    request::success(wire.status, wire.errcode)?;
    let mut scenes = wire.data.scenes;
    scenes.sort_by_key(|s| s.sort);
    Ok(scenes)
}
pub async fn execute(client: &ApiClient, identity: &Identity) -> Result<Vec<u8>, ApiError> {
    let bytes = ai_free_listen::send(
        client,
        identity,
        "/concepts/v1/scene_radio/config",
        None,
        "Android16-1070-11621-130-0-GetSceneRadioConfigProtocol",
    )
    .await?;
    request::encode(&convert(&bytes)?)
}
