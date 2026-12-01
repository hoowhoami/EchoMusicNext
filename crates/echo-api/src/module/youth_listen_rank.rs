//! Song listening ranks (week/all); distinct from the user listening-level ranks.
//! Wire facts sampled from PR300 using the selected native account on 2026-12-01.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity},
        youth_history,
    },
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    #[serde(default)]
    pub kind: u32,
}
#[derive(Deserialize, Serialize)]
pub struct Page {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub data_date: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub servertime: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub listen_total: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub total_week: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub total_history: Option<u64>,
    #[serde(
        default,
        rename = "lists",
        deserialize_with = "crate::util::response::list",
        skip_serializing
    )]
    rows: Vec<Value>,
    #[serde(default)]
    pub items: Vec<Value>,
}
#[derive(Deserialize)]
struct Row {
    #[serde(default, deserialize_with = "crate::util::response::text")]
    album_audio_id: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    id: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    name: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    singername: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    album_name: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    hash: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    image: String,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    duration: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    privilege: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    listen_count: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::object")]
    trans_param: crate::util::catalog_rights::WireTrans,
}
pub fn convert(bytes: &[u8]) -> Result<Page, ApiError> {
    let mut page: Page = request::decode_value(youth_history::data(bytes)?, &["lists"])?;
    page.items = std::mem::take(&mut page.rows)
        .into_iter()
        .map(convert_row)
        .collect::<Result<_, ApiError>>()?;
    Ok(page)
}
fn convert_row(raw: Value) -> Result<Value, ApiError> {
    let row: Row = request::decode_value(raw.clone(), &[])?;
    let title = row
        .name
        .strip_prefix(&format!("{} - ", row.singername))
        .unwrap_or(&row.name)
        .to_owned();
    let (rights, mut resources) = row.trans_param.convert()?;
    for (quality, suffix) in [("standard", "128"), ("high", "320"), ("lossless", "sq")] {
        let hash = optional_string(&raw[format!("hash_{suffix}")]);
        let size = number(&raw[format!("filesize_{suffix}")]);
        let privilege = number(&raw[format!("privilege_{suffix}")]);
        if hash.is_some() || size.is_some() || privilege.is_some() {
            resources.push(crate::domain::discovery::AudioResource {
                quality: quality.into(),
                hash,
                size_bytes: size,
                duration_ms: None,
                bit_rate_bps: None,
                extension: None,
                privilege: privilege.and_then(|v| v.try_into().ok()),
                payment_type: None,
                failure_code: None,
                download_status: None,
            });
        }
    }
    resources.push(crate::domain::discovery::AudioResource {
        quality: "source".into(),
        hash: optional_string(&raw["hash"]),
        size_bytes: number(&raw["filesize"]),
        duration_ms: row.duration,
        bit_rate_bps: number(&raw["bitrate"]).and_then(|n| n.checked_mul(1000)),
        extension: optional_string(&raw["extname"]),
        privilege: row.privilege,
        payment_type: number(&raw["pay_type"]).and_then(|n| n.try_into().ok()),
        failure_code: number(&raw["fail_process"]).and_then(|n| n.try_into().ok()),
        download_status: None,
    });
    Ok(json!({
        "id": row.album_audio_id,
        "hash": row.hash,
        "title": title,
        "artists": [{"id": null, "name": row.singername}],
        "album_id": "",
        "album_title": row.album_name,
        "cover_url": row.image,
        "duration_ms": row.duration,
        "privilege": row.privilege,
        "metadata": {
            "audio_id": row.id,
            "source_file_name": row.name,
            "listen_count": row.listen_count,
            "rights": rights,
            "resources": resources,
            "payment_type": number(&raw["pay_type"]),
            "failure_code": number(&raw["fail_process"]),
            "old_copyright_code": number(&raw["old_cpy"]),
            "provider_extension": raw,
        },
    }))
}
pub(crate) fn number(v: &Value) -> Option<u64> {
    v.as_u64().or_else(|| v.as_str()?.parse().ok())
}
pub(crate) fn optional_string(v: &Value) -> Option<String> {
    v.as_str().filter(|s| !s.is_empty()).map(str::to_owned)
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    request::encode(&convert(
        &youth_history::rank(client, identity, q.kind, "/v3/get_list").await?,
    )?)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn absent_counts_and_resources_stay_unknown_without_dropping_rows() {
        let page = convert(br#"{"status":1,"error_code":0,"data":{"lists":[{"album_audio_id":9007199254740993,"name":"Song","hash_sq":"lossless-only","privilege_320":10}]}}"#).unwrap();
        assert_eq!(page.items.len(), 1);
        assert_eq!(page.items[0]["id"], "9007199254740993");
        assert!(page.items[0]["metadata"]["listen_count"].is_null());
        let resources = page.items[0]["metadata"]["resources"].as_array().unwrap();
        assert!(
            resources
                .iter()
                .any(|r| r["hash"] == "lossless-only" && r["size_bytes"].is_null())
        );
        assert!(
            resources
                .iter()
                .any(|r| r["quality"] == "high" && r["privilege"] == 10 && r["hash"].is_null())
        );
    }
    #[test]
    fn business_errors_take_priority_over_unusable_payloads() {
        let e = convert(br#"{"status":0,"error_code":12345,"data":{"lists":"invalid"}}"#)
            .err()
            .unwrap();
        assert_eq!(e.kind, "business");
        assert_eq!(e.code, Some(12345));
    }
}
