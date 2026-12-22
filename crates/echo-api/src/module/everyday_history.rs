//! The directory includes song previews. Only the selected day's response
//! supplies a playable catalog. The provider's history name is opaque.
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
use std::collections::BTreeMap;

#[derive(Deserialize)]
#[serde(tag = "mode", rename_all = "snake_case", deny_unknown_fields)]
pub enum Query {
    List,
    Song { history_name: String, date: String },
}

#[derive(Deserialize, Serialize)]
pub struct Day {
    #[serde(default, deserialize_with = "response::text")]
    pub date: String,
    #[serde(default, deserialize_with = "response::text")]
    pub history_name: String,
    #[serde(
        default,
        rename(deserialize = "history_title"),
        deserialize_with = "response::text"
    )]
    pub title: String,
}

#[derive(Deserialize)]
struct Directory {
    #[serde(default, deserialize_with = "response::list")]
    lists: Vec<Day>,
}

#[derive(Deserialize)]
struct Catalog {
    #[serde(default, deserialize_with = "response::list")]
    lists: Vec<SongList>,
}

#[derive(Deserialize)]
struct SongList {
    #[serde(default, deserialize_with = "response::list")]
    song_list: Vec<Song>,
}

#[derive(Serialize)]
#[serde(untagged)]
pub enum History {
    Directory { days: Vec<Day> },
    Catalog { songs: Vec<DiscoverySong> },
}

pub fn convert(bytes: &[u8], query: &Query) -> Result<History, ApiError> {
    let wire: Envelope<serde_json::Value> = request::decode(bytes)?;
    request::success(wire.status, wire.error_code)?;
    match query {
        Query::List => {
            let data: Directory =
                response::from_value(wire.data).map_err(|_| ApiError::decode())?;
            Ok(History::Directory { days: data.lists })
        }
        Query::Song { .. } => {
            let data: Catalog = response::from_value(wire.data).map_err(|_| ApiError::decode())?;
            let songs = data
                .lists
                .into_iter()
                .flat_map(|list| list.song_list)
                .map(Song::convert)
                .collect::<Result<_, _>>()?;
            Ok(History::Catalog { songs })
        }
    }
}

impl Query {
    fn parameters(&self) -> Result<BTreeMap<String, String>, ApiError> {
        let mut params = BTreeMap::from([("platform".into(), "ios".into())]);
        match self {
            Self::List => {
                params.insert("mode".into(), "list".into());
            }
            Self::Song { history_name, date } => {
                if history_name.trim().is_empty()
                    || date.len() != 8
                    || !date.bytes().all(|b| b.is_ascii_digit())
                {
                    return Err(ApiError::new("input", "历史推荐日期或标识无效"));
                }
                params.insert("mode".into(), "song".into());
                params.insert("date".into(), date.clone());
                params.insert("history_name".into(), history_name.clone());
            }
        }
        Ok(params)
    }
}

pub async fn execute(client: &ApiClient, query: Query, id: &Identity) -> Result<Vec<u8>, ApiError> {
    let bytes = client
        .request(
            id,
            "/everyday/api/v1/get_history",
            Some("everydayrec.service.kugou.com"),
            Method::POST,
            query.parameters()?,
            Vec::new(),
        )
        .await?;
    request::encode(&convert(&bytes, &query)?)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn history_modes_keep_the_server_key_and_date_together() {
        let params = Query::List.parameters().unwrap();
        assert_eq!(params["mode"], "list");
        assert_eq!(params["platform"], "ios");
        assert!(!params.contains_key("history_name") && !params.contains_key("date"));
        let query = Query::Song {
            history_name: "opaque".into(),
            date: "20261221".into(),
        };
        let params = query.parameters().unwrap();
        assert_eq!(params["mode"], "song");
        assert_eq!(params["history_name"], "opaque");
        assert_eq!(params["date"], "20261221");
        assert!(
            Query::Song {
                history_name: "".into(),
                date: "20261221".into()
            }
            .parameters()
            .is_err()
        );
        assert!(
            Query::Song {
                history_name: "opaque".into(),
                date: "2026-12-21".into()
            }
            .parameters()
            .is_err()
        );
        assert!(convert(br#"{"status":0,"error_code":123}"#, &query).is_err());
        assert!(
            matches!(convert(br#"{"status":1,"error_code":0,"data":{}}"#, &query), Ok(History::Catalog{songs}) if songs.is_empty())
        );
    }
}
