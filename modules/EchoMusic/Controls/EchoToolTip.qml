pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQml.Models

// Cold anchors retain only the recipe. Timers, window/overlay attached objects,
// cancellation subscriptions and the native Popup belong to one hover session.
QtObject {
    id: tip
    required property Item parent
    property string text: ""
    property string description: ""
    property bool requestedVisible: false
    property int delay: 500
    property real anchorPosition: 0.5
    property bool screenBounded: false
    property bool dismissOnPress: true
    property Component contentComponent: null
    property real preferredWidth: 0
    property bool lockPlacement: false
    property real placementHeightHint: 0
    property bool dismissedUntilHoverEnds: false
    readonly property HoverSession session: requests.count > 0 ? requests.objectAt(0) as HoverSession : null
    readonly property var hostWindow: session ? session.hostWindow : null
    readonly property Item overlayItem: session ? session.overlayItem : null
    readonly property bool eligible: session !== null && session.eligible
    readonly property bool triggered: eligible && !dismissedUntilHoverEnds
    property bool delayElapsed: false
    readonly property EchoToolTipPopup popup: session ? session.popup : null
    readonly property bool visible: popup !== null && popup.visible
    readonly property bool placedAbove: popup ? popup.placedAbove : true
    readonly property real contentHeightLimit: popup ? popup.contentHeightLimit : Infinity
    onRequestedVisibleChanged: {
        if (!requestedVisible)
            dismissedUntilHoverEnds = false;
    }
    onTriggeredChanged: {
        if (!triggered)
            delayElapsed = false;
    }
    onDelayChanged: delayElapsed = false
    // Stop the creation chain before window/overlay teardown changes bindings.
    Component.onDestruction: if (requests)
        requests.active = false
    property Instantiator requests: Instantiator {
        model: 1
        active: tip.requestedVisible && tip.parent !== null && tip.parent.visible && tip.parent.enabled && (tip.description.length > 0 || tip.text.length > 0)
        delegate: HoverSession {
            controller: tip
        }
    }
    component HoverSession: Item {
        id: hover
        required property EchoToolTip controller
        parent: hostWindow ? hostWindow.contentItem : null
        width: parent ? parent.width : 0
        height: parent ? parent.height : 0
        z: 100000
        readonly property var hostWindow: controller.parent ? controller.parent.Window.window : null
        readonly property Item overlayItem: controller.parent ? controller.parent.Overlay.overlay : null
        readonly property bool eligible: hostWindow !== null && hostWindow.visible && hostWindow.visibility !== Window.Minimized
        readonly property EchoToolTipPopup popup: instance.count > 0 ? instance.objectAt(0) as EchoToolTipPopup : null
        // Observe the window press without taking the button's exclusive grab.
        // This also cancels a pending hint; holding the same hover cannot reopen it.
        PointHandler {
            enabled: hover.controller.dismissOnPress
            acceptedButtons: Qt.AllButtons
            target: null
            onActiveChanged: if (active)
                Qt.callLater(hover.dismissAfterPress)
        }
        function dismissAfterPress() {
            // Keep Popup teardown outside Qt's traversal of pointer targets.
            if (controller.dismissOnPress)
                controller.dismissedUntilHoverEnds = true;
        }
        property Timer requestDelay: Timer {
            interval: Math.max(1, hover.controller.delay)
            running: hover.controller.triggered && hover.controller.delay > 0 && !hover.controller.delayElapsed
            onTriggered: hover.controller.delayElapsed = true
        }
        property Instantiator instance: Instantiator {
            model: 1
            active: hover.controller.triggered && (hover.controller.delay <= 0 || hover.controller.delayElapsed)
            delegate: EchoToolTipPopup {
                controller: hover.controller
                parent: controller.parent
                text: controller.text
                description: controller.description
                anchorPosition: controller.anchorPosition
                screenBounded: controller.screenBounded
            }
        }
        property Connections popupEvents: Connections {
            target: hover.controller.eligible ? EchoPopupCoordinator : null
            function onNativeMenuOpening() {
                hover.controller.dismissedUntilHoverEnds = true;
            }
            function onHintOpening(surface, overlay) {
                const hint = surface as EchoToolTipPopup;
                if ((!hint || hint.controller !== hover.controller) && overlay === hover.overlayItem)
                    hover.controller.dismissedUntilHoverEnds = true;
            }
            function onPopupOpening(surface, overlay) {
                if (overlay && overlay === hover.overlayItem)
                    hover.controller.dismissedUntilHoverEnds = true;
            }
        }
    }
}
