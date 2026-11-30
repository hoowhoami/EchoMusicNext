pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.PluginSdk
import EchoMusic.Plugins

EchoDialog {
    id: dialog
    required property PluginRuntime runtime
    required property string installationId
    required property EchoPluginContext scope
    objectName: "pluginSettingsDialog"
    heading: qsTr("%1 设置").arg(dialog.runtime.record(dialog.installationId).name || qsTr("插件"))
    preferredWidth: 640
    maximumHeight: 760
    windowHeightMargin: 120
    flushBody: true
    // Keep the settings recipe while following the shared floating palette
    // and the user's floating-frost preference.
    background: EchoPopupSurface {
        radius: Theme.popoverRadius
        color: Theme.withAlpha(Theme.floating.elevated, Theme.dark ? 0.98 : 0.96)
        blurSigma: 18
        backdropFillOpacity: 1
        border.width: 0
        dialogShadow: true
    }
    body: Component {
        Flickable {
            id: viewport
            objectName: "pluginSettingsViewport"
            implicitHeight: contentHeight
            contentWidth: width
            contentHeight: settingsLoader.height
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: dialog
                view: viewport
                resourceActive: dialog.visible
            }
            Loader {
                id: settingsLoader
                EchoUiScope.owner: dialog.scope ? dialog.scope.id : ""
                EchoUiScope.surface: "settings"
                EchoUiScope.key: "settings"
                width: Math.max(0, viewport.width - 24)
                height: item ? (item as Item).implicitHeight : 80
                active: dialog.visible && dialog.scope !== null && dialog.scope.active && dialog.scope.ui.settingsComponent.toString().length > 0
                onActiveChanged: reload()
                function reload() {
                    const selectedScope = dialog.scope;
                    // A closing popup can be reused for another plugin. Drop
                    // both the old component and its initial plugin property,
                    // including when the component URL itself is unchanged.
                    setSource("");
                    if (active && selectedScope && dialog.scope === selectedScope && selectedScope.active)
                        setSource(selectedScope.ui.settingsComponent, {
                            plugin: selectedScope
                        });
                }
                Component.onCompleted: reload()
                Connections {
                    target: dialog
                    function onScopeChanged() {
                        settingsLoader.reload();
                    }
                }
                Connections {
                    target: dialog.scope ? dialog.scope.ui : null
                    function onSettingsChanged() {
                        settingsLoader.reload();
                    }
                }
            }
            Label {
                anchors.centerIn: parent
                visible: !settingsLoader.active
                text: qsTr("插件设置入口不可用")
                font: Theme.font(13, Theme.regularWeight)
                color: Theme.floatingSecondaryText
            }
        }
    }
}
