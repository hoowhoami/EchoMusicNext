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
    // The optional override belongs only to the playback page, never a wallpaper
    // or the global window preferences. It stays active when a narrow window
    // falls back to the square layout; only a missing or failed cover restores
    // the window material.
    property bool opaqueFullCover: false
    readonly property bool hasCover: playback.cover.toString().length > 0
    readonly property bool fullCoverSkin: Theme.store.extensions.selectedSkin === "fullCover" && GraphicsInfo.api !== GraphicsInfo.Software && hasCover
    readonly property bool opaque: opaqueFullCover && fullCoverSkin && !failed
    readonly property bool frosted: !opaque && Theme.store.windowFrosted
    readonly property real materialOpacity: opaque ? 1 : frosted ? .55 : 1 - Theme.store.transparency / 100
    readonly property color materialColor: frosted ? "#000000" : displayedBaseColor
    // The full-size album is foreground content. Only the scene behind it
    // is replaced by a system material or disabled at full transparency.
    readonly property string style: playback.lyricAppearance.backgroundStyle
    readonly property bool sceneEnabled: !frosted && materialOpacity > 0 && style !== "solid"
    readonly property bool fullCover: fullCoverSkin && width > 768
    readonly property bool failed: (effect.item as PlaybackBlurredBackground)?.incomingArtwork?.failed ?? false
    readonly property bool blurActive: resourceActive && hasCover && (fullCover || sceneEnabled)
    readonly property bool blurReady: effect.item !== null && (effect.item as PlaybackBlurredBackground).ready
    readonly property bool rhythmActive: blurActive && sceneEnabled && playback.lyricAppearance.dynamicBackground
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
        color: Theme.withAlpha(background.materialColor, background.materialOpacity)
    }
    Loader {
        id: effect
        anchors.fill: parent
        active: background.blurActive
        sourceComponent: PlaybackBlurredBackground {
            objectName: "playbackBackgroundSurface"
            playback: background.playback
            coverSource: background.playback.cover
            rhythm: background.rhythmActive
            sceneEnabled: background.sceneEnabled
            fullCover: background.fullCover
            autoTrim: background.playback.lyricAppearance.fullCoverAutoTrim
            style: background.style === "flow" ? "mesh" : background.style
            pulseSource: background.animating && background.style === "flow" && background.playback.playing && background.playback.lyricAppearance.bassPulse ? background.playback : null
            phase: background.phase
            baseColor: background.materialColor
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
