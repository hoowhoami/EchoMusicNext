//! Per-song and singer facts returned for the signed-in listener.
use crate::{
    error::ApiError,
    util::{
        detail_protocol::{data, number, read, rows},
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;

pub fn convert(bytes: &[u8], song: u64, artist: u64) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    let listeners = rows(&d["realtime"]["count_result"])
        .iter()
        .find(|r| song > 0 && number(&r["mixsongid"]) == Some(song))
        .and_then(|r| number(&r["count"]))
        .filter(|_| number(&d["realtime_show"]) != Some(0));
    let memory = &d["song_memory"];
    let singer = &d["singer_memory"];
    let info = &singer["singer_info"];
    let song_matches = song > 0 && number(&memory["song_info"]["mixsongid"]) == Some(song);
    let artist_matches = artist > 0 && number(&info["singer_id"]) == Some(artist);
    let text = |v: &Value| {
        v.as_str()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .map(str::to_owned)
    };
    let memory = if song_matches { memory } else { &Value::Null };
    let singer = if artist_matches { singer } else { &Value::Null };
    let info = &singer["singer_info"];
    Ok(json!({
        "listeners":listeners,
        "first_listen":text(&memory["first_listen"]["date"]),
        "listen_note":text(&memory["first_listen"]["text"]),
        "first_like":text(&memory["first_like"]["date"]),
        "like_note":text(&memory["first_like"]["text"]),
        "meet_days":number(&memory["meet_days"]["days"]),
        "meet_note":text(&memory["meet_days"]["text"]),
        "plays":number(&memory["accumulate_play"]["total"]),
        "minutes":number(&memory["accumulate_play"]["duration"]),
        "play_note":text(&memory["accumulate_play"]["text"]),
        "artist":text(&info["name"]),
        "artist_id":artist_matches.then(||artist.to_string()),
        "avatar":text(&info["avatar"]).map(|url| url.replace("{size}","240")),
        "artist_songs":number(&singer["listen_total"]),
        "artist_seconds":number(&singer["listen_duration"]),
        "provider_extension":d
    }))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    song: u64,
    artist: u64,
) -> Result<Vec<u8>, ApiError> {
    if (song == 0 && artist == 0) || identity.userid == 0 || identity.token.is_empty() {
        return Err(ApiError::new("input", "请登录后选择歌曲或歌手"));
    }
    let mut params: BTreeMap<String, String> = [
        ("play_quality", "1"),
        ("quality_bit_index", "2"),
        ("sound_eq_id", "A1"),
        ("sound_eq_type", "1"),
        ("plat", "1"),
        ("data_type", "0"),
        ("data_ver", "3"),
        ("system_return_all", "1"),
        ("immerse_package_version", "1"),
        ("change_version3", "0"),
        ("change_api_version2", "0"),
        ("immerse_version1", "0"),
    ]
    .into_iter()
    .map(|(k, v)| (k.into(), v.into()))
    .collect();
    if song > 0 {
        params.insert("mixsongid".into(), song.to_string());
    }
    if artist > 0 {
        params.insert("singerid".into(), artist.to_string());
    }
    params.insert(
        "clienttime".into(),
        request::unix_milliseconds()?.to_string(),
    );
    let bytes = read(
        client,
        identity,
        Origin::WebGateway,
        "/listeningc/play_page_left/v1/related_data",
        params,
        None,
    )
    .await?;
    request::encode(&convert(&bytes, song, artist)?)
}
