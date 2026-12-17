pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme

Switch {
    id: control
    EchoActionCursor {}
    EchoMotionScope {
        id: motion
        target: control
        animations: [trackColor, trackBorder, knobMove, knobStretch]
    }
    EchoUiPart {
        id: formPart
        target: control
        role: "control.switch"
        key: control.objectName
        properties: ["foreground", "background", "accent", "borderColor", "borderWidth", "radius"]
    }
    property ThemeColors colors: Theme.colors
    property bool compact: false
    implicitWidth: compact ? 36 : 44
    implicitHeight: compact ? 20 : 24
    padding: 0
    hoverEnabled: true
    indicator: Rectangle {
        width: control.implicitWidth
        height: control.implicitHeight
        radius: formPart.value("radius", height / 2)
        // EchoMusic mixes the foreground into the off track; the generic
        // muted surface alone disappears against light cards.
        color: formPart.value("background", control.checked ? formPart.value("accent", control.colors.accent) : Theme.mix(control.colors.mutedSurface, control.colors.text, control.enabled && control.hovered ? .20 : .14))
        border.width: formPart.value("borderWidth", 1)
        border.color: formPart.value("borderColor", control.checked ? formPart.value("accent", control.colors.accent) : Theme.mix(control.colors.controlBorder, control.colors.text, control.enabled && control.hovered ? .36 : .26))
        opacity: control.enabled ? 1 : 0.6
        Behavior on color {
            enabled: motion.allowed && Theme.colorFeedbackDuration > 0
            ColorAnimation {
                id: trackColor
                duration: Theme.colorFeedbackDuration
                easing.type: Easing.BezierSpline
                easing.bezierCurve: Theme.easeStandard
            }
        }
        Behavior on border.color {
            enabled: motion.allowed && Theme.colorFeedbackDuration > 0
            ColorAnimation {
                id: trackBorder
                duration: Theme.colorFeedbackDuration
                easing.type: Easing.BezierSpline
                easing.bezierCurve: Theme.easeStandard
            }
        }
        EchoGlassButton {
            objectName: "switchGlass"
            anchors.fill: parent
            radius: parent.radius
            highlighted: control.hovered || control.visualFocus
        }
        Rectangle {
            readonly property real inset: control.compact ? 3 : 4
            x: inset + (parent.width - width - 2 * inset) * (Theme.store.liquidGlass ? control.visualPosition : control.checked ? 1 : 0)
            y: control.compact ? 3 : 4
            height: control.compact ? 14 : 16
            width: height * (Theme.store.liquidGlass && control.down && motion.allowed ? 1 + 0.6 * Theme.glassElasticity : 1)
            radius: height / 2
            Behavior on width {
                enabled: motion.allowed && Theme.store.liquidGlass
                NumberAnimation {
                    id: knobStretch
                    duration: Theme.normalDuration
                    easing.type: Easing.OutBack
                }
            }
            readonly property color face: formPart.value("foreground", "white")
            color: Theme.store.liquidGlass ? Theme.withAlpha(face, face.a * (control.down ? .65 : .88)) : face
            EchoGlassButton {
                objectName: "switchThumbGlass"
                anchors.fill: parent
                pressed: control.down
                standaloneAction: true
            }
            Behavior on x {
                enabled: motion.allowed && !(Theme.store.liquidGlass && control.down)
                NumberAnimation {
                    id: knobMove
                    duration: Theme.fastDuration
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: Theme.easeStandard
                }
            }
        }
    }
    background: Rectangle {
        color: "transparent"
        radius: formPart.value("radius", height / 2)
        border.width: formPart.value("borderWidth", control.visualFocus ? 2 : 0)
        border.color: formPart.value("borderColor", formPart.value("accent", control.colors.accent))
    }
}
