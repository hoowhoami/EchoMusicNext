//! Current-account mutual follows, mapped from a nonempty friends capture.
use crate::{
    domain::{ProfileIdentity, SocialIdentityFacts, SocialMembership, SocialPage, SocialUser},
    error::ApiError,
    util::{
        request::{self, ApiClient, Endpoint, Identity, Origin},
        user_protocol,
    },
};
use serde::Deserialize;
use std::collections::BTreeMap;
type Wire = crate::util::response::Envelope<serde_json::Value>;
#[derive(Deserialize)]
struct Row {
    #[serde(deserialize_with = "crate::util::response::scalar")]
    userid: u64,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    nickname: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    pic: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    source_desc: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    grade: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    kq_talent: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    is_star: Option<i32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    vip_type: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    user_type: Option<u32>,
    #[serde(flatten)]
    extension: BTreeMap<String, serde_json::Value>,
}
#[derive(Deserialize)]
struct Data {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    total: Option<u64>,
    #[serde(default)]
    lists: serde_json::Value,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    list_ver: Option<u64>,
}
pub fn convert(bytes: &[u8]) -> Result<SocialPage, ApiError> {
    let wire: Wire = request::decode(bytes)?;
    request::success(wire.status, wire.error_code)?;
    let data: Data =
        crate::util::response::from_value(wire.data).map_err(|_| ApiError::decode())?;
    let empty = data.lists.is_null()
        || data.lists.as_object().is_some_and(|v| v.is_empty())
        || data.lists.as_array().is_some_and(|v| v.is_empty());
    let (users, unmapped_entries) = if empty {
        (Vec::new(), None)
    } else if data.lists.is_array() {
        let rows: Vec<Row> =
            crate::util::response::from_value(data.lists).map_err(|_| ApiError::decode())?;
        let users = rows
            .into_iter()
            .map(|r| SocialUser {
                key: format!("user:{}", r.userid),
                user_id: r.userid,
                artist_id: None,
                nickname: r.nickname,
                avatar_url: r.pic,
                description: r.source_desc,
                grade: r.grade,
                // Membership in this endpoint is the mutual-follow relationship;
                // its sampled rows do not carry an is_friend flag.
                following: Some(true),
                mutual: Some(true),
                visited_at_seconds: None,
                identity_facts: SocialIdentityFacts {
                    talent_bits: r.kq_talent,
                    star_code: r.is_star,
                    vip_type: r.vip_type,
                    user_type: r.user_type,
                    ..Default::default()
                },
                identity: ProfileIdentity {
                    talent_bits: r.kq_talent,
                    singer: r.is_star == Some(1),
                    ..Default::default()
                },
                membership: SocialMembership {
                    super_active: r.user_type.is_some_and(|v| v & 16 != 0),
                    deluxe_active: r.vip_type == Some(6),
                },
                provider_extension: r.extension,
            })
            .collect();
        (users, None)
    } else {
        (Vec::new(), Some(data.lists))
    };
    Ok(SocialPage {
        users,
        total: data.total,
        next_page: None,
        visitor_count: None,
        list_revision: data.list_ver,
        unmapped_entries,
    })
}
pub async fn execute(client: &ApiClient, identity: &Identity) -> Result<Vec<u8>, ApiError> {
    let body = user_protocol::body(identity, request::unix_seconds()?)?;
    let bytes = client
        .request_grade(
            identity,
            Endpoint {
                origin: Origin::Gateway,
                path: "/v1/friends_list",
                router: Some("relationuser.kugou.com"),
                method: reqwest::Method::POST,
                params: BTreeMap::from([("dfid".into(), identity.dfid.clone())]),
                body: request::encode(&body)?,
                headers: &[],
            },
        )
        .await?;
    request::encode(&convert(&bytes)?)
}
