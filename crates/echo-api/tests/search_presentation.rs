use echo_api::{
    domain::SearchResults,
    module::search::{self, SearchKind},
};
use serde_json::Value;
fn sample(name: &str) -> SearchResults {
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../.planning/search-presentation-design/samples")
        .join(name);
    let record: Value = serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap();
    search::convert(
        SearchKind::Song,
        &serde_json::to_vec(&record["responses"][0]["payload"]).unwrap(),
    )
    .unwrap()
}
#[test]
fn real_search_em_keeps_translations_context_and_plain_identity() {
    let SearchResults::Songs(silence) = sample("silence-em.json") else {
        panic!()
    };
    assert_eq!(silence.items.len(), 30);
    assert_eq!(silence.items[0].id, "101854141");
    assert_eq!(silence.items[0].title, "The Sound of Silence");
    assert_eq!(silence.items[0].artists.len(), 1);
    assert_eq!(silence.items[0].artists[0].name, "Simon & Garfunkel");
    let aux = &silence.items[0].search_presentation.auxiliary;
    assert_eq!(aux.text, "译名 : 寂静之声");
    assert_eq!((aux.highlights[0].start, aux.highlights[0].length), (5, 4));
    let piano = &silence.items[2];
    assert_eq!(piano.title, "寂静之声 (钢琴纯音乐)");
    assert_eq!(piano.search_presentation.title.text, "寂静之声");
    assert_eq!(piano.search_presentation.suffix.text, "(钢琴纯音乐)");
    assert!(!piano.title.contains("<em>"));
    let SearchResults::Songs(gundam) = sample("gundam-em.json") else {
        panic!()
    };
    assert_eq!(gundam.items.len(), 30);
    assert_eq!(
        gundam.items[1].search_presentation.auxiliary.text,
        "《机动战士高达ZZ》动画第26-47集OP"
    );
    assert_eq!(
        gundam.items[1].search_presentation.suffix.text,
        "(寂静之声)"
    );
    assert_eq!(
        gundam.items[2]
            .search_presentation
            .auxiliary
            .highlights
            .len(),
        3
    );
    let tracer = gundam.items.iter().find(|s| s.id == "309017403").unwrap();
    assert_eq!(tracer.artists.len(), 3);
    assert_eq!(tracer.artists[1].id, Some(819321));
    for s in gundam.items.iter().chain(&silence.items) {
        assert!(!s.title.contains("<em>"));
        assert!(s.artists.iter().all(|a| !a.name.contains("<em>")));
    }
}
#[test]
fn plain_upstream_has_no_fabricated_highlight_ranges() {
    let SearchResults::Songs(page) = sample("silence-plain.json") else {
        panic!()
    };
    assert_eq!(page.items.len(), 30);
    for s in page.items {
        let p = s.search_presentation;
        assert!(p.title.highlights.is_empty());
        assert!(p.auxiliary.highlights.is_empty());
        assert!(p.suffix.highlights.is_empty());
    }
}
