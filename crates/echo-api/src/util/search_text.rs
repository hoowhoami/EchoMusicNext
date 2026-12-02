//! Only the provider's exact em markers carry presentation meaning. Everything
//! else remains text; the UI escapes it before applying its own span styling.
use crate::domain::search::{Range, Text};
pub fn parse(input: &str) -> Text {
    let mut result = Text::default();
    let mut rest = input;
    let mut start = None;
    let mut offset = 0;
    while !rest.is_empty() {
        if let Some(next) = rest.strip_prefix("<em>") {
            start.get_or_insert(offset);
            rest = next;
        } else if let Some(next) = rest.strip_prefix("</em>") {
            if let Some(begin) = start.take() {
                if offset > begin {
                    result.highlights.push(Range {
                        start: begin,
                        length: offset - begin,
                    });
                }
            }
            rest = next;
        } else {
            let entity = rest.strip_prefix('&').and_then(|tail| {
                let end = tail.find(';')?;
                let value = &tail[..end];
                let decoded = match value {
                    "amp" => '&',
                    "lt" => '<',
                    "gt" => '>',
                    "quot" => '"',
                    "apos" | "#39" => '\'',
                    "nbsp" => '\u{a0}',
                    _ => {
                        let number = value
                            .strip_prefix("#x")
                            .or_else(|| value.strip_prefix("#X"))
                            .and_then(|v| u32::from_str_radix(v, 16).ok())
                            .or_else(|| value.strip_prefix('#').and_then(|v| v.parse().ok()))?;
                        char::from_u32(number)?
                    }
                };
                Some((decoded, end + 2))
            });
            let (ch, size) = entity.unwrap_or_else(|| {
                let ch = rest.chars().next().unwrap();
                (ch, ch.len_utf8())
            });
            result.text.push(ch);
            offset += ch.len_utf16();
            rest = &rest[size..];
        }
    }
    // An unmatched marker never discards the row or fabricates a match range.
    result
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn markers_are_server_ranges_in_utf16_and_entities_are_text() {
        let t = parse("🎵《<em>机动战士</em>Z<em>高达</em>》<em>动</em>画 &amp; &lt;b&gt;");
        assert_eq!(t.text, "🎵《机动战士Z高达》动画 & <b>");
        assert_eq!(
            t.highlights
                .iter()
                .map(|r| (r.start, r.length))
                .collect::<Vec<_>>(),
            vec![(3, 4), (8, 2), (11, 1)]
        );
    }
    #[test]
    fn unknown_markup_and_broken_markers_do_not_become_html() {
        let t = parse("A <img src=x> </em>B<em>C");
        assert_eq!(t.text, "A <img src=x> BC");
        assert!(t.highlights.is_empty());
        assert_eq!(parse("Simon & Garfunkel").text, "Simon & Garfunkel");
        assert_eq!(parse("&#x1f3b5;&#20013;").text, "🎵中");
    }
}
