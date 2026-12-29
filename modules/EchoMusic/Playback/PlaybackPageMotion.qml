pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import EchoMusic.Theme
import EchoMusic.Controls

// Own only transient compositor resources; playback and layout remain elsewhere.
Item {
    id: motion
    property EchoCover sourceCover: null
    required property EchoCover targetCover
    property Item targetSlot: targetCover
    onTargetCoverChanged: if (!targetCover)
        finish()
    property real hostOpacity: 0
    property real contentOpacity: 0
    property real contentOffset: 20
    property real progress: 1
    property real fromBlend: 0
    property real toBlend: 1
    property bool coverFlight: false
    readonly property Item flightSurface: flightOwner.item as Item
    property bool entering: true
    signal previewAvailable(url artwork, size pixels)
    property rect fromRect
    property rect toRect
    property rect largeRect
    property real smallRadius: 0
    property real smallGlyphSize: 0
    property Item snapshotSource: null
    property Component snapshotPlaceholder: null
    property url snapshotArtworkSource
    property size snapshotArtworkSize
    property size snapshotViewSize
    readonly property real cornerBlend: fromBlend + (toBlend - fromBlend) * progress
    readonly property rect currentRect: Qt.rect(fromRect.x + (toRect.x - fromRect.x) * progress, fromRect.y + (toRect.y - fromRect.y) * progress, fromRect.width + (toRect.width - fromRect.width) * progress, fromRect.height + (toRect.height - fromRect.height) * progress)
    readonly property int travelDuration: !Theme.store.motionEnabled ? 0 : coverFlight ? (entering ? 460 : 360) : 400
    function bounds(item: Item): rect {
        return item.mapToItem(motion, 0, 0, item.width, item.height);
    }
    function blendColor(from: color, to: color): color {
        const t = cornerBlend;
        return Qt.rgba(from.r + (to.r - from.r) * t, from.g + (to.g - from.g) * t, from.b + (to.b - from.b) * t, from.a + (to.a - from.a) * t);
    }
    function prepare(forward: bool): void {
        const interrupted = coverFlight;
        const previous = currentRect;
        const blend = cornerBlend;
        entering = forward;
        // The bar and playback page use different physical decode keys. Pass
        // the ready key before the shell retires its image, even without motion.
        if (forward && sourceCover && targetCover && sourceCover.status === Image.Ready && targetCover.status !== Image.Ready && sourceCover.source.toString().length > 0 && sourceCover.source.toString() === targetCover.source.toString()) {
            const image = sourceCover.transitionArtwork as Image;
            if (image)
                previewAvailable(image.source, image.sourceSize);
        }
        // Popup has assigned its final size. Flush its native layout once,
        // never read layout geometry on an animation frame.
        if (targetSlot) {
            targetSlot.parent.parent.ensurePolished();
            targetSlot.parent.ensurePolished();
        }
        const small = sourceCover ? bounds(sourceCover) : Qt.rect(0, 0, 0, 0);
        largeRect = targetSlot ? bounds(targetSlot) : Qt.rect(0, 0, 0, 0);
        coverFlight = Theme.store.motionEnabled && small.width > 0 && small.height > 0 && largeRect.width > 0 && largeRect.height > 0;
        if (coverFlight) {
            fromRect = interrupted ? previous : forward ? small : largeRect;
            toRect = forward ? largeRect : small;
            fromBlend = interrupted ? blend : forward ? 0 : 1;
            toBlend = forward ? 1 : 0;
            smallRadius = sourceCover.cornerRadius * largeRect.width / small.width;
            smallGlyphSize = sourceCover.placeholderGlyphSize * small.width / sourceCover.width;
            // Both artwork and placeholder use the same flight and corner masks.
            // Freeze the choice across interruptions without another decoder.
            if (!interrupted) {
                const cover = forward ? sourceCover : targetCover;
                snapshotSource = cover.transitionArtwork;
                snapshotPlaceholder = cover.status === Image.Ready ? null : cover.transitionPlaceholder;
                const image = snapshotPlaceholder ? null : snapshotSource as Image;
                // The flight Image already exists. Set the size first so the
                // URL immediately hits the accepted cover's exact cache key.
                snapshotArtworkSize = image?.sourceSize ?? Qt.size(0, 0);
                snapshotArtworkSource = image?.source ?? "";
                snapshotViewSize = image ? Qt.size(image.width, image.height) : Qt.size(0, 0);
            }
        }
        progress = 0;
        if (forward && !interrupted) {
            contentOpacity = 0;
            contentOffset = coverFlight ? 20 : 0;
        }
    }
    function finish(): void {
        coverFlight = false;
        snapshotSource = null;
        snapshotPlaceholder = null;
        snapshotArtworkSource = "";
        snapshotArtworkSize = Qt.size(0, 0);
        snapshotViewSize = Qt.size(0, 0);
    }
    visible: coverFlight
    enabled: false
    EchoImageMetrics {
        id: flightMetrics
        item: motion.targetCover
        active: motion.coverFlight && motion.snapshotPlaceholder !== null
    }
    // Keep the placeholder at its actual animated size. The shared mask owns
    // its corners, while the glyph travels between the bar and page sizes.
    Loader {
        id: placeholderSnapshot
        objectName: "playbackCoverFlightPlaceholder"
        active: motion.coverFlight && motion.snapshotPlaceholder !== null
        sourceComponent: motion.snapshotPlaceholder
        width: motion.currentRect.width
        height: motion.currentRect.height
        Binding {
            target: placeholderSnapshot.item
            property: "glyphSize"
            value: motion.targetCover ? motion.smallGlyphSize + (motion.targetCover.placeholderGlyphSize - motion.smallGlyphSize) * motion.cornerBlend : 0
            when: placeholderSnapshot.item !== null
        }
        Binding {
            target: placeholderSnapshot.item
            property: "color"
            value: !motion.targetCover ? "transparent" : motion.sourceCover ? motion.blendColor(motion.sourceCover.placeholderColor, motion.targetCover.placeholderColor) : motion.targetCover.placeholderColor
            when: placeholderSnapshot.item !== null
        }
        Binding {
            target: placeholderSnapshot.item
            property: "glyphColor"
            value: !motion.targetCover ? "transparent" : motion.sourceCover ? motion.blendColor(motion.sourceCover.colors.text, motion.targetCover.colors.text) : motion.targetCover.colors.text
            when: placeholderSnapshot.item !== null
        }
        Binding {
            target: placeholderSnapshot.item
            property: "glyphOpacity"
            value: !motion.targetCover ? 0 : motion.sourceCover ? motion.sourceCover.placeholderOpacity + (motion.targetCover.placeholderOpacity - motion.sourceCover.placeholderOpacity) * motion.cornerBlend : motion.targetCover.placeholderOpacity
            when: placeholderSnapshot.item !== null
        }
    }
    Loader {
        id: flightOwner
        active: motion.coverFlight
        sourceComponent: Item {
            objectName: "playbackCoverFlight"
            width: motion.largeRect.width
            height: motion.largeRect.height
            x: motion.currentRect.x
            y: motion.currentRect.y
            transform: Scale {
                xScale: motion.currentRect.width / Math.max(1, motion.largeRect.width)
                yScale: motion.currentRect.height / Math.max(1, motion.largeRect.height)
            }
            Loader {
                anchors.fill: parent
                active: !placeholderSnapshot.active
                sourceComponent: Item {
                    // Freeze the accepted URL/decode key across interruptions or
                    // track changes. EchoCover's live cache entry is reused by
                    // Qt; an already-decoded image needs no capture/resampling.
                    Image {
                        id: frozenArtwork
                        objectName: "playbackCoverFlightImage"
                        source: motion.snapshotArtworkSource
                        sourceSize: motion.snapshotArtworkSize
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        visible: false
                    }
                    EchoRoundedImage {
                        anchors.fill: parent
                        image: frozenArtwork
                        cropSize: motion.snapshotViewSize
                        cornerRadius: motion.smallRadius
                        opacity: Math.min(1, (1 - motion.cornerBlend) / .35)
                    }
                    EchoRoundedImage {
                        anchors.fill: parent
                        image: frozenArtwork
                        cropSize: motion.snapshotViewSize
                        cornerRadius: motion.targetCover ? motion.targetCover.cornerRadius : 0
                        opacity: Math.min(1, motion.cornerBlend / .35)
                    }
                }
            }
            Loader {
                anchors.fill: parent
                active: placeholderSnapshot.active
                sourceComponent: Item {
                    ShaderEffectSource {
                        id: snapshot
                        objectName: "playbackCoverFlightCapture"
                        anchors.fill: parent
                        sourceItem: placeholderSnapshot.item as Item
                        hideSource: true
                        // Placeholder glyphs are drawn at the destination density,
                        // independently of the compact bar cover's geometry.
                        textureSize: flightMetrics.pixelSize
                        live: true
                        visible: false
                    }
                    Item {
                        id: largeMask
                        anchors.fill: parent
                        visible: false
                        layer.enabled: true
                        layer.smooth: true
                        layer.textureSize: flightMetrics.pixelSize
                        Rectangle {
                            anchors.fill: parent
                            radius: motion.targetCover ? motion.targetCover.cornerRadius : 0
                            antialiasing: true
                            color: "white"
                        }
                    }
                    Item {
                        id: smallMask
                        anchors.fill: parent
                        visible: false
                        layer.enabled: true
                        layer.smooth: true
                        layer.textureSize: flightMetrics.pixelSize
                        Rectangle {
                            anchors.fill: parent
                            radius: motion.smallRadius
                            antialiasing: true
                            color: "white"
                        }
                    }
                    MultiEffect {
                        anchors.fill: parent
                        source: snapshot
                        maskEnabled: true
                        maskThresholdMin: 0.5
                        maskSpreadAtMin: 1
                        autoPaddingEnabled: false
                        maskSource: smallMask
                        opacity: Math.min(1, (1 - motion.cornerBlend) / .35)
                    }
                    MultiEffect {
                        anchors.fill: parent
                        source: snapshot
                        maskEnabled: true
                        maskThresholdMin: 0.5
                        maskSpreadAtMin: 1
                        autoPaddingEnabled: false
                        maskSource: largeMask
                        opacity: Math.min(1, motion.cornerBlend / .35)
                    }
                }
            }
        }
    }
}
