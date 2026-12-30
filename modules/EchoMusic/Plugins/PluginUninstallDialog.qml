pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Plugins

EchoDialog {
    id: dialog
    objectName: "pluginUninstallDialog"
    required property PluginRuntime runtime
    required property string installationId
    property bool removeData: false
    property bool removeEngines: false
    property string engineNames: ""
    function resetOptions(): void {
        const options = runtime.uninstallOptions(installationId);
        removeData = !!options.removeData;
        engineNames = (options.engineNames || []).join("、");
        removeEngines = engineNames.length > 0 && !!options.removeEngines;
    }
    onAboutToShow: resetOptions()
    onInstallationIdChanged: if (visible)
        resetOptions()
    heading: qsTr("卸载插件")
    description: qsTr("确定卸载 %1？插件目录会被删除。").arg(dialog.runtime.record(dialog.installationId).name || "")
    closable: !dialog.runtime.loading
    component RemovalOption: RowLayout {
        id: option
        required property string key
        required property string label
        required property bool selected
        signal toggle
        spacing: 8
        EchoCheckBox {
            checked: option.selected
            onToggled: option.toggle()
            objectName: option.key
            Accessible.name: option.label
            colors: Theme.floating
            enabled: !dialog.runtime.loading
        }
        Label {
            objectName: option.key + "Label"
            Layout.fillWidth: true
            text: option.label
            textFormat: Text.PlainText
            color: Theme.floatingText
            font: Theme.font(14, Theme.regularWeight)
            wrapMode: Text.Wrap
            MouseArea {
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                anchors.fill: parent
                enabled: !dialog.runtime.loading
                onClicked: option.toggle()
            }
        }
    }
    body: Component {
        ColumnLayout {
            spacing: 12
            RemovalOption {
                Layout.fillWidth: true
                key: "pluginRemoveData"
                selected: dialog.removeData
                onToggle: dialog.removeData = !dialog.removeData
                label: qsTr("同时删除插件私有数据（保留授权目录中的文件）")
            }
            RemovalOption {
                Layout.fillWidth: true
                visible: dialog.engineNames.length > 0
                key: "pluginRemoveEngines"
                selected: dialog.removeEngines
                onToggle: dialog.removeEngines = !dialog.removeEngines
                label: qsTr("同时删除音效引擎「%1」").arg(dialog.engineNames)
            }
        }
    }
    footerContent: Component {
        RowLayout {
            spacing: 5
            Item {
                Layout.fillWidth: true
            }
            PluginActionButton {
                text: qsTr("取消")
                enabled: !dialog.runtime.loading
                onClicked: dialog.close()
            }
            PluginActionButton {
                objectName: "pluginConfirmUninstall"
                danger: true
                text: qsTr("卸载")
                enabled: !dialog.runtime.loading
                onClicked: dialog.runtime.uninstall(dialog.installationId, dialog.removeData, dialog.removeEngines)
            }
        }
    }
}
