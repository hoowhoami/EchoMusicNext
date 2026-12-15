pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: background
    required property PlaybackService playback
    property bool resourceActive: visible
    property color baseColor: "#1a1d22"
    property PlaybackFrameClock externalClock: null
    property real phase: 0
    property color displayedBaseColor: baseColor
    Behavior on displayedBaseColor {
        ColorAnimation {
            duration: Theme.store.motionEnabled ? 500 : 0
        }
    }
    readonly property bool frosted: Theme.store.windowFrosted
    readonly property real materialOpacity: 1 - Theme.store.transparency / 100
    readonly property string style: playback.lyricAppearance.backgroundStyle
    readonly property bool fullCover: Theme.store.extensions.selectedSkin === "fullCover" && width > 768 && !frosted && materialOpacity > 0 && GraphicsInfo.api !== GraphicsInfo.Software && playback.cover.toString().length > 0 && !(playback.hasTrack && playback.lyricState === "empty" && playback.lyrics.count === 0)
    readonly property bool failed: (effect.item as PlaybackBlurredBackground)?.incomingArtwork?.failed ?? false
    readonly property bool blurActive: resourceActive && !frosted && materialOpacity > 0 && (fullCover || style !== "solid") && playback.cover.toString().length > 0
    readonly property bool blurReady: effect.item !== null && (effect.item as PlaybackBlurredBackground).ready
    readonly property bool rhythmActive: blurActive && playback.lyricAppearance.dynamicBackground
    property bool pauseWithPlayer: false
    readonly property bool animating: rhythmActive && blurReady && (playback.playing || (!pauseWithPlayer && !playback.lyricAppearance.freezeOnPause)) && Theme.store.motionEnabled
    onRhythmActiveChanged: if (!rhythmActive)
        phase = 0
    clip: true
    Rectangle {
        anchors.fill: parent
        // Exactly one final background quad is visible. Applying opacity to
        // overlapping base/artwork/scrim Items would accumulate their alpha.
        visible: !background.blurReady
        color: background.frosted ? Qt.rgba(0, 0, 0, .55) : Theme.withAlpha(background.displayedBaseColor, background.materialOpacity)
    }
    Loader {
        id: effect
        anchors.fill: parent
        active: background.blurActive
        sourceComponent: PlaybackBlurredBackground {
            objectName: "playbackBackgroundSurface"
            coverSource: background.playback.cover
            rhythm: background.rhythmActive
            fullCover: background.fullCover
            autoTrim: background.playback.lyricAppearance.fullCoverAutoTrim
            style: background.style === "flow" ? "mesh" : background.style
            pulseSource: background.animating && background.style === "flow" && background.playback.playing && background.playback.lyricAppearance.bassPulse ? background.playback : null
            phase: background.phase
            baseColor: background.displayedBaseColor
            backgroundOpacity: background.materialOpacity
        }
    }
    PlaybackFrameClock {
        id: pageClock
        running: background.animating && !background.externalClock
        fps: background.playback.lyricAppearance.backgroundFps
    }
    Connections {
        target: background.externalClock ?? pageClock
        enabled: background.animating
        function onTick(elapsed: real): void {
            background.phase += elapsed;
        }
    }
}
