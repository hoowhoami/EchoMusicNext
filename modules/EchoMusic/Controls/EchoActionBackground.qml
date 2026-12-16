pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Shared soft-action colors and outer shadow.
// Transparent fills must not expose the shadow inside the surface.
Rectangle {
    id: actionSurface
    EchoMotionScope {
        id: colorMotion
        target: actionSurface
        animations: [fill]
    }
    property EchoUiPart publicPart: null
    function visual(name: string, fallback: var): var {
        return publicPart ? publicPart.value(name, fallback) : fallback;
    }
    property ThemeColors colors: Theme.colors
    property bool accent: false
    property bool danger: false
    property bool pressed: false
    property bool highlighted: false
    readonly property bool liquid: Theme.store.liquidGlass
    radius: visual("radius", Theme.buttonRadius(width, height))
    readonly property color neutralFill: liquid ? Theme.glassButtonFill : pressed ? colors.neutralPressed : highlighted ? colors.hover : colors.mutedSurface
    color: visual("background", danger ? Theme.withAlpha(colors.danger, pressed ? 0.16 : highlighted ? 0.12 : 0.08) : accent ? Theme.withAlpha(colors.accent, pressed ? 0.22 : highlighted ? 0.18 : 0.12) : neutralFill)
    border.width: visual("borderWidth", 0)
    border.color: visual("borderColor", "transparent")
    Behavior on color {
        enabled: colorMotion.allowed && Theme.colorFeedbackDuration > 0
        ColorAnimation {
            id: fill
            objectName: "actionColorFeedback"
            duration: Theme.colorFeedbackDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
    EchoGlassButton {
        anchors.fill: parent
        radius: actionSurface.radius
        standaloneAction: true
        pressed: actionSurface.pressed
        highlighted: actionSurface.highlighted
    }
    EchoSurfaceShadow {
        anchors.fill: parent
        surface: actionSurface
        z: -1
        radius: actionSurface.radius
        blur: actionSurface.liquid && !actionSurface.pressed ? 6 : 2.4
        offset: Qt.vector2d(0, actionSurface.liquid && !Theme.dark ? 3 : 1)
        color: Qt.rgba(0, 0, 0, actionSurface.liquid ? Theme.dark ? .045 : .023 : .06)
    }
}
