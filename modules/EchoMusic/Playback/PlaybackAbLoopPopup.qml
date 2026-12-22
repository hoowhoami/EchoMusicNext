pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Playback
import EchoMusic.Controls
import EchoMusic.Theme

EchoAnchoredPopup {
    id: popup
    objectName: "playbackAbLoopPopup"
    required property PlaybackService playback
    readonly property PlaybackAbLoop loop: playback.abLoop
    readonly property bool complete: loop.startMs >= 0 && loop.endMs >= 0
    readonly property bool valid: complete && loop.endMs > loop.startMs
    preferredWidth: 372
    preferAbove: true
    alignEnd: false
    padding: 20
    implicitHeight: panel.implicitHeight + topPadding + bottomPadding
    function time(ms: real): string {
        return ms < 0 ? "--:--.-" : Theme.duration(Math.floor(ms / 1000), true) + "." + Math.floor(ms % 1000 / 100);
    }
    Connections {
        target: popup.loop
        function onChanged(): void {
            if (!popup.loop.available)
                popup.close();
        }
    }
    component PointRow: ColumnLayout {
        id: point
        required property bool end
        readonly property real value: end ? popup.loop.endMs : popup.loop.startMs
        readonly property real maximum: popup.playback.durationMs - (end ? 0 : 1)
        function update(ms: real): void {
            const a = end ? popup.loop.startMs : ms;
            const b = end ? ms : popup.loop.endMs;
            popup.loop.configure(a, b, popup.loop.enabled && a >= 0 && b > a);
        }
        spacing: 9
        RowLayout {
            spacing: 8
            EchoTag {
                colors: Theme.floating
                text: point.end ? "B" : "A"
                size: EchoTag.Small
                tone: point.value < 0 ? EchoTag.Muted : EchoTag.Accent
            }
            Label {
                Layout.fillWidth: true
                text: point.end ? qsTr("终点") : qsTr("起点")
                font: Theme.font(13, Theme.semiboldWeight)
                color: Theme.floating.text
            }
            Label {
                text: popup.time(point.value)
                font: Theme.font(15, Theme.semiboldWeight)
                color: point.value < 0 ? Theme.floating.secondaryText : Theme.floating.accentText
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            EchoSoftButton {
                objectName: point.end ? "abMarkB" : "abMarkA"
                Layout.fillWidth: true
                colors: Theme.floating
                accent: point.value < 0
                text: qsTr("设为当前")
                Accessible.name: point.end ? qsTr("将终点设为当前时间") : qsTr("将起点设为当前时间")
                onClicked: popup.loop.mark(point.end)
            }
            EchoSoftButton {
                objectName: point.end ? "abEarlierB" : "abEarlierA"
                Layout.fillWidth: true
                colors: Theme.floating
                text: qsTr("−0.1 秒")
                enabled: point.value > 0
                onClicked: point.update(Math.max(0, point.value - 100))
            }
            EchoSoftButton {
                objectName: point.end ? "abLaterB" : "abLaterA"
                Layout.fillWidth: true
                colors: Theme.floating
                text: qsTr("+0.1 秒")
                enabled: point.value >= 0 && point.value < point.maximum
                onClicked: point.update(Math.min(point.maximum, point.value + 100))
            }
            EchoSoftButton {
                objectName: point.end ? "abClearB" : "abClearA"
                colors: Theme.floating
                text: qsTr("清除")
                plain: true
                enabled: point.value >= 0
                onClicked: point.update(-1)
            }
        }
    }
    contentItem: Flickable {
        id: scroll
        clip: true
        contentWidth: width
        contentHeight: panel.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: popup
            view: scroll
            resourceActive: popup.visible
        }
        ColumnLayout {
            id: panel
            width: scroll.width
            spacing: 12
            RowLayout {
                spacing: 10
                Label {
                    text: qsTr("AB 循环")
                    font: Theme.font(15, Theme.semiboldWeight)
                    color: Theme.floating.text
                }
                EchoSwitch {
                    objectName: "abLoopSwitch"
                    colors: Theme.floating
                    compact: true
                    enabled: popup.valid
                    checked: popup.loop.enabled
                    Accessible.name: qsTr("启用 AB 循环")
                    onToggled: popup.loop.configure(popup.loop.startMs, popup.loop.endMs, checked)
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    wrapMode: Text.Wrap
                    font: Theme.font(12, Theme.mediumWeight)
                    color: Theme.floating.secondaryText
                    text: popup.valid ? qsTr("循环时长 %1 秒").arg(Number(((popup.loop.endMs - popup.loop.startMs) / 1000).toFixed(3))) : popup.complete ? qsTr("终点 B 必须晚于起点 A") : popup.loop.startMs < 0 ? qsTr("请设置起点 A") : qsTr("请设置终点 B")
                }
            }
            ColumnLayout {
                spacing: 4
                RowLayout {
                    spacing: 12
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        textFormat: Text.PlainText
                        font: Theme.font(13, Theme.mediumWeight)
                        color: Theme.floating.secondaryText
                        text: (popup.playback.lyrics.count > 0 && popup.playback.lyrics.previewTextAt(Math.round(progress.displayedMs), false, false)) || popup.playback.title
                    }
                    Label {
                        objectName: "abPreviewTime"
                        text: popup.time(progress.displayedMs)
                        font: Theme.font(13, Theme.semiboldWeight)
                        color: Theme.floating.text
                    }
                }
                PlaybackProgress {
                    id: progress
                    objectName: "abLoopProgress"
                    Layout.fillWidth: true
                    edgeToEdge: true
                    previewAbLoop: true
                    // Allow room for time, lyric, romanization and translation.
                    // In a short window use the space around the slider instead.
                    readonly property real outsideSpace: Math.max(popup.placementY, popup.placementRect.height - popup.placementY - popup.height * popup.uiScale)
                    seekTipAnchor: outsideSpace >= 100 * popup.uiScale ? popup.background : null
                    colors: Theme.floating
                    playback: popup.playback
                }
            }
            PointRow {
                end: false
            }
            EchoDivider {
                Layout.fillWidth: true
                lineColor: Theme.floating.subtleBorder
            }
            PointRow {
                end: true
            }
        }
    }
}
