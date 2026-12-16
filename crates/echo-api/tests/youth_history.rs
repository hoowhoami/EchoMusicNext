//! Local raw captures are explicitly opt-in; these assertions check mapping,
//! not upstream availability or a manufactured listening occurrence.
use echo_api::module::{
    youth_listen_rank as rank, youth_listen_rank_total as total, youth_playhistory_get as history,
    youth_playhistory_upload as upload,
};
use serde_json::Value;
fn capture(name: &str, file: &str) -> Value {
    let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/api");
    serde_json::from_slice::<Value>(&std::fs::read(root.join(name).join(file)).unwrap()).unwrap()["responses"][0]["payload"].clone()
}
#[test]
fn actual_rank_preserves_all_songs_counts_resources_and_unknown_extensions() {
    for kind in 0..=1 {
        let wire = capture(
            "youth_listen_rank",
            &format!("current-{kind}-20261201.json"),
        );
        let p = rank::convert(&serde_json::to_vec(&wire).unwrap()).unwrap();
        let rows = wire["data"]["lists"].as_array().unwrap();
        assert_eq!(p.items.len(), rows.len());
        assert_eq!(p.items.len(), 120);
        assert_eq!(p.listen_total, wire["data"]["listen_total"].as_u64());
        for (song, row) in p.items.iter().zip(rows) {
            assert_eq!(
                song["id"].as_str().unwrap(),
                row["album_audio_id"].to_string()
            );
            assert_eq!(song["metadata"]["listen_count"], row["listen_count"]);
            assert_eq!(song["duration_ms"], row["duration"]);
            assert_eq!(song["metadata"]["provider_extension"], *row);
            assert_eq!(
                song["metadata"]["rights"]["copyright_attributes"],
                row["trans_param"]["cpy_attr0"]
            );
            assert!(
                song["metadata"]["resources"]
                    .as_array()
                    .unwrap()
                    .iter()
                    .any(|r| r["quality"] == "source" && r["hash"] == row["hash"])
            );
        }
    }
}
#[test]
fn actual_cloud_maps_ledger_and_typed_catalog_facts() {
    let w = capture("youth_playhistory_get", "current-0-20261201.json");
    let p = history::convert(&serde_json::to_vec(&w).unwrap()).unwrap();
    assert_eq!(p.items.len(), w["data"]["songs"].as_array().unwrap().len());
    assert_eq!(p.has_more, Some(true));
    let value = serde_json::to_value(&p).unwrap();
    assert!(value.get("cursor").is_some());
    for (song, row) in p.items.iter().zip(w["data"]["songs"].as_array().unwrap()) {
        assert_eq!(song["id"].as_str().unwrap(), row["mxid"].to_string());
        assert_eq!(song["metadata"]["play_count"], row["pc"]);
        assert_eq!(
            song["metadata"]["played_at"].as_u64(),
            row["ot"].as_u64().map(|n| n * 1000)
        );
        assert_eq!(song["metadata"]["provider_extension"], row["info"]);
    }
}
#[test]
fn actual_upload_and_total_are_successful_without_invented_ack_fields() {
    let w = capture("youth_playhistory_upload", "current-0-20261201.json");
    let ack = upload::convert(&serde_json::to_vec(&w).unwrap()).unwrap();
    assert!(ack.accepted);
    assert_eq!(ack.details, w["data"]);
    let deletion = capture("youth_playhistory_upload", "deletion-20261216.json");
    let ack = upload::convert(&serde_json::to_vec(&deletion).unwrap()).unwrap();
    assert!(ack.accepted);
    assert_eq!(ack.details, deletion["data"]);
    assert_eq!(ack.cursor.as_deref(), deletion["data"]["bp"].as_str());
    assert!(ack.details.get("uploaded_mix_ids").is_none());
    assert!(ack.details.get("upload_result").is_none());
    let w = capture("youth_listen_rank_total", "current-0-20261201.json");
    let t = total::convert(&serde_json::to_vec(&w).unwrap()).unwrap();
    assert_eq!(t.listen_total, w["data"]["listen_total"].as_u64());
    assert_eq!(t.cover.split(',').count(), 3);
}
