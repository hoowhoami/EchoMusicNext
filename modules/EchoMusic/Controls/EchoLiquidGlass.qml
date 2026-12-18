pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import "vendor/liquidglass/material.js" as Material

// Consume an already scoped texture. Its owner controls capture and lifetime.
Item {
    id: glass
    required property Item source
    // Only host controls may draw lighting on an untextured surface.
    // The plugin component still fails closed without its scoped texture.
    property bool ambient: false
    property bool shellLens: false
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
    property real lightX: -.62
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
        sourceComponent: glass.shellLens ? shellMaterial : adaptableMaterial
    }
    // The shell runs the upstream Qt Quick material. The host owns the
    // capture, so scrolling only changes its sourceRect and the UV offset.
    Component {
        id: shellMaterial
        GlassEffect {
            vertexShader: "qrc:/qt/qml/EchoMusic/Controls/vendor/liquidglass/shaders/liquidglass.vert.qsb"
            fragmentShader: "qrc:/qt/qml/EchoMusic/Controls/vendor/liquidglass/shaders/liquidglass.frag.qsb"
            source: glass.source
            field: source
            readonly property real density: Screen.devicePixelRatio
            readonly property color base: Theme.shell
            readonly property real band: Math.min(height * .36, glass.bounded(glass.material.thickness ?? glass.thickness, 64) * .88)
            readonly property real bend: glass.bounded(glass.material.refraction ?? glass.refraction, 1)
            readonly property real lightLength: Math.sqrt(1 + glass.lightX * glass.lightX)
            uLight: Qt.point(glass.lightX / lightLength, -1 / lightLength)
            uLayerSize: Qt.point(width * density, height * density)
            uBase: Qt.vector3d(base.r, base.g, base.b)
            uBackdrop: Qt.vector4d(glass.textureRect.x, glass.textureRect.y - glass.textureRect.height * glass.drift * band * bend / Math.max(height, 1), glass.textureRect.width, glass.textureRect.height)
            uRefractBand: band * density * bend / .65
            uRestMap: 1
            uOuterContour: Qt.point(.18, .25)
            uTopShade: Qt.point(.045, 6 * density)
            uEdgeShadow: Theme.dark ? .025 : .065
            uInnerShadow: Theme.dark ? .035 : .09
            uSpecular: glass.bounded(glass.material.highlight ?? glass.highlight, 1)
            uAberration: glass.bounded(glass.material.dispersion ?? .07, 1)
            uBlur: density * glass.bounded(glass.material.blur ?? glass.blur, 16) / 18
            readonly property var parameters: Material.uniforms({
                radius: glass.cornerRadius,
                tintAmount: glass.buttonGroup ? 50 : Math.round(glass.tint.a * 100),
                dark: Theme.dark
            }, width * density, height * density, density)
            function configure(): void {
                // Keep frequently changing bindings out of setUniforms.
                const values = Object.assign({}, parameters);
                for (const key of ["uLight", "uBackdrop", "uRefractBand", "uSpecular", "uAberration", "uBlur"])
                    delete values[key];
                values.uPad = [0];
                values.uBevel = [1.7 * density];
                values.uSpecularPow = [2.6];
                // Leave room for specular reflections on a white page.
                if (!Theme.dark)
                    values.uTint = [.89, .9, .92, values.uTint[3]];
                setUniforms(values);
            }
            Component.onCompleted: configure()
            onParametersChanged: configure()
        }
    }
    Component {
        id: adaptableMaterial
        ShaderEffect {
            property var source: glass.source
            property vector2d flow: Qt.vector2d(glass.buttonGroup ? 0 : glass.stretch, glass.drift)
            // The SDK and the moving selection retain the
            // source alpha. Only the host applies the in-app material tone.
            property real materialStrength: glass.themed && !glass.clearGlass ? 1 - glass.bounded(glass.clarity, 1) * .6 : 0
            property real dark: Theme.dark ? 1 : 0
            property real compression: glass.themed ? Theme.glassElasticity * glass.pressure : 0
            property real hasTexture: glass.source !== null ? 1 : 0
            property rect textureRect: glass.textureRect
            property size viewSize: Qt.size(width, height)
            property real cornerRadius: glass.cornerRadius
            property real thickness: glass.bounded(glass.material.thickness ?? glass.thickness, Math.min(64, width / 2, height / 2))
            property real refraction: glass.bounded(glass.material.refraction ?? glass.refraction, 1) * (1 - 0.52 * glass.pressure + 0.18 * glass.hoverLift)
            property real dispersion: glass.bounded(glass.material.dispersion ?? glass.dispersion, 1)
            property real blur: glass.bounded(glass.material.blur ?? (glass.clearGlass ? 1 : glass.blur), 16)
            property real toneLod: (glass.source as ShaderEffectSource)?.mipmap ? Math.log2(Math.max(1, Math.min(12, blur * 2))) : 0
            property real highlight: glass.highlight === 0 ? 0 : glass.bounded(glass.material.highlight ?? glass.highlight, 1)
            property color tint: glass.tint
            property vector2d light: pointer.enabled && pointer.hovered ? Qt.vector2d(pointer.point.position.x / width - 0.5, pointer.point.position.y / height - 0.5) : Qt.vector2d(glass.themed ? glass.lightX : 0, -1)
            HoverHandler {
                id: pointer
                enabled: !glass.buttonGroup && glass.interactive && Theme.store.motionEnabled
                blocking: false
            }
            fragmentShader: "qrc:/qt/qml/EchoMusic/Controls/shaders/liquid-glass.frag.qsb"
        }
    }
}
