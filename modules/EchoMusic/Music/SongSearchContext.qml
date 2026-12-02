pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Work titles yield width to the useful episode/OP detail in compact results.
// Both segments retain only the provider's ranges in the canonical source text.
Item {
    id: context
    property var presentation: ({})
    property string fallbackText: ""
    property font font: Theme.font(11, Theme.regularWeight)
    property color color: Theme.secondaryText
    property color highlightColor: Theme.accentText
    property real lineHeight: 18
    readonly property string text: presentation.text || fallbackText
    readonly property int workEnd: text.startsWith("《") ? text.indexOf("》") + 1 : 0
    readonly property alias textItem: work.textItem
    implicitWidth: work.implicitWidth + detail.implicitWidth + 12
    implicitHeight: lineHeight
    function rangesFor(start: int, length: int): var {
        const ranges = context.presentation.highlights || [];
        const result = [];
        for (const range of ranges) {
            const first = Math.max(start, range.start);
            const last = Math.min(start + length, range.start + range.length);
            if (last > first)
                result.push({
                    start: first - start,
                    length: last - first
                });
        }
        return result;
    }
    Rectangle {
        anchors.fill: parent
        radius: 3
        color: Theme.withAlpha(Theme.text, 0.045)
    }
    TextMetrics {
        id: ellipsis
        font: context.font
        text: "…"
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        spacing: 0
        EchoTextLine {
            id: work
            objectName: "songSearchContextWork"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: implicitWidth
            text: context.workEnd ? context.text.slice(0, context.workEnd) : context.text
            highlightRanges: context.rangesFor(0, text.length)
            font: context.font
            color: context.color
            highlightColor: context.highlightColor
            lineHeight: context.lineHeight
        }
        EchoTextLine {
            id: detail
            objectName: "songSearchContextDetail"
            visible: text.length > 0
            Layout.minimumWidth: 0
            Layout.preferredWidth: Math.min(implicitWidth, Math.max(0, context.width - 12 - ellipsis.advanceWidth))
            Layout.maximumWidth: implicitWidth
            text: context.workEnd ? context.text.slice(context.workEnd) : ""
            highlightRanges: context.rangesFor(context.workEnd, text.length)
            font: context.font
            color: context.color
            highlightColor: context.highlightColor
            lineHeight: context.lineHeight
        }
    }
    HoverHandler {
        id: hover
    }
    EchoToolTip {
        parent: context
        requestedVisible: hover.hovered && (work.isTruncated() || detail.isTruncated())
        text: context.text
    }
}
