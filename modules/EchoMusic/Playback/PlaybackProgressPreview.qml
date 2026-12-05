pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme

// The rail-facing edge and time baseline stay fixed as lyric height changes.
// All sizes are logical; the shared hint carrier applies window/UI scaling.
Item {
    id: preview
    objectName: "playbackProgressPreviewContent"
    property string timeText: ""
    property var line: ({})
    property bool placedAbove: true
    property real maximumHeight: Infinity
    readonly property bool hasLyrics: (line.text || "").length > 0 || (line.romanization || "").length > 0 || (line.translation || "").length > 0
    readonly property real gap: hasLyrics ? 6 : 0
    readonly property real lyricHeight: Math.min(lyricStack.implicitHeight, Math.max(0, Math.floor((maximumHeight - 18 - gap) / 18) * 18))
    implicitWidth: 262
    implicitHeight: 18 + gap + lyricHeight
    Text {
        id: time
        objectName: "progressPreviewTime"
        width: parent.width
        height: 18
        y: preview.placedAbove ? parent.height - height : 0
        text: preview.timeText
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: Theme.floatingText
        font: Theme.font(12, Theme.mediumWeight)
        elide: Text.ElideRight
    }
    Item {
        width: parent.width
        height: preview.lyricHeight
        y: preview.placedAbove ? 0 : time.height + preview.gap
        clip: true
        ColumnLayout {
            id: lyricStack
            width: parent.width
            spacing: 0
            Text {
                objectName: "progressPreviewLyric"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: text.length > 0
                text: preview.line.text || ""
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                color: Theme.floatingText
                font: Theme.font(12, Theme.regularWeight)
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeightMode: Text.FixedHeight
                lineHeight: 18
            }
            Text {
                objectName: "progressPreviewRomanization"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: text.length > 0
                text: preview.line.romanization ? qsTr("音译：%1").arg(preview.line.romanization) : ""
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                color: Theme.withAlpha(Theme.floatingText, Theme.floatingText.a * 0.72)
                font: Theme.font(11, Theme.regularWeight)
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeightMode: Text.FixedHeight
                lineHeight: 18
            }
            Text {
                objectName: "progressPreviewTranslation"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: text.length > 0
                text: preview.line.translation ? qsTr("翻译：%1").arg(preview.line.translation) : ""
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                color: Theme.withAlpha(Theme.floatingText, Theme.floatingText.a * 0.72)
                font: Theme.font(11, Theme.regularWeight)
                wrapMode: Text.WrapAnywhere
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeightMode: Text.FixedHeight
                lineHeight: 18
            }
        }
    }
}
