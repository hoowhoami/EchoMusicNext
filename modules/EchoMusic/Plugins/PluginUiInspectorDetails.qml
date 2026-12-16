pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Plugins

ColumnLayout {
    id: details
    required property EchoDialog surface
    required property PluginUiInspectorModel nodes
    required property bool compact
    readonly property var part: nodes.selected
    signal backRequested
    spacing: 12

    function setContribution(owner: string, id: string, preferred: bool): void {
        const key = owner + ":" + id;
        const order = EchoUiPartRegistry.preference(part.address).filter(value => value !== key && value !== "!" + key && (!preferred || value !== "@host"));
        order.push(preferred ? key : "!" + key);
        EchoUiPartRegistry.setPreference(part.address, order);
    }
    function capabilities(): string {
        const labels = {
            insert: qsTr("插入"),
            wrap: qsTr("包裹"),
            replace: qsTr("替换"),
            hide: qsTr("隐藏"),
            layout: qsTr("布局"),
            move: qsTr("移动"),
            style: qsTr("样式"),
            model: qsTr("模型")
        };
        return Object.keys(labels).filter(key => part.capabilities?.[key]?.supported).map(key => labels[key]).join("、") || "—";
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.rightMargin: 24
        spacing: 8
        EchoIconButton {
            visible: details.compact
            objectName: "uiInspectorBack"
            glyph: "arrow-left"
            colors: Theme.floating
            text: qsTr("返回区域列表")
            onClicked: details.backRequested()
        }
        EchoTabBar {
            id: tabs
            objectName: "uiInspectorDetailsTabs"
            Layout.fillWidth: true
            compact: true
            colors: Theme.floating
            labels: [qsTr("区域概览"), qsTr("诊断数据")]
            onPicked: index => currentIndex = index
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        Layout.minimumWidth: 0
        sourceComponent: tabs.currentIndex === 0 ? overview : contract
    }
    Component {
        id: overview
        ListView {
            id: contributions
            objectName: "uiInspectorContributions"
            clip: true
            reuseItems: true
            model: details.nodes.contributions
            boundsBehavior: Flickable.StopAtBounds
            EchoViewPoolGuard {
                targetView: contributions
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: details.surface
                view: contributions
                resourceActive: contributions.visible
            }
            header: ColumnLayout {
                width: contributions.width - 24
                spacing: 12
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: details.part.label || details.part.key || details.part.role || ""
                    color: Theme.floating.text
                    font: Theme.font(16, Theme.boldWeight)
                    wrap: true
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: grid.implicitHeight + 28
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    border.color: Theme.floating.subtleBorder
                    GridLayout {
                        id: grid
                        x: 14
                        y: 14
                        width: parent.width - 28
                        columns: 2
                        columnSpacing: 14
                        rowSpacing: 8
                        Caption {
                            visible: !!details.part.label
                            text: qsTr("标识")
                        }
                        Value {
                            visible: !!details.part.label
                            text: details.part.key || ""
                        }
                        Caption {
                            text: qsTr("类型")
                        }
                        Value {
                            text: details.part.role || "—"
                        }
                        Caption {
                            text: qsTr("所属")
                        }
                        Value {
                            text: details.part.owner === "@host" ? qsTr("宿主") : details.part.owner || "—"
                        }
                        Caption {
                            text: qsTr("布局")
                        }
                        Value {
                            text: [details.part.layoutKind, details.part.layoutEngine].filter(Boolean).join(" · ") || qsTr("未指定")
                        }
                        Caption {
                            text: qsTr("支持操作")
                        }
                        Value {
                            text: details.capabilities()
                        }
                        Caption {
                            text: qsTr("偏好范围")
                        }
                        Value {
                            text: details.part.persistent ? qsTr("当前账号") : qsTr("仅本次实例（匿名或重名区域）")
                        }
                    }
                }
                RowLayout {
                    spacing: 8
                    EchoSoftButton {
                        objectName: "uiInspectorHost"
                        text: qsTr("恢复宿主内容")
                        colors: Theme.floating
                        onClicked: EchoUiPartRegistry.setPreference(details.part.address, ["@host"])
                    }
                    EchoSoftButton {
                        objectName: "uiInspectorRestore"
                        text: qsTr("恢复插件组合")
                        colors: Theme.floating
                        onClicked: EchoUiPartRegistry.setPreference(details.part.address, [])
                    }
                }
                EchoDivider {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    lineColor: Theme.floating.surfaceOutline
                }
                EchoTextLine {
                    text: qsTr("插件贡献")
                    color: Theme.floating.text
                    font: Theme.font(14, Theme.boldWeight)
                }
                EchoTextLine {
                    visible: !contributions.count
                    text: qsTr("暂无插件修改此区域")
                    color: Theme.floating.secondaryText
                    font: Theme.font(13)
                }
            }
            delegate: RowLayout {
                id: entry
                required property var modelData
                width: contributions.width - 24
                height: 60
                spacing: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 2
                    EchoTextLine {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: entry.modelData.owner + " / " + entry.modelData.id
                        color: Theme.floating.text
                        font: Theme.font(13, Theme.semiboldWeight)
                    }
                    EchoTextLine {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: [entry.modelData.operation, entry.modelData.enabled === false ? qsTr("已停用") : entry.modelData.status, qsTr("优先级 %1").arg(entry.modelData.priority)].filter(Boolean).join(" · ")
                        color: Theme.floating.secondaryText
                        font: Theme.font(12)
                    }
                }
                EchoIconButton {
                    objectName: "uiInspectorPrefer"
                    glyph: "arrow-up"
                    colors: Theme.floating
                    text: qsTr("优先使用")
                    onClicked: details.setContribution(entry.modelData.owner, entry.modelData.id, true)
                }
                EchoIconButton {
                    objectName: "uiInspectorSuppress"
                    glyph: "x"
                    colors: Theme.floating
                    text: qsTr("此处停用")
                    onClicked: details.setContribution(entry.modelData.owner, entry.modelData.id, false)
                }
            }
        }
    }
    component Caption: EchoTextLine {
        color: Theme.floating.secondaryText
        font: Theme.font(12)
        Layout.alignment: Qt.AlignTop
    }
    component Value: EchoTextLine {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        color: Theme.floating.text
        font: Theme.font(12, Theme.mediumWeight)
        wrap: true
    }
    Component {
        id: contract
        Flickable {
            id: viewport
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            contentWidth: width
            contentHeight: raw.height
            EchoTextArea {
                id: raw
                objectName: "uiInspectorContract"
                width: viewport.width - 24
                height: Math.max(viewport.height, contentHeight + topPadding + bottomPadding)
                colors: Theme.floating
                readOnly: true
                selectByMouse: true
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.WrapAnywhere
                font: Theme.font(12, Theme.regularWeight)
                text: JSON.stringify(details.part, null, 2)
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: details.surface
                view: viewport
                resourceActive: viewport.visible
            }
        }
    }
}
