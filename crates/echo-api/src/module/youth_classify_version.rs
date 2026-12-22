//! Group order and card thresholds are account-specific, including dynamic artists.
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
    pub version: u64,
}
#[derive(Serialize)]
struct Body<'a> {
    userid: u64,
    token: &'a str,
    total_ver: u64,
}

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let v = youth_classify::data(bytes)?;
    let cards = v["list"].as_array().map(|list| {
        list.iter()
            .map(|c| {
                json!({
                    "type": number(&c["cid"]),
                    "name": c["name"],
                    "artist_id": id(&c["sid"]),
                    "count": number(&c["count"]),
                    "minimum": number(&c["condition"]["count"]),
                    "version": number(&c["list_ver"]),
                    "first_id": id(&c["first_song"]["mixsongid"]),
                    "first_scid": id(&c["first_song"]["scid"]),
                    "provider_extension": c["m2"]
                })
            })
            .collect::<Vec<_>>()
    });
    let groups = v["list2"].as_array().map(|list| {
        list.iter()
            .map(|g| {
                json!({
                    "title": g["name"],
                    "types": g["cids"],
                    "limit": number(&g["max_card_count"])
                })
            })
            .collect::<Vec<_>>()
    });
    Ok(json!({
        "cards": cards,
        "groups": groups,
        "version": number(&v["total_ver"]),
        "sync_seconds": number(&v["next_sync_time"]),
        "visible": number(&v["is_show_catagory"]).map(|x| x != 0),
        "minimum": number(&v["min_card_count"])
    }))
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    let body = request::encode(&Body {
        userid: identity.userid,
        token: &identity.token,
        total_ver: q.version,
    })?;
    request::encode(&convert(
        &youth_classify::post(client, identity, "get_version", "1cd1f27", body).await?,
    )?)
}
