//! Favorite albums do not include the content category. Resolve it in bounded batches.
use crate::{
    error::ApiError,
    util::request::{self, ApiClient, Endpoint, Identity, Origin},
};
use serde::Deserialize;
use std::collections::BTreeMap;
#[derive(Deserialize)]
struct Wire {
    #[serde(deserialize_with = "crate::util::response::scalar")]
    status: u32,
    #[serde(deserialize_with = "crate::util::response::scalar")]
    error_code: i64,
    #[serde(default, deserialize_with = "crate::util::response::list")]
    data: Vec<Album>,
}
#[derive(Deserialize)]
struct Album {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    album_id: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    category: Option<u32>,
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    ids: Vec<u64>,
) -> Result<Vec<u8>, ApiError> {
    if ids.is_empty() || ids.len() > 50 || ids.contains(&0) {
        return Err(ApiError::new("input", "专辑编号无效"));
    }
    let body=serde_json::to_vec(&serde_json::json!({"data":ids.iter().map(|id|serde_json::json!({"album_id":id.to_string()})).collect::<Vec<_>>(),"show_album_tag":1,"fields":"album_name,album_id,category,authors,sizable_cover,intro,author_name,trans_param,album_tag,mix_intro,full_intro,is_publish"})).map_err(|_|ApiError::encoding())?;
    let bytes = client
        .request_endpoint(
            identity,
            Endpoint {
                origin: Origin::Gateway,
                path: "/openapi/v2/broadcast",
                router: None,
                method: reqwest::Method::POST,
                params: BTreeMap::new(),
                body,
                headers: &[("KG-TID", "78")],
            },
        )
        .await?;
    let wire: Wire = request::decode_envelope(&bytes, "error_code")?;
    request::success(wire.status, wire.error_code)?;
    let categories: BTreeMap<_, _> = wire
        .data
        .into_iter()
        .filter_map(|a| Some((a.album_id?.to_string(), a.category?)))
        .collect();
    request::encode(&categories)
}
