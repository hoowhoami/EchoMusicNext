//! Concept H5 listening ranks; independent from main-site grades and VIP growth.
//! Source: MakcRe/KuGouMusicApi youth_listen_level_rank.js, verified 2026-11-29.
use super::user_vip_detail::{self, Memberships};
use crate::{
    error::ApiError,
    util::{
        crypto,
        request::{self, ApiClient, Endpoint, Identity, Origin},
        signature,
    },
};
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Query {
    pub rank_type: u32,
    pub page: u32,
    pub page_size: u32,
}
#[derive(Deserialize)]
struct Data {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    userid: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    rank_type: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    rank: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    rank_percent: Option<f64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    rank_distance: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    point: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_speed: Option<f64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_grade: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_grade_point: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_current_point: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_next_grade: Option<u32>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_next_grade_point: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_current_grade_min: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_next_grade_min: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_remain_grade_min: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    duration: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    province_id: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    city_id: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    total: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    next_updatetime: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    nickname: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    pic: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    province_name: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    city_name: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    reg_time: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    servertime: String,
    #[serde(default, deserialize_with = "crate::util::response::list")]
    rank_list: Vec<Entry>,
    #[serde(default, deserialize_with = "crate::util::response::number_map")]
    p_speed_info: BTreeMap<String, Option<f64>>,
    #[serde(default)]
    vipinfo: serde_json::Value,
    #[serde(flatten)]
    extension: BTreeMap<String, serde_json::Value>,
}
#[derive(Deserialize)]
struct Entry {
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    userid: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    rank: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    p_speed: Option<f64>,
    #[serde(default, deserialize_with = "crate::util::response::optional")]
    point: Option<u64>,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    nickname: String,
    #[serde(default, deserialize_with = "crate::util::response::text")]
    pic: String,
    #[serde(default)]
    vipinfo: serde_json::Value,
    #[serde(flatten)]
    extension: BTreeMap<String, serde_json::Value>,
}
#[derive(Serialize)]
pub struct RankEntry {
    pub user_id: Option<u64>,
    pub rank: Option<u64>,
    pub nickname: String,
    pub avatar_url: String,
    pub listening_speed: Option<f64>,
    pub points: Option<u64>,
    pub membership: Option<Memberships>,
    pub membership_raw: serde_json::Value,
    pub extension: BTreeMap<String, serde_json::Value>,
}
#[derive(Serialize)]
pub struct RankPage {
    pub user_id: Option<u64>,
    pub rank_type: Option<u32>,
    pub rank: Option<u64>,
    pub rank_percent: Option<f64>,
    pub rank_distance: Option<u64>,
    pub period_points: Option<u64>,
    pub listening_speed: Option<f64>,
    pub grade: Option<u32>,
    pub grade_points: Option<u64>,
    pub current_points: Option<u64>,
    pub next_grade: Option<u32>,
    pub next_grade_points: Option<u64>,
    pub current_grade_minutes: Option<u64>,
    pub next_grade_minutes: Option<u64>,
    pub remaining_minutes: Option<u64>,
    pub listening_minutes: Option<u64>,
    pub province_id: Option<u64>,
    pub city_id: Option<u64>,
    pub total: Option<u64>,
    pub next_update: Option<u64>,
    pub nickname: String,
    pub avatar_url: String,
    pub province_name: String,
    pub city_name: String,
    pub registered_at: String,
    pub server_time: String,
    pub speed_tiers: BTreeMap<String, Option<f64>>,
    pub membership: Option<Memberships>,
    pub membership_raw: serde_json::Value,
    pub entries: Vec<RankEntry>,
    pub extension: BTreeMap<String, serde_json::Value>,
}
fn membership(value: &serde_json::Value) -> Result<Option<Memberships>, ApiError> {
    if value.is_object() {
        user_vip_detail::from_value(value.clone()).map(Some)
    } else {
        Ok(None)
    }
}
pub fn convert(bytes: &[u8]) -> Result<RankPage, ApiError> {
    let wire: crate::util::response::Envelope<serde_json::Value> = request::decode(bytes)?;
    request::success(wire.status, wire.error_code)?;
    let d: Data = crate::util::response::from_value(wire.data).map_err(|_| ApiError::decode())?;
    Ok(RankPage {
        user_id: d.userid,
        rank_type: d.rank_type,
        rank: d.rank,
        rank_percent: d.rank_percent,
        rank_distance: d.rank_distance,
        period_points: d.point,
        listening_speed: d.p_speed,
        grade: d.p_grade,
        grade_points: d.p_grade_point,
        current_points: d.p_current_point,
        next_grade: d.p_next_grade,
        next_grade_points: d.p_next_grade_point,
        current_grade_minutes: d.p_current_grade_min,
        next_grade_minutes: d.p_next_grade_min,
        remaining_minutes: d.p_remain_grade_min,
        listening_minutes: d.duration,
        province_id: d.province_id,
        city_id: d.city_id,
        total: d.total,
        next_update: d.next_updatetime,
        nickname: d.nickname,
        avatar_url: d.pic,
        province_name: d.province_name,
        city_name: d.city_name,
        registered_at: d.reg_time,
        server_time: d.servertime,
        membership: membership(&d.vipinfo)?,
        membership_raw: d.vipinfo,
        speed_tiers: d.p_speed_info,
        extension: d.extension,
        entries: d
            .rank_list
            .into_iter()
            .map(|v| {
                Ok(RankEntry {
                    user_id: v.userid,
                    rank: v.rank,
                    nickname: v.nickname,
                    avatar_url: v.pic,
                    listening_speed: v.p_speed,
                    points: v.point,
                    membership: membership(&v.vipinfo)?,
                    membership_raw: v.vipinfo,
                    extension: v.extension,
                })
            })
            .collect::<Result<_, ApiError>>()?,
    })
}
pub async fn execute(
    client: &ApiClient,
    identity: &Identity,
    query: Query,
) -> Result<Vec<u8>, ApiError> {
    if identity.userid == 0 || identity.token.is_empty() {
        return Err(ApiError::new("authentication", "请先登录"));
    }
    if !(2..=4).contains(&query.rank_type)
        || query.page == 0
        || !(1..=100).contains(&query.page_size)
    {
        return Err(ApiError::new("input", "排行榜分页参数无效"));
    }
    #[derive(Serialize)]
    struct Plain<'a> {
        token: &'a str,
        page: u32,
        page_size: u32,
        rank_type: u32,
        busi_type: &'a str,
        get_type: u32,
    }
    #[derive(Serialize)]
    struct Body {
        userid: String,
        p: String,
        params: String,
    }
    let time = request::unix_milliseconds()?;
    let plain = request::encode(&Plain {
        token: &identity.token,
        page: query.page,
        page_size: query.page_size,
        rank_type: query.rank_type,
        busi_type: "concept",
        get_type: 3,
    })?;
    let (p, params) = crypto::h5_parameter_envelope(&plain, time)?;
    let body = request::encode(&Body {
        userid: identity.userid.to_string(),
        p,
        params,
    })?;
    let mut parameters = BTreeMap::from([
        ("appid".into(), "3116".into()),
        ("clientver".into(), "11621".into()),
        ("clienttime".into(), time.to_string()),
        ("srcappid".into(), "2919".into()),
        ("userid".into(), identity.userid.to_string()),
        ("token".into(), identity.token.clone()),
        ("mid".into(), identity.mid.clone()),
        ("uuid".into(), "-".into()),
        ("dfid".into(), identity.dfid.clone()),
    ]);
    parameters.insert("signature".into(), signature::web(&parameters, &body));
    let user = identity.userid.to_string();
    let time = time.to_string();
    let bytes = client
        .request_h5(
            identity,
            Endpoint {
                origin: Origin::ConceptUserInfo,
                path: "/v1/youth/get_rank_list",
                router: Some("userinfoservice.kugou.com"),
                method: reqwest::Method::POST,
                params: parameters,
                body,
                headers: &[
                    (
                        "User-Agent",
                        "Android16-1070-11621-130-0-mobileCallProtocol-wifi",
                    ),
                    ("Content-Type", "application/json"),
                    ("KG-THash", "26c94b9"),
                    ("KG-Rec", "1"),
                    ("KG-RC", "1"),
                    ("KG-RFB", "0"),
                    ("KG-FAKE", &user),
                    ("KG-CLIENTTIMEMS", &time),
                ],
            },
        )
        .await?;
    request::encode(&convert(&bytes)?)
}

