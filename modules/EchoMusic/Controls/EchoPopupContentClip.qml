pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T

// Keep the original content directly rendered between the rounded corners.
// Corner tiles and one-device-pixel outer strips retain fractional edge AA.
// Recipes may declare bounded painted regions to avoid even those small tiles.
QtObject {
    id: clipping
    objectName: "popupContentClip"
    required property T.Popup surface
    property bool enabled: true
    property list<rect> paintRegions: []
    // Popup's background/contentItem are deferred. Reading them while the
    // derived recipe is still constructing can instantiate the style default
    // before its replacement. Wait for show, after the full recipe is ready.
    readonly property Item content: surface.visible ? surface.contentItem : null
    readonly property EchoFloatingSurface frame: surface.visible ? surface.background as EchoFloatingSurface : null
    readonly property real inset: frame ? frame.border.width : 0
    readonly property rect frameRect: frame && content ? Qt.rect(frame.x - content.x + inset, frame.y - content.y + inset, Math.max(0, frame.width - inset * 2), Math.max(0, frame.height - inset * 2)) : Qt.rect(0, 0, 0, 0)
    readonly property real radius: frame ? Math.min(Math.max(0, (frame.dialogShadow ? frame.paintedRadius : frame.radius) - inset), frameRect.width / 2, frameRect.height / 2) : 0
    readonly property rect paintedRect: Qt.rect(0, 0, content ? content.width : 0, content ? content.height : 0)
    function contains(x: real, y: real): bool {
        const r = frameRect;
        if (x < r.x || y < r.y || x > r.x + r.width || y > r.y + r.height)
            return false;
        const cx = Math.max(r.x + radius, Math.min(x, r.x + r.width - radius));
        const cy = Math.max(r.y + radius, Math.min(y, r.y + r.height - radius));
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
    }
    function needsClip(): bool {
        if (!frame || !content || paintedRect.width <= 0 || paintedRect.height <= 0)
            return false;
        const regions = paintRegions.length ? paintRegions : [paintedRect];
        for (const r of regions) {
            if (r.width > 0 && r.height > 0 && (!contains(r.x, r.y) || !contains(r.x + r.width, r.y) || !contains(r.x, r.y + r.height) || !contains(r.x + r.width, r.y + r.height)))
                return true;
        }
        return false;
    }
    readonly property bool needed: needsClip()
    readonly property bool active: enabled && needed && frame.resourceActive && frame.shaderEffectsSupported
    property EchoPopupAnchor geometry: EchoPopupAnchor {
        item: clipping.active ? clipping.content : null
        coordinateItem: clipping.active && clipping.content && clipping.content.Window.window ? clipping.content.Window.window.contentItem : null
    }
    readonly property real dpr: content ? content.Screen.devicePixelRatio : 1
    readonly property real scaleX: geometry.available && geometry.rect.width > 0 && paintedRect.width > 0 ? geometry.rect.width / paintedRect.width : 1
    readonly property real scaleY: geometry.available && geometry.rect.height > 0 && paintedRect.height > 0 ? geometry.rect.height / paintedRect.height : 1
    // Shared tile/clip boundaries land on the same device pixels. The
    // extra pixel contains the rounded mask's complete AA fringe.
    function pixelX(x: real): real {
        return (geometry.rect.x + x * scaleX) * dpr;
    }
    function pixelY(y: real): real {
        return (geometry.rect.y + y * scaleY) * dpr;
    }
    function localX(x: real): real {
        return (x / dpr - geometry.rect.x) / scaleX;
    }
    function localY(y: real): real {
        return (y / dpr - geometry.rect.y) / scaleY;
    }
    readonly property real left: localX(Math.floor(pixelX(frameRect.x)))
    readonly property real top: localY(Math.floor(pixelY(frameRect.y)))
    readonly property real right: localX(Math.ceil(pixelX(frameRect.x + frameRect.width)))
    readonly property real bottom: localY(Math.ceil(pixelY(frameRect.y + frameRect.height)))
    readonly property real innerLeft: Math.min((left + right) / 2, localX(Math.ceil(pixelX(frameRect.x + radius)) + 1))
    readonly property real innerRight: Math.max(innerLeft, localX(Math.floor(pixelX(frameRect.x + frameRect.width - radius)) - 1))
    readonly property real innerTop: Math.min((top + bottom) / 2, localY(Math.ceil(pixelY(frameRect.y + radius)) + 1))
    readonly property real innerBottom: Math.max(innerTop, localY(Math.floor(pixelY(frameRect.y + frameRect.height - radius)) - 1))
    readonly property rect interior: Qt.rect(innerLeft, innerTop, innerRight - innerLeft, innerBottom - innerTop)
    readonly property rect directFrame: Qt.rect(localX(Math.ceil(pixelX(frameRect.x))), localY(Math.ceil(pixelY(frameRect.y))), Math.max(0, localX(Math.floor(pixelX(frameRect.x + frameRect.width))) - localX(Math.ceil(pixelX(frameRect.x)))), Math.max(0, localY(Math.floor(pixelY(frameRect.y + frameRect.height))) - localY(Math.ceil(pixelY(frameRect.y)))))
    readonly property list<rect> patches: [Qt.rect(left, top, innerLeft - left, innerTop - top), Qt.rect(innerRight, top, right - innerRight, innerTop - top), Qt.rect(left, innerBottom, innerLeft - left, bottom - innerBottom), Qt.rect(innerRight, innerBottom, right - innerRight, bottom - innerBottom), Qt.rect(innerLeft, top, innerRight - innerLeft, Math.max(0, directFrame.y - top)), Qt.rect(innerLeft, directFrame.y + directFrame.height, innerRight - innerLeft, Math.max(0, bottom - directFrame.y - directFrame.height)), Qt.rect(left, innerTop, Math.max(0, directFrame.x - left), innerBottom - innerTop), Qt.rect(directFrame.x + directFrame.width, innerTop, Math.max(0, right - directFrame.x - directFrame.width), innerBottom - innerTop)]
    readonly property bool ready: active && geometry.available && geometry.rect.width > 0 && geometry.rect.height > 0
    property Binding directClip: Binding {
        target: clipping.content
        property: "clip"
        value: true
        when: clipping.ready
        restoreMode: Binding.RestoreBindingOrValue
    }
    property EchoPopupContentRegion directRegion: EchoPopupContentRegion {
        target: clipping.ready ? clipping.content : null
        enabled: clipping.ready
        frame: clipping.directFrame
        interior: clipping.interior
    }
    property Loader renderOwner: Loader {
        // A sibling never enters Menu rows or Flickable's scroll extent.
        parent: clipping.content ? clipping.content.parent : null
        active: clipping.ready
        width: clipping.content ? clipping.content.width : 0
        height: clipping.content ? clipping.content.height : 0
        x: clipping.content ? clipping.content.x : 0
        y: clipping.content ? clipping.content.y : 0
        z: clipping.content ? clipping.content.z : 0
        scale: clipping.content ? clipping.content.scale : 1
        rotation: clipping.content ? clipping.content.rotation : 0
        transformOrigin: clipping.content ? clipping.content.transformOrigin : Item.Center
        opacity: clipping.content ? clipping.content.opacity : 1
        sourceComponent: Item {
            Repeater {
                model: 8
                delegate: Loader {
                    id: patch
                    required property int index
                    readonly property rect region: clipping.patches[index]
                    x: region.x
                    y: region.y
                    width: region.width
                    height: region.height
                    active: width > 0.000001 && height > 0.000001
                    sourceComponent: Item {
                        id: tile
                        readonly property size pixels: Qt.size(Math.max(1, Math.round(width * clipping.scaleX * clipping.dpr)), Math.max(1, Math.round(height * clipping.scaleY * clipping.dpr)))
                        ShaderEffectSource {
                            id: capture
                            objectName: "popupContentCapture"
                            sourceItem: clipping.ready ? clipping.content : null
                            sourceRect: patch.region
                            textureSize: tile.pixels
                            // Qt's effect root lies below the source item's own
                            // clip. Capture corners without hiding direct content.
                            hideSource: false
                            visible: false
                            smooth: false
                            live: true
                            recursive: false
                        }
                        Item {
                            id: mask
                            objectName: "popupContentRoundedMask"
                            visible: false
                            width: tile.width
                            height: tile.height
                            layer.enabled: true
                            layer.smooth: true
                            layer.textureSize: tile.pixels
                            Rectangle {
                                x: clipping.frameRect.x - patch.x
                                y: clipping.frameRect.y - patch.y
                                width: clipping.frameRect.width
                                height: clipping.frameRect.height
                                radius: clipping.radius
                                visible: !clipping.frame.smoothCorners
                                antialiasing: true
                                color: "white"
                            }
                            Loader {
                                x: clipping.frameRect.x - patch.x
                                y: clipping.frameRect.y - patch.y
                                width: clipping.frameRect.width
                                height: clipping.frameRect.height
                                active: clipping.active && clipping.frame.smoothCorners
                                sourceComponent: EchoRoundedRect {
                                    radius: clipping.radius
                                }
                            }
                        }
                        MultiEffect {
                            objectName: "popupContentMaskEffect"
                            anchors.fill: parent
                            source: capture
                            maskEnabled: true
                            maskSource: mask
                            maskThresholdMin: 0.5
                            maskSpreadAtMin: 1
                            autoPaddingEnabled: false
                        }
                    }
                }
            }
        }
    }
}
