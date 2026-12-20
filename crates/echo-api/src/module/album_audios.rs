//! Union album response embeds the existing album and audio wire records.
use super::{album_detail, album_songs};
use crate::{
    domain::cover_url,
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
        response,
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;

pub fn convert(bytes: &[u8], page: u32, size: u32) -> Result<Value, ApiError> {
    let mut root = data(bytes)?;
    let mut info = root
        .get_mut("album_info")
        .map(Value::take)
        .unwrap_or_default();
    let mut detail = json!(album_detail::from_album(info.clone())?);
    if detail.is_object() {
        for (artist, source) in detail["artists"]
            .as_array_mut()
            .into_iter()
            .flatten()
            .zip(rows(&info["authors"]))
        {
            artist["avatar_url"] = json!(cover_url(text(&source["avatar"])));
        }
        detail["video_urls"] = json!(super::album_dycover::album_urls(info["dycover"].take()));
        detail["duration_ms"] = json!(number(&info["album_audios_timelength"]));
        detail["tag_type"] = json!(
            rows(&info["album_tags"])
                .iter()
                .find(|x| !text(&x["desc"]).is_empty())
                .and_then(|x| number(&x["type"]))
        );
        detail["tags"] = json!(
            rows(&info["album_tags"])
                .iter()
                .map(|x| text(&x["desc"]))
                .filter(|label| !label.is_empty())
                .collect::<Vec<_>>()
        );
        detail["style"] = info["style_tag"].take();
        detail["summary"] = info["short_intro_v2"].take();
        detail["rating_count"] = json!(number(&info["grade_count"]));
        detail["rating"] = info["grade"].take();
        detail["provider_extension"] = info;
    }
    let songs = root
        .get_mut("song_data")
        .filter(|v| v.is_object())
        .map(Value::take)
        .unwrap_or_else(|| json!({}));
    let disc_count = response::from_value(songs["extra"]["disc_cnt"].clone()).ok();
    let mut result = json!(album_songs::from_songs(
        songs.clone(),
        disc_count,
        page,
        size
    )?);
    for (track, source) in result["page"]["items"]
        .as_array_mut()
        .into_iter()
        .flatten()
        .zip(rows(&songs["song_list"]))
    {
        track["metadata"]["provider_extension"] = json!({
            "mvdata": source["mvdata"],
            "trans_param": source["trans_param"],
            "copyright": source["copyright"],
            "deprecated": source["deprecated"],
            "audio_id": source["base"]["audio_id"],
            "extra": source["extra"]
        });
    }
    result["detail"] = detail;
    Ok(result)
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    q: PageQuery,
) -> Result<Vec<u8>, ApiError> {
    q.validate()?;
    let mut params = BTreeMap::from([
        ("album_id".into(), q.id.to_string()),
        ("page".into(), q.page.to_string()),
        ("pagesize".into(), q.page_size.to_string()),
        ("is_buy".into(), "0".into()),
    ]);
    for key in [
        "area_code",
        "show_album_info",
        "show_album_tags",
        "show_short_intro_v2",
        "show_dycover",
        "show_classical_author",
        "show_album_audios_timelength",
        "show_awards",
    ] {
        params.insert(key.into(), "1".into());
    }
    let bytes = read(
        client,
        identity,
        Origin::Gateway,
        "/openapi/v1/union/album/audios",
        params,
        None,
    )
    .await?;
    request::encode(&convert(&bytes, q.page, q.page_size)?)
}
