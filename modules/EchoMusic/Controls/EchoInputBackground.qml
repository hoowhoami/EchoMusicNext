pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

Rectangle {
    id: surface
    EchoMotionScope {
        id: motion
        target: surface
        animations: [fill, ring]
    }
    property ThemeColors colors: Theme.colors
    property bool focused: false
    // Floating composers need an opaque base to occlude scrolled content.
    property color baseColor: "transparent"
    property bool singleLine: false
    property bool externalGlass: false
    radius: singleLine ? Theme.buttonRadius(width, height) : Theme.controlRadius
    EchoGlassButton {
        anchors.fill: parent
        presented: !surface.externalGlass
        radius: surface.radius
        highlighted: surface.focused
        fill: Theme.withAlpha(surface.colors.elevated, surface.singleLine ? (highlighted ? 0.45 : 0.24) : 0.10)
    }
    color: Theme.mix(baseColor, colors.tone, focused ? 0.07 : 0.05)
    Behavior on color {
        enabled: motion.allowed && Theme.colorFeedbackDuration > 0
        ColorAnimation {
            id: fill
            duration: Theme.colorFeedbackDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
    Behavior on border.color {
        enabled: motion.allowed && Theme.colorFeedbackDuration > 0
        ColorAnimation {
            id: ring
            duration: Theme.colorFeedbackDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
}
