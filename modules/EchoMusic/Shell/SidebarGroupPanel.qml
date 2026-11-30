pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

GridLayout {
    id: panel
    objectName: "sidebarGroupPanel"
    required property SidebarLayoutModel layout
    required property var groupData
    required property Popup surface
    property RouteController router: null
    property bool resourceActive: true
    columns: width >= 560 ? 2 : 1
    columnSpacing: 16
    rowSpacing: 16
    ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: panel.groupData.key === "shortcuts" ? 240 : 220
        Layout.maximumHeight: panel.columns === 1 ? Math.min(200, panel.height * .7, selected.count > 0 ? selected.implicitHeight + selectedHeading.implicitHeight + 8 : 64) : Infinity
        spacing: 8
        Label {
            id: selectedHeading
            text: qsTr("已添加")
            font: Theme.font(13, Theme.semiboldWeight)
            color: Theme.floatingText
        }
        SidebarEditableEntries {
            id: selected
            objectName: "sidebarEditorItems-" + panel.groupData.key
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            visible: count > 0
            layout: panel.layout
            sectionKey: panel.groupData.key || ""
            model: {
                const group = panel.groupData;
                return panel.layout.groupItems(group.key || "", false);
            }
            surface: panel.surface
            reorderable: panel.groupData.lockedOrder !== true
            resourceActive: panel.resourceActive
        }
        Label {
            visible: selected.count === 0
            Layout.fillWidth: true
            text: qsTr("当前没有显示的入口。")
            color: Theme.floatingSecondaryText
            font: Theme.font(12, Theme.regularWeight)
            wrapMode: Text.Wrap
        }
        Item {
            visible: selected.count === 0
            Layout.fillHeight: true
            Layout.minimumHeight: 0
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: panel.groupData.key === "shortcuts" ? 320 : 340
        sourceComponent: panel.groupData.key === "shortcuts" && panel.router ? commonCandidates : menuCandidates
    }
    Component {
        id: commonCandidates
        SidebarShortcutPicker {
            layout: panel.layout
            router: panel.router
            surface: panel.surface
            resourceActive: panel.resourceActive
        }
    }
    Component {
        id: menuCandidates
        ColumnLayout {
            spacing: 8
            Label {
                text: qsTr("可添加")
                font: Theme.font(13, Theme.semiboldWeight)
                color: Theme.floatingText
            }
            SidebarEditableEntries {
                id: available
                objectName: "sidebarAvailableItems-" + panel.groupData.key
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                visible: count > 0
                layout: panel.layout
                sectionKey: panel.groupData.key || ""
                model: {
                    const group = panel.groupData;
                    return panel.layout.groupItems(group.key || "", true);
                }
                surface: panel.surface
                reorderable: false
                resourceActive: panel.resourceActive
            }
            Label {
                visible: available.count === 0
                Layout.fillWidth: true
                text: qsTr("暂无可添加的入口。")
                color: Theme.floatingSecondaryText
                font: Theme.font(12, Theme.regularWeight)
                wrapMode: Text.Wrap
            }
            Item {
                visible: available.count === 0
                Layout.fillHeight: true
                Layout.minimumHeight: 0
            }
        }
    }
}
