pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Settings

EchoDialog {
    id: dialog
    required property ExperimentalSettingsService service
    property string text: ""
    objectName: "settingsImportUserInfoDialog"
    heading: qsTr("导入用户信息")
    description: qsTr("支持粘贴「复制鉴权头」的内容或包含 userid/token 的 JSON。已登录时只会添加到账号列表，不会切换当前账号。")
    preferredWidth: 520
    windowHeightMargin: 100
    maximumHeight: parent ? parent.height / uiScale * .8 : 640
    flushBody: true
    onAboutToShow: text = ""
    onClosed: {
        text = "";
        overwriteOwner.close();
        dialog.service.cancelImportUserInfo();
    }
    Connections {
        target: dialog.service
        function onImportOverwriteRequested(accountLabel) {
            overwriteOwner.open({
                accountLabel: accountLabel
            });
        }
        function onImportFailed() {
            // A retry must submit the retained draft for a new confirmation.
            overwriteOwner.close();
        }
        function onImportCompleted() {
            overwriteOwner.close();
            dialog.close();
        }
    }
    body: Flickable {
        id: scroll
        implicitHeight: content.implicitHeight
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ColumnLayout {
            id: content
            width: scroll.width - 24
            spacing: 10
            EchoTextArea {
                objectName: "settingsImportUserInfoText"
                Layout.fillWidth: true
                Layout.preferredHeight: 140
                colors: Theme.floating
                text: dialog.text
                placeholderText: qsTr('token=...; userid=...; t1=...\n或 {"userid": 123, "token": "...", "nickname": "..."}')
                Accessible.name: qsTr("导入用户信息")
                onTextChanged: if (text !== dialog.text)
                    dialog.text = text
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("未登录时导入会直接恢复登录；账号已存在时会先询问是否覆盖。")
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.floatingSecondaryText
            }
        }
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: dialog
            view: scroll
        }
    }
    footerContent: RowLayout {
        Item {
            Layout.fillWidth: true
        }
        EchoSoftButton {
            objectName: "settingsImportUserInfoCancel"
            text: qsTr("取消")
            colors: Theme.floating
            onClicked: dialog.close()
        }
        EchoSoftButton {
            objectName: "settingsImportUserInfoSubmit"
            text: qsTr("导入")
            accent: true
            enabled: !dialog.service.busy && !dialog.service.resetPending
            colors: Theme.floating
            onClicked: dialog.service.importUserInfo(dialog.text)
        }
    }
    EchoPopupLoader {
        id: overwriteOwner
        objectName: "settingsImportOverwriteOwner"
        hostItem: dialog.contentItem
        sourceComponent: Component {
            EchoDialog {
                id: overwrite
                property string accountLabel: ""
                objectName: "settingsImportOverwriteDialog"
                uiScale: dialog.uiScale
                heading: qsTr("账号已存在")
                description: qsTr("%1 已在账号列表中，是否使用导入的信息覆盖？").arg(overwrite.accountLabel)
                footerContent: RowLayout {
                    Item {
                        Layout.fillWidth: true
                    }
                    EchoSoftButton {
                        objectName: "settingsImportOverwriteCancel"
                        text: qsTr("取消")
                        colors: Theme.floating
                        onClicked: overwrite.close()
                    }
                    EchoSoftButton {
                        objectName: "settingsImportOverwriteConfirm"
                        text: qsTr("覆盖")
                        danger: true
                        enabled: !dialog.service.busy && !dialog.service.resetPending
                        colors: Theme.floating
                        onClicked: dialog.service.confirmImportUserInfo()
                    }
                }
            }
        }
    }
}
