pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme

// Share MiniVolumePopup's frameless, shadow-free native carrier, with the hint's
// input-transparent window policy so hover stays on the underlying trigger.
EchoHintPopup {
    id: tip
    EchoPopupMotion {
        id: appearance
        surface: tip
        fromY: tip.placedAbove ? 2 : -2
        fade: false
        enterDuration: Theme.fastDuration
        exitDuration: 0
    }
    enter: appearance.enter
    exit: appearance.exit
    required property EchoToolTip controller
    property string text: ""
    property string description: ""
    // Public parent remains the trigger for ownership and lifecycle. Popup.Item
    // paints in the overlay, so both its scale and placement need scene geometry.
    property real anchorPosition: 0.5
    property bool screenBounded: false
    // Native tooltip bounds are physical window DIP; scale content inside them.
    readonly property real contentScale: screenBounded ? uiScale : 1
    readonly property real placementScale: screenBounded ? 1 : uiScale
    readonly property rect placementRect: screenBounded ? anchorGeometry.screenRect : Qt.rect(0, 0, overlayItem ? overlayItem.width : 0, overlayItem ? overlayItem.height : 0)
    readonly property Item overlayItem: parent ? parent.Overlay.overlay : null
    readonly property var hostWindow: parent ? parent.Window.window : null
    // The overlay itself changes visibility while Popup opens. Cache availability
    // so an unchanged geometry notification cannot re-enter visible's binding.
    readonly property bool anchorAvailable: anchorGeometry.available
    // UI zoom is window geometry, not the trigger's hover/press animation scale.
    readonly property real uiScale: hostWindow && typeof hostWindow.uiScale === "number" ? hostWindow.uiScale : 1
    // Popup.Window clips at its native bounds. Keep the complete shared shadow
    // inside transparent gutters, and place those gutters clear of the trigger.
    readonly property real shadowPadding: screenBounded ? Math.ceil(10 * uiScale) : 0
    readonly property real edge: 8 * uiScale + shadowPadding
    readonly property real gap: 6 * uiScale + shadowPadding
    readonly property real aboveSpace: Math.max(0, anchorGeometry.rect.y - placementRect.y - edge - gap)
    readonly property real belowSpace: Math.max(0, placementRect.y + placementRect.height - anchorGeometry.rect.y - anchorGeometry.rect.height - edge - gap)
    readonly property real placementSpace: Math.max(aboveSpace, belowSpace)
    readonly property bool placedAbove: aboveSpace >= implicitHeight * placementScale || aboveSpace >= belowSpace
    readonly property real windowX: Math.max(placementRect.x + edge, Math.min(anchorGeometry.rect.x + anchorGeometry.rect.width * anchorPosition - width * placementScale / 2, placementRect.x + placementRect.width - edge - width * placementScale))
    readonly property real windowY: placedAbove ? anchorGeometry.rect.y - gap - height * placementScale : anchorGeometry.rect.y + anchorGeometry.rect.height + gap
    readonly property point anchorOffset: parent && overlayItem ? parent.mapFromItem(overlayItem, windowX, windowY) : Qt.point(0, 0)
    EchoPopupAnchor {
        id: anchorGeometry
        item: tip.parent
        coordinateItem: item ? tip.overlayItem : null
    }
    // HoverSession cancels on passive pointer observation. Overlay auto-close
    // must not consume one half of the underlying control's press/release pair.
    closePolicy: Popup.NoAutoClose
    focus: false
    modal: false
    dim: false
    popupType: screenBounded ? Popup.Window : Popup.Item
    scale: placementScale
    transformOrigin: Popup.TopLeft
    x: anchorOffset.x
    y: anchorOffset.y
    margins: screenBounded ? -1 : edge
    leftInset: -shadowPadding
    rightInset: -shadowPadding
    topInset: -shadowPadding
    bottomInset: -shadowPadding
    height: Math.min(implicitHeight, placementSpace / Math.max(placementScale, 0.01))
    visible: anchorAvailable && parent.enabled && (description.length > 0 || text.length > 0) && uiScale > 0 && placementSpace >= (18 * contentScale + topPadding + bottomPadding) * placementScale
    onAboutToShow: EchoPopupCoordinator.hintOpening(tip, overlayItem)
    onClosed: {
        if (controller && controller.requestedVisible)
            controller.dismissedUntilHoverEnds = true;
    }
    padding: 6 * contentScale
    leftPadding: 9 * contentScale
    rightPadding: 9 * contentScale
    implicitWidth: Math.max(1, Math.min(300 * contentScale, (placementRect.width - 2 * edge) / Math.max(placementScale, 0.01), contentItem.implicitWidth + leftPadding + rightPadding))
    implicitHeight: implicitContentHeight + topPadding + bottomPadding
    contentItem: Item {
        Accessible.role: Accessible.ToolTip
        Accessible.name: tip.description.length ? tip.description : tip.text
        readonly property bool truncated: previewText.truncated
        implicitWidth: previewText.implicitWidth * tip.contentScale
        implicitHeight: previewText.implicitHeight * tip.contentScale
        Text {
            id: previewText
            objectName: "toolTipText"
            width: parent.width / tip.contentScale
            scale: tip.contentScale
            transformOrigin: Item.TopLeft
            textFormat: Text.PlainText
            horizontalAlignment: tip.controller.horizontalAlignment
            text: tip.description.length ? tip.description : tip.text
            color: Theme.floatingText
            font: Theme.font(12, Theme.regularWeight)
            wrapMode: Text.WrapAnywhere
            maximumLineCount: Math.max(1, Math.floor((tip.placementSpace / Math.max(tip.placementScale, 0.01) - tip.topPadding - tip.bottomPadding) / (18 * tip.contentScale)))
            elide: Text.ElideRight
            lineHeightMode: Text.FixedHeight
            lineHeight: 18
        }
    }
    background: Loader {
        active: tip.visible
        sourceComponent: Item {
            EchoFloatingSurface {
                id: tooltipSurface
                objectName: "tooltipSurface"
                x: tip.shadowPadding
                y: tip.shadowPadding
                width: tip.width
                height: tip.height
                shadowEnabled: false
                frostedEnabled: false
                color: Theme.elevated
                radius: 6 * tip.contentScale
                // Mini's volume surface is borderless; retain the ordinary
                // overlay hint recipe only inside the main window.
                border.width: tip.screenBounded ? 0 : tip.contentScale
                border.color: Theme.floating.surfaceOutline
                EchoSurfaceShadow {
                    anchors.fill: parent
                    surface: tooltipSurface
                    z: -1
                    radius: 6 * tip.contentScale
                    blur: 8 * tip.contentScale
                    offset: Qt.vector2d(0, 2 * tip.contentScale)
                    color: Qt.rgba(0, 0, 0, Theme.dark ? 0.28 : 0.12)
                }
            }
        }
    }
}
