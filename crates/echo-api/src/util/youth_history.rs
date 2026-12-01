//! PR300 concept history/rank protocol. Recipes own every parameter and sign
//! the exact bytes sent; transport must not inject main-site identity defaults.
use crate::{
    error::ApiError,
    util::{
        crypto, relation,
        request::{self, ApiClient, Endpoint, Identity, Origin},
        signature,
    },
};
use serde_json::{Value, json};
use std::collections::BTreeMap;
pub fn common(identity: &Identity, time: u64) -> BTreeMap<String, String> {
    BTreeMap::from([
        ("appid".into(), "3116".into()),
        ("clientver".into(), "11621".into()),
        ("clienttime".into(), time.to_string()),
        ("uuid".into(), "-".into()),
        ("dfid".into(), identity.dfid.clone()),
        ("mid".into(), identity.mid.clone()),
    ])
}
pub async fn send(
    client: &ApiClient,
    identity: &Identity,
    rank: bool,
    path: &str,
    method: reqwest::Method,
    mut params: BTreeMap<String, String>,
    body: Vec<u8>,
    protocol: &str,
) -> Result<Vec<u8>, ApiError> {
    relation::require_account(identity)?;
    params.insert("signature".into(), signature::android(&params, &body));
    let ua = format!("Android16-1070-11621-130-0-{protocol}");
    let user = identity.userid.to_string();
    let mut headers = vec![
        ("User-Agent", ua.as_str()),
        ("Content-Type", "application/json; charset=utf-8"),
    ];
    if rank {
        headers.extend([("KG-RC", "1"), ("KG-Rec", "1"), ("KG-FAKE", user.as_str())]);
    }
    client
        .request_discovery(
            identity,
            Endpoint {
                origin: if rank {
                    Origin::ListenService
                } else {
                    Origin::Gateway
                },
                path,
                router: None,
                method,
                params,
                body,
                headers: &headers,
            },
        )
        .await
}
pub async fn rank(
    client: &ApiClient,
    identity: &Identity,
    kind: u32,
    path: &str,
) -> Result<Vec<u8>, ApiError> {
    relation::require_account(identity)?;
    if kind > 1 {
        return Err(ApiError::new("input", "听歌排行类型无效"));
    }
    let time = request::unix_seconds()?;
    let mut params = common(identity, time);
    params.insert("plat".into(), "1070".into());
    #[derive(serde::Serialize)]
    struct Proof<'a> {
        clienttime: u64,
        token: &'a str,
    }
    let proof = crypto::user_portrait(&request::encode(&Proof {
        clienttime: time,
        token: &identity.token,
    })?)?;
    let body = request::encode(&json!({
        "userid": identity.userid,
        "t_userid": identity.userid,
        "p": proof.to_uppercase(),
        "area_code": "1",
        "list_type": kind,
        "cover": 2,
        "concept": "1",
    }))?;
    send(
        client,
        identity,
        true,
        path,
        reqwest::Method::POST,
        params,
        body,
        "RecentPlayRankProtocol",
    )
    .await
}
pub fn data(bytes: &[u8]) -> Result<Value, ApiError> {
    let wire: crate::util::response::Envelope<Value> = request::decode(bytes)?;
    request::success(wire.status, wire.error_code)?;
    Ok(wire.data)
}
