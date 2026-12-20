//! Upstream response fixtures and derived optional-field robustness cases.
//! Offline variations do not become runtime admission conditions.
use echo_api::{
    module,
    util::{comment, comment_write},
};
use serde_json::{Value, json};
fn payload(module: &str, name: &str) -> Vec<u8> {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/api")
        .join(module)
        .join(format!("{name}-song-mv-20261018.json"));
    let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    serde_json::to_vec(&record["responses"].as_array().unwrap().last().unwrap()["payload"]).unwrap()
}
#[test]
fn comments_keep_rows_relations_unknowns_and_independent_fields() {
    let first = comment::convert(&payload("comment_music", "detail-music-first")).unwrap();
    assert_eq!(first.comments.len(), 30);
    assert!(!first.categories.is_empty());
    assert_eq!(first.hot_words.len(), 20);
    let item = &first.comments[0];
    assert_eq!(item.resource_id, "154262");
    assert_eq!(item.category_id, "2364");
    assert!(!item.user_id.is_empty());
    assert!(item.likes.count.is_some());
    assert_eq!(item.mix_song_id, Some(32042818));
    assert_eq!(item.display_text, "[REDACTED]");
    assert!(!item.extension.is_empty());
    let category = comment::convert(&payload("comment_music_classify", "detail-classify")).unwrap();
    assert_eq!(category.comments.len(), 20);
    assert_eq!(category.total, Some(72));
    let hot = comment::convert(&payload("comment_music_hotword", "detail-hotword")).unwrap();
    assert_eq!(hot.comments.len(), 30);
    assert!(hot.comments[0].images.is_empty());
    let floor = comment::convert(&payload("comment_floor", "detail-floor-resource-id")).unwrap();
    assert_eq!(floor.comments.len(), 10);
    assert_eq!(floor.reply_total, Some(10));
    assert!(!floor.comments[0].thread_id.is_empty());
    let partial = json!({"status":1,"list":[{"id":7,"content":"partial","reply_num":12,"like":{"count":4}},{"id":8,"images":""}],"count":null});
    let page = comment::convert(&serde_json::to_vec(&partial).unwrap()).unwrap();
    assert_eq!(page.comments.len(), 2);
    assert_eq!(page.comments[0].reply_count, Some(12));
    assert_eq!(page.comments[0].likes.count, Some(4));
    assert_eq!(page.comments[0].mix_song_id, None);
    assert_eq!(page.total, None);
}
#[test]
fn real_comment_singer_probes_keep_ordinary_pages() {
    // These default-filter response fixtures contain no singer collection.
    for name in [
        "detail-singer-comments",
        "detail-singer-gem",
        "detail-singer-xue",
    ] {
        let bytes = payload("comment_music", name);
        let raw: Value = serde_json::from_slice(&bytes).unwrap();
        assert!(raw.get("star_cmts").is_none());
        assert!(raw.get("star_comment").is_none());
        let page = comment::convert(&bytes).unwrap();
        assert_eq!(page.comments.len(), 30);
        assert!(page.total.unwrap() > 30);
        assert!(page.singer_comments.is_empty());
    }
    let bytes = payload("comment_music", "detail-singer-chuntingxue-deng");
    let raw: Value = serde_json::from_slice(&bytes).unwrap();
    let page = comment::convert(&bytes).unwrap();
    assert_eq!(page.comments.len(), 30);
    assert_eq!(page.singer_comments.len(), 1);
    let singer = &page.singer_comments[0];
    let expected = &raw["star_cmts"]["list"][0];
    assert_eq!(singer.id, expected["id"].as_i64().unwrap().to_string());
    assert_eq!(singer.content, expected["content"].as_str().unwrap());
    assert_eq!(singer.reply_count, expected["reply_num"].as_u64());
    assert_eq!(singer.likes.count, expected["like"]["count"].as_u64());
    assert_eq!(
        page.extension["star_cmts"]["title"],
        raw["star_cmts"]["title"]
    );
    assert_eq!(page.total, raw["count"].as_u64());
}
#[test]
fn real_video_versions_resolutions_and_urls() {
    let versions =
        module::kmr_audio_mv::convert(&payload("kmr_audio_mv", "detail-mv-versions")).unwrap();
    assert_eq!(versions.len(), 2);
    assert_eq!(versions[0].id, Some(33958));
    assert_eq!(versions[1].id, Some(756652));
    assert_eq!(versions[0].duration_ms, Some(270003));
    assert_eq!(versions[0].sources.len(), 4);
    assert!(
        versions[0]
            .sources
            .iter()
            .any(|s| s.codec == "H.265" && s.size_bytes == Some(13098344))
    );
    assert_eq!(versions[0].artists[0].id, Some(3520));
    assert_eq!(versions[0].tags.len(), 6);
    let detail = module::video_detail::convert(&payload("video_detail", "detail-video")).unwrap();
    assert_eq!(detail[0].id, Some(33958));
    assert_eq!(detail[0].sources.len(), 4);
    assert_eq!(detail[0].collection_count, Some(4357));
    let b = payload("video_url", "detail-source");
    let wire: Value = serde_json::from_slice(&b).unwrap();
    let hash = wire["data"].as_object().unwrap().keys().next().unwrap();
    let url = module::video_url::convert(&b, hash).unwrap().unwrap();
    assert_eq!(url.size_bytes, Some(21549465));
    assert!(!url.url.is_empty());
    assert_eq!(url.backup_urls.len(), 1);
    let rights =
        module::video_privilege::convert(&payload("video_privilege", "detail-privilege")).unwrap();
    assert_eq!(rights.len(), 1);
    assert_eq!(rights[0].status, Some(1));
    assert_eq!(rights[0].privilege, Some(0));
    // Facts without a playable hash remain available in the domain model.
    let partial = module::kmr_audio_mv::convert(
        br#"{"status":1,"data":[[{"h264":{"sd_filesize":123,"ld_hash":"independent-hash"}}]]}"#,
    )
    .unwrap();
    assert_eq!(partial[0].sources.len(), 1);
    assert_eq!(partial[0].sources[0].quality, "ld");
    assert_eq!(partial[0].sources[0].size_bytes, None);
    assert_eq!(partial[0].encodings[0].facts.sd_filesize, Some(123));
    assert_eq!(partial[0].id, None);
    let ordered = module::kmr_audio_mv::convert(br#"{"status":1,"data":[[{"h264":{"fhd_hash":"a","hd_hash":"b","qhd_hash":"c","sd_hash":"d","ld_hash":"e"}}]]}"#).unwrap();
    assert_eq!(
        ordered[0]
            .sources
            .iter()
            .map(|source| source.quality.as_str())
            .collect::<Vec<_>>(),
        ["fhd", "hd", "qhd", "sd", "ld"]
    );
}
#[test]
fn authors_and_barrage_preserve_actual_fields() {
    let bytes = payload("user_batch_union_vipinfo", "detail-author-products");
    let raw: Value = serde_json::from_slice(&bytes).unwrap();
    let authors = module::user_batch_union_vipinfo::convert(&bytes).unwrap();
    assert_eq!(
        authors.len(),
        raw["data"]["busi_vip"].as_object().unwrap().len()
    );
    assert!(!authors.is_empty());
    for author in authors {
        let rows = raw["data"]["busi_vip"][&author.user_id].as_array().unwrap();
        assert_eq!(author.products.len(), rows.len());
        for (product, row) in author.products.iter().zip(rows) {
            assert_eq!(product.product, row["product_type"].as_str().unwrap());
            assert_eq!(
                product.active_code,
                row["is_vip"].as_u64().map(|value| value as u32)
            );
        }
    }
    let barrage =
        module::video_barrage::convert(&payload("video_barrage", "detail-barrage")).unwrap();
    assert_eq!(barrage.comments.len(), 50);
    assert!(!barrage.resource_id.is_empty());
    assert!(!barrage.comments[0].content.is_empty());
    assert!(!barrage.comments[0].id.is_empty());
}
#[test]
fn achievements_counts_and_reversible_collection() {
    let ranks = module::song_ranking::convert(&payload("song_ranking", "detail-ranking")).unwrap();
    assert_eq!(ranks.info.len(), 3);
    let filtered = module::song_ranking_filter::convert(&payload(
        "song_ranking_filter",
        "detail-ranking-filter",
    ))
    .unwrap();
    assert_eq!(filtered.list.len(), 5);
    let favorites =
        module::favorite_count::convert(&payload("favorite_count", "detail-favorite-count"))
            .unwrap();
    assert_eq!(favorites[0].mixsongid, Some(32042818));
    assert!(favorites[0].count.is_some());
    assert!(
        module::mv_collect::convert(&payload("mv_collect", "detail-collection-add"))
            .unwrap()
            .accepted
    );
    assert!(
        module::mv_collect_del::convert(&payload("mv_collect_del", "detail-collection-remove"))
            .unwrap()
            .accepted
    );
}
#[test]
fn creator_comment_identity_is_not_an_account_cloud_list_id() {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/api/playlist_detail/public-list-playlist-detail-20261016.json");
    let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    let raw = &record["responses"].as_array().unwrap().last().unwrap()["payload"];
    let details = module::playlist_detail::convert(&serde_json::to_vec(raw).unwrap()).unwrap();
    assert!(!details.is_empty());
    let serialized = serde_json::to_value(&details[0]).unwrap();
    assert!(
        serialized["creator_list_id"]
            .as_u64()
            .is_some_and(|id| id > 0)
    );
    assert!(serialized["creator_id"].as_u64().is_some_and(|id| id > 0));
    assert!(serialized.get("listid").is_none());
}
#[test]
fn real_write_rejections_are_not_moderation_success() {
    assert_eq!(
        comment_write::convert(&payload("comment_album_send", "detail-album-send"))
            .unwrap_err()
            .code,
        Some(60045)
    );
    assert_eq!(
        comment_write::convert(&payload("comment_music_send", "detail-send"))
            .unwrap_err()
            .code,
        Some(60045)
    );
    assert_eq!(
        comment_write::convert(&payload("comment_floor_send", "detail-reply-nonexistent"))
            .unwrap_err()
            .code,
        Some(60046)
    );
    assert!(
        comment_write::convert(&payload("comment_music_del", "detail-delete-nonexistent")).is_err()
    );
}

#[test]
fn song_barrage_uses_its_sampled_pool_and_preserves_identity() {
    for (requested, expected) in [(100, 50), (1, 1)] {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join(format!(
            "../../tests/fixtures/api/song_barrage/playback-{requested}-20261019.json"
        ));
        let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
        let bytes = serde_json::to_vec(&record["responses"][0]["payload"]).unwrap();
        let page = module::song_barrage::convert(&bytes).unwrap();
        assert_eq!(page.comments.len(), expected);
        assert_eq!(page.resource_id, "154262");
        assert_eq!(page.total, Some(2767));
        let first = &page.comments[0];
        assert_eq!(first.code, "articulossong");
        assert_eq!(first.mix_song_id, Some(32042818));
        assert!(!first.user_id.is_empty());
        assert!(!first.content.is_empty());
    }
}

#[test]
fn explicit_comment_write_failure_is_not_an_acceptance() {
    let bytes = br#"{"status":1,"err_code":401,"message":"offline rejection"}"#;
    assert!(comment_write::convert(bytes).is_err());
}

#[test]
fn song_comment_orders_keep_images_and_page_totals() {
    for (operation, pictures) in [
        ("comment_music_main", 1),
        ("comment_rank_topliked", 0),
        ("comment_rank_newest", 2),
    ] {
        let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("../../tests/fixtures/api")
            .join(operation)
            .join("song-orders-20261217.json");
        let sample: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
        let bytes = serde_json::to_vec(&sample["responses"][0]["payload"]).unwrap();
        let page = comment::convert(&bytes).unwrap();
        assert_eq!(page.total, Some(11530));
        assert_eq!(page.comments.len(), 30);
        let images: Vec<_> = page.comments.iter().flat_map(|c| &c.images).collect();
        assert_eq!(images.len(), pictures);
        for image in images {
            assert_eq!(image.url, "https://example.invalid/image");
            assert!(image.width.unwrap() > 0 && image.height.unwrap() > 0);
            assert_eq!(image.extension["mark"], 1);
        }
    }
}

fn detail_sample(module: &str) -> Vec<u8> {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/api")
        .join(module)
        .join("pr308-20261220.json");
    let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    assert_eq!(record["http_status"], 200);
    serde_json::to_vec(&record["raw_response"]).unwrap()
}

#[test]
fn union_album_preserves_credits_and_playback_resources() {
    let album = module::album_audios::convert(&detail_sample("album_audios"), 1, 50).unwrap();
    assert_eq!(album["detail"]["publisher"], "华纳唱片");
    assert_eq!(album["detail"]["tag_type"], 1);
    assert_eq!(album["detail"]["video_urls"], json!([]));
    let mut source: Value = serde_json::from_slice(&detail_sample("album_audios")).unwrap();
    source["data"]["album_info"]["dycover"] = json!({
        "h264_url":"https://example.org/test.mp4",
        "h264_backup_url":["https://example.org/test.mp4", "file:///tmp/x", "https://user@example.org/bad", "https://example.org/alt.mp4"]
    });
    let dynamic =
        module::album_audios::convert(&serde_json::to_vec(&source).unwrap(), 1, 50).unwrap();
    assert_eq!(
        dynamic["detail"]["video_urls"],
        json!([
            "https://example.org/test.mp4",
            "https://example.org/alt.mp4"
        ])
    );
    assert_eq!(album["detail"]["rating_count"], 211);
    assert_eq!(album["detail"]["duration_ms"], 2465628);
    assert_eq!(album["detail"]["tags"].as_array().unwrap().len(), 3);
    assert_eq!(album["detail"]["artists"][0]["id"], 5826);
    assert_eq!(album["page"]["items"].as_array().unwrap().len(), 10);
    let row = &album["page"]["items"][0];
    assert_eq!(row["song"]["id"], "32161293");
    assert_eq!(row["song"]["title"], "超快感");
    assert_eq!(row["song"]["duration_ms"], 219715);
    assert!(
        row["metadata"]["resources"]
            .as_array()
            .unwrap()
            .iter()
            .any(|v| v["quality"] == "320" && v["size_bytes"] == 8789883)
    );
}
#[test]
fn artist_tabs_keep_listener_scopes_memory_flags_and_word_frequencies() {
    let bio = module::artist_info::convert(&detail_sample("artist_info")).unwrap();
    assert_eq!(bio["sections"][0]["title"], "简介");
    assert_eq!(bio["sections"][1]["title"], "基本资料");
    assert!(
        bio["sections"][2]["content"]
            .as_str()
            .unwrap()
            .contains("2000年")
    );
    assert_eq!(bio["monthly"], 13854791);
    assert_eq!(bio["listeners"][1]["label"], "作词月听众数");
    let authors = module::artist_author::convert(&detail_sample("artist_author")).unwrap();
    assert_eq!(authors["profiles"][0]["collaborators"][0]["id"], 149624);
    let memory = module::artist_memory::convert(&detail_sample("artist_memory")).unwrap();
    let tracks =
        module::artist_memory_listened::convert(&detail_sample("artist_memory_listened")).unwrap();
    assert_eq!(memory["items"], tracks["items"]);
    assert_eq!(memory["items"].as_array().unwrap().len(), 50);
    assert_eq!(memory["items"][0]["metadata"]["artist_listened"], false);
    assert_eq!(memory["stats"]["total"], 904);
    let words =
        module::artist_song_hotword::convert(&detail_sample("artist_song_hotword")).unwrap();
    assert_eq!(words["words"][0], json!({"word":"世界","frequency":113}));
    let matches =
        module::artist_song_hotword_songs::convert(&detail_sample("artist_song_hotword_songs"))
            .unwrap();
    assert_eq!(matches["items"].as_array().unwrap().len(), 45);
    assert_eq!(matches["items"][0]["id"], "32161300");
    assert_eq!(
        matches["items"][0]["metadata"]["resources"][2]["size_bytes"],
        24217798
    );
}
#[test]
fn song_index_retains_decimals_and_chart_history() {
    let basic = module::song_exponent::convert(&detail_sample("song_exponent")).unwrap();
    assert_eq!(basic["index"], 25454.05);
    assert_eq!(basic["listeners"], 55747109);
    let trend =
        module::song_exponent_trend::convert(&detail_sample("song_exponent_trend")).unwrap();
    assert_eq!(trend["points"].as_array().unwrap().len(), 30);
    assert_eq!(trend["points"][0]["timestamp"], 1795017600);
    let charts = module::song_exponent_rank::convert(&detail_sample("song_exponent_rank")).unwrap();
    assert_eq!(charts["charts"][0]["best"], 9);
    assert_eq!(charts["charts"][0]["history"][0]["position"], 320);
    assert_eq!(charts["custom"][0]["stats_key"], "song_kg_rank_cn_style");
}

fn playback_sample(module: &str, name: &str) -> Vec<u8> {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/api")
        .join(module)
        .join(format!("{name}-20261220.json"));
    let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    assert_eq!(record["http_status"], 200);
    serde_json::to_vec(&record["raw_response"]).unwrap()
}

#[test]
fn playback_related_scopes_listener_and_memory_by_identity() {
    use module::play_page_related::convert;
    let pair = playback_sample("play_page_related", "song-artist");
    let data = convert(&pair, 32042818, 3520).unwrap();
    assert_eq!(data["listeners"], 277);
    assert_eq!(data["artist"], "周杰伦");
    assert_eq!(data["first_like"], "2000.01.01");
    assert_eq!(data["artist_id"], "3520");
    assert!(data["plays"].is_null() && data["meet_days"].is_null());
    assert_eq!(data["artist_seconds"], 0);
    let mut enriched: Value = serde_json::from_slice(&pair).unwrap();
    let body = &mut enriched["data"];
    body["song_memory"]["first_listen"] = json!({"date":"2023.08.12","text":"清晨"});
    body["song_memory"]["meet_days"] = json!({"days":98});
    body["song_memory"]["accumulate_play"] = json!({"total":"36","duration":122});
    body["singer_memory"]["listen_duration"] = json!(3541);
    let full = convert(&serde_json::to_vec(&enriched).unwrap(), 32042818, 3520).unwrap();
    assert_eq!(full["first_listen"], "2023.08.12");
    assert_eq!(full["listen_note"], "清晨");
    assert_eq!(full["meet_days"], 98);
    assert_eq!(full["plays"], 36);
    assert_eq!(full["minutes"], 122);
    assert_eq!(full["artist_seconds"], 3541);
    let other = convert(&pair, 1, 2).unwrap();
    assert!(
        other["listeners"].is_null() && other["first_like"].is_null() && other["artist"].is_null()
    );
    let song = convert(&playback_sample("play_page_related", "song"), 312274678, 0).unwrap();
    assert!(song["artist"].is_null());
    assert_eq!(song["listeners"], 6799);
    let artist = convert(&playback_sample("play_page_related", "artist"), 0, 5826).unwrap();
    assert!(artist["listeners"].is_null());
    assert_eq!(artist["artist"], "孙燕姿");
    assert!(
        convert(
            &playback_sample("play_page_related", "expired"),
            32201262,
            5097
        )
        .is_err()
    );
}

#[test]
fn ktv_tracks_keep_alignment_backups_and_rights() {
    let bytes = playback_sample("ktv_bg_video", "batch");
    let tracks = module::ktv_bg_video::convert(&bytes).unwrap();
    assert_eq!(tracks.len(), 8);
    assert_eq!(tracks[0]["backup"], true);
    assert_eq!(tracks[0]["song_id"], 245296580);
    assert_eq!(tracks[0]["urls"].as_array().unwrap().len(), 2);
    assert!(tracks[0]["audio_start_ms"].is_null());
    assert_eq!(tracks[2]["backup"], false);
    assert_eq!(tracks[2]["audio_start_ms"], 960);
    assert_eq!(tracks[2]["video_start_ms"], 17792);
    assert_eq!(tracks[2]["video_end_ms"], 292351);
    assert_eq!(tracks[2]["provider_extension"]["copyright"]["privilege"], 0);
    let mut denied: Value = serde_json::from_slice(&bytes).unwrap();
    denied["data"][2]["tracker_info"]["status"] = json!(0);
    let unavailable = module::ktv_bg_video::convert(&serde_json::to_vec(&denied).unwrap()).unwrap();
    assert_eq!(unavailable[2]["urls"], json!([]));
}
