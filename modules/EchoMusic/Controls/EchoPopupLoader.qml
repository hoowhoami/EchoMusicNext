pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T

// Owns a component recipe, never an invisible Popup. Keep the native Qt surface
// through its exit transition; release its entire QObject tree after closed.
QtObject {
    id: owner
    required property Item hostItem
    required property Component sourceComponent
    property Item popupParent: hostItem?.Overlay?.overlay ?? null
    property bool requestedVisible: false
    // A minimize is not a dismissal. Owners that opt in keep the surface (and
    // its open intent) so it is still there when the window comes back; window
    // hide still closes, because the host is really gone.
    property bool keepOnMinimize: false
    readonly property bool hostMinimized: hostWindow !== null && hostWindow.visible && hostWindow.visibility === Window.Minimized
    property T.Popup item: null
    property bool closing: false
    readonly property bool visible: item !== null && item.visible
    readonly property bool opened: item !== null && item.opened
    readonly property var hostWindow: hostItem?.Window?.window ?? null
    readonly property bool hostAlive: hostItem !== null && hostItem.visible && hostWindow !== null && hostWindow.visible && hostWindow.visibility !== Window.Minimized
    readonly property bool available: hostAlive && hostItem !== null && hostItem.enabled
    property int revision: 0

    function create(properties: var): T.Popup {
        if (!available || !sourceComponent)
            return null;
        ++revision;
        if (!item) {
            // Preserve a recipe's visual parent (anchored popups use their
            // trigger for Qt's CloseOnPressOutsideParent). Other surfaces keep
            // the owner's overlay fallback.
            const initial = Object.assign({}, properties || {});
            item = sourceComponent.createObject(owner, initial) as T.Popup;
            if (item && !item.parent)
                item.parent = popupParent;
        } else if (properties) {
            for (const key of Object.keys(properties))
                item[key] = properties[key];
        }
        return item;
    }
    // Actions and restored visibility can open without an initial property map.
    function open(properties = undefined): void {
        const surface = create(properties);
        if (surface)
            surface.open();
    }
    // A shared owner can present several options or anchors. Switching the
    // target keeps opening; activating the same target again closes it.
    function toggle(properties = undefined): void {
        const surface = item;
        const sameTarget = !properties || Object.keys(properties).every(key => surface && surface[key] === properties[key]);
        if (surface && surface.visible && !closing && sameTarget)
            close();
        else
            open(properties);
    }
    // Menu.popup keeps Qt's item-relative coordinates and Popup.Window behavior.
    function popup(anchor: Item, x: real, y: real, properties = undefined): void {
        const menu = create(Object.assign({}, properties || {}, {
            parent: anchor
        })) as T.Menu;
        if (menu)
            menu.popup(anchor, x, y);
    }
    function togglePopup(anchor: Item, x: real, y: real, properties = undefined): void {
        if (item && item.visible && !closing && item.parent === anchor)
            close();
        else
            popup(anchor, x, y, Object.assign({}, properties || {}, {
                closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
            }));
    }
    function close(): void {
        const surface = item;
        if (surface) {
            surface.close();
            if (owner && owner.item === surface && !surface.visible)
                releaseAfterClose();
        }
    }
    function releaseAfterClose(): void {
        const surface = item;
        const token = revision;
        Qt.callLater(function () {
            // The host can be destroyed before this queued close completes.
            if (owner && surface && owner.item === surface && token === owner.revision && !surface.visible) {
                owner.item = null;
                surface.destroy();
            }
        });
    }
    onRequestedVisibleChanged: requestedVisible ? open() : close()
    onHostAliveChanged: {
        if (!hostAlive && !(keepOnMinimize && hostMinimized && hostItem !== null && hostItem.visible))
            close();
    }
    onAvailableChanged: {
        if (!available) {
            const covered = hostAlive && EchoPopupCoordinator.interactionSuspended(hostWindow);
            if (!covered && !(keepOnMinimize && hostMinimized && hostItem !== null && hostItem.visible))
                close();
        } else if (requestedVisible) {
            open();
        }
    }
    Component.onCompleted: if (requestedVisible)
        open()
    Component.onDestruction: {
        const surface = item;
        if (surface)
            surface.close();
    }
    property Connections surfaceEvents: Connections {
        target: owner.item
        function onAboutToShow(): void {
            owner.closing = false;
        }
        function onAboutToHide(): void {
            owner.closing = true;
        }
        function onClosed(): void {
            owner.releaseAfterClose();
        }
    }
}
