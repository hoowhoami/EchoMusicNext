pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import EchoMusic.Controls
import EchoMusic.Playback

EchoCover {
    id: cover
    coverScope: "lyrics"
    required property PlaybackService playback
    property DynamicCoverController albumController: null
    property bool allowVideo: true
    readonly property alias videoSurface: video.item
    source: playback.cover
    // Album headers use their own display budget unless the host fixes the decode size.
    minimumDecodeSize: 380
    placeholderColor: colors.mutedSurface
    Rectangle {
        id: mask
        anchors.fill: parent
        visible: false
        layer.enabled: video.ready
        radius: cover.cornerRadius
        antialiasing: true
        color: "white"
    }
    AlbumVideo {
        id: video
        anchors.fill: parent
        playback: cover.playback
        albumController: cover.albumController
        requested: cover.allowVideo && cover.resourceActive && cover.playback.lyricAppearance.dynamicAlbumCover
        opacity: cover.artworkOpacity
        layer.enabled: ready
        layer.effect: MultiEffect {
            maskEnabled: true
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
            autoPaddingEnabled: false
            maskSource: mask
        }
    }
}
