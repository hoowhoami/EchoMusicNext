pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

EchoAnchoredPopup {
    id: panel
    objectName: "sidebarLayoutPopup"
    required property SidebarLayoutModel layout
    property RouteController router: null
    property Item sidebarItem: null
    readonly property real sidebarRight: sidebarGeometry.rect.x + sidebarGeometry.rect.width
    readonly property real editorWidth: globalEditor ? 620 : 640
    property string initialSection: ""
    readonly property bool globalEditor: initialSection.length === 0
    property string editorSection: globalEditor ? "layout" : initialSection
    readonly property var groupData: layout.groups.find(group => group.key === editorSection) || null
    readonly property bool common: editorSection === "shortcuts"
    readonly property real entryHeightLimit: Math.max(0, contentHeightLimit - 88)
    readonly property real entryPanelHeight: common ? entryHeightLimit : Math.min(entryHeightLimit, Math.max(240, (groupData ? groupData.items.length : 0) * 43 + 120))
    readonly property var editors: [
        {
            key: "layout",
            title: qsTr("分组布局")
        },
        {
            key: "library",
            title: qsTr("我的音乐")
        },
        {
            key: "defaults",
            title: qsTr("默认歌单")
        }
    ].concat(layout.groups.filter(group => group.key !== "shortcuts" && group.key !== "library" && group.playlistTab === undefined).map(group => ({
                key: group.key,
                title: group.title
            })))
    property bool reorderActive: false
    onAboutToShow: reorderActive = true
    onAboutToHide: reorderActive = false
    Connections {
        target: panel.layout
        function onChanged(): void {
            if (!panel.visible || ["layout", "defaults"].includes(panel.editorSection) || panel.layout.groups.some(group => group.key === panel.editorSection))
                return;
            if (panel.globalEditor)
                panel.editorSection = "layout";
            else
                panel.close();
        }
    }
    background: EchoPopupSurface {
        border.width: 1
        border.color: Theme.withAlpha(Theme.floatingText, 0.12)
    }
    readonly property real besideWidth: (placementRect.x + placementRect.width - edge - sidebarRight) / uiScale - 12
    preferredWidth: sidebarGeometry.available && besideWidth >= 320 ? Math.min(editorWidth, besideWidth) : editorWidth
    sideOffset: sidebarGeometry.available ? (sidebarRight - anchorRect.x - anchorRect.width) / uiScale + 12 : 8
    maximumHeight: globalEditor ? 360 : 620
    padding: 16
    alignEnd: globalEditor
    side: EchoAnchoredPopup.Beside
    implicitHeight: globalEditor ? maximumHeight : body.implicitHeight + topPadding + bottomPadding
    EchoPopupAnchor {
        id: sidebarGeometry
        item: panel.sidebarItem
        coordinateItem: panel.placementItem
    }
    contentItem: ColumnLayout {
        id: body
        spacing: panel.globalEditor ? 10 : 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideRight
                text: panel.globalEditor ? qsTr("侧栏布局") : qsTr("编辑%1").arg(panel.groupData ? panel.groupData.title : "")
                color: Theme.floatingText
                font: Theme.font(15, Theme.boldWeight)
            }
            EchoSoftButton {
                text: qsTr("恢复默认")
                implicitHeight: 28
                colors: Theme.floating
                onClicked: panel.editorSection === "layout" ? panel.layout.restoreGroups() : panel.layout.restoreGroup(panel.editorSection === "defaults" ? "playlists-owned" : panel.editorSection)
            }
        }
        EchoTabBar {
            objectName: "sidebarEditorTabs"
            Layout.fillWidth: true
            visible: panel.globalEditor && panel.editors.length <= 4
            compact: true
            colors: Theme.floating
            labels: panel.editors.map(editor => editor.title)
            currentIndex: Math.max(0, panel.editors.findIndex(editor => editor.key === panel.editorSection))
            onPicked: index => panel.editorSection = panel.editors[index].key
        }
        EchoSelect {
            objectName: "sidebarEditorSectionPicker"
            Layout.fillWidth: true
            visible: panel.globalEditor && panel.editors.length > 4
            colors: Theme.floating
            options: panel.editors.map(editor => ({
                        value: editor.key,
                        label: editor.title
                    }))
            value: panel.editorSection
            onValueEdited: value => panel.editorSection = value
        }
        Label {
            Layout.fillWidth: true
            text: panel.editorSection === "layout" ? qsTr("拖动分组调整位置，眼睛控制分组显示。") : panel.editorSection === "defaults" ? qsTr("控制默认歌单的显示，不改变云端歌单。") : panel.common ? qsTr("点击候选直接打开，点 + 添加；已添加项可拖动排序，首项作为首页。") : qsTr("拖动已添加项调整顺序，点击加减号增减入口。")
            color: Theme.floatingSecondaryText
            font: Theme.font(12, Theme.regularWeight)
            wrapMode: Text.Wrap
        }
        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: panel.globalEditor ? 0 : panel.entryPanelHeight
            sourceComponent: panel.editorSection === "layout" ? globalLayout : panel.editorSection === "defaults" ? defaults : groupPanel
        }
    }
    Component {
        id: globalLayout
        SidebarEditableEntries {
            objectName: "sidebarEditorGroups"
            layout: panel.layout
            model: panel.layout.groupLayoutModel
            groupOrder: true
            maximumViewportHeight: 240
            surface: panel
            resourceActive: panel.visible && panel.reorderActive
        }
    }
    Component {
        id: defaults
        Flickable {
            id: defaultsView
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: defaultsContent.implicitHeight
            SidebarPlaylistVisibility {
                id: defaultsContent
                width: defaultsView.width
                layout: panel.layout
                resourceActive: panel.visible && panel.reorderActive
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                id: defaultsBar
                surface: panel
                view: defaultsView
                resourceActive: panel.visible && panel.reorderActive
            }
        }
    }
    Component {
        id: groupPanel
        SidebarGroupPanel {
            layout: panel.layout
            groupData: panel.groupData || ({})
            router: panel.router
            surface: panel
            resourceActive: panel.visible && panel.reorderActive
        }
    }
}
