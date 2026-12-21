pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import EchoMusic.Theme
import EchoMusic.Playback
import EchoMusic.Shell

Window {
    id: window
    objectName: "desktopLyricWindow"
    required property FloatingPlayerController service
    required property PlaybackService playback
    readonly property FloatingLyricPreferences style: service.desktop
    readonly property bool vertical: style.layout === "vertical"
    readonly property bool controlsVisible: !service.locked && (chrome.hovered || toolbar.menuActive)
    color: "transparent"
    title: qsTr("EchoMusicNext 桌面歌词")
    visible: true
    width: 720
    height: 200
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus
    // Declared inside the main window, so Qt Quick would otherwise assign the
    // main window as transient parent when the component completes. The show
    // turns a transient parent into the Win32 owner, which then minimizes and
    // restores this window along with the main window; an explicit null opts
    // out of the automatic assignment.
    transientParent: null
    Component.onCompleted: service.attachDesktop(window)
    Component.onDestruction: service.attachDesktop(null)
    Rectangle {
        id: panel
        anchors.fill: parent
        objectName: "desktopLyricPanel"
        radius: Theme.cardRadius
        color: window.controlsVisible ? "#99000000" : "transparent"
        Behavior on color {
            ColorAnimation {
                duration: Theme.store.motionEnabled ? 300 : 0
            }
        }
        HoverHandler {
            id: chrome
            enabled: !window.service.locked
        }
        MouseArea {
            anchors.fill: parent
            enabled: !window.service.locked
            onPressed: window.service.moveDesktop()
        }
        DesktopLyricToolbar {
            id: toolbar
            service: window.service
            playback: window.playback
            vertical: window.vertical
            opacity: window.controlsVisible ? 1 : 0
            enabled: !window.service.locked && opacity > .05
            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.store.motionEnabled ? 300 : 0
                }
            }
        }
        FloatingLyricViewport {
            objectName: "desktopLyricViewport"
            x: window.vertical ? 16 : 24
            y: window.vertical ? 18 : 64
            width: Math.max(0, parent.width - x - (window.vertical ? 62 : 24))
            height: Math.max(0, parent.height - y - (window.vertical ? 18 : 12))
            contentInset: 0
            sourceSpacing: true
            clip: true
            playback: window.playback
            windowSize: Qt.size(window.width, window.height)
            resourceActive: window.visible && window.visibility !== Window.Minimized
            vertical: window.vertical
            alignment: window.style.alignment
            nextLinePreview: window.style.showNextLinePreview
            bold: window.style.bold
            shadowStrength: window.style.shadowStrength
            playedColor: window.style.followCoverColor ? Theme.store.lyricAccent(window.playback.coverColor) : window.style.playedColor
            secondaryColor: LyricColors.secondary(window.style, Theme.store.lyricAccent(window.playback.coverColor), window.style.unplayedFollowCoverColor ? Theme.store.lyricAccent(window.playback.coverColor) : window.style.unplayedColor)
            unplayedColor: window.style.unplayedFollowCoverColor ? Theme.store.lyricAccent(window.playback.coverColor) : window.style.unplayedColor
        }
        // Native edge resize retains the platform's drag/scale behavior on Wayland too.
        Repeater {
            model: [Qt.LeftEdge | Qt.TopEdge, Qt.TopEdge, Qt.RightEdge | Qt.TopEdge, Qt.LeftEdge, Qt.RightEdge, Qt.LeftEdge | Qt.BottomEdge, Qt.BottomEdge, Qt.RightEdge | Qt.BottomEdge]
            delegate: MouseArea {
                id: edge
                required property int modelData
                readonly property bool edgeLeft: (modelData & Qt.LeftEdge) !== 0
                readonly property bool edgeRight: (modelData & Qt.RightEdge) !== 0
                readonly property bool edgeTop: (modelData & Qt.TopEdge) !== 0
                readonly property bool edgeBottom: (modelData & Qt.BottomEdge) !== 0
                x: edgeRight ? panel.width - 6 : 0
                y: edgeBottom ? panel.height - 6 : 0
                width: edgeLeft || edgeRight ? 6 : panel.width
                height: edgeTop || edgeBottom ? 6 : panel.height
                enabled: !window.service.locked
                cursorShape: edgeLeft && edgeTop || edgeRight && edgeBottom ? Qt.SizeFDiagCursor : edgeRight && edgeTop || edgeLeft && edgeBottom ? Qt.SizeBDiagCursor : edgeLeft || edgeRight ? Qt.SizeHorCursor : Qt.SizeVerCursor
                onPressed: window.service.resizeDesktop(modelData)
            }
        }
    }
}
