pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Plugins

EchoPopupLoader {
    id: owner
    required property PluginManager manager
    property real uiScale: 1
    requestedVisible: manager !== null && !!manager.replacementRequest.requestId
    sourceComponent: Component {
        EchoDialog {
            id: dialog
            objectName: "pluginInstallConfirmation"
            property var request: owner.manager.replacementRequest
            Component.onCompleted: request = request
            uiScale: owner.uiScale
            heading: qsTr("覆盖安装插件")
            description: qsTr("%1（%2）的安装来源将发生变化。").arg(request.name || "").arg(request.id || "")
            onClosed: owner.manager.decideReplacement(request.requestId || "", false)
            body: Component {
                ColumnLayout {
                    spacing: 12
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("当前：%1 · v%2\n安装：%3 · v%4").arg(dialog.request.previousSource || "").arg(dialog.request.installedVersion || "").arg(dialog.request.source || "").arg(dialog.request.version || "")
                        textFormat: Text.PlainText
                        color: Theme.floatingText
                        font: Theme.font(14, Theme.regularWeight)
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("将保留现有设置和私有数据。安装失败时会恢复原版本。")
                        color: Theme.floatingSecondaryText
                        font: Theme.font(13, Theme.regularWeight)
                        wrapMode: Text.Wrap
                    }
                }
            }
            footerContent: Component {
                RowLayout {
                    spacing: 8
                    Item {
                        Layout.fillWidth: true
                    }
                    PluginActionButton {
                        objectName: "pluginReplacementCancel"
                        text: qsTr("取消")
                        onClicked: dialog.close()
                    }
                    PluginActionButton {
                        objectName: "pluginReplacementAccept"
                        text: qsTr("覆盖安装")
                        accent: true
                        onClicked: owner.manager.decideReplacement(dialog.request.requestId || "", true)
                    }
                }
            }
        }
    }
}
