pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Consume an already scoped texture. Its owner controls capture and lifetime.
Item {
    id: glass
    required property Item source
    // Only host controls may draw lighting on an untextured surface.
    // The plugin component still fails closed without its scoped texture.
    property bool ambient: false
    property bool themed: false
    readonly property var material: themed ? Theme.glassMaterial : ({})
    // Sub-lenses share the same capture. Bounds are normalized texture UVs.
    property rect textureRect: Qt.rect(0, 0, 1, 1)
    property real radius: 24
    property real thickness: 18
    property real refraction: 0.65
    property real dispersion: 0.12
    property real blur: 8
    property real highlight: 0.8
    property bool interactive: true
    property bool lightFace: false
    property real pressure: 0
    property real hoverLift: 0
    property color tint: Theme.withAlpha(Theme.floating.elevated, 0.18)
    property color fallbackColor: Theme.floating.elevated
    readonly property real cornerRadius: bounded(radius, Math.min(width, height) / 2)
    readonly property bool ready: effect.active && effect.shader !== null && effect.shader.status !== ShaderEffect.Error

    function bounded(value: real, maximum: real): real {
        return isFinite(value) ? Math.max(0, Math.min(value, maximum)) : 0;
    }
    Rectangle {
        anchors.fill: parent
        visible: !glass.ready
        color: glass.fallbackColor
        radius: glass.cornerRadius
        antialiasing: true
    }
    Loader {
        id: effect
        anchors.fill: parent
        active: glass.visible && (glass.ambient || ((glass.themed || glass.enabled) && glass.source !== null)) && width > 0 && height > 0 && glass.Window.window !== null && glass.Window.window.visible && glass.Window.window.visibility !== Window.Minimized && GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null
        readonly property ShaderEffect shader: item as ShaderEffect
        sourceComponent: ShaderEffect {
            property var source: glass.source
            property real lightFace: glass.lightFace ? 1 : 0
            property real fixedLight: glass.themed && !glass.interactive ? 1 : 0
            property real hasTexture: glass.source !== null ? 1 : 0
            property rect textureRect: glass.textureRect
            property size viewSize: Qt.size(width, height)
            property real cornerRadius: glass.cornerRadius
            property real thickness: glass.bounded(glass.material.thickness ?? glass.thickness, Math.min(64, width / 2, height / 2))
            property real refraction: glass.bounded(glass.material.refraction ?? glass.refraction, 1) * (1 - 0.52 * glass.pressure + 0.18 * glass.hoverLift)
            property real dispersion: glass.bounded(glass.material.dispersion ?? glass.dispersion, 1)
            property real blur: glass.bounded(glass.material.blur ?? glass.blur, 16)
            property real highlight: glass.highlight === 0 ? 0 : glass.bounded(glass.material.highlight ?? glass.highlight, 1)
            property color tint: glass.tint
            property vector2d light: pointer.enabled && pointer.hovered ? Qt.vector2d(pointer.point.position.x / width - 0.5, pointer.point.position.y / height - 0.5) : Qt.vector2d(-0.32, -0.5)
            HoverHandler {
                id: pointer
                enabled: glass.interactive && Theme.store.motionEnabled
                blocking: false
            }
            fragmentShader: "qrc:/qt/qml/EchoMusic/Controls/shaders/liquid-glass.frag.qsb"
        }
    }
}
