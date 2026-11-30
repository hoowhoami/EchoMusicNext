pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

EchoAnchoredPopup {
    id: popup
    objectName: "sidebarLayoutPopup"
    required property SidebarLayoutModel layout
    property RouteController router: null
    // Empty means whole-group layout; a key opens only that group's contents.
    property string initialSection: ""
    readonly property var groupData: layout.groups.find(group => group.key === initialSection) || null
    readonly property var playlistGroup: layout.groups.find(group => group.key === "playlists") || ({})
    readonly property int defaultsCount: (playlistGroup.items || []).length
    readonly property bool playlistVisibility: initialSection === "playlists"
    readonly property bool common: initialSection === "shortcuts"
    property bool reorderActive: false
    onAboutToShow: reorderActive = true
    onAboutToHide: reorderActive = false
    onOpened: if (initialSection.length && !groupData)
        close()
    onGroupDataChanged: if (visible && initialSection.length && !groupData)
        close()
    background: EchoPopupSurface {
        border.width: 1
        border.color: Theme.withAlpha(Theme.floatingText, 0.12)
    }
    preferredWidth: initialSection.length && !playlistVisibility ? 620 : 360
    maximumHeight: 620
    padding: 16
    alignEnd: false
    side: EchoAnchoredPopup.Beside
    implicitHeight: body.implicitHeight + topPadding + bottomPadding
    contentItem: ColumnLayout {
        id: body
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: popup.playlistVisibility ? qsTr("歌单显隐") : popup.initialSection.length ? qsTr("编辑%1").arg(popup.groupData ? popup.groupData.title : "") : qsTr("侧栏布局")
                color: Theme.floatingText
                font: Theme.font(15, Theme.boldWeight)
            }
            EchoSoftButton {
                text: qsTr("恢复默认")
                implicitHeight: 28
                colors: Theme.floating
                onClicked: popup.initialSection.length ? popup.playlistVisibility ? popup.restorePlaylistVisibility() : popup.layout.restoreGroup(popup.initialSection) : popup.layout.restoreGroups()
            }
        }
        Label {
            Layout.fillWidth: true
            text: popup.playlistVisibility ? qsTr("控制分组与默认歌单的显示。") : popup.common ? qsTr("点击候选直接打开，点 + 添加；已添加项可拖动排序，首项作为首页。") : popup.initialSection.length ? qsTr("拖动已添加项调整顺序，点击加减号增减入口。") : qsTr("拖动分组调整位置，眼睛控制整个分组的显示。")
            color: Theme.floatingSecondaryText
            font: Theme.font(12, Theme.regularWeight)
            wrapMode: Text.Wrap
        }
        Loader {
            Layout.fillWidth: true
            Layout.preferredHeight: popup.playlistVisibility ? 108 + popup.defaultsCount * 44 : popup.initialSection.length ? Math.max(0, popup.contentHeightLimit - 88) : Math.min(240, (popup.layout.groups.length - 1) * 47) + 64
            sourceComponent: !popup.initialSection.length ? globalLayout : popup.playlistVisibility ? playlistControls : group
        }
    }
    function restorePlaylistVisibility(): void {
        if (playlistGroup.hidden)
            layout.toggleGroup("playlists");
        layout.restoreGroup("playlists");
    }
    Component {
        id: globalLayout
        ColumnLayout {
            spacing: 12
            SidebarEditableEntries {
                id: groupsEditor
                objectName: "sidebarEditorGroups"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.maximumHeight: implicitHeight
                layout: popup.layout
                model: popup.layout.groupLayoutModel
                groupOrder: true
                maximumViewportHeight: 240
                surface: popup
                resourceActive: popup.visible && popup.reorderActive
            }
            EchoDivider {
                Layout.fillWidth: true
            }
            SidebarLayoutEntry {
                objectName: "sidebarLayoutPlaylistVisibility"
                Layout.fillWidth: true
                Layout.rightMargin: groupsEditor.rowRightInset
                Layout.preferredHeight: 40
                entryData: ({
                        key: "playlists",
                        title: qsTr("歌单"),
                        glyph: "playlist-add",
                        hidden: popup.playlistGroup.hidden === true,
                        groupEntry: true
                    })
                reorderable: false
                resourceActive: popup.visible && popup.reorderActive
                onVisibilityRequested: popup.layout.toggleGroup("playlists")
            }
        }
    }
    Component {
        id: playlistControls
        SidebarPlaylistVisibility {
            layout: popup.layout
            groupData: popup.playlistGroup
            resourceActive: popup.visible && popup.reorderActive
        }
    }
    Component {
        id: group
        SidebarGroupPanel {
            layout: popup.layout
            groupData: popup.groupData || ({})
            router: popup.router
            surface: popup
            resourceActive: popup.visible && popup.reorderActive
        }
    }
}
