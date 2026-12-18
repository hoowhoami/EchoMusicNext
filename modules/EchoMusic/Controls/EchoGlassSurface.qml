pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Sample a sibling below the control, never a subtree containing the lens.
// Local controls and shell overlays use separate capture and placement spaces.
Loader {
    id: glassSurface
    required property Item artwork
    // The player samples contentItem, while tabs sample the viewport itself.
    property Flickable flowView: artwork as Flickable
    readonly property real drift: (item as Lens)?.drift ?? 0
    required property Item target
    property Item hoverTarget: target
    required property color tint
    required property real radius
    property real clarity: 0
    property bool shellLens: false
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
        id: surfaceHover
        parent: glassSurface.hoverTarget
        enabled: glassSurface.active && !glassSurface.captureOnly
        blocking: true
    }
    component Lens: Item {
        id: lens
        readonly property bool ready: glass.ready
        readonly property Item texture: drawable ? capture : null
        // Share one bounded response with all buttons on this surface.
        readonly property real velocity: motion.allowed && glassSurface.flowView?.visible && Theme.glassElasticity > 0 ? glassSurface.flowView.verticalVelocity : 0
        readonly property real drag: -velocity / (650 + Math.abs(velocity))
        property real wake: drag
        readonly property real drift: Theme.glassElasticity * (0.25 * drag + 0.75 * wake)
        Behavior on wake {
            enabled: motion.allowed && Theme.glassElasticity > 0
            NumberAnimation {
                id: settle
                duration: lens.drag === 0 ? Theme.panelDuration : Theme.fastDuration
                easing.type: lens.drag === 0 ? Easing.OutBack : Easing.OutCubic
            }
        }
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
            mipmap: glassSurface.artwork instanceof Flickable || glassSurface.artwork === glassSurface.flowView?.contentItem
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
            // Use the input surface's coordinates even when the lens is
            // drawn in the background. Pointer motion only steers the light.
            lightX: motion.allowed && highlight > 0 && surfaceHover.hovered && surfaceHover.parent.width > 0 ? 2 * surfaceHover.point.position.x / surfaceHover.parent.width - 1 : -.62
            drift: lens.drift
            hoverLift: glassSurface.lifted ? Theme.glassElasticity : 0
            blur: glassSurface.blur
            clarity: glassSurface.clarity
            shellLens: glassSurface.shellLens
            EchoMotionScope {
                id: motion
                target: lens
                animations: [pressAnimation, liftAnimation, settle, reflection]
            }
            Behavior on lightX {
                enabled: motion.allowed
                SmoothedAnimation {
                    id: reflection
                    velocity: 8
                    duration: Theme.fastDuration
                }
            }
            Behavior on pressure {
                enabled: motion.allowed
                NumberAnimation {
                    id: pressAnimation
                    duration: Theme.glassPressDuration
                    easing.type: Easing.OutCubic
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
            x: placement.rect.x - outsetX
            y: placement.rect.y - outsetY
            width: placement.rect.width + 2 * outsetX
            height: placement.rect.height + 2 * outsetY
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
