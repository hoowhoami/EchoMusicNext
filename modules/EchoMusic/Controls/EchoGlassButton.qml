pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Optical layer only. The original button retains hit testing, accessibility,
// focus and layout. Buttons in a strip share one texture, never one per row.
Loader {
    id: optics
    property EchoGlassSurface backdrop: null
    property bool presented: true
    property bool pressed: false
    property bool highlighted: false
    property bool standaloneAction: false
    readonly property bool lightFace: standaloneAction && !grouped && !Theme.dark
    property real radius: Theme.buttonRadius(width, height)
    property color fill: "transparent"
    // The surrounding toolbar owns elevation. Keep the refraction on the
    // button itself, without stacking another cast shadow on the panel.
    readonly property bool grouped: backdrop !== null && !backdrop.captureOnly
    active: Theme.store.liquidGlass && presented && visible && width > 0 && height > 0 && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    sourceComponent: Rectangle {
        id: plate
        objectName: "glassButtonSurface"
        color: optics.fill
        radius: optics.radius
        readonly property Item panel: optics.backdrop?.target ?? null
        EchoPopupAnchor {
            id: region
            item: plate.panel ? plate : null
            coordinateItem: plate.panel
        }
        EchoLiquidGlass {
            objectName: "glassButtonLens"
            anchors.fill: parent
            themed: true
            // Fixed directional lighting on host buttons. Hover changes the
            // fill without a travelling radial highlight.
            interactive: false
            // In light mode the reflection stays above the hover wash so
            // the north and south highlights survive when the face darkens.
            lightFace: optics.lightFace
            z: optics.lightFace ? 1 : 0
            // A texture-backed lens retires with its provider. Only
            // standalone actions can draw the untextured light field.
            ambient: optics.backdrop === null
            source: region.available && plate.panel && plate.panel.width > 0 && plate.panel.height > 0 ? optics.backdrop?.texture ?? null : null
            textureRect: source && plate.panel ? Qt.rect(region.rect.x / plate.panel.width, region.rect.y / plate.panel.height, region.rect.width / plate.panel.width, region.rect.height / plate.panel.height) : Qt.rect(0, 0, 1, 1)
            radius: plate.radius
            pressure: optics.pressed ? Theme.glassElasticity : 0
            highlight: optics.grouped ? 0.09 : 0.24
            opacity: optics.lightFace ? 1 : source ? 0.31 : 0.54
            tint: "transparent"
            fallbackColor: "transparent"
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
                animations: [fade]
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
