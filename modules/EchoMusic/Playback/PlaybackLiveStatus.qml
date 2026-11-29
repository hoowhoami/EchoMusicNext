pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

// LiveStatusDot from EchoMusic: the service owns transport/buffering facts;
// this component owns only the visible badge and its disposable pulse.
Item {
    id: root
    property PlaybackService playback: null
    property string elapsedText: "00:00"
    property bool compact: true
    property ThemeColors colors: Theme.colors
    readonly property string status: playback && playback.clock.displayState === "error" ? "error" : playback && (playback.loading || playback.progressBusyReason === PlaybackService.ProgressBuffering) ? "buffering" : "normal"
    readonly property bool idle: status === "normal" && (!playback || !playback.playing)
    readonly property color statusColor: status === "error" ? "#ef4444" : status === "buffering" ? "#eab308" : "#22c55e"
    readonly property string statusText: status === "error" ? qsTr("播放异常") : status === "buffering" ? qsTr("正在缓冲") : idle ? qsTr("已暂停") : qsTr("正常播放")
    implicitWidth: content.implicitWidth
    implicitHeight: Math.max(16, content.implicitHeight)
    objectName: "playbackLiveStatus"
    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("直播状态：%1").arg(statusText)
    HoverHandler {
        id: hover
    }
    EchoToolTip {
        parent: root
        requestedVisible: hover.hovered
        text: qsTr("直播 · %1").arg(root.statusText)
    }
    RowLayout {
        id: content
        objectName: "playbackLiveContent"
        anchors.centerIn: parent
        height: parent.height
        spacing: 6
        // Shared-height slots avoid independently rounded centers in nested
        // layouts. Native ink metrics center the numbers and capitals alike.
        EchoTextLine {
            objectName: "playbackLiveTime"
            text: root.elapsedText
            font: Theme.font(root.compact ? 10 : 12, Theme.mediumWeight)
            lineHeight: font.pixelSize * 1.5
            color: root.colors.secondaryText
            Layout.fillHeight: true
            Layout.rightMargin: 2
        }
        EchoTextLine {
            objectName: "playbackLiveText"
            text: "LIVE"
            font: Theme.spacedFont(root.compact ? 10 : 12, Theme.semiboldWeight, 0.6)
            lineHeight: font.pixelSize * 1.5
            color: root.statusColor
            opacity: root.idle ? 0.45 : 1
            Layout.fillHeight: true
        }
        Item {
            implicitWidth: 6
            implicitHeight: 6
            Layout.fillHeight: true
            Rectangle {
                objectName: "playbackLiveDot"
                anchors.centerIn: parent
                width: 6
                height: 6
                radius: 3
                color: root.statusColor
                opacity: root.idle ? 0.35 : pulse.item ? pulse.item.value : 1
            }
        }
    }
    EchoMotionScope {
        id: motion
        target: root
        active: !root.idle && root.status !== "error"
    }
    Loader {
        id: pulse
        objectName: "playbackLivePulseOwner"
        active: motion.allowed
        sourceComponent: Item {
            property real value: 1
            SequentialAnimation on value {
                running: true
                loops: Animation.Infinite
                NumberAnimation {
                    from: 1
                    to: root.status === "buffering" ? 0.3 : 0.45
                    duration: root.status === "buffering" ? 500 : 1200
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
                }
                NumberAnimation {
                    from: root.status === "buffering" ? 0.3 : 0.45
                    to: 1
                    duration: root.status === "buffering" ? 500 : 1200
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
                }
            }
        }
    }
}
