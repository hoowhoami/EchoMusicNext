pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme

// Preserve line boxes and gaps while centering rendered glyphs.
// Font ascent boxes differ across fallback fonts; avoid page-specific y offsets.
Item {
    id: row
    default property alias tags: tagRow.data
    property string text: ""
    property var highlightRanges: []
    property color highlightColor: Theme.accentText
    property font font: Theme.font(14, Theme.regularWeight)
    property color color: Theme.text
    property real spacing: 8
    property real textTagSpacing: spacing
    property real lineHeight: font.pixelSize * 1.5
    property bool wrap: false
    // Zero keeps the natural line count. Opt-in bounds use native Qt elision.
    property int maximumLineCount: 0
    // Keep tab label and badge on one line even when layout rounding
    // reduces preferred width during asynchronous count changes.
    property bool wrapTags: true
    // Flex labels can reserve the remaining line width and pin tags to its end.
    property bool fillTextWidth: false
    // Same-size inline text can share Qt's font-line baseline instead of
    // independently moving each string by its own visible outline bounds.
    property bool alignFontBaseline: false
    // Identity names align their letter body consistently; underscores and
    // descenders remain visible without moving the other letters upward.
    property bool alignFontBody: false
    readonly property bool truncated: ink.displayText !== text
    readonly property alias naturalTextWidth: ink.naturalWidth
    property int horizontalAlignment: Text.AlignLeft
    property alias textItem: label
    readonly property alias textBox: textSlot
    baselineOffset: flow.y + textSlot.y + label.y + label.baselineOffset
    readonly property real firstLineInkCenter: flow.y + textSlot.y + label.y + label.baselineOffset + ink.firstLineInkCenterFromBaseline
    // Layouts allocate integer widths. Preserve enough room for the complete
    // fractional native text/tag advance before applying elision.
    implicitWidth: Math.ceil(ink.naturalWidth + (tagRow.implicitWidth > 0 ? textTagSpacing + tagRow.implicitWidth : 0))
    implicitHeight: flow.implicitHeight
    data: [
        EchoTextInkMetrics {
            id: ink
            font: row.font
            text: row.text
            layoutWidth: textSlot.width
            lineHeight: row.lineHeight
            wrap: row.wrap
            elide: !row.wrap
            maximumLineCount: row.maximumLineCount
        },
        Flow {
            id: flow
            width: row.wrapTags ? row.width : Math.max(row.width, Math.ceil(textSlot.width + (tagRow.implicitWidth > 0 ? row.textTagSpacing + tagRow.implicitWidth : 0)))
            // Controls may stretch contentItem beyond its natural line height.
            // Center shaped glyphs within the available extent, retaining fractional
            // child heights even when Flow rounds its implicitHeight.
            y: (row.height - childrenRect.height) / 2 - childrenRect.y
            spacing: row.textTagSpacing

            Item {
                id: textSlot

                // Use the available width for a tag-free wrapped label too;
                // metric natural width can be narrower than rendered glyphs.
                // Inline tags reserve their width before wrapping the name;
                // ordinary tagged flows keep their intrinsic wrapping behavior.
                width: Math.max(0, Math.min(row.fillTextWidth && (!row.wrap || !row.wrapTags || tagRow.implicitWidth === 0) ? row.width : ink.naturalWidth, row.wrap && row.wrapTags ? row.width : row.width - (tagRow.implicitWidth > 0 ? row.textTagSpacing + tagRow.implicitWidth : 0)))
                height: Math.max(row.lineHeight * Math.max(1, label.lineCount), tagRow.implicitHeight)
                Text {
                    id: label
                    width: textSlot.width
                    height: implicitHeight
                    // baselineOffset is local to this Text. Center the shaped
                    // multiline ink without changing inter-line spacing.
                    y: row.alignFontBody ? textSlot.height / 2 - baselineOffset - ink.fontCapCenterFromBaseline : !row.alignFontBaseline && ink.hasInk ? textSlot.height / 2 - baselineOffset - ink.inkCenterFromBaseline : (textSlot.height - height) / 2
                    text: row.highlightRanges.length > 0 ? EchoTextPresentation.highlighted(ink.displayText, row.text, row.highlightRanges, row.highlightColor) : (ink.displayText)
                    Accessible.role: Accessible.StaticText
                    Accessible.name: row.text
                    textFormat: row.highlightRanges.length > 0 ? Text.StyledText : Text.PlainText
                    font: row.font
                    color: row.color
                    lineHeightMode: Text.FixedHeight
                    lineHeight: row.lineHeight
                    verticalAlignment: Text.AlignTop
                    horizontalAlignment: row.horizontalAlignment
                    wrapMode: row.wrap ? Text.Wrap : Text.NoWrap
                    maximumLineCount: row.maximumLineCount > 0 ? row.maximumLineCount : 2147483647
                    elide: row.wrap && row.maximumLineCount > 0 ? Text.ElideRight : Text.ElideNone
                }
            }
            Item {
                id: tagSlot
                // Empty layouts naturally have zero width. Hiding the layout
                // by its own implicitWidth creates a visibility/size cycle when
                // an async badge changes from hidden to visible.
                readonly property bool inline: !row.wrapTags || textSlot.width + row.textTagSpacing + tagRow.implicitWidth <= row.width
                width: tagRow.implicitWidth
                height: inline ? textSlot.height : Math.max(row.lineHeight, tagRow.implicitHeight)
                // Keep the native layout at its natural height, then center the
                // whole group. Stretching it to a 21px text line rounds an 18px
                // badge's 1.5px offset to 2px and shifts it off the ink center.
                RowLayout {
                    id: tagRow
                    // The non-layout parent positions the whole group, outside
                    // Flow's direct children and rounded layout child geometry.
                    y: (tagSlot.height - height) / 2
                    width: implicitWidth
                    height: implicitHeight
                    spacing: row.spacing
                }
            }
        }
    ]
}
