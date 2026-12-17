//! Signed rank request routed through the HTTPS gateway.
pub use super::comment_music_main::Query;
use crate::{
    error::ApiError,
    util::request::{ApiClient, Identity},
};
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    query: Query,
) -> Result<Vec<u8>, ApiError> {
    super::comment_music_main::list(client, identity, query, Some("/r/v1/rank/topliked")).await
}
