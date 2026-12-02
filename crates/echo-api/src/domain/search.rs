//! Query-scoped display facts, separate from canonical song/playback metadata.
use serde::Serialize;

#[derive(Debug, Default, Serialize)]
pub struct Text {
    pub text: String,
    /// UTF-16 offsets, shared with QString/QML. No query matching in the UI.
    pub highlights: Vec<Range>,
}
#[derive(Debug, Serialize)]
pub struct Range {
    pub start: usize,
    pub length: usize,
}
#[derive(Debug, Serialize)]
pub struct SongPresentation {
    pub title: Text,
    pub suffix: Text,
    pub auxiliary: Text,
    pub artists: Vec<Text>,
    pub album: Text,
    pub tag_content: String,
    pub tag_details: serde_json::Value,
}
