//! Song orderings share the comment row and pagination contract. Rank endpoints
//! require the track hash in both fields and use the comment service router.
use crate::{
    error::ApiError,
    util::{
        comment::{self, Resource},
        request::{self, ApiClient, Identity},
    },
};
use std::collections::BTreeMap;
#[derive(serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    pub id: String,
    #[serde(default)]
    pub hash: String,
    pub page: u32,
    pub page_size: u32,
    pub mix_song_id: Option<u64>,
    pub resource: Option<Resource>,
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    query: Query,
) -> Result<Vec<u8>, ApiError> {
    list(client, identity, query, None).await
}
pub(super) async fn list(
    client: &ApiClient,
    i: &Identity,
    q: Query,
    rank: Option<&str>,
) -> Result<Vec<u8>, ApiError> {
    if q.id.is_empty() || q.page == 0 || q.page_size == 0 {
        return Err(ApiError::new("input", "评论资源或分页无效"));
    }
    let mut p = BTreeMap::<String, String>::from([
        ("mixsongid".into(), q.id),
        ("code".into(), Resource::Music.code().into()),
        ("p".into(), q.page.to_string()),
        ("pagesize".into(), q.page_size.to_string()),
        ("ver".into(), "10".into()),
        ("reply_version".into(), "3".into()),
    ]);
    for key in ["hidden_cmt", "ret_images", "ret_relativity_label"] {
        p.insert(key.into(), "1".into());
    }
    if !i.token.is_empty() {
        p.insert("clienttoken".into(), i.token.clone());
    }
    if i.userid != 0 {
        p.insert("kugouid".into(), i.userid.to_string());
    }
    if !q.hash.is_empty() {
        p.insert("extdata".into(), q.hash.clone());
    }
    if rank.is_some() {
        if q.hash.is_empty() {
            return Err(ApiError::new("input", "缺少歌曲 hash，无法读取评论排行"));
        }
        p.insert("schash".into(), q.hash);
    } else {
        for key in [
            "ret_cmt_card_media_info",
            "show_star_cmts",
            "show_diversion",
            "empty_local_cache",
            "page_source",
            "area_code",
            "config_version",
            "show_subject",
        ] {
            p.insert(key.into(), "1".into());
        }
        for key in ["show_classify", "is_show_hot_word"] {
            p.insert(key.into(), u8::from(q.page == 1).to_string());
        }
        p.insert("tag".into(), "5".into());
        p.insert("gitversion".into(), "d7fd3be".into());
        p.insert(
            "fakem".into(),
            "47f1cb11c3d74985969f48b7100013916b04".into(),
        );
    }
    let bytes = client
        .request(
            i,
            rank.unwrap_or("/commentmain/v1/cmtlist"),
            rank.map(|_| "m.comment.service.kugou.com"),
            reqwest::Method::GET,
            p,
            Vec::new(),
        )
        .await?;
    request::encode(&comment::convert(&bytes)?)
}
