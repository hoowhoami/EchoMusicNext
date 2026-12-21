pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Playback
import EchoMusic.Theme

// The outline and the native word masks use the same Qt font and alignment.
// The whole line is fitted as a unit. The playhead never changes its layout.
Item {
    id: row
    required property var lineData
    required property bool rightSide
    required property bool singing
    required property real clockMs
    required property real size
    required property real resizeScale
    required property int weight
    required property real fadeWidth
    required property color played
    required property color unplayed
    readonly property string label: lineData?.lineText || ""
    property real offset: 0
    readonly property real start: (lineData?.startMs || 0) - offset
    readonly property real duration: lineData?.durationMs || 0
    readonly property font typeface: Theme.store.styledFont(Theme.store.lyricBaseFont, size, weight, 0, false, false)
    readonly property real fit: Math.min(resizeScale, width / Math.max(1, measure.advanceWidth))
    implicitHeight: Math.ceil(ink.textHeight * fit)
    Accessible.role: Accessible.StaticText
    Accessible.name: label
    TextMetrics {
        id: measure
        font: row.typeface
        text: row.label
    }
    Item {
        // Position a single measured box. Fractional QFonts use points and
        // may report pixelSize == -1, so never align the two layers separately.
        width: Math.ceil(measure.advanceWidth)
        x: row.rightSide ? row.width - width * row.fit : 0
        height: ink.textHeight
        scale: row.fit
        transformOrigin: Item.TopLeft
        Text {
            anchors.fill: parent
            font: row.typeface
            text: row.label
            textFormat: Text.PlainText
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignLeft
            style: Text.Outline
            color: row.unplayed
            styleColor: row.singing ? "#edffffff" : "#b0000000"
        }
        LyricLine {
            id: ink
            x: -paintPadding
            y: -paintPadding
            visible: row.singing
            width: parent.width + 2 * Math.ceil(row.size)
            height: implicitHeight
            font: row.typeface
            wrap: false
            alignment: Qt.AlignLeft
            text: row.label
            current: row.singing
            startMs: row.start
            durationMs: row.duration
            // Plain timed LRC gets one continuous line sweep, never fake
            // syllable timestamps in the shared lyric model.
            words: row.lineData?.wordTimed ? row.lineData.words : row.label && row.duration > 0 ? [
                {
                    text: row.label,
                    start_ms: row.start,
                    duration_ms: row.duration
                }
            ] : []
            timeMs: row.singing ? row.clockMs : -1
            playedColor: row.played
            unplayedColor: row.unplayed
            fadeWidth: row.fadeWidth
            animateWords: false
        }
    }
}
