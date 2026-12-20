use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    let charts = rows(&d["normal_list"])
        .iter()
        .map(|v| {
            let history = rows(&v["rank_sort_list"])
                .iter()
                .map(|x| {
                    json!({
                        "date": x["publish_date"],
                        "position": number(&x["sort"]),
                        "id": x["cid"]
                    })
                })
                .collect::<Vec<_>>();
            json!({
                "id": number(&v["rank_id"]),
                "name": v["rank_name"],
                "best": number(&v["highest_rank"]),
                "appearances": number(&v["rank_times"]),
                "history": history
            })
        })
        .collect::<Vec<_>>();
    Ok(json!({
        "charts": charts,
        "custom": d["custom_list"],
        "updated": d["timestamp"]
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
) -> Result<Vec<u8>, ApiError> {
    let mut params = super::song_exponent::web_params(identity);
    params.insert("album_audio_id".into(), id.to_string());
    params.insert("is_get_all".into(), "1".into());
    let body = request::encode(&json!({"stats_keys": "song_kg_rank_cn_style"}))?;
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::WebGateway,
            "/ocean/v6/song/rank_data",
            params,
            Some(body),
        )
        .await?,
    )?)
}
