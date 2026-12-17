pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Shared page chrome. The real page owns commands; construction uses pure
// presentation values and disables input without creating management services.
Item {
    id: header
    objectName: "pluginManagementHeader"
    property string directory: ""
    property bool marketplace: false
    property list<string> counts: ["-", "-"]
    property bool interactive: true
    property bool busy: false
    property bool runtimeLoading: false
    property bool catalogLoading: false
    // Undefined represents a preference not yet available to construction UI.
    property var safeMode: undefined
    readonly property bool safeModeEnabled: interactive && safeMode !== undefined && !runtimeLoading && !busy
    property bool resourceActive: visible
    readonly property bool compactLayout: width <= 720
    signal inspectRequested
    signal installRequested
    signal dataRequested
    signal grantsRequested
    signal directoryRequested
    signal refreshRequested
    signal viewPicked(int index)
    signal safeModeEdited(bool checked)
    implicitHeight: content.implicitHeight + 16
    ColumnLayout {
        id: content
        x: Theme.pageHorizontalInset
        y: 16
        width: Math.max(0, header.width - Theme.pageHorizontalInset * 2)
        spacing: 16
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                radius: Theme.controlRadius
                color: Theme.accent
                EchoIcon {
                    objectName: "pluginHeaderIcon"
                    anchors.centerIn: parent
                    name: "puzzle"
                    width: 20
                    height: 20
                    color: Theme.accentForeground
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false
                Layout.minimumWidth: 0
                spacing: 2
                Label {
                    objectName: "pluginManagementTitle"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 27
                    text: qsTr("插件管理")
                    font: Theme.font(18, Theme.boldWeight)
                    color: Theme.text
                    elide: Text.ElideRight
                }
                Label {
                    objectName: "pluginDirectory"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 18
                    text: header.directory
                    font: Theme.font(12, Theme.regularWeight)
                    color: Theme.secondaryText
                    elide: Text.ElideRight
                }
            }
            RowLayout {
                objectName: "pluginHeaderActions"
                Layout.fillWidth: false
                Layout.fillHeight: false
                spacing: 8
                PluginActionButton {
                    objectName: "pluginUiInspectorAction"
                    iconOnly: true
                    text: qsTr("界面扩展检查器")
                    tooltipText: text
                    glyph: "search"
                    enabled: header.interactive
                    onClicked: header.inspectRequested()
                }
                PluginActionButton {
                    objectName: "pluginInstallPackage"
                    iconOnly: true
                    text: qsTr("安装插件")
                    tooltipText: text
                    glyph: "plus"
                    enabled: header.interactive && !header.busy && !header.runtimeLoading
                    onClicked: header.installRequested()
                }
                PluginActionButton {
                    objectName: "pluginDataManagement"
                    iconOnly: true
                    glyph: "database"
                    text: qsTr("保留数据")
                    tooltipText: text
                    enabled: header.interactive
                    onClicked: header.dataRequested()
                }
                PluginActionButton {
                    objectName: "pluginGrantsAction"
                    iconOnly: true
                    glyph: "lock-open"
                    text: qsTr("插件授权")
                    tooltipText: text
                    enabled: header.interactive
                    onClicked: header.grantsRequested()
                }
                PluginActionButton {
                    objectName: "pluginOpenDirectory"
                    iconOnly: true
                    glyph: "folder-open"
                    text: qsTr("打开插件目录")
                    enabled: header.interactive
                    onClicked: header.directoryRequested()
                }
                PluginActionButton {
                    objectName: "pluginRefresh"
                    iconOnly: true
                    glyph: "refresh"
                    loading: header.catalogLoading || header.runtimeLoading
                    text: qsTr("刷新插件列表")
                    enabled: header.interactive && !header.busy && !header.catalogLoading && !header.runtimeLoading
                    onClicked: header.refreshRequested()
                }
            }
        }
        Item {
            Layout.fillWidth: true
            implicitHeight: header.compactLayout ? 44 + 16 + safeSurface.height : 44
            EchoTabBar {
                objectName: "pluginViewTabs"
                contentSpacing: 7
                labelLetterSpacing: 0
                width: header.compactLayout ? parent.width : Math.min(280, parent.width)
                glyphs: ["puzzle", "cloud"]
                counts: header.counts
                labels: [qsTr("已安装"), qsTr("在线插件")]
                accessibleName: qsTr("插件视图")
                currentIndex: header.marketplace ? 1 : 0
                enabled: header.interactive
                onPicked: index => header.viewPicked(index)
            }
            Rectangle {
                id: safeSurface
                objectName: "pluginSafeModeSurface"
                x: parent.width - width
                y: header.compactLayout ? 60 : (44 - height) / 2
                width: safe.implicitWidth + 24
                height: safe.implicitHeight + 12
                radius: Theme.controlRadius
                color: Theme.mutedSurface
                border.color: Theme.colors.controlBorder
                HoverHandler {
                    id: safeHover
                    enabled: header.resourceActive && header.safeModeEnabled
                }
                EchoToolTip {
                    id: safeHint
                    objectName: "pluginSafeModeToolTip"
                    parent: safeSurface
                    requestedVisible: safeHover.hovered
                    text: qsTr("开启后暂停所有插件，关闭后按原设置恢复。")
                }
                RowLayout {
                    id: safe
                    anchors.centerIn: parent
                    spacing: 8
                    EchoIcon {
                        name: "shield"
                        Layout.preferredWidth: 14
                        Layout.preferredHeight: 14
                        color: Theme.accentText
                    }
                    Label {
                        text: qsTr("安全模式")
                        color: Theme.text
                        font: Theme.font(12, Theme.mediumWeight)
                    }
                    Loader {
                        Layout.preferredWidth: 44
                        Layout.preferredHeight: 24
                        sourceComponent: header.safeMode === undefined ? pendingSafeMode : knownSafeMode
                    }
                }
            }
        }
        EchoDivider {
            objectName: "pluginHeaderDivider"
            Layout.fillWidth: true
            lineColor: Theme.subtleBorder
        }
    }
    Component {
        id: knownSafeMode
        EchoSwitch {
            objectName: "pluginSafeMode"
            checked: header.safeMode === true
            enabled: header.safeModeEnabled
            Accessible.name: qsTr("安全模式")
            Accessible.description: safeHint.text
            onToggled: header.safeModeEdited(checked)
        }
    }
    Component {
        id: pendingSafeMode
        EchoSkeleton {
            objectName: "pluginSafeModePlaceholder"
            radius: height / 2
            animate: header.resourceActive
        }
    }
}
