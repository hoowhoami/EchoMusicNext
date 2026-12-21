use crate::{
    error::ApiError,
    util::{
        detail_protocol::*,
        request::{self, ApiClient, Identity, Origin},
    },
};
use serde_json::{Value, json};

pub fn convert(bytes: &[u8]) -> Result<Value, ApiError> {
    let d = data(bytes)?;
    let mut days = std::collections::BTreeMap::new();
    for row in rows(&d["lists"]) {
        let Some(mut ts) = number(&row["date"]) else {
            continue;
        };
        if ts >= 1_000_000_000_000 {
            ts /= 1000;
        }
        let index = &row["exponent"];
        let Some(value) = index
            .as_f64()
            .or_else(|| index.as_str()?.parse::<f64>().ok())
        else {
            continue;
        };
        if !(1..=253_402_300_799).contains(&ts) || !value.is_finite() || value < 0. {
            continue;
        }
        days.insert((ts + 28800) / 86400, json!({"timestamp":ts,"index":value}));
        if days.len() > 366 {
            days.pop_first();
        }
    }
    let points = days.into_values().collect::<Vec<_>>();
    Ok(json!({"points": points, "count": number(&d["count"])}))
}

pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    id: u64,
    days: u16,
) -> Result<Vec<u8>, ApiError> {
    if !matches!(days, 30 | 90 | 366) {
        return Err(ApiError::new("input", "歌曲指数周期无效"));
    }
    let mut params = super::song_exponent::web_params(identity);
    params.insert("mixsongid".into(), id.to_string());
    params.insert("lastday".into(), days.to_string());
    request::encode(&convert(
        &read(
            client,
            identity,
            Origin::WebGateway,
            "/count/v1/audio/exponent",
            params,
            None,
        )
        .await?,
    )?)
}

#[test]
fn trend_uses_real_days_and_preserves_zero() {
    let bytes = serde_json::to_vec(&json!({"status":1,"data":{"lists":[
        {"date":1797696000000u64,"exponent":"23.1"},{"date":1795190400,"exponent":9},
        {"date":1795190400,"exponent":0},{"date":1795290400,"exponent":null},
        {"date":1795390400,"exponent":-3},{"date":0,"exponent":1}
    ]}}))
    .unwrap();
    assert_eq!(
        convert(&bytes).unwrap()["points"],
        json!([{"timestamp":1795190400,"index":0.0},{"timestamp":1797696000,"index":23.1}])
    );
}
