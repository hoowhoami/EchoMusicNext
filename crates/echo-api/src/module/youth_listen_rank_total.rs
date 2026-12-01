//! Cumulative listening count and three cover URLs, sampled 2026-12-01.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity},
        youth_history,
    },
};
use serde::{Deserialize, Serialize};
#[derive(Deserialize, Serialize)]
pub struct Total {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    pub listen_total: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    pub cover: String,
}
pub fn convert(bytes: &[u8]) -> Result<Total, ApiError> {
    request::decode_value(youth_history::data(bytes)?, &[])
}
pub async fn execute(client: &ApiClient, identity: &Identity) -> Result<Vec<u8>, ApiError> {
    request::encode(&convert(
        &youth_history::rank(client, identity, 1, "/v3/get_listen_total").await?,
    )?)
}
