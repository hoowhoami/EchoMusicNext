//! Concept cloud history, independently mapped from the 2026-12-01 raw sample.
//! op=0 is a tombstone, not a listen. Cursor and completion remain independent.
use super::youth_listen_rank::{number, optional_string};
use crate::{
    error::ApiError,
    util::{
        relation,
        request::{self, ApiClient, Identity},
        youth_history,
    },
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
#[derive(Default, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    #[serde(default)]
    pub bp: Option<String>,
}
#[derive(Deserialize, Serialize)]
pub struct Page {
    #[serde(
        default,
        deserialize_with = "crate::util::response::text",
        rename(deserialize = "userid")
    )]
    pub user_id: String,
    #[serde(
        default,
        deserialize_with = "crate::util::response::optional",
        rename(deserialize = "bp")
    )]
    pub cursor: Option<String>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub has_more: Option<bool>,
    #[serde(
        default,
        deserialize_with = "crate::util::response::list",
        rename = "songs",
        skip_serializing
    )]
    rows: Vec<Row>,
    #[serde(default)]
    pub items: Vec<Value>,
}
#[derive(Deserialize)]
struct Row {
    #[serde(default, deserialize_with = "crate::util::response::text")]
    mxid: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    ot: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pc: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    op: Option<u32>,
    #[serde(default)]
    info: Value,
}
#[derive(Default, Deserialize)]
struct Info {
    #[serde(default, deserialize_with = "crate::util::response::text")]
    name: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    singername: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    hash: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    cover: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    album_id: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    timelen: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    privilege: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::object")]
    trans_param: crate::util::catalog_rights::WireTrans,
}
pub fn convert(bytes: &[u8]) -> Result<Page, ApiError> {
    let mut p: Page = request::decode_value(youth_history::data(bytes)?, &["songs"])?;
    p.items = std::mem::take(&mut p.rows)
        .into_iter()
        .map(convert_row)
        .collect::<Result<_, ApiError>>()?;
    Ok(p)
}
fn convert_row(r: Row) -> Result<Value, ApiError> {
    let raw = r.info;
    let info: Info = if raw.is_null() {
        Info::default()
    } else {
        request::decode_value(raw.clone(), &[])?
    };
    let (rights, mut resources) = info.trans_param.convert()?;
    resources.push(crate::domain::discovery::AudioResource {
        quality: "source".into(),
        hash: optional_string(&raw["hash"]),
        size_bytes: number(&raw["size"]),
        duration_ms: info.timelen,
        bit_rate_bps: number(&raw["bitrate"]).and_then(|n| n.checked_mul(1000)),
        extension: None,
        privilege: info.privilege,
        payment_type: None,
        failure_code: None,
        download_status: None,
    });
    for item in raw["relate_goods"].as_array().into_iter().flatten() {
        let quality = match number(&item["level"]) {
            Some(2) => "standard",
            Some(4) => "high",
            Some(5) => "lossless",
            Some(6) => "hires",
            _ => "related",
        };
        let download = raw["download"]
            .as_array()
            .and_then(|a| a.iter().find(|x| x["hash"] == item["hash"]));
        resources.push(crate::domain::discovery::AudioResource {
            quality: quality.into(),
            hash: optional_string(&item["hash"]),
            size_bytes: number(&item["size"]),
            duration_ms: None,
            bit_rate_bps: number(&item["bitrate"]).and_then(|n| n.checked_mul(1000)),
            extension: None,
            privilege: number(&item["privilege"]).and_then(|v| v.try_into().ok()),
            payment_type: download
                .and_then(|x| number(&x["pay_type"]))
                .and_then(|v| v.try_into().ok()),
            failure_code: download
                .and_then(|x| number(&x["fail_process"]))
                .and_then(|v| v.try_into().ok()),
            download_status: download
                .and_then(|x| number(&x["status"]))
                .and_then(|v| v.try_into().ok()),
        });
    }
    let mut artists: Vec<Value> = raw["singerinfo"]
        .as_array()
        .into_iter()
        .flatten()
        .map(|a| {
            json!({"id":number(&a["id"]),
            "name":a["name"].as_str().unwrap_or_default(),
            "avatar_url":a["avatar"],
            "publication_code":a["publish"]})
        })
        .collect();
    if artists.is_empty() && !info.singername.is_empty() {
        artists.push(json!({"id":null,"name":info.singername}));
    }
    let videos: Vec<Value> = raw["mvdata"]
        .as_array()
        .into_iter()
        .flatten()
        .map(|m| {
            json!({"hash":m["id"],
            "kind":m["typ"],
            "id":null})
        })
        .collect();
    Ok(json!({
        "id": r.mxid,
        "hash": info.hash,
        "title": info.name,
        "artists": artists,
        "album_id": info.album_id,
        "album_title": raw["albuminfo"]["name"],
        "cover_url": info.cover,
        "duration_ms": info.timelen,
        "privilege": info.privilege,
        "metadata": {
            "audio_id": number(&raw["audio_id"]),
            "play_count": r.pc,
            "played_at": r.ot.and_then(|n| n.checked_mul(1000)),
            "cloud_operation": r.op,
            "rights": rights,
            "resources": resources,
            "artists": artists,
            "videos": videos,
            "old_copyright_code": number(&raw["media_old_cpy"]),
            "provider_extension": raw,
        },
    }))
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    relation::require_account(identity)?;
    if q.bp.as_ref().is_some_and(|s| s.len() > 4096) {
        return Err(ApiError::new("input", "听歌历史分页游标无效"));
    }
    let mut params = youth_history::common(identity, request::unix_seconds()?);
    params.insert("userid".into(), identity.userid.to_string());
    params.insert("token".into(), identity.token.clone());
    params.insert("type".into(), "1".into());
    if let Some(bp) = q.bp.filter(|s| !s.is_empty()) {
        params.insert("bp".into(), bp);
    }
    let bytes = youth_history::send(
        client,
        identity,
        false,
        "/playhistory/youth/v1/get_songs",
        reqwest::Method::GET,
        params,
        vec![],
        "HistoryFetchProtocol",
    )
    .await?;
    request::encode(&convert(&bytes)?)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn tombstones_and_unknown_pagination_are_preserved() {
        let p=convert(br#"{"status":1,"error_code":0,"data":{"songs":[{"mxid":9007199254740993,"op":0,"pc":0}],"bp":"next"}}"#).unwrap();
        assert_eq!(p.items.len(), 1);
        assert_eq!(p.items[0]["id"], "9007199254740993");
        assert_eq!(p.items[0]["metadata"]["cloud_operation"], 0);
        assert_eq!(p.items[0]["metadata"]["play_count"], 0);
        assert!(p.items[0]["metadata"]["played_at"].is_null());
        assert_eq!(p.has_more, None);
        assert_eq!(p.cursor.as_deref(), Some("next"));
    }
}
