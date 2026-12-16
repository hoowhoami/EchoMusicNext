pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme
import EchoMusic.Shell

EchoIconButton {
    id: button
    required property ShellActionModel actions
    required property string actionKey
    required property string actionId
    required property string actionTitle
    required property string actionIcon
    required property bool actionEnabled
    required property bool actionActive
    required property string actionBadge
    required property bool actionBusy
    required property bool actionHover
    required property string actionTooltip
    required property string badgeTitle
    required property bool badgeVisible
    readonly property string builtinId: actionKey.startsWith("host/") ? actionId : ""
    property bool player: false
    property bool playbackLoading: false
    property PlaybackService playback: null
    property bool lyricStyle: false
    property bool compact: false
    property int projection: ShellActionModel.All
    objectName: (player ? "playerbar-action-" : "titlebar-action-") + actionId
    glyph: actionBusy && builtinId.length === 0 ? "" : actionIcon
    readonly property bool favoriteBusy: player && builtinId === "favorite" && actionBusy
    iconCovered: player && builtinId === "play-toggle" && playbackLoading || favoriteBusy
    animatePlayPause: player && builtinId === "play-toggle"
    playbackTooltipEnabled: player && builtinId === "play-toggle"
    playIconOffset: 1
    text: actionTitle
    readonly property string volumeTooltip: player && builtinId === "volume" && playback ? (playback.volume > 100 && !playback.cast.remote ? qsTr("音量 %1% · 软件增益").arg(Math.round(playback.volume)) : qsTr("音量 %1%").arg(Math.round(playback.volume))) : ""
    Accessible.description: player && builtinId === "volume" && playback && playback.volume > 100 && !playback.cast.remote ? qsTr("已启用软件增益，可能影响音质") : ""
    tooltipText: volumeTooltip.length > 0 ? volumeTooltip : actionTooltip !== actionTitle || badgeTitle.length > 0 ? actionTooltip + (badgeVisible && badgeTitle.length > 0 ? " · " + badgeTitle + ": " + actionBadge : "") : builtinId === "barrage" ? actionActive ? qsTr("弹幕已开启 · 设置与发送") : qsTr("弹幕已关闭 · 设置与发送") : text
    enabled: actionEnabled || player && builtinId === "play-toggle" && playbackLoading
    hoverBackground: !player
    hoverWhenDisabled: !player
    implicitWidth: compact ? 28 : player && builtinId === "play-toggle" ? 38 : player ? 36 : 34
    implicitHeight: compact ? 28 : player && builtinId === "play-toggle" ? 38 : player ? 36 : 34
    padding: compact ? 4 : player && builtinId === "play-toggle" ? 9 : player ? 8 : 7
    leftPadding: padding
    rightPadding: padding
    disabledOpacity: player ? playbackLoading && ["previous", "next"].includes(builtinId) ? 0.75 : 0.6 : 0.4
    // Titlebar actions use neutral interaction colors.
    // The player accent is reserved for playback controls.
    foreground: player && builtinId === "favorite" && actionActive ? button.colors.danger : player && (actionActive || hoverHighlighted || visualFocus || builtinId === "play-toggle" && playbackLoading) ? button.colors.accentText : hoverHighlighted || visualFocus ? button.colors.text : button.colors.iconMain
    scaleFeedback: player
    pressedScale: builtinId === "play-toggle" ? 0.95 : 0.9
    signal aboutToActivate(string id, Item anchor)
    onClicked: {
        if (builtinId.length > 0)
            aboutToActivate(builtinId, button);
        actions.activate(actionKey);
    }
    Loader {
        active: button.player && button.builtinId === "volume" && button.playback !== null && button.visualContentActive
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: button.padding - 2
        anchors.topMargin: button.padding - 1
        sourceComponent: PlaybackVolumeBoostMark {
            playback: button.playback
            colors: button.colors
        }
    }
    HoverHandler {
        enabled: button.visible && button.visualContentActive
        onHoveredChanged: {
            if (hovered && button.actionHover && button.enabled) {
                if (button.builtinId.length > 0)
                    button.aboutToActivate(button.builtinId, button);
                button.actions.activate(button.actionKey);
            }
        }
    }
    PlayerVolumeWheelArea {
        anchors.fill: parent
        playback: button.playback
        enabled: button.visible && button.visualContentActive && button.player && button.builtinId === "volume" && button.playback !== null && button.enabled
    }
    Loader {
        scale: button.visualScale
        anchors.centerIn: parent
        width: 18
        height: 18
        active: button.actionBusy && (button.builtinId.length === 0 || button.favoriteBusy) && button.visualContentActive && button.visible
        sourceComponent: EchoSpinner {
            objectName: "actionBusyIndicator"
            anchors.fill: parent
            resourceActive: button.Window.window !== null && button.Window.window.visible
            color: button.foreground
        }
    }
    Shape {
        scale: button.visualScale
        anchors.centerIn: parent
        width: 16
        height: 16
        visible: button.player && button.builtinId === "play-toggle" && button.playbackLoading
        ShapePath {
            fillColor: "transparent"
            strokeColor: button.foreground
            strokeWidth: 2
            PathAngleArc {
                centerX: 8
                centerY: 8
                radiusX: 7
                radiusY: 7
                startAngle: 0
                sweepAngle: 270
            }
        }
        RotationAnimator on rotation {
            from: 0
            to: 360
            duration: 800
            loops: Animation.Infinite
            running: button.visible && button.playbackLoading && Theme.store.motionEnabled
        }
    }
    background: Rectangle {
        id: plate
        scale: button.visualScale
        radius: button.floatingAction ? Theme.buttonRadius(width, height) : button.animatePlayPause ? 19 : Theme.controlRadius
        color: {
            if (button.floatingAction)
                return "transparent";
            if (button.animatePlayPause)
                return button.playbackLoading || button.lyricStyle && button.hoverHighlighted || !button.lyricStyle && Theme.dark ? button.colors.hover : button.colors.mutedSurface;
            return !button.player && button.hoverHighlighted ? button.colors.hover : "transparent";
        }
        EchoDashedFrame {
            anchors.fill: parent
            solid: true
            strokeColor: button.colors.accent
            radius: plate.radius
            thickness: button.visualFocus ? 2 : 0
            visible: button.visualFocus
        }
    }
    Keys.onShortcutOverride: event => {
        if ((event.modifiers & Qt.AltModifier) && (event.key === Qt.Key_Left || event.key === Qt.Key_Right))
            event.accepted = true;
    }
    Keys.onPressed: event => {
        if ((event.modifiers & Qt.AltModifier) && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            actions.shiftAction(actionKey, event.key === Qt.Key_Left ? -1 : 1, projection);
            event.accepted = true;
        }
    }
    EchoBadge {
        scale: button.visualScale
        objectName: "actionBadge"
        visible: button.badgeVisible && button.builtinId !== "tasks"
        count: button.actionBadge
        colors: button.colors
        placement: EchoBadge.Floating
        tone: ["quality", "effect", "desktop-lyric", "taskbar-lyric", "wallpaper", "cast"].includes(button.builtinId) ? button.actionBadge === "OFF" ? EchoBadge.Muted : EchoBadge.Accent : EchoBadge.Neutral
    }
    Rectangle {
        objectName: "taskIndicatorDot"
        visible: button.badgeVisible && button.builtinId === "tasks"
        scale: button.visualScale
        width: 5
        height: 5
        radius: width / 2
        x: button.width - width - 5
        y: 5
        color: button.colors.danger
    }
}
