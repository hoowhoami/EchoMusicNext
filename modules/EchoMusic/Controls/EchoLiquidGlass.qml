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
    // At default elasticity the pressed face grows by a fixed number of
    // logical pixels, independent of the control's aspect ratio (MyGo Glass).
    readonly property real expansion: themed ? pressure * Theme.glassElasticity / Theme.defaultGlassElasticity : 0
    readonly property real outsetX: 1.1 * expansion
    readonly property real outsetY: 0.45 * expansion
    property real drift: 0
    property real stretch: 0
    // A button group is one capsule, independent of button count, size
    // and spacing. Only the moving selection of a tab may form a waist.
    property bool buttonGroup: false
    property bool clearGlass: false
    property real clarity: 0
    property real hoverLift: 0
    property color tint: Theme.withAlpha(Theme.floating.elevated, 0.18)
    property color fallbackColor: Theme.floating.elevated
    readonly property real cornerRadius: buttonGroup ? Math.min(width, height) / 2 : bounded(radius, Math.min(width, height) / 2)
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
            property real fixedLight: glass.buttonGroup || (glass.themed && !glass.interactive) ? 1 : 0
            property vector2d flow: Qt.vector2d(glass.buttonGroup ? 0 : glass.stretch, glass.drift)
            property color paneBase: glass.buttonGroup && glass.themed && glass.source !== null ? Theme.shell : "transparent"
            // Regular glass compresses luminance while retaining chroma.
            // Large panes can gradually reveal more of the original artwork.
            readonly property real sizeFactor: Math.max(0, Math.min(1, (Math.min(width, height) - 100) / 100))
            readonly property real clarity: glass.bounded(glass.clarity, 1) * sizeFactor * sizeFactor * (3 - 2 * sizeFactor)
            property vector4d tone: {
                if (!glass.themed)
                    return Qt.vector4d(0, 1, 1, 1);
                if (glass.clearGlass)
                    return Qt.vector4d(.125, 1.082, 1, 1);
                const first = Math.min(1, 2 * clarity);
                const second = Math.max(0, 2 * clarity - 1);
                if (Theme.dark)
                    return Qt.vector4d(.15 - .05 * second, .51 + .09 * first + .25 * second, 2, 2.2);
                return Qt.vector4d(.541 - .191 * first - .15 * second, 1, 1.2, 1);
            }
            property real compression: glass.themed ? Theme.glassElasticity * glass.pressure : 0
            property real hasTexture: glass.source !== null ? 1 : 0
            property rect textureRect: glass.textureRect
            property size viewSize: Qt.size(width, height)
            property real cornerRadius: glass.cornerRadius
            property real thickness: glass.bounded(glass.material.thickness ?? glass.thickness, Math.min(64, width / 2, height / 2))
            property real refraction: glass.bounded(glass.material.refraction ?? glass.refraction, 1) * (1 - 0.52 * glass.pressure + 0.18 * glass.hoverLift)
            property real dispersion: glass.bounded(glass.material.dispersion ?? glass.dispersion, 1)
            property real blur: glass.bounded(glass.material.blur ?? (!glass.themed ? glass.blur : glass.clearGlass ? 1 : Math.min(glass.blur, 10 - 8 * clarity)), 16)
            property real highlight: glass.highlight === 0 ? 0 : glass.bounded(glass.material.highlight ?? glass.highlight, 1)
            property color tint: glass.tint
            property vector2d light: pointer.enabled && pointer.hovered ? Qt.vector2d(pointer.point.position.x / width - 0.5, pointer.point.position.y / height - 0.5) : Qt.vector2d(-0.32, -0.5)
            HoverHandler {
                id: pointer
                enabled: !glass.buttonGroup && glass.interactive && Theme.store.motionEnabled
                blocking: false
            }
            fragmentShader: "qrc:/qt/qml/EchoMusic/Controls/shaders/liquid-glass.frag.qsb"
        }
    }
}
