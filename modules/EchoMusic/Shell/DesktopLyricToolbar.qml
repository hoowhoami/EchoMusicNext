pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback
import EchoMusic.Shell

Item {
    id: bar
    objectName: "desktopLyricToolbar"
    required property FloatingPlayerController service
    required property PlaybackService playback
    required property bool vertical
    // Opening a native popup can end host hover before Qt emits visibleChanged.
    // Keep the trigger enabled throughout creation, display and dismissal.
    readonly property bool menuActive: menu.item !== null
    readonly property string track: [playback.title, playback.artist].filter(value => value.length > 0).join(" - ")
    readonly property bool hasOffsets: playback.lyrics.count > 0

    // Budget from the window, never from the arranged size of a disappearing
    // item. The side lanes are symmetric even when only one fills its budget.
    readonly property real extent: vertical ? parent.height : parent.width
    readonly property int inset: extent < 240 ? 8 : vertical ? 10 : 12
    readonly property int length: extent - 2 * inset
    // Budget both language slots and the reset button even while a track is
    // loading. Only the window geometry may move settings into the menu.
    readonly property int titleMinimum: vertical ? 0 : 64
    readonly property int fullSide: 6 * 32 + 4 * 6
    readonly property bool compact: vertical || length < 108 + 24 + 2 * fullSide
    readonly property int buttonSize: compact ? 30 : 32
    readonly property int gap: compact ? 2 : 6
    readonly property int clearance: compact ? 6 : 12
    readonly property int transportWidth: 3 * buttonSize + 12
    readonly property bool skips: length >= transportWidth + 2 * (clearance + Math.max(titleMinimum, buttonSize))
    readonly property int centerSize: skips ? transportWidth : buttonSize
    readonly property int sideSize: Math.floor((length - centerSize) / 2) - clearance
    readonly property bool split: sideSize < buttonSize
    readonly property bool showTitle: !vertical && track.length > 0 && sideSize >= titleMinimum

    readonly property int languageSize: 2 * buttonSize + gap
    function buttons(count: int): int {
        return count * buttonSize + (count - 1) * gap;
    }
    readonly property int offsetSize: 2 * 30 + (compact ? 30 : 29) + 2 * gap
    readonly property bool allFit: skips && sideSize >= buttons(4) + languageSize && sideSize >= titleMinimum + offsetSize + gap
    readonly property bool offsets: hasOffsets && allFit
    readonly property bool texts: toggles.count > 0 && sideSize >= buttons(3) + languageSize
    readonly property bool lock: sideSize >= buttons(3)
    readonly property bool closeAction: sideSize >= buttons(2)

    x: vertical ? parent.width - 44 : inset
    y: vertical ? inset : 12
    width: vertical ? 36 : length
    height: vertical ? length : 36

    GridLayout {
        width: bar.vertical ? bar.width : Math.max(0, bar.sideSize)
        height: bar.vertical ? implicitHeight : bar.height
        columns: bar.vertical ? 1 : 2
        columnSpacing: bar.gap
        EchoTextLine {
            objectName: "desktopLyricTitle"
            visible: bar.showTitle
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.leftMargin: bar.compact ? 0 : 8
            Layout.rightMargin: bar.compact ? 0 : 8
            text: bar.track
            stableElisionBaseline: true
            font: Theme.font(14, 400)
            color: "white"
        }
        GridLayout {
            objectName: "desktopLyricOffsets"
            visible: bar.offsets
            Layout.alignment: Qt.AlignCenter
            Layout.preferredWidth: bar.vertical ? 30 : bar.offsetSize
            columns: bar.vertical ? 1 : 3
            columnSpacing: bar.gap
            rowSpacing: bar.gap
            Repeater {
                model: [-1, 1, 0]
                delegate: DesktopLyricButton {
                    required property int modelData
                    objectName: "desktopLyricOffset-" + modelData
                    enabled: modelData !== 0 || bar.playback.lyricText.trackOffsetMs !== 0
                    opacity: enabled ? 1 : 0
                    implicitWidth: modelData === 0 && !bar.compact ? 29 : 30
                    implicitHeight: implicitWidth
                    padding: 6
                    glyph: modelData < 0 ? "rotate-2" : modelData > 0 ? "rotate-clockwise-2" : "refresh"
                    text: modelData < 0 ? qsTr("歌词后退 %1 秒").arg(bar.playback.lyricText.offsetStep) : modelData > 0 ? qsTr("歌词前进 %1 秒").arg(bar.playback.lyricText.offsetStep) : qsTr("重置单曲偏移")
                    onClicked: modelData === 0 ? bar.playback.lyricText.resetTrackOffset() : bar.playback.lyricText.adjustTrackOffset(modelData)
                }
            }
        }
    }
    GridLayout {
        objectName: "desktopLyricTransport"
        x: bar.split && !bar.vertical ? 0 : (bar.width - width) / 2
        y: bar.split && bar.vertical ? 0 : (bar.height - height) / 2
        columns: bar.vertical ? 1 : 3
        rowSpacing: 6
        columnSpacing: 6
        DesktopLyricButton {
            objectName: "desktopLyricPrevious"
            compact: bar.compact
            visible: bar.skips
            glyph: "player-skip-back"
            text: qsTr("上一首")
            onClicked: bar.playback.previous()
        }
        DesktopLyricButton {
            objectName: "desktopLyricPlay"
            compact: bar.compact
            glyph: bar.playback.playing ? "pause" : "play"
            animatePlayPause: true
            text: bar.playback.playing ? qsTr("暂停") : qsTr("播放")
            onClicked: bar.playback.toggle()
        }
        DesktopLyricButton {
            objectName: "desktopLyricNext"
            compact: bar.compact
            visible: bar.skips
            glyph: "player-skip-forward"
            text: qsTr("下一首")
            onClicked: bar.playback.next()
        }
    }
    GridLayout {
        objectName: "desktopLyricWindowActions"
        x: bar.vertical ? (parent.width - width) / 2 : parent.width - width
        y: bar.vertical ? parent.height - height : (parent.height - height) / 2
        columns: bar.vertical ? 1 : 6
        rowSpacing: bar.gap
        columnSpacing: bar.gap
        DesktopLyricButton {
            compact: bar.compact
            objectName: "desktopLyricSource"
            visible: bar.allFit
            glyph: "list"
            text: qsTr("选择歌词")
            onClicked: bar.service.selectLyrics()
        }
        DesktopLyricTextToggles {
            id: toggles
            objectName: "desktopLyricTextToggles"
            playback: bar.playback
            vertical: bar.vertical
            compact: bar.compact
            visible: bar.texts
        }
        DesktopLyricButton {
            compact: bar.compact
            objectName: "desktopLyricSettings"
            visible: bar.allFit
            glyph: "settings"
            padding: bar.compact ? 5.5 : 6.5
            text: qsTr("桌面歌词设置")
            onClicked: bar.service.openSettings()
        }
        DesktopLyricButton {
            id: more
            objectName: "desktopLyricMore"
            compact: bar.compact
            visible: !bar.allFit
            glyph: "dots"
            text: qsTr("更多")
            onClicked: menu.toggle()
        }
        DesktopLyricButton {
            id: lockAction
            compact: bar.compact
            objectName: "desktopLyricLock"
            Component.onCompleted: bar.service.attachUnlockButton(lockAction)
            Component.onDestruction: bar.service.attachUnlockButton(null)
            visible: bar.lock
            glyph: "lock"
            text: qsTr("锁定桌面歌词")
            tooltipText: qsTr("锁定后鼠标穿透，从解锁按钮或托盘解锁")
            onClicked: bar.service.locked = true
        }
        DesktopLyricButton {
            compact: bar.compact
            objectName: "desktopLyricClose"
            visible: bar.closeAction
            glyph: "x"
            text: qsTr("关闭桌面歌词")
            onClicked: bar.service.desktopEnabled = false
        }
    }
    EchoPopupLoader {
        id: menu
        objectName: "desktopLyricMoreOwner"
        hostItem: more
        sourceComponent: Component {
            DesktopLyricMorePopup {
                anchorItem: bar
                triggerItem: more
                service: bar.service
                playback: bar.playback
                track: bar.showTitle ? "" : bar.track
                showSkips: !bar.skips
                showTexts: !bar.texts
                showOffsets: bar.hasOffsets && !bar.offsets
                showLock: !bar.lock
                showClose: !bar.closeAction
            }
        }
    }
}
