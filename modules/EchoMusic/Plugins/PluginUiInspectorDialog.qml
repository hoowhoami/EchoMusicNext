pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Plugins

EchoDialog {
    id: dialog
    objectName: "pluginUiInspector"
    echoUiSurface: "inspector"
    heading: qsTr("界面扩展检查器")
    preferredWidth: 940
    maximumHeight: 700
    windowHeightMargin: 80
    flushBody: true
    opacity: probe.active ? 0 : 1
    modal: !probe.active
    readonly property bool compact: width < 720
    readonly property PluginUiInspectorModel nodes: PluginUiInspectorModel {}
    property string selectedId: ""
    property bool showAll: false
    property string query: ""
    readonly property var roleNames: ({
            "control.button": qsTr("按钮"),
            "control.iconButton": qsTr("图标按钮"),
            "control.textField": qsTr("输入框"),
            "control.switch": qsTr("开关"),
            "control.select": qsTr("下拉框"),
            "control.slider": qsTr("滑块"),
            "control.checkbox": qsTr("复选框"),
            "layout.column": qsTr("纵向布局"),
            "layout.row": qsTr("横向布局"),
            "layout.grid": qsTr("网格布局"),
            "item.region": qsTr("容器"),
            "item.text": qsTr("文字"),
            "item.image": qsTr("图片"),
            "item.rectangle": qsTr("矩形")
        })
    readonly property EchoUiInspectorProbe probe: EchoUiInspectorProbe {
        color: Theme.floating.accent
        onChanged: {
            if (!active && selectedId !== dialog.selectedId)
                Qt.callLater(dialog.syncHighlight);
        }
        onPicked: identity => dialog.reveal(identity)
    }
    function syncHighlight(): void {
        if (opened && !probe.active && probe.selectedId !== selectedId && (!selectedId || nodes.indexOf(selectedId) >= 0))
            probe.selectedId = selectedId;
    }
    function reveal(identity: string): void {
        query = "";
        const target = nodes.pickedId(identity);
        if (nodes.indexOf(target) < 0)
            showAll = true;
        selectedId = target;
        locateSelection();
    }
    signal locateSelection
    function filterNodes(): void {
        nodes.filter(query, showAll);
        if (selectedId && nodes.indexOf(selectedId) < 0)
            selectedId = "";
    }
    onQueryChanged: filterNodes()
    onShowAllChanged: filterNodes()
    onSelectedIdChanged: {
        nodes.select(selectedId);
        syncHighlight();
    }
    // Discovery itself publishes a tree change. Merge that with the initial read.
    Timer {
        id: refresh
        interval: 0
        property bool tree: false
        onTriggered: {
            if (!dialog.opened)
                return;
            if (tree) {
                tree = false;
                dialog.nodes.refresh(dialog.roleNames);
            }
            if (dialog.selectedId) {
                dialog.nodes.select(dialog.selectedId);
                if (!dialog.nodes.selected.id)
                    dialog.selectedId = "";
            }
        }
    }
    function scheduleTree(): void {
        refresh.tree = true;
        if (!refresh.running)
            refresh.start();
    }
    onOpened: {
        EchoUiPartRegistry.acquireStructure(dialog, true);
        scheduleTree();
    }
    onClosed: {
        refresh.stop();
        probe.active = false;
        probe.selectedId = "";
        selectedId = "";
        EchoUiPartRegistry.releaseStructure(dialog);
    }
    Connections {
        target: EchoUiPartRegistry
        enabled: dialog.opened
        function onPartChanged(part) {
            if (dialog.selectedId && part.identity === dialog.selectedId && !refresh.running)
                refresh.start();
        }
        function onModelDiagnosticsChanged() {
            if (dialog.selectedId && !refresh.running)
                refresh.start();
        }
        function onTreeChanged() {
            if (dialog.selectedId && !refresh.running)
                refresh.start();
        }
        function onStructureChanged() {
            dialog.scheduleTree();
        }
    }
    body: Component {
        RowLayout {
            readonly property string echoUiSurface: "inspector"
            spacing: 18
            ColumnLayout {
                visible: !dialog.compact || !dialog.selectedId
                Layout.fillHeight: true
                Layout.fillWidth: dialog.compact
                Layout.preferredWidth: dialog.compact ? 0 : Math.min(310, dialog.width * 0.34)
                Layout.minimumWidth: 0
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    Layout.rightMargin: dialog.compact ? 24 : 0
                    spacing: 8
                    EchoTextField {
                        id: filter
                        objectName: "uiInspectorSearch"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        colors: Theme.floating
                        clearable: true
                        placeholderText: qsTr("搜索区域、类型或插件")
                        Accessible.name: placeholderText
                        text: dialog.query
                        onTextEdited: dialog.query = text
                    }
                    EchoSoftButton {
                        objectName: "uiInspectorPick"
                        colors: Theme.floating
                        glyph: "focus-centered"
                        text: qsTr("拾取")
                        Accessible.description: qsTr("点击界面区域，Esc 取消")
                        onClicked: dialog.probe.active = true
                    }
                }
                EchoTabBar {
                    objectName: "uiInspectorScope"
                    Layout.fillWidth: true
                    Layout.rightMargin: dialog.compact ? 24 : 0
                    compact: true
                    colors: Theme.floating
                    labels: [qsTr("扩展区域"), qsTr("全部节点")]
                    currentIndex: dialog.showAll ? 1 : 0
                    onPicked: index => dialog.showAll = index === 1
                }
                ListView {
                    id: list
                    objectName: "uiInspectorNodes"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 390
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    reuseItems: true
                    spacing: 2
                    model: dialog.nodes
                    currentIndex: -1
                    Connections {
                        target: dialog
                        function onLocateSelection() {
                            const row = dialog.nodes.indexOf(dialog.selectedId);
                            if (row >= 0)
                                list.positionViewAtIndex(row, ListView.Contain);
                        }
                    }
                    ScrollBar.vertical: EchoPopupScrollBar {
                        surface: dialog
                        surfaceEdge: false
                        view: list
                        resourceActive: list.visible
                    }
                    EchoTextLine {
                        anchors.centerIn: parent
                        visible: !list.count
                        text: !dialog.showAll ? qsTr("未找到区域，试试“全部节点”") : dialog.query ? qsTr("没有匹配的节点") : qsTr("暂无可用节点")
                        color: Theme.floating.secondaryText
                        font: Theme.font(13)
                    }
                    delegate: EchoActionButton {
                        id: row
                        required property string nodeId
                        required property string nodeKey
                        required property string nodeLabel
                        required property string kindLabel
                        required property string nodeOwner
                        required property int depth
                        readonly property bool chosen: dialog.selectedId === nodeId
                        width: Math.max(0, list.width - (dialog.compact ? 24 : 12))
                        height: 52
                        leftPadding: 12 + Math.min(5, depth) * 8
                        rightPadding: 10
                        Accessible.name: (nodeLabel || nodeKey) + " " + kindLabel
                        Accessible.selected: chosen
                        onClicked: dialog.selectedId = nodeId
                        background: Rectangle {
                            radius: Theme.itemRadius
                            color: row.chosen ? Theme.floating.selected : row.hovered || row.visualFocus ? Theme.floating.hover : "transparent"
                        }
                        contentItem: ColumnLayout {
                            spacing: 0
                            EchoTextLine {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: row.nodeLabel || row.nodeKey || row.kindLabel
                                color: row.chosen ? Theme.floating.accentText : Theme.floating.text
                                font: Theme.font(13, Theme.semiboldWeight)
                            }
                            EchoTextLine {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: (row.nodeLabel ? row.nodeKey : row.kindLabel) + (row.nodeOwner === "@host" ? "" : " · " + row.nodeOwner)
                                color: Theme.floating.secondaryText
                                font: Theme.font(12)
                            }
                        }
                    }
                }
            }
            EchoDivider {
                visible: !dialog.compact
                orientation: Qt.Vertical
                Layout.fillHeight: true
                lineColor: Theme.floating.surfaceOutline
            }
            Loader {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                Layout.preferredHeight: 478
                visible: !dialog.compact || !!dialog.selectedId
                active: visible
                sourceComponent: dialog.selectedId ? details : prompt
                Component {
                    id: prompt
                    Item {
                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 8
                            EchoIcon {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                name: "focus-centered"
                                color: Theme.floating.secondaryText
                            }
                            EchoTextLine {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("选择要检查的区域")
                                color: Theme.floating.text
                                font: Theme.font(15, Theme.semiboldWeight)
                            }
                            EchoTextLine {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("从左侧列表选择，或用“拾取”直接点击界面。")
                                color: Theme.floating.secondaryText
                                font: Theme.font(13)
                            }
                        }
                    }
                }
                Component {
                    id: details
                    PluginUiInspectorDetails {
                        surface: dialog
                        nodes: dialog.nodes
                        compact: dialog.compact
                        onBackRequested: dialog.selectedId = ""
                    }
                }
            }
        }
    }
    footerContent: Component {
        RowLayout {
            spacing: 10
            EchoSwitch {
                objectName: "uiInspectorEnabled"
                colors: Theme.floating
                checked: EchoUiPartRegistry.enabled
                onToggled: EchoUiPartRegistry.enabled = checked
                Accessible.name: qsTr("启用界面扩展")
            }
            EchoTextLine {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("启用界面扩展")
                color: Theme.floating.text
                font: Theme.font(13, Theme.mediumWeight)
            }
            EchoSoftButton {
                colors: Theme.floating
                text: qsTr("清除全部排序偏好")
                onClicked: EchoUiPartRegistry.resetPreferences()
            }
        }
    }
}
