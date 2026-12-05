//! Fixed concept identity and exact-body signing shared by the free-listen APIs.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity},
        signature,
    },
};
use std::collections::BTreeMap;

#[derive(serde::Deserialize)]
struct Ack {
    #[serde(deserialize_with = "crate::util::response::scalar")]
    status: u32,
    #[serde(deserialize_with = "crate::util::response::scalar")]
    errcode: i64,
}
pub fn accept(bytes: &[u8]) -> Result<(), ApiError> {
    let ack: Ack = request::decode(bytes)?;
    request::success(ack.status, ack.errcode)
}

pub fn params(identity: &Identity, time: u64, body: &[u8]) -> BTreeMap<String, String> {
    let mut params = BTreeMap::from([
        ("dfid".into(), identity.dfid.clone()),
        ("mid".into(), identity.mid.clone()),
        ("uuid".into(), "-".into()),
        ("appid".into(), "3116".into()),
        ("clientver".into(), "11621".into()),
        ("clienttime".into(), time.to_string()),
    ]);
    params.insert("signature".into(), signature::android(&params, body));
    params
}
pub fn body(identity: &Identity, page: u32, pagesize: u32, source: u32) -> serde_json::Value {
    if source == 1 {
        serde_json::json!({"page":page.max(1),"pagesize":pagesize.max(1),"source":1})
    } else {
        serde_json::json!({"page":page.max(1),"pagesize":pagesize.max(1),"source":2,"userid":identity.userid,"apiver":2})
    }
}
pub async fn send(
    client: &ApiClient,
    identity: &Identity,
    path: &str,
    body: Option<serde_json::Value>,
    ua: &str,
) -> Result<Vec<u8>, ApiError> {
    let method = if body.is_some() {
        reqwest::Method::POST
    } else {
        reqwest::Method::GET
    };
    let body = body
        .map(|v| serde_json::to_vec(&v))
        .transpose()
        .map_err(|_| ApiError::encoding())?
        .unwrap_or_default();
    client
        .request_discovery(
            identity,
            request::Endpoint {
                origin: request::Origin::Gateway,
                path,
                router: None,
                method,
                params: params(identity, request::unix_seconds()?, &body),
                body,
                headers: &[
                    ("User-Agent", ua),
                    ("Content-Type", "application/json; charset=utf-8"),
                ],
            },
        )
        .await
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    #[test]
    fn main_list_authentication_is_numeric_and_signed_without_default_query() {
        let identity: Identity = serde_json::from_value(
            json!({"userid":42,"token":"test","mid":"device","dfid":"dfid"}),
        )
        .unwrap();
        let body = body(&identity, 1, 30, 2);
        assert_eq!(
            body,
            json!({"page":1,"pagesize":30,"source":2,"userid":42,"apiver":2})
        );
        let bytes = serde_json::to_vec(&body).unwrap();
        let mut params = params(&identity, 1234, &bytes);
        assert_eq!(params.len(), 7);
        assert!(!params.contains_key("userid"));
        assert!(!params.contains_key("token"));
        let signature = params.remove("signature").unwrap();
        assert_eq!(signature, crate::util::signature::android(&params, &bytes));
        assert_ne!(signature, crate::util::signature::android(&params, b""));
        assert_eq!(
            super::body(&identity, 2, 6, 1),
            json!({"page":2,"pagesize":6,"source":1})
        );
        let query = crate::module::top_song::Query::default();
        let body = crate::module::top_song::body(&identity, &query);
        assert_eq!(
            body,
            json!({"show_video":1,"filter_original_remarks":1,"user_id":42,"page":1,"pagesize":100,"rank_id":0,"area_code":"1"})
        );
        let query = crate::module::top_song::Query {
            rank_id: 24047,
            page: 0,
        };
        assert_eq!(crate::module::top_song::body(&identity, &query)["page"], 1);
    }
}
