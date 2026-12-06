use echo_api::{module::personal_fm, util::request::Identity};
use serde_json::{Value, json};

fn body(query: Value) -> Value {
    let identity: Identity = serde_json::from_value(json!({
        "userid":900001,"token":"fixture-token","mid":"fixture-mid","dfid":"fixture-dfid"
    }))
    .unwrap();
    personal_fm::body(
        &identity,
        serde_json::from_value(query).unwrap(),
        1234567890000,
    )
    .unwrap()
}

#[test]
fn android_defaults_and_token_envelope_match_the_source_request() {
    let body = body(json!({"action":"login"}));
    for (key, expected) in [
        ("platform", json!("android")),
        ("m_type", json!(0)),
        ("vip_flags", json!(3)),
        ("uuid", json!("-")),
        ("playlist_ver", json!(2)),
        ("active_swtich", json!("on")),
        ("area_code", json!("1")),
        ("callerid", json!("0")),
        ("recommend_source_locked", json!("0")),
        ("mark_list", json!("")),
        ("hash_like_list", json!("")),
    ] {
        assert_eq!(body[key], expected, "{key}");
    }
    // Node crypto.createCipheriv against the pinned upstream ASCII key/IV.
    assert_eq!(
        body["u_info"],
        "b874cb5e51d560ddfba6c8360a96dfe98c57ab7f65772b39cfc21b305be9e8d8"
    );
    assert!(body.get("new_sync_point").is_none());
    assert!(body.get("client_playlist").is_none());
}

#[test]
fn sync_cursor_is_login_only_and_feedback_keeps_its_audio_fields() {
    for action in ["login", "play", "change_song_pool", "click_red", "garbage"] {
        let body = body(
            json!({"action":action,"new_sync_point":42,"mark_list":"server-mark",
            "hash_like_list":"abc-def","songid":123,"hash":"abc","playtime":12,
            "cur_mark":"track-mark","is_overplay":true}),
        );
        assert_eq!(body["mark_list"], "server-mark");
        assert_eq!(body["hash_like_list"], "abc-def");
        assert_eq!(
            body["new_sync_point"],
            if action == "login" {
                json!(42)
            } else {
                Value::Null
            }
        );
        assert_eq!(body["songid"], 123);
        assert_eq!(body["playtime"], 12);
        assert_eq!(body["cur_mark"], "track-mark");
        assert_eq!(body["is_overplay"], 1);
    }
    assert!(
        body(json!({"action":"login","new_sync_point":0}))
            .get("new_sync_point")
            .is_none()
    );
}

#[test]
fn sync_values_are_optional_and_do_not_reject_successful_empty_feeds() {
    // Shape perturbations of the sampled data fields, not fabricated captures.
    for data in [
        json!({}),
        json!({"mark_list":"","sync_point":0}),
        json!({"mark_list":"mark","sync_point":"42","future_field":[1,2]}),
    ] {
        let out =
            personal_fm::convert(&serde_json::to_vec(&json!({"status":1,"data":data})).unwrap())
                .unwrap();
        assert!(out.songs.is_empty());
        assert_eq!(
            out.mark_list.as_deref(),
            data.get("mark_list").and_then(Value::as_str)
        );
        if data.get("sync_point").is_some() {
            assert_eq!(
                out.sync_point,
                Some(if data["sync_point"] == 0 { 0 } else { 42 })
            );
        } else {
            assert!(out.sync_point.is_none());
        }
        if data.get("future_field").is_some() {
            assert_eq!(out.provider_extension["future_field"], json!([1, 2]));
        }
    }
}

#[test]
fn profile_request_keeps_official_fields_and_omits_unknown_mixsong_id() {
    let profile = json!([
        {"A":1,"T":466,"C":2,"f":32,"h":"abc","m":123,"s":0},
        {"A":3,"T":467,"C":1,"f":1,"h":"def","s":128},
        {"A":4,"T":468,"C":1,"f":0,"h":"ghi","m":456,"s":1},
        {"A":5,"T":469,"C":1,"f":0,"h":"jkl","s":0}
    ]);
    assert_eq!(
        body(json!({"action":"login","client_playlist":profile}))["client_playlist"],
        profile
    );
    assert_eq!(
        body(json!({"action":"change_song_pool","client_playlist":profile}))["client_playlist"],
        profile
    );
    let too_many = vec![profile[0].clone(); 1201];
    let identity: Identity = serde_json::from_value(json!({
        "userid":900001,"token":"fixture-token","mid":"fixture-mid","dfid":"fixture-dfid"
    }))
    .unwrap();
    let query = serde_json::from_value(json!({"client_playlist":too_many})).unwrap();
    assert!(personal_fm::body(&identity, query, 1).is_err());
}
