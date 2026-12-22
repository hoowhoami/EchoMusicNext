//! Public tests exercise cursor handling. Captured provider payloads stay local.
use echo_api::module::youth_classify_songs::Pages;

#[test]
fn a_failed_continuation_never_publishes_a_prefix() {
    let mut pages = Pages::default();
    let first = br#"{"status":1,"errcode":0,"data":{"has_more":1,"offset":87,"songs":[{"mixsongid":9007199254740993}]}}"#;
    assert!(pages.accept(first).unwrap().is_none());
    let failed = br#"{"status":0,"errcode":20017}"#;
    assert_eq!(pages.accept(failed).unwrap_err().code, Some(20017));
    assert!(pages.accept(first).is_err());
    let mut pages = Pages::default();
    assert!(pages.accept(first).unwrap().is_none());
    let last =
        br#"{"status":1,"errcode":0,"data":{"has_more":0,"songs":[{"mixsongid":"42","scid":8}]}}"#;
    let page = pages.accept(last).unwrap().unwrap();
    assert_eq!(page["items"].as_array().unwrap().len(), 2);
    assert_eq!(page["items"][0]["id"], "9007199254740993");
    assert_eq!(
        page["items"].as_array().unwrap().last().unwrap()["scid"],
        "8"
    );
}

#[test]
fn mixed_versions_and_degraded_results_are_retriable_errors() {
    let mut pages = Pages::default();
    let first = br#"{"status":1,"errcode":0,"data":{"has_more":1,"offset":200,"list_ver":7}}"#;
    assert!(pages.accept(first).unwrap().is_none());
    let other = br#"{"status":1,"errcode":0,"data":{"has_more":0,"list_ver":8}}"#;
    assert!(pages.accept(other).is_err());
    let degraded = br#"{"status":1,"errcode":0,"data":{"downgrade":1}}"#;
    assert!(Pages::default().accept(degraded).is_err());
}

#[cfg(feature = "local-api-fixtures")]
#[test]
fn maps_current_favorite_classification_captures() {
    use echo_api::module::{youth_audio_cover, youth_audio_extend, youth_classify_version};
    use serde_json::Value;
    fn payload(name: &str) -> Vec<u8> {
        let file = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join(format!(
            "../../tests/fixtures/api/youth_{name}/current-20261222.json"
        ));
        let capture = serde_json::from_slice::<Value>(&std::fs::read(file).unwrap()).unwrap();
        serde_json::to_vec(&capture["responses"][0]["payload"]).unwrap()
    }
    let definition = youth_classify_version::convert(&payload("classify_version")).unwrap();
    assert_eq!(definition["cards"].as_array().unwrap().len(), 26);
    assert_eq!(definition["groups"][2]["types"], serde_json::json!([15]));
    assert_eq!(definition["cards"][0]["minimum"], 10);
    assert_eq!(definition["visible"], true);
    let page = Pages::default()
        .accept(&payload("classify_songs"))
        .unwrap()
        .unwrap();
    assert_eq!(page["items"].as_array().unwrap().len(), 94);
    assert_eq!(page["items"][0]["id"], definition["cards"][0]["first_id"]);
    let extra = youth_audio_extend::convert(&payload("audio_extend")).unwrap();
    let song = &extra["items"][0];
    assert_eq!(song["id"], "32155307");
    assert_eq!(song["published"], 1);
    assert_eq!(song["genre"], "589824");
    assert_eq!(song["attributes"], "2474975178752");
    assert_eq!(song["language"], "粤语");
    assert_eq!(song["year"], 1993);
    assert_eq!(song["bpm"], 76);
    assert_eq!(song["artists"][0]["name"], "BEYOND");
    let cover = youth_audio_cover::convert(&payload("audio_cover")).unwrap();
    assert!(cover["cover_url"].as_str().unwrap().contains("/{size}/"));
}
