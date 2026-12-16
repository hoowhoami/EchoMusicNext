pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Sample a sibling below the control, never a subtree containing the lens.
// Local controls and shell overlays use separate capture and placement spaces.
Loader {
    id: glassSurface
    required property Item artwork
    required property Item target
    property Item hoverTarget: target
    required property color tint
    required property real radius
    property bool captureOnly: false
    property real thickness: 16
    property bool pressed: false
    property bool lifted: false
    property real blur: 6
    property real elevation: 3
    property real highlight: 0.32
    readonly property Item texture: (item as Lens)?.texture ?? null
    readonly property bool ready: (item as Lens)?.ready ?? false
    active: Theme.store.liquidGlass && visible && opacity > 0 && target !== null && target.visible && target.width > 0 && target.height > 0 && artwork !== null && artwork.visible && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized && GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null

    // Capture is optical only. Stop hover at the input surface, including
    // gaps between its children, without swallowing clicks or wheel events.
    HoverHandler {
        parent: glassSurface.hoverTarget
        enabled: glassSurface.active && !glassSurface.captureOnly
        blocking: true
    }
    component Lens: Item {
        id: lens
        readonly property bool ready: glass.ready
        readonly property Item texture: drawable ? capture : null
        EchoPopupAnchor {
            id: placement
            item: glassSurface.target
            coordinateItem: lens
        }
        readonly property bool drawable: bounds.available && bounds.rect.width > 0 && bounds.rect.height > 0
        EchoPopupAnchor {
            id: bounds
            item: glassSurface.target
            coordinateItem: glassSurface.artwork
        }
        ShaderEffectSource {
            id: capture
            visible: false
            sourceItem: lens.drawable ? glassSurface.artwork : null
            sourceRect: bounds.rect
            textureSize: Qt.size(Math.max(1, Math.ceil(bounds.rect.width)), Math.max(1, Math.ceil(bounds.rect.height)))
            smooth: true
        }
        EchoSurfaceShadow {
            anchors.fill: glass
            surface: glass
            visible: !glassSurface.captureOnly && glass.ready && glassSurface.elevation > 0
            radius: glass.cornerRadius
            blur: Math.max(4, glass.lift * 2.8)
            offset: Qt.vector2d(0, glass.lift * 0.72)
            color: Qt.rgba(0.03, 0.07, 0.18, Theme.dark ? 0.18 : 0.09)
        }
        EchoLiquidGlass {
            id: glass
            visible: !glassSurface.captureOnly
            themed: true
            interactive: false
            readonly property real lift: glassSurface.elevation * (1 - pressure * 0.72 + hoverLift * 0.48)
            pressure: glassSurface.pressed ? 1 : 0
            hoverLift: glassSurface.lifted ? Theme.glassElasticity : 0
            blur: glassSurface.blur
            EchoMotionScope {
                id: motion
                target: glass
                animations: [pressAnimation, liftAnimation]
            }
            Behavior on pressure {
                enabled: motion.allowed
                NumberAnimation {
                    id: pressAnimation
                    duration: glassSurface.pressed ? Theme.fastDuration : Theme.panelDuration
                    easing.type: glassSurface.pressed ? Easing.OutCubic : Easing.OutBack
                }
            }
            Behavior on hoverLift {
                enabled: motion.allowed
                NumberAnimation {
                    id: liftAnimation
                    duration: Theme.panelDuration
                    easing.type: Easing.OutBack
                }
            }
            objectName: glassSurface.objectName + "Lens"
            x: placement.rect.x
            y: placement.rect.y
            width: placement.rect.width
            height: placement.rect.height
            source: lens.drawable ? capture : null
            radius: glassSurface.radius
            thickness: glassSurface.thickness
            highlight: glassSurface.highlight
            tint: glassSurface.tint
            fallbackColor: "transparent"
        }
    }
    sourceComponent: Lens {}
}
