pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme

// EchoMusic 34e23cf9, CoverFrostedGlass.vue and coverFrostedGlassRenderer.ts.
// Dirty propagation follows the texture graph. Moving the light invalidates
// only the composite, while a new video frame also refreshes the pyramid.
Item {
    id: glass
    objectName: "playbackCoverGlass"
    required property Image artwork
    required property Item video
    required property Item slot
    required property real cornerRadius
    required property vector4d pose
    required property real glare
    readonly property int pixels: Math.max(16, Math.min(PlaybackCoverLayout.pageCoverPixels, metrics.deviceSize.width))
    EchoImageMetrics {
        id: metrics
        item: glass.slot
    }
    component Pass: ShaderEffectSource {
        required property int side
        width: side
        height: side
        textureSize: Qt.size(side, side)
        visible: false
        smooth: true
        format: ShaderEffectSource.RGBA8
    }
    // Store XY normals, height and curvature as independent channels.
    // The alpha channel is data, so blending must stay off during the bake.
    Pass {
        // Keep dirty tracking enabled so a scene graph rebuild at landing
        // restores the texture. Its source has no animated inputs.
        id: relief
        side: 1024
        mipmap: true
        wrapMode: ShaderEffectSource.Repeat
        sourceItem: ShaderEffect {
            width: relief.side
            height: width
            blending: false
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-normal.frag.qsb"
        }
    }
    Pass {
        id: frame
        side: glass.pixels
        // VideoOutput already uses PreserveAspectCrop. Capture its unmasked
        // surface before the parent applies rounded corners.
        sourceItem: glass.video
    }
    Pass {
        id: scene
        side: glass.pixels
        sourceItem: ShaderEffect {
            width: scene.side
            height: width
            blending: false
            property var source: glass.video ? frame : glass.artwork
            property vector2d cropScale: {
                if (glass.video || !glass.artwork)
                    return Qt.vector2d(1, 1);
                const aspect = Math.max(1, glass.artwork.implicitWidth) / Math.max(1, glass.artwork.implicitHeight);
                return Qt.vector2d(Math.min(1, 1 / aspect), Math.min(1, aspect));
            }
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-scene.frag.qsb"
        }
    }
    component Blur: Pass {
        id: pass
        required property ShaderEffectSource inputTexture
        required property real radius
        sourceItem: ShaderEffect {
            width: pass.side
            height: width
            blending: false
            property var tInput: pass.inputTexture
            property vector2d uTexelSize: Qt.vector2d(1 / pass.inputTexture.width, 1 / pass.inputTexture.height)
            property real uRadius: pass.radius
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-blur.frag.qsb"
        }
    }
    Blur {
        id: halfFirst
        inputTexture: scene
        side: Math.max(2, glass.pixels >> 1)
        radius: 1.35
    }
    Blur {
        id: halfBlur
        inputTexture: halfFirst
        side: halfFirst.side
        radius: 2.1
    }
    Blur {
        id: quarterFirst
        inputTexture: halfBlur
        side: Math.max(2, glass.pixels >> 2)
        radius: 1.75
    }
    Blur {
        id: quarterBlur
        inputTexture: quarterFirst
        side: quarterFirst.side
        radius: 2.75
    }
    Blur {
        id: eighthFirst
        inputTexture: quarterBlur
        side: Math.max(2, glass.pixels >> 3)
        radius: 2.2
    }
    Blur {
        id: eighthBlur
        inputTexture: eighthFirst
        side: eighthFirst.side
        radius: 3.2
    }
    Blur {
        id: lastFirst
        inputTexture: eighthBlur
        side: Math.max(2, glass.pixels >> 4)
        radius: 2.65
    }
    Blur {
        id: wide
        inputTexture: lastFirst
        side: lastFirst.side
        radius: 3.85
    }
    Pass {
        id: result
        side: glass.pixels
        sourceItem: ShaderEffect {
            id: composite
            width: result.side
            height: width
            blending: false
            property var tScene: scene
            property var tGlassNormal: relief
            property var tBlur1: halfBlur
            property var tBlur2: quarterBlur
            property var tBlur3: eighthBlur
            property var tBlur4: wide
            property vector2d uResolution: Qt.vector2d(width, height)
            property real uAspect: width / height
            property vector2d tilt: Qt.vector2d(glass.pose.x, -glass.pose.y).times(Math.PI / 180)
            property real uFrost: 0
            property real uBumpStrength: 0.12
            property real uPebbleScale: 2
            property real uRefract: 0.08
            property real uGlare: glass.glare * 0.08
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-highlight.frag.qsb"
        }
    }
    ShaderEffect {
        anchors.fill: parent
        property var source: result
        property size viewSize: Qt.size(width, height)
        property real cornerRadius: glass.cornerRadius
        property vector2d cropScale: Qt.vector2d(1, 1)
        fragmentShader: "qrc:/qt/qml/EchoMusic/Controls/shaders/cover-rounded.frag.qsb"
        // Waiting for Compiled at zero opacity can suppress the first draw
        // that initializes the offscreen shaders on a newly attached window.
        property real reveal: 1
        Component.onCompleted: {
            if (Theme.panelDuration > 0)
                enter.start();
        }
        opacity: composite.status === ShaderEffect.Error ? 0 : reveal
        NumberAnimation on reveal {
            id: enter
            running: false
            from: 0
            to: 1
            duration: Theme.panelDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1]
        }
    }
}
