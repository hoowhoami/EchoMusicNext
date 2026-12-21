pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: body
    objectName: "simplePlayback"
    required property PlaybackService playback
    required property ThemeColors colors
    required property real renderTime
    required property bool resourceActive
    required property real pageWidth
    required property real pageHeight
    property real controlsTopReserve: 0
    property real overlayRightReserve: 0
    readonly property LyricSkinStyle settings: playback.lyricAppearance.simple
    PlaybackLyricViewport {
        objectName: "simpleLyricViewport"
        scaleDuringResize: true
        skinStyle: body.settings
        anchors.fill: parent
        anchors.leftMargin: 32
        anchors.rightMargin: 32
        anchors.bottomMargin: Math.max(96, body.controlsTopReserve + 16)
        playback: body.playback
        colors: body.colors
        renderTime: body.renderTime
        resourceActive: body.resourceActive
        pageWidth: body.pageWidth
        pageHeight: body.pageHeight
        horizontalAlignment: Qt.AlignHCenter
        overlayRightReserve: body.overlayRightReserve
    }
}
