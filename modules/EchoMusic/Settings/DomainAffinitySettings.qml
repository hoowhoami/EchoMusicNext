pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

SettingsRow {
    id: row
    required property DomainAffinity service
    required property real uiScale
    property string permissionState: service.enabled ? service.permission() : ""
    readonly property bool needsPermission: service.enabled && permissionState !== "authorized"
    heading: qsTr("域名亲和性")
    description: qsTr("播放酷狗曲库和云盘音乐时，优先使用当前网络下更稳定的域名。总分超过 20 分后开始排序，关闭排序仍会在本机计分。")
    statusText: needsPermission ? qsTr("未获得定位权限，暂时无法识别当前 Wi-Fi。") : ""
    EchoSoftButton {
        visible: row.needsPermission
        text: qsTr("查看开启指引")
        colors: Theme.floating
        onClicked: guide.open()
    }
    EchoSoftButton {
        objectName: "domainAffinityScoresButton"
        text: qsTr("查看分数")
        colors: Theme.floating
        onClicked: scores.open()
    }
    EchoSwitch {
        objectName: "domainAffinitySwitch"
        checked: row.service.enabled
        Accessible.name: row.heading
        onToggled: {
            if (!row.service.setEnabled(checked)) {
                checked = Qt.binding(() => row.service.enabled);
                guide.open();
            }
        }
    }
    EchoPopupLoader {
        id: scores
        objectName: "domainAffinityScoresOwner"
        hostItem: row
        sourceComponent: DomainAffinityScoresDialog {
            service: row.service
            uiScale: row.uiScale
        }
    }
    EchoPopupLoader {
        id: guide
        objectName: "domainAffinityGuideOwner"
        hostItem: row
        sourceComponent: EchoDialog {
            id: dialog
            property bool requested: false
            property string feedback: ""
            uiScale: row.uiScale
            preferredWidth: 520
            windowHeightMargin: 48
            heading: qsTr("开启域名亲和性需要定位权限")
            description: qsTr("macOS 需要定位权限才能读取当前 Wi-Fi 名称。网络名称和域名分数仅保存在本机，不读取地理坐标。请在系统设置的「隐私与安全性 → 定位服务」中允许 EchoMusicNext 访问。")
            onAboutToShow: row.permissionState = row.service.permission()
            body: Label {
                text: dialog.feedback || (row.permissionState === "disabled" ? qsTr("请先打开系统定位服务。") : row.permissionState === "restricted" ? qsTr("系统限制了定位服务的使用。") : qsTr("授权后请重新检查权限。"))
                color: Theme.floatingSecondaryText
                font: Theme.font(13, Theme.regularWeight)
                wrapMode: Text.Wrap
            }
            footerContent: RowLayout {
                Item {
                    Layout.fillWidth: true
                }
                EchoSoftButton {
                    text: qsTr("取消")
                    colors: Theme.floating
                    onClicked: dialog.close()
                }
                EchoSoftButton {
                    text: qsTr("重新检查")
                    colors: Theme.floating
                    onClicked: {
                        row.permissionState = row.service.permission();
                        if (row.service.setEnabled(true))
                            dialog.close();
                        else
                            dialog.feedback = qsTr("尚未获得定位权限，请检查系统设置。");
                    }
                }
                EchoSoftButton {
                    readonly property bool canRequest: !dialog.requested && row.permissionState === "undetermined"
                    text: canRequest ? qsTr("请求定位权限") : qsTr("打开系统设置")
                    colors: Theme.floating
                    accent: true
                    onClicked: {
                        if (canRequest) {
                            dialog.requested = true;
                            row.service.requestPermission();
                        } else if (!row.service.openSettings())
                            dialog.feedback = qsTr("无法打开系统设置，请手动前往定位服务。");
                    }
                }
            }
        }
    }
}
