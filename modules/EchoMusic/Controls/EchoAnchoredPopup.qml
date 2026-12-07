pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Controls

Popup {
    id: popup
    EchoPopupLifecycle {
        surface: popup
    }
    required property Item anchorItem
    // Placement can use a wider field/header; only the actual trigger is
    // excluded from outside dismissal. Qt owns mouse and touch delivery.
    property Item triggerItem: anchorItem
    readonly property Item placementItem: anchorItem ? anchorItem.Overlay.overlay : null
    // Avoid Popup.Right (TransformOrigin): an inherited enum name resolves
    // differently in callers and in this component.
    enum Side {
        BelowOrAbove,
        Beside
    }
    property int side: EchoAnchoredPopup.BelowOrAbove
    property real uiScale: 1
    property real preferredWidth: 280
    property real maximumHeight: 420
    property real sideOffset: 8
    property bool preferAbove: false
    property bool alignEnd: true
    property string contentAlign: alignEnd ? "end" : "center"
    property bool showArrow: false
    // Native Popup.Window surfaces may extend beyond a small host (Mini),
    // while ordinary application popovers remain bounded by their overlay.
    property bool screenBounded: false
    readonly property rect placementRect: screenBounded ? geometry.screenRect : Qt.rect(0, 0, placementItem ? placementItem.width : preferredWidth, placementItem ? placementItem.height : 0)
    readonly property real edge: 12 * uiScale
    readonly property rect anchorRect: geometry.rect
    readonly property real aboveSpace: Math.max(0, anchorRect.y - placementRect.y - edge - sideOffset * uiScale)
    readonly property real belowSpace: Math.max(0, placementRect.y + placementRect.height - anchorRect.y - anchorRect.height - edge - sideOffset * uiScale)
    readonly property bool placedAbove: preferAbove ? (aboveSpace >= height * uiScale || aboveSpace >= belowSpace) : !(belowSpace >= height * uiScale || belowSpace >= aboveSpace)
    readonly property real placementHeight: side === EchoAnchoredPopup.Beside ? Math.max(0, placementRect.height - edge * 2) : Math.max(aboveSpace, belowSpace)
    // Geometry is in overlay pixels; public sizes and padding are logical DIP.
    // Scale available space before applying the caller's logical height limit.
    readonly property real contentHeightLimit: Math.max(0, Math.min(maximumHeight, placementHeight / uiScale) - topPadding - bottomPadding)
    parent: triggerItem
    scale: uiScale
    transformOrigin: Popup.TopLeft
    width: Math.max(0, Math.min(preferredWidth, placementRect.width / uiScale - 24))
    height: Math.min(implicitHeight, contentHeightLimit + topPadding + bottomPadding)
    property real placementX: Math.max(placementRect.x + edge, Math.min(side === EchoAnchoredPopup.Beside ? anchorRect.x + anchorRect.width + sideOffset * uiScale : contentAlign === "end" ? anchorRect.x + anchorRect.width - width * uiScale : contentAlign === "start" ? anchorRect.x : anchorRect.x + (anchorRect.width - width * uiScale) / 2, placementRect.x + placementRect.width - edge - width * uiScale))
    property real placementY: side === EchoAnchoredPopup.Beside ? Math.max(placementRect.y + edge, Math.min(alignEnd ? anchorRect.y + anchorRect.height - height * uiScale : anchorRect.y, placementRect.y + placementRect.height - edge - height * uiScale)) : placedAbove ? anchorRect.y - sideOffset * uiScale - height * uiScale : anchorRect.y + anchorRect.height + sideOffset * uiScale
    readonly property point parentPosition: {
        // mapFromItem does not notify on transforms. Read the observed rect
        // even when edge clamping keeps the desired overlay position constant.
        const anchor = anchorRect;
        return parent && placementItem ? parent.mapFromItem(placementItem, placementX, placementY) : Qt.point(placementX, placementY);
    }
    x: parentPosition.x
    y: parentPosition.y
    padding: 8
    focus: true
    // EchoMusic popovers dismiss on an outside press while letting the same
    // gesture reach the background control. Drawers and dialogs own modality.
    modal: false
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    Overlay.modal: Item {}
    onOpened: {
        // Qt 6.12 can restore window focus when an older popup finishes exiting
        // during this entry. Recover only from the window/trigger, never from
        // another popup or editor that has already taken focus.
        const window = parent ? parent.Window.window : null;
        const target = window ? window.activeFocusItem : null;
        if (focus && !activeFocus && window && (target === window.contentItem || target === anchorItem))
            forceActiveFocus(Qt.PopupFocusReason);
    }
    background: EchoPopupSurface {
        // Anchored popovers are borderless; search panels can opt into a ring.
        border.width: 0
        EchoPopupArrow {
            id: arrow
            objectName: "anchoredPopupArrow"
            fillColor: Theme.elevated
            above: popup.placedAbove
            visible: popup.showArrow
            resourceActive: popup.visible
            width: 14
            height: 8
            x: Math.max(Theme.popoverRadius, Math.min((popup.anchorRect.x + popup.anchorRect.width / 2 - popup.placementX) / popup.uiScale - width / 2, popup.width - Theme.popoverRadius - width))
            y: above ? popup.height - 1 : -height + 1
        }
    }
    EchoPopupMotion {
        id: appearance
        surface: popup
        fromX: popup.side === EchoAnchoredPopup.Beside ? -4 : 0
        fromY: popup.side === EchoAnchoredPopup.Beside ? 0 : popup.placedAbove ? 4 : -4
    }
    enter: appearance.enter
    exit: appearance.exit
    EchoPopupAnchor {
        id: geometry
        item: popup.anchorItem
        coordinateItem: popup.placementItem
        onGeometryChanged: if (!geometry.available && popup.visible)
            popup.close()
    }
}
