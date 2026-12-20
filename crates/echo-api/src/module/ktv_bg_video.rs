//! Optional silent video for the KTV skin. Only the tracker can grant a URL.
//! MV metadata, audio resources and hashes are never alternate playback URLs.
use crate::{
    error::ApiError,
    util::{
        detail_protocol::{data, number, rows},
        request::{self, ApiClient, Identity},
    },
};
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::BTreeMap;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    pub ids: Vec<u64>,
    #[serde(default = "default_quality")]
    pub quality: u32,
    #[serde(default)]
    pub video_id: u64,
}

fn default_quality() -> u32 {
    2
}

pub fn convert(bytes: &[u8]) -> Result<Vec<Value>, ApiError> {
    let data = data(bytes)?;
    Ok(rows(&data)
        .iter()
        .map(|item| {
            let base = &item["mv_info"]["base"];
            let song = &item["song_info"]["base"];
            let tracker = &item["tracker_info"];
            let step = &item["step_info"];
            let mut urls = Vec::new();
            if number(&item["__status"]) == Some(1) && number(&tracker["status"]) == Some(1) {
                for codec in ["h264", "h265"] {
                    let info = &tracker[codec]["info"];
                    for url in std::iter::once(&info["downurl"]).chain(rows(&info["backupdownurl"]))
                    {
                        if let Some(raw) = url.as_str()
                            && let Ok(parsed) = reqwest::Url::parse(raw)
                            && matches!(parsed.scheme(), "http" | "https")
                            && parsed.has_host()
                            && !urls.contains(&raw)
                        {
                            urls.push(raw);
                        }
                    }
                }
            }
            json!({
                "song_id": number(&song["album_audio_id"]),
                "video_id": number(&base["video_id"]),
                "duration_ms": number(&base["duration"]),
                "backup": number(&item["is_backup_video"]).map(|n| n==1),
                "audio_start_ms": number(&step["audio_start_time"]),
                "audio_end_ms": number(&step["audio_end_time"]),
                "video_start_ms": number(&step["hmv_start_time"]),
                "video_end_ms": number(&step["hmv_end_time"]),
                "urls": urls,
                "provider_extension": item
            })
        })
        .collect())
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: Query,
) -> Result<Vec<u8>, ApiError> {
    if q.ids.is_empty() || q.ids.contains(&0) || identity.userid == 0 || identity.token.is_empty() {
        return Err(ApiError::new("input", "请登录后选择歌曲"));
    }
    let items = q
        .ids
        .iter()
        .map(|id| json!({"album_audio_id":id,"quality":q.quality,"video_id":q.video_id}))
        .collect::<Vec<_>>();
    let body =
        request::encode(&json!({"userid":identity.userid,"token":identity.token,"data":items}))?;
    let bytes = client
        .request(
            identity,
            "/openapi/v1/batch/audio_mv_play",
            None,
            reqwest::Method::POST,
            BTreeMap::new(),
            body,
        )
        .await?;
    request::encode(&convert(&bytes)?)
}
