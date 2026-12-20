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
    let d = data(bytes)?;
    let profiles = rows(&d)
        .iter()
        .map(|a| {
            let collaborators = rows(&a["author_cooperate"])
                .iter()
                .map(|p| {
                    json!({
                        "id": number(&p["base"]["author_id"]),
                        "name": p["base"]["author_name"],
                        "avatar_url": crate::domain::cover_url(text(&p["base"]["avatar"])),
                        "roles": p["other"]["identity_desc"],
                        "songs": number(&p["other"]["cooperate_audio_total"])
                    })
                })
                .collect::<Vec<_>>();
            json!({
                "id": number(&a["base"]["author_id"]),
                "birthday": a["base"]["birthday"],
                "nickname": a["extra"]["othername"],
                "summary": a["extra"]["short_intro"],
                "debut": a["other"]["debut"],
                "constellation": a["other"]["constellation"],
                "collaborator_count": number(&a["cooperate_author_total"]),
                "collaborators": collaborators,
                "provider_extension": a
            })
        })
        .collect::<Vec<_>>();
    Ok(json!({"profiles": profiles}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let body = request::encode(&json!({
        "data": [{
            "author_id": id.to_string()
        }],
        "query": "authorPage"
    }))?;
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::WebGateway,
            "/kmrservicep2/v2/author",
            BTreeMap::new(),
            Some(body),
        )
        .await?,
    )?)
}
