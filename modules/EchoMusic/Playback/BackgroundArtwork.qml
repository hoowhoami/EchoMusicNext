pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback

// Only the selected renderer is instantiated. Soft focus and mesh share
// the separable cover filter. Its passes run once per decoded image.
Item {
    id: artwork
    required property string style
    required property bool fullCover
    property bool autoTrim: false
    required property real pulse
    readonly property bool soft: style === "soft"
    readonly property int resolution: soft ? 128 : 32
    required property url coverSource
    required property real phase
    required property size targetSize
    required property real renderDpr
    property alias image: cover
    readonly property bool imageReady: cover.status === Image.Ready
    // Qt can release the decoded pixels after uploading the texture. Keep
    // only the measured insets so a later toggle never needs the image again.
    readonly property vector2d detectedInset: fullCover && imageReady ? CoverTrim.inset(cover) : Qt.vector2d(0, 0)
    readonly property vector2d trimInset: autoTrim ? detectedInset : Qt.vector2d(0, 0)
    readonly property bool ready: imageReady && effects.status === Loader.Ready
    readonly property bool failed: cover.status === Image.Error
    readonly property var texture: style === "solid" ? cover : (effects.item as Stage)?.texture ?? null
    readonly property BackgroundMesh mesh: (effects.item as Effects)?.mesh ?? null
    signal rendered
    signal prepared
    function refresh(): void {
        (effects.item as Stage)?.requestFrame();
    }
    onPhaseChanged: refresh()
    onTargetSizeChanged: refresh()
    EchoImageMetrics {
        id: metrics
        item: cover
        source: artwork.coverSource
        fixedDecodeSize: artwork.fullCover ? PlaybackCoverLayout.pageCoverPixels : 0
        maximumDecodeSize: artwork.fullCover ? PlaybackCoverLayout.pageCoverPixels : artwork.resolution
        deferRequests: true
    }
    Image {
        id: cover
        objectName: "playbackBackgroundCover"
        width: metrics.maximumDecodeSize / artwork.renderDpr
        mipmap: artwork.fullCover
        height: width
        source: metrics.resolvedSource
        sourceSize: metrics.decodeSize
        cache: false
        asynchronous: true
        visible: false
    }
    Loader {
        id: effects
        active: artwork.imageReady
        sourceComponent: artwork.style === "solid" ? plainRecipe : artwork.soft || artwork.style === "mesh" ? filterRecipe : landscapeRecipe
        onLoaded: (item as Stage).prepare()
    }
    Component {
        id: plainRecipe
        Stage {
            onPrepare: artwork.prepared()
        }
    }
    Component {
        id: filterRecipe
        Effects {}
    }
    Component {
        id: landscapeRecipe
        Landscape {}
    }
    component Stage: Item {
        property var texture: null
        signal requestFrame
        signal prepare
    }
    component Landscape: Stage {
        texture: scene
        onPrepare: {
            requestFrame();
            artwork.prepared();
        }
        onRequestFrame: {
            scene.scheduleUpdate();
            artwork.rendered();
        }
        ShaderEffect {
            id: field
            visible: false
            width: artwork.targetSize.width / artwork.renderDpr
            height: artwork.targetSize.height / artwork.renderDpr
            property var source: cover
            property real time: artwork.phase
            property real aspect: width / Math.max(1, height)
            property int styleIndex: ["sand", "aurora", "water", "galaxy", "dunes"].indexOf(artwork.style)
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/background-landscape.frag.qsb"
        }
        ShaderEffectSource {
            id: scene
            objectName: "playbackLandscapeTexture"
            sourceItem: field
            textureSize: artwork.targetSize
            format: ShaderEffectSource.RGBA16F
            live: false
            visible: false
        }
    }
    component BlurPass: Item {
        id: pass
        required property int index
        required property var input
        required property real dpr
        readonly property alias texture: capture
        function refresh(): void {
            capture.scheduleUpdate();
        }
        ShaderEffect {
            id: blur
            width: artwork.resolution / pass.dpr
            height: width
            visible: false
            property var source: pass.input
            property vector2d step: pass.index % 2 === 0 ? Qt.vector2d(1 / artwork.resolution, 0) : Qt.vector2d(0, 1 / artwork.resolution)
            property real grade: 0
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/background-preprocess.frag.qsb"
        }
        ShaderEffectSource {
            id: capture
            sourceItem: blur
            textureSize: Qt.size(artwork.resolution, artwork.resolution)
            // Horizontal sums retain precision; each completed 2D iteration
            // quantizes just once, matching the upstream ImageData filter.
            format: pass.index % 2 === 0 ? ShaderEffectSource.RGBA16F : ShaderEffectSource.RGBA8
            live: false
            visible: false
        }
    }
    component Effects: Stage {
        id: stage
        texture: artwork.soft ? filtered : result
        readonly property var filtered: passes.count === 8 ? (passes.itemAt(7) as BlurPass)?.texture ?? null : null
        readonly property alias mesh: mesh
        onRequestFrame: {
            if (!artwork.soft)
                updateFrame.restart();
        }
        onPrepare: {
            prepareFrame.restart();
        }
        Timer {
            id: prepareFrame
            interval: 0
            onTriggered: {
                gradingTexture.scheduleUpdate();
                for (let i = 0; i < passes.count; ++i)
                    (passes.itemAt(i) as BlurPass).refresh();
                stage.requestFrame();
                artwork.prepared();
            }
        }
        ShaderEffect {
            id: grading
            width: artwork.resolution / artwork.renderDpr
            height: width
            visible: false
            property var source: cover
            property vector2d step: Qt.vector2d(0, 0)
            property real grade: artwork.soft ? 2 : 1
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/background-preprocess.frag.qsb"
        }
        ShaderEffectSource {
            id: gradingTexture
            objectName: "playbackBackgroundGradingTexture"
            sourceItem: grading
            textureSize: Qt.size(artwork.resolution, artwork.resolution)
            live: false
            visible: false
        }
        Repeater {
            id: passes
            model: artwork.imageReady ? 8 : 0
            delegate: BlurPass {
                input: index === 0 ? gradingTexture : (passes.itemAt(index - 1) as BlurPass)?.texture
                dpr: artwork.renderDpr
            }
        }
        BackgroundMesh {
            id: mesh
            objectName: "playbackBackgroundMesh"
            width: artwork.targetSize.width / artwork.renderDpr
            height: artwork.targetSize.height / artwork.renderDpr
            source: artwork.soft ? null : stage.filtered
            pulse: artwork.pulse
            phase: artwork.phase
            visible: false
            // Deterministic per-cover geometry makes resizing/reopening stable.
            seed: {
                let hash = 2166136261;
                const url = artwork.coverSource.toString();
                for (let i = 0; i < url.length; ++i)
                    hash = Math.imul(hash ^ url.charCodeAt(i), 16777619);
                return hash >>> 0 || 1;
            }
        }
        ShaderEffectSource {
            id: result
            objectName: "playbackBackgroundTexture"
            sourceItem: artwork.soft ? null : mesh
            textureSize: artwork.targetSize
            format: ShaderEffectSource.RGBA16F
            live: false
            visible: false
        }
        Timer {
            id: updateFrame
            interval: 0
            onTriggered: if (artwork.ready) {
                result.scheduleUpdate();
                artwork.rendered();
            }
        }
    }
}
