pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

EchoDialog {
    id: dialog
    required property DomainAffinity service
    property bool connectionChecked: false
    readonly property var connected: connectionChecked ? service.currentNetwork : null
    readonly property var networks: {
        const saved = service.networks;
        if (!connected?.key || saved.some(network => network.key === connected.key))
            return saved;
        return [Object.assign({
                rows: [],
                total: 0
            }, connected), ...saved];
    }
    property string selection: ""
    readonly property var selected: networks.find(network => network.key === selection) ?? networks.find(network => network.key === connected?.key) ?? networks[0] ?? null
    readonly property bool hasScores: (selected?.rows.length ?? 0) > 0
    readonly property bool isConnected: !!connected?.key && selected?.key === connected.key
    onAboutToShow: {
        connectionChecked = false;
        service.refreshNetwork();
    }
    Connections {
        target: dialog.service
        function onNetworkReady(): void {
            dialog.connectionChecked = true;
        }
    }
    Timer {
        interval: 5000
        repeat: true
        running: dialog.opened && dialog.contentItem.Window.active
        onTriggered: dialog.service.refreshNetwork()
    }
    objectName: "domainAffinityScoresDialog"
    heading: qsTr("域名亲和性分数")
    preferredWidth: 536
    windowHeightMargin: 64
    body: ColumnLayout {
        id: content
        spacing: 12
        RowLayout {
            id: summary
            Layout.fillWidth: true
            visible: !!dialog.selected
            spacing: 12
            Label {
                objectName: "domainAffinityNetworkLabel"
                visible: dialog.networks.length === 1
                Layout.minimumWidth: 0
                Layout.maximumWidth: 260
                text: dialog.selected?.label || qsTr("未识别网络")
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.floatingText
                font: Theme.font(13, Theme.mediumWeight)
            }
            EchoSelect {
                objectName: "domainAffinityNetworkSelect"
                visible: dialog.networks.length > 1
                colors: Theme.floating
                Layout.preferredWidth: 220
                Layout.minimumWidth: 0
                Accessible.name: qsTr("选择网络")
                displayText: dialog.selected?.label || qsTr("未识别网络")
                options: dialog.networks.map(network => ({
                            label: network.key === dialog.connected?.key ? qsTr("%1（已连接）").arg(network.label) : network.label || qsTr("未识别网络"),
                            value: network.key
                        }))
                value: dialog.selected?.key ?? ""
                onValueEdited: key => dialog.selection = key === dialog.connected?.key ? "" : key
            }
            EchoTag {
                objectName: "domainAffinityConnected"
                visible: dialog.isConnected
                text: qsTr("已连接")
                colors: Theme.floating
                tone: EchoTag.Accent
                size: EchoTag.Small
                borderVisible: false
            }
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
                text: !dialog.hasScores ? "" : qsTr("%1 个域名 · 共 %2 分").arg(dialog.selected?.rows.length ?? 0).arg(dialog.selected?.total ?? 0)
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.floatingSecondaryText
            }
        }
        Label {
            objectName: "domainAffinityEmpty"
            Layout.fillWidth: true
            Layout.topMargin: 16
            Layout.bottomMargin: 16
            visible: !dialog.hasScores
            horizontalAlignment: Text.AlignHCenter
            text: dialog.isConnected ? qsTr("此网络暂无分数，播放音乐后会自动计分。") : qsTr("暂无分数。识别到网络并播放音乐后，会在这里显示记录。")
            wrapMode: Text.Wrap
            font: Theme.font(13, Theme.regularWeight)
            color: Theme.floatingSecondaryText
        }
        EchoBoundedListView {
            id: domains
            objectName: "domainAffinityDomains"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: dialog.hasScores
            maximumViewportHeight: Math.min(320, dialog.bodyHeightLimit - summary.implicitHeight - content.spacing)
            clip: true
            reuseItems: true
            model: dialog.selected?.rows ?? []
            boundsBehavior: Flickable.StopAtBounds
            spacing: 6
            delegate: Rectangle {
                id: entry
                required property var modelData
                width: domains.width
                implicitHeight: details.implicitHeight + 24
                radius: Theme.cardRadius
                color: Theme.floating.mutedSurface
                RowLayout {
                    id: details
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 4
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: entry.modelData.domain
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                            font: Theme.font(13, Theme.semiboldWeight)
                            color: Theme.floatingText
                        }
                        Label {
                            objectName: "domainAffinityFailures"
                            visible: text.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: !entry.modelData.failures ? "" : entry.modelData.failures === 1 ? qsTr("上次播放失败") : qsTr("连续播放失败 %1 次").arg(entry.modelData.failures)
                            font: Theme.font(12, Theme.regularWeight)
                            color: Theme.floatingSecondaryText
                        }
                    }
                    Label {
                        text: qsTr("%1 分").arg(entry.modelData.score)
                        font: Theme.font(14, Theme.semiboldWeight)
                        color: Theme.floatingAccentText
                    }
                }
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                view: domains
                surface: dialog
            }
        }
    }
    footerContent: service.networks.length ? actions : null
    Component {
        id: actions
        RowLayout {
            spacing: 16
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("各网络独立计分。播放成功加 1 分，首次失败不扣分。\n连续失败时，从第二次起每次扣 1 分，最低 0 分。")
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.floatingSecondaryText
                wrapMode: Text.Wrap
            }
            EchoSoftButton {
                objectName: "domainAffinityReset"
                text: qsTr("重置全部分数")
                colors: Theme.floating
                danger: true
                onClicked: confirm.open()
            }
        }
    }
    EchoPopupLoader {
        id: confirm
        objectName: "domainAffinityResetOwner"
        hostItem: dialog.contentItem
        sourceComponent: EchoDialog {
            id: prompt
            uiScale: dialog.uiScale
            heading: qsTr("重置全部分数")
            description: qsTr("将清空本机保存的网络名称、域名分数和连续失败记录。此操作无法撤销，之后仍会正常计分。")
            footerContent: RowLayout {
                Item {
                    Layout.fillWidth: true
                }
                EchoSoftButton {
                    text: qsTr("取消")
                    colors: Theme.floating
                    onClicked: prompt.close()
                }
                EchoSoftButton {
                    objectName: "domainAffinityConfirm"
                    text: qsTr("确认重置")
                    danger: true
                    colors: Theme.floating
                    onClicked: {
                        if (dialog.service.resetScores())
                            prompt.close();
                        else
                            prompt.errorMessage = qsTr("未能保存重置结果，请检查本机设置文件。");
                    }
                }
            }
        }
    }
}
