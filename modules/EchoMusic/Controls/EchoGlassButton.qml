pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Explicit floating controls only. Title groups share one capture and the
// buttons above them keep their native hover, keyboard and focus handling.
Loader {
    id: optics
    property EchoGlassSurface backdrop: null
    property bool buttonGroup: false
    property bool shadowed: buttonGroup
    property bool presented: true
    property bool pressed: false
    property bool highlighted: false
    active: Theme.store.liquidGlass && presented && visible && width > 0 && height > 0 && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    sourceComponent: Item {
        id: plate
        objectName: "glassButtonSurface"
        readonly property real radius: Math.min(width, height) / 2
        // Only the glass grows. Keep glyphs, text and the hit region fixed.
        transform: Scale {
            origin.x: plate.width / 2
            origin.y: plate.height / 2
            xScale: plate.width > 0 ? 1 + 2 * lens.outsetX / plate.width : 1
            yScale: plate.height > 0 ? 1 + 2 * lens.outsetY / plate.height : 1
        }
        readonly property Item panel: optics.backdrop?.target ?? null
        EchoPopupAnchor {
            id: region
            item: plate.panel ? plate : null
            coordinateItem: plate.panel
        }
        EchoSurfaceShadow {
            anchors.fill: lens
            visible: optics.shadowed && lens.ready
            surface: lens
            radius: lens.cornerRadius
            blur: 7
            offset: Qt.vector2d(0, 2)
            color: Qt.rgba(.03, .07, .18, Theme.dark ? .16 : .08)
        }
        EchoLiquidGlass {
            id: lens
            objectName: "glassButtonLens"
            anchors.fill: parent
            themed: true
            // Fixed directional lighting on host buttons. Hover changes the
            // fill without a travelling radial highlight.
            interactive: false
            // A texture-backed lens retires with its provider. Only
            // standalone actions can draw the untextured light field.
            ambient: optics.backdrop === null
            source: region.available && plate.panel && plate.panel.width > 0 && plate.panel.height > 0 ? optics.backdrop?.texture ?? null : null
            textureRect: source && plate.panel ? Qt.rect(region.rect.x / plate.panel.width, region.rect.y / plate.panel.height, region.rect.width / plate.panel.width, region.rect.height / plate.panel.height) : Qt.rect(0, 0, 1, 1)
            radius: plate.radius
            buttonGroup: optics.buttonGroup
            shellLens: optics.buttonGroup
            pressure: optics.pressed && motion.allowed && Theme.glassElasticity > 0 ? 1 : 0
            hoverLift: feedback.opacity * Theme.glassElasticity
            drift: optics.backdrop?.drift ?? 0
            Behavior on pressure {
                enabled: motion.allowed && Theme.glassElasticity > 0
                NumberAnimation {
                    id: press
                    duration: Theme.glassPressDuration
                    easing.type: Easing.OutCubic
                }
            }
            highlight: .27 + hoverLift * .12
            tint: optics.buttonGroup ? "transparent" : Theme.glassButtonFill
            fallbackColor: Theme.glassButtonFill
        }
        // Native glass buttons change luminance across the entire control.
        // Keep the optical edges and hit box fixed as the pointer moves.
        Rectangle {
            id: feedback
            anchors.fill: parent
            radius: plate.radius
            color: Theme.glassHoverTint
            opacity: optics.pressed || optics.highlighted ? 1 : 0
            EchoMotionScope {
                id: motion
                target: feedback
                animations: [fade, press]
            }
            Behavior on opacity {
                enabled: motion.allowed
                NumberAnimation {
                    id: fade
                    duration: Theme.fastDuration
                    easing.type: Easing.OutCubic
                }
            }
        }
    }
}
