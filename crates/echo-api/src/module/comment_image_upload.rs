//! One selected, preprocessed comment picture. Neither the BSS credential nor
//! the image bytes are part of the final comment submission.
use crate::{
    error::ApiError,
    util::{
        request::{self, ApiClient, Identity},
        signature,
    },
};

use md5::{Digest, Md5};
use reqwest::Method;
use std::collections::BTreeMap;
pub const MAX_IMAGE_BYTES: usize = 10 * 1024 * 1024;

fn params(i: &Identity) -> Result<BTreeMap<String, String>, ApiError> {
    Ok(BTreeMap::from([
        ("bucket".into(), "cmtimg".into()),
        ("userid".into(), i.userid.to_string()),
        ("token".into(), i.token.clone()),
        ("dfid".into(), i.dfid.clone()),
        ("mid".into(), i.mid.clone()),
        ("uuid".into(), i.uuid.clone()),
        ("appid".into(), "3116".into()),
        ("clientver".into(), "11440".into()),
        ("clienttime".into(), request::unix_seconds()?.to_string()),
    ]))
}
fn extension(data: &[u8]) -> Result<&'static str, ApiError> {
    if data.len() < 12 || data.len() > MAX_IMAGE_BYTES {
        return Err(ApiError::new("input", "图片为空或超过 10MB"));
    }
    if data.starts_with(b"\xff\xd8\xff") {
        Ok("jpg")
    } else if data.starts_with(b"\x89PNG\r\n\x1a\n") {
        Ok("png")
    } else if data.starts_with(b"RIFF") && &data[8..12] == b"WEBP" {
        Ok("webp")
    } else {
        Err(ApiError::new("input", "仅支持 JPG、PNG、WebP 图片"))
    }
}
fn data(bytes: &[u8]) -> Result<serde_json::Value, ApiError> {
    let wire: crate::util::response::DefaultDataEnvelope<serde_json::Value> =
        request::decode(bytes)?;
    if let Err(mut error) = request::success(wire.status, wire.error_code) {
        let raw: serde_json::Value = request::decode(bytes)?;
        if let Some(msg) = ["message", "msg", "error_msg"]
            .iter()
            .find_map(|key| raw[*key].as_str().filter(|s| !s.is_empty()))
        {
            error.message = msg.into();
        }
        return Err(error);
    }
    Ok(wire.data)
}
pub async fn execute(c: &ApiClient, i: &Identity, bytes: Vec<u8>) -> Result<Vec<u8>, ApiError> {
    if i.userid == 0 || i.token.is_empty() {
        return Err(ApiError::new("authentication", "请先登录后再上传图片"));
    }

    let ext = extension(&bytes)?;
    let mut p = params(i)?;
    for (k, v) in [
        ("filename", ""),
        ("method", "POST"),
        ("loginType", "1"),
        ("extranet", "1"),
        ("version", "11440"),
    ] {
        p.insert(k.into(), v.into());
    }
    p.insert(
        "buVerifyCode".into(),
        format!("{:x}", Md5::digest(b"3116cmtimg7915f8a960727876")),
    );
    p.insert("signature".into(), signature::android(&p, &[]));
    let auth = data(
        &c.request_cloud_upload(
            "https://gateway.kugou.com/bsstrackercdngz/v1/upload/auth",
            Method::GET,
            p,
            "",
            Vec::new(),
        )
        .await?,
    )?;
    let token = auth["authorization"]
        .as_str()
        .filter(|s| !s.is_empty())
        .ok_or_else(ApiError::decode)?;
    let mut p = params(i)?;
    for (k, v) in [
        ("extendname", ext),
        ("authorization", token),
        ("use_ext", "1"),
        ("body_empty", "1"),
    ] {
        p.insert(k.into(), v.into());
    }
    p.insert("signature".into(), signature::android(&p, &[]));
    let result = data(
        &c.request_cloud_upload(
            "https://bssul.service.kugou.com/v3/upload",
            Method::POST,
            p,
            token,
            bytes,
        )
        .await?,
    )?;
    let filename = result["x-bss-filename"]
        .as_str()
        .filter(|s| !s.is_empty())
        .ok_or_else(ApiError::decode)?;
    if result["x-bss-bucket"] != "cmtimg" {
        return Err(ApiError::decode());
    }
    request::encode(&serde_json::json!({"url":format!("https://cmtimgbssdl.kugou.com/{filename}")}))
}
