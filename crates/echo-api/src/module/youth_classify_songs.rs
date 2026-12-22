//! Resolve one server card atomically. A failed continuation cannot publish a prefix.
use super::youth_listen_rank::number;
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity},
        youth_classify::{self, id},
    },
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
#[derive(Deserialize)]
pub struct Query {
    pub cid: u32,
    pub name: String,
}
#[derive(Serialize)]
struct Body<'a> {
    #[serde(rename = "userId")]
    user_id: u64,
    token: &'a str,
    cid: u32,
    name: &'a str,
    offset: u64,
    pagesize: u32,
}

#[derive(Default)]
pub struct Pages {
    items: Vec<Value>,
    offset: u64,
    version: Option<u64>,
}
impl Pages {
    pub fn accept(&mut self, bytes: &[u8]) -> Result<Option<Value>, ApiError> {
        let page = youth_classify::data(bytes)?;
        let version = number(&page["list_ver"]);
        if self.version.zip(version).is_some_and(|(a, b)| a != b) {
            return Err(ApiError::new("business", "分类歌曲已更新，请重试"));
        }
        self.version = self.version.or(version);
        if let Some(songs) = page["songs"].as_array() {
            self.items.extend(
                songs
                    .iter()
                    .map(|s| json!({"id":id(&s["mixsongid"]),"scid":id(&s["scid"])})),
            );
        }
        if number(&page["has_more"]) != Some(1) {
            return Ok(Some(json!({
                "items": std::mem::take(&mut self.items),
                "version": self.version,
                "name": page["name"],
                "subtitle": page["name2"]
            })));
        }
        self.offset = number(&page["offset"])
            .filter(|o| *o > self.offset)
            .ok_or_else(|| ApiError::new("business", "分类歌曲分页未前进，请重试"))?;
        Ok(None)
    }
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    let mut pages = Pages::default();
    for _ in 0..199 {
        let body = request::encode(&Body {
            user_id: identity.userid,
            token: &identity.token,
            cid: q.cid,
            name: &q.name,
            offset: pages.offset,
            pagesize: 100,
        })?;
        let bytes = youth_classify::post(client, identity, "get_songs", "4d254e0", body).await?;
        if let Some(result) = pages.accept(&bytes)? {
            return request::encode(&result);
        }
    }
    Err(ApiError::new("business", "分类歌曲超出分页上限"))
}
