use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let mut d = data(bytes)?;
    let listeners = rows(&d["month_listener_list"])
        .iter()
        .map(|x| {
            json!({
                "label": x["text"],
                "count": number(&x["listener"]),
                "identity_code": x["identity"],
                "owner_code": x["is_owner"]
            })
        })
        .collect::<Vec<_>>();
    let sections = rows(&d["long_intro"])
        .iter()
        .filter_map(|item| {
            let content = item["content"].as_str()?.trim();
            (!content.is_empty()).then(|| json!({"title": text(&item["title"]), "content":content}))
        })
        .collect::<Vec<_>>();
    if let Some(fields) = d.as_object_mut() {
        fields.remove("long_intro");
    }
    Ok(json!({
        "sections": sections,
        "id": number(&d["singerid"]),
        "name": d["singername"],
        "avatar_url": crate::domain::cover_url(text(&d["imgurl"])),
        "monthly": number(&d["month_listener"]),
        "yearly": number(&d["year_listener"]),
        "listeners": listeners,
        "songs": number(&d["songcount"]),
        "albums": number(&d["albumcount"]),
        "videos": number(&d["mvcount"]),
        "identity_code": d["identity"],
        "alias": d["alias"],
        "biography": d.get_mut("mix_intro").map(Value::take),
        "profile": d.get_mut("profile").map(Value::take),
        "provider_extension": d
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let params = BTreeMap::from([
        ("singerid".into(), id.to_string()),
        ("version".into(), "1".into()),
        (
            "clienttime".into(),
            request::unix_milliseconds()?.to_string(),
        ),
        ("with_listener_index".into(), "1".into()),
        ("with_long_intro".into(), "1".into()),
        ("with_res_tag".into(), "0".into()),
    ]);
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::WebGateway,
            "/mobiles/api/v3/singer/info",
            params,
            None,
        )
        .await?,
    )?)
}
