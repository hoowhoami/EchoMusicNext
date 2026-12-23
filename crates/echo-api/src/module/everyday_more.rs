//! A single extra batch for today's recommendations. The platform belongs
//! in the JSON body, unlike the ordinary daily recommendation request.
use crate::{
    domain::discovery::DiscoverySong,
    error::ApiError,
    util::{
        recommendation_song::Song,
        request::{self, ApiClient, Identity},
        response::{self, Envelope},
    },
};
use reqwest::Method;
use serde::{Deserialize, Serialize};

#[derive(Deserialize)]
struct Data {
    #[serde(default, deserialize_with = "response::list")]
    song_list: Vec<Song>,
    #[serde(default, deserialize_with = "response::optional")]
    song_list_size: Option<u64>,
}

#[derive(Serialize)]
pub struct More {
    pub songs: Vec<DiscoverySong>,
    pub reported_count: Option<u64>,
}

pub fn convert(bytes: &[u8]) -> Result<More, ApiError> {
    let wire: Envelope<serde_json::Value> = request::decode(bytes)?;
    request::success(wire.status, wire.error_code)?;
    let data: Data = response::from_value(wire.data).map_err(|_| ApiError::decode())?;
    Ok(More {
        songs: data
            .song_list
            .into_iter()
            .map(Song::convert)
            .collect::<Result<_, _>>()?,
        reported_count: data.song_list_size,
    })
}

pub async fn execute(client: &ApiClient, id: &Identity) -> Result<Vec<u8>, ApiError> {
    let bytes = client
        .request(
            id,
            "/everyday/api/v1/more",
            Some("everydayrec.service.kugou.com"),
            Method::POST,
            Default::default(),
            br#"{"platform":"ios"}"#.to_vec(),
        )
        .await?;
    request::encode(&convert(&bytes)?)
}
