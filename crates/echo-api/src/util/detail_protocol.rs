//! Shared transport and errcode envelope for catalog detail reads. Web POST
//! requests sign exactly the bytes that go to the gateway.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Endpoint, Identity, Origin},
        response,
    },
};
use serde::Deserialize;
use serde_json::Value;
use std::collections::BTreeMap;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PageQuery {
    pub id: u64,
    pub page: u32,
    pub page_size: u32,
}

impl PageQuery {
    pub fn validate(&self) -> Result<(), ApiError> {
        if self.id == 0 || self.page == 0 || !(1..=100).contains(&self.page_size) {
            return Err(ApiError::new("input", "分页参数无效"));
        }
        Ok(())
    }
}

pub async fn read(
    client: &ApiClient,
    identity: &Identity,
    origin: Origin,
    path: &str,
    mut params: BTreeMap<String, String>,
    post: Option<Vec<u8>>,
) -> Result<Vec<u8>, ApiError> {
    if matches!(origin, Origin::WebGateway) {
        params.insert("srcappid".into(), "2919".into());
    }
    client
        .request_endpoint(
            identity,
            Endpoint {
                origin,
                path,
                router: None,
                method: if post.is_some() {
                    reqwest::Method::POST
                } else {
                    reqwest::Method::GET
                },
                params,
                body: post.unwrap_or_default(),
                headers: &[],
            },
        )
        .await
}

pub fn data(bytes: &[u8]) -> Result<Value, ApiError> {
    #[derive(Deserialize)]
    struct Wire {
        #[serde(deserialize_with = "response::scalar")]
        status: u32,
        #[serde(default, deserialize_with = "response::scalar")]
        errcode: i64,
        #[serde(default, deserialize_with = "response::scalar")]
        error_code: i64,
        #[serde(default, deserialize_with = "response::text")]
        errmsg: String,
        #[serde(default, deserialize_with = "response::text")]
        error: String,
        #[serde(default)]
        data: Value,
    }
    let wire: Wire = request::decode_envelope(bytes, "errcode")?;
    let code = if wire.errcode != 0 {
        wire.errcode
    } else {
        wire.error_code
    };
    if let Err(mut error) = request::success(wire.status, code) {
        if let Some(message) = [wire.errmsg, wire.error]
            .into_iter()
            .find(|s| !s.trim().is_empty())
        {
            error.message = message;
        }
        return Err(error);
    }
    Ok(wire.data)
}
pub fn rows(value: &Value) -> &[Value] {
    value.as_array().map_or(&[], Vec::as_slice)
}
pub fn number(value: &Value) -> Option<u64> {
    response::from_value(value.clone()).ok()
}
pub fn text(value: &Value) -> String {
    response::from_value(value.clone()).unwrap_or_default()
}