#[cfg(all(test, feature = "local-api-fixtures"))]
mod tests {
    use serde_json::Value;
    fn sample(path: &str) -> Vec<u8> {
        let p = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures/api")
            .join(path);
        let record: Value = serde_json::from_slice(&std::fs::read(p).unwrap()).unwrap();
        serde_json::to_vec(&record["responses"][0]["payload"]).unwrap()
    }
    #[test]
    fn listening_ranks_preserve_real_scopes_and_unknown_facts() {
        use crate::module::youth_listen_level_rank::convert;
        for (account, grade, speed) in [(1, 15, 2.0), (2, 6, 1.5)] {
            for scope in [2, 3, 4] {
                let bytes = sample(&format!(
                    "youth_listen_level_rank/account-{account}-rank-{scope}-20261129.json"
                ));
                let rank = convert(&bytes).unwrap();
                assert_eq!(rank.grade, Some(grade));
                assert_eq!(rank.listening_speed, Some(speed));
                assert_eq!(rank.rank_type, Some(scope));
                assert_eq!(rank.entries.len(), 30);
                assert_eq!(rank.total, Some(if scope == 2 { 1000 } else { 100 }));
                assert_eq!(rank.next_update, Some(0));
                assert_eq!(rank.speed_tiers["p1"], Some(1.5));
                assert_eq!(
                    rank.membership.as_ref().unwrap().user_type_code,
                    Some(if account == 1 { 21 } else { 13 })
                );
                assert!(
                    rank.membership
                        .as_ref()
                        .unwrap()
                        .extension
                        .contains_key("annual_fee_end_time")
                );
                assert!(rank.entries[0].rank.is_some());
                assert!(rank.entries[0].points.is_some());
                assert!(rank.entries[0].membership.is_some());
                if account == 1 && scope == 3 {
                    assert_eq!(rank.rank, Some(12));
                }
                if account == 1 && scope == 4 {
                    assert_eq!(rank.rank, Some(6));
                }
                if account == 2 {
                    assert_eq!(rank.rank, None);
                    assert!(rank.rank_percent.is_some());
                }
                let mut sparse: Value = serde_json::from_slice(&bytes).unwrap();
                for key in [
                    "p_grade",
                    "p_speed",
                    "p_current_point",
                    "p_remain_grade_min",
                ] {
                    sparse["data"][key] = Value::Null;
                }
                sparse["data"]["rank_list"][0]["userid"] = Value::Null;
                sparse["data"]["rank_list"][0]["vipinfo"] = Value::Null;
                sparse["data"]["provider_future"] = serde_json::json!({"value":7});
                sparse["data"]["rank_list"][0]["future_entry"] = 9.into();
                let unknown = convert(&serde_json::to_vec(&sparse).unwrap()).unwrap();
                assert_eq!(unknown.grade, None);
                assert_eq!(unknown.listening_speed, None);
                assert_eq!(unknown.current_points, None);
                assert_eq!(unknown.remaining_minutes, None);
                assert_eq!(unknown.entries.len(), 30);
                assert_eq!(unknown.entries[0].user_id, None);
                assert!(unknown.entries[0].membership.is_none());
                assert_eq!(unknown.extension["provider_future"]["value"], 7);
                assert_eq!(unknown.entries[0].extension["future_entry"], 9);
            }
        }
        assert!(convert(br#"{"status":0,"error_code":20018}"#).is_err());
    }

    #[test]
    #[ignore = "Explicit read-only live rank verification; identities arrive only through stdin"]
    fn listening_ranks_live_saved_accounts() {
        use crate::{
            module::youth_listen_level_rank::{self, Query},
            util::request::{ApiClient, Identity},
        };
        use std::io::Read;
        let mut input = String::new();
        std::io::stdin().read_to_string(&mut input).unwrap();
        let identities: Vec<Identity> = serde_json::from_str(&input).expect("identity input");
        let runtime = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .unwrap();
        runtime.block_on(async {
            let client = ApiClient::new().unwrap();
            for (index, identity) in identities.iter().enumerate() {
                for rank_type in [2, 3, 4] {
                    let bytes = youth_listen_level_rank::execute(
                        &client,
                        identity,
                        Query {
                            rank_type,
                            page: 1,
                            page_size: 30,
                        },
                    )
                    .await
                    .expect("native rank request");
                    let value: Value = serde_json::from_slice(&bytes).unwrap();
                    println!(
                        "account={} scope={} grade={} speed={} rank={} percent={} rows={}",
                        index + 1,
                        rank_type,
                        value["grade"],
                        value["listening_speed"],
                        value["rank"],
                        value["rank_percent"],
                        value["entries"].as_array().unwrap().len()
                    );
                    assert!(value["grade"].is_number());
                    assert_eq!(value["entries"].as_array().unwrap().len(), 30);
                }
            }
        });
    }
}
