pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Optical layer only. The original button retains hit testing, accessibility,
// focus and layout. Buttons in a strip share one texture, never one per row.
Loader {
    id: optics
    property EchoGlassSurface backdrop: null
    property bool buttonGroup: false
    property bool onPane: false
    property bool presented: true
    property bool pressed: false
    property bool highlighted: false
    property bool standaloneAction: false
    readonly property bool lightFace: standaloneAction && !grouped && !Theme.dark
    property real radius: Theme.buttonRadius(width, height)
    property color fill: buttonGroup ? Theme.glassButtonFill : "transparent"
    // The surrounding toolbar owns elevation. Keep the refraction on the
    // button itself, without stacking another cast shadow on the panel.
    readonly property bool grouped: backdrop !== null && !backdrop.captureOnly
    active: Theme.store.liquidGlass && presented && visible && width > 0 && height > 0 && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    // Group members draw only local feedback. They own no lens, edge,
    // shadow or backdrop observer, even while hovered or pressed.
    sourceComponent: onPane ? wash : face
    Component {
        id: wash
        Item {
            id: member
            objectName: "glassGroupFeedback"
            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                radius: Math.min(width, height) / 2
                color: Theme.withAlpha(Theme.glassHoverTint, Theme.glassHoverTint.a * 1.6)
                opacity: optics.pressed ? 1 : optics.highlighted ? .62 : 0
                EchoMotionScope {
                    id: memberMotion
                    target: member
                    animations: [washFade]
                }
                Behavior on opacity {
                    enabled: memberMotion.allowed
                    NumberAnimation {
                        id: washFade
                        duration: Theme.fastDuration
                        easing.type: Easing.OutCubic
                    }
                }
            }
        }
    }
    Component {
        id: face
        Rectangle {
            id: plate
            objectName: "glassButtonSurface"
            color: optics.buttonGroup ? "transparent" : optics.fill
            radius: optics.radius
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
            EchoLiquidGlass {
                id: lens
                objectName: "glassButtonLens"
                anchors.fill: parent
                themed: true
                // Fixed directional lighting on host buttons. Hover changes the
                // fill without a travelling radial highlight.
                interactive: false
                // In light mode the reflection stays above the hover wash so
                // the north and south highlights survive when the face darkens.
                lightFace: optics.lightFace || (optics.buttonGroup && !Theme.dark)
                z: optics.lightFace ? 1 : 0
                // A texture-backed lens retires with its provider. Only
                // standalone actions can draw the untextured light field.
                ambient: optics.backdrop === null
                source: region.available && plate.panel && plate.panel.width > 0 && plate.panel.height > 0 ? optics.backdrop?.texture ?? null : null
                textureRect: source && plate.panel ? Qt.rect(region.rect.x / plate.panel.width, region.rect.y / plate.panel.height, region.rect.width / plate.panel.width, region.rect.height / plate.panel.height) : Qt.rect(0, 0, 1, 1)
                radius: plate.radius
                buttonGroup: optics.buttonGroup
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
                highlight: (optics.buttonGroup ? .2 : optics.grouped ? 0.09 : 0.24) + hoverLift * .18
                opacity: optics.buttonGroup ? .78 : optics.lightFace ? 1 : source ? 0.31 : 0.54
                tint: optics.buttonGroup ? optics.fill : "transparent"
                fallbackColor: tint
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
}
