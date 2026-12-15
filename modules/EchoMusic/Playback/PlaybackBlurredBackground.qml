pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: surface
    required property url coverSource
    required property string style
    required property bool fullCover
    property bool autoTrim: false
    required property PlaybackService pulseSource
    required property bool rhythm
    required property real phase
    required property color baseColor
    required property real backgroundOpacity
    property BackgroundArtwork currentArtwork: null
    property BackgroundArtwork incomingArtwork: null
    readonly property BackgroundArtwork activeArtwork: incomingArtwork?.ready ? incomingArtwork : currentArtwork
    readonly property bool ready: activeArtwork !== null && activeArtwork.ready
    readonly property real renderDpr: Math.max(1, Screen.devicePixelRatio)
    readonly property size textureSize: {
        const limit = style === "mesh" ? 192 : 640;
        const ratio = Math.min(1, limit / Math.max(1, width * renderDpr, height * renderDpr));
        return Qt.size(Math.max(1, Math.round(width * renderDpr * ratio)), Math.max(1, Math.round(height * renderDpr * ratio)));
    }
    Loader {
        id: pulse
        active: surface.pulseSource !== null
        sourceComponent: BackgroundPulse {
            playback: surface.pulseSource
        }
    }
    // Both sides of a cover transition sample the same spectrum subscription.
    readonly property real bass: pulse.item ? .1 + .24 * (pulse.item as BackgroundPulse).strength : 0
    property int renderedFrames: 0
    property real transition: 0
    property bool initialized: false
    function refresh(): void {
        currentArtwork?.refresh();
        incomingArtwork?.refresh();
    }
    function finishTransition(): void {
        if (!incomingArtwork)
            return;
        const old = currentArtwork;
        currentArtwork = incomingArtwork;
        incomingArtwork = null;
        transition = 0;
        old?.destroy();
    }
    function replaceCover(): void {
        if (!initialized)
            return;
        fade.stop();
        if (incomingArtwork) {
            // Keep at most two cover graphs, even during rapid queue changes.
            if (incomingArtwork.ready && transition >= 0.5)
                finishTransition();
            else {
                incomingArtwork.destroy();
                incomingArtwork = null;
            }
        }
        transition = 0;
        incomingArtwork = artworkRecipe.createObject(surface, {
            coverSource: surface.coverSource,
            style: surface.style,
            fullCover: surface.fullCover,
            phase: Qt.binding(() => surface.style === "mesh" && surface.rhythm ? surface.phase * 4 : surface.phase),
            targetSize: Qt.binding(() => surface.textureSize),
            renderDpr: Qt.binding(() => surface.renderDpr)
        });
    }
    function resetArtwork(): void {
        if (!initialized)
            return;
        fade.stop();
        currentArtwork?.destroy();
        currentArtwork = null;
        incomingArtwork?.destroy();
        incomingArtwork = null;
        replaceCover();
    }
    onStyleChanged: resetArtwork()
    onFullCoverChanged: resetArtwork()
    onCoverSourceChanged: replaceCover()
    Component.onCompleted: {
        initialized = true;
        replaceCover();
    }
    Component {
        id: artworkRecipe
        BackgroundArtwork {
            id: artwork
            autoTrim: surface.autoTrim
            pulse: surface.bass
            visible: false
            onRendered: if (surface.activeArtwork === artwork)
                ++surface.renderedFrames
            onPrepared: if (surface.incomingArtwork === artwork) {
                if (Theme.store.motionEnabled)
                    fade.restart();
                else
                    surface.finishTransition();
            }
            onFailedChanged: if (failed && surface.incomingArtwork === artwork) {
                fade.stop();
                surface.currentArtwork?.destroy();
                surface.currentArtwork = null;
                // Keep the failed Image status observable, but no effect chain.
            }
        }
    }
    Connections {
        target: Theme.store
        function onMotionEnabledChanged(): void {
            if (!Theme.store.motionEnabled) {
                fade.stop();
                surface.finishTransition();
            }
        }
    }
    NumberAnimation {
        id: fade
        target: surface
        property: "transition"
        from: 0
        to: 1
        duration: 500
        easing.type: Easing.InOutSine
        onFinished: surface.finishTransition()
    }
    Loader {
        anchors.fill: parent
        active: surface.ready
        sourceComponent: ShaderEffect {
            property var source: surface.activeArtwork?.texture ?? null
            property var previous: surface.currentArtwork?.texture ?? surface.activeArtwork?.texture ?? null
            property var album: surface.activeArtwork?.image ?? null
            property var oldAlbum: surface.currentArtwork?.image ?? album
            property real aspect: width / Math.max(1, height)
            property real albumAspect: album ? album.implicitWidth / Math.max(1, album.implicitHeight) : 1
            property real oldAspect: oldAlbum ? oldAlbum.implicitWidth / Math.max(1, oldAlbum.implicitHeight) : 1
            property vector2d albumInset: surface.activeArtwork?.trimInset ?? Qt.vector2d(0, 0)
            property vector2d oldInset: surface.currentArtwork?.trimInset ?? albumInset
            property real full: surface.fullCover ? 1 : 0
            property real mode: surface.style === "solid" ? 0 : surface.style === "soft" ? 1 : surface.style === "mesh" && !surface.rhythm ? 2 : 3
            property real blend: surface.incomingArtwork?.ready ? surface.transition : 1
            property real hasPrevious: surface.currentArtwork ? 1 : 0
            property color baseColor: surface.baseColor
            property real backgroundOpacity: surface.backgroundOpacity
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/lyric-fluid.frag.qsb"
        }
    }
}
