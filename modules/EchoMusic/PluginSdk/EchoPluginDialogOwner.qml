pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.PluginSdk

QtObject {
    id: owner
    required property Item hostItem
    required property EchoPluginDialog handle
    required property var options
    property EchoPluginContext plugin: null
    property real uiScale: 1
    signal ready
    signal closing
    signal finished
    signal failed
    signal bodyLoaded
    function open(): void {
        popupOwner.open();
        if (!popupOwner.item) {
            failed();
            finished();
        }
    }
    function close(): void {
        if (popupOwner.item && popupOwner.item.visible)
            popupOwner.close();
        else
            finished();
    }
    property EchoPopupLoader popup: EchoPopupLoader {
        id: popupOwner
        hostItem: owner.hostItem
        keepOnMinimize: true
        sourceComponent: Component {
            EchoDialog {
                id: surface
                objectName: "pluginDialog"
                preferredWidth: owner.options.width
                heading: owner.options.title || ""
                modal: owner.options.modal
                closePolicy: Popup.CloseOnEscape | (owner.options.closeOnMask ? Popup.CloseOnPressOutside : 0)
                uiScale: owner.uiScale
                windowHeightMargin: 32
                y: parent ? Math.max(0, (parent.height - height * uiScale) / 2) : 0
                readonly property real reservedHeight: owner.options.height || 0
                Binding {
                    target: surface
                    property: "height"
                    when: surface.reservedHeight > 0
                    value: Math.min(surface.reservedHeight, surface.maximumHeight, surface.parent ? Math.max(120, surface.parent.height / surface.uiScale - surface.windowHeightMargin) : surface.reservedHeight)
                }
                onOpened: if (bodyReady)
                    owner.ready()
                onAboutToHide: owner.closing()
                onClosed: owner.finished()
                loading: owner.handle.loading
                loadingText: owner.handle.loadingText
                errorMessage: owner.handle.errorMessage
                Component.onCompleted: {
                    contentItem.EchoUiScope.owner = owner.plugin ? owner.plugin.id : "";
                    contentItem.EchoUiScope.surface = "dialog";
                    contentItem.EchoUiScope.key = "dialog:" + owner.options.component.toString().split("/").pop();
                    if (owner.plugin && owner.plugin.active)
                        loadBody(owner.options.component, {
                            plugin: owner.plugin,
                            dialog: owner.handle
                        }, owner.options.loadingComponent || "");
                }
                onBodyFailed: owner.failed()
                onBodyLoaded: {
                    owner.bodyLoaded();
                    if (opened)
                        owner.ready();
                }
            }
        }
    }
}
