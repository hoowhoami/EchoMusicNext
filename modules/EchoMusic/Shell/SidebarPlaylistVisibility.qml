pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

ColumnLayout {
    id: visibility
    required property SidebarLayoutModel layout
    required property var groupData
    property bool resourceActive: true
    spacing: 8
    SidebarLayoutEntry {
        objectName: "sidebarPlaylistGroupVisibility"
        Layout.fillWidth: true
        Layout.preferredHeight: 40
        entryData: ({
                key: "playlists",
                title: qsTr("歌单分组"),
                glyph: "playlist-add",
                hidden: visibility.groupData.hidden === true,
                groupEntry: true
            })
        reorderable: false
        resourceActive: visibility.resourceActive
        onVisibilityRequested: visibility.layout.toggleGroup("playlists")
    }
    Label {
        text: qsTr("默认歌单")
        color: Theme.floatingSecondaryText
        font: Theme.font(12, Theme.semiboldWeight)
    }
    Repeater {
        model: visibility.layout.defaultPlaylistModel
        delegate: SidebarLayoutEntry {
            required property var rowData
            objectName: "sidebarDefaultPlaylist-" + rowData.key
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            entryData: Object.assign({}, rowData, {
                visibilityOnly: true
            })
            reorderable: false
            resourceActive: visibility.resourceActive
            onVisibilityRequested: visibility.layout.toggleHidden(rowData.key)
        }
    }
    Label {
        visible: !visibility.groupData.items || visibility.groupData.items.length === 0
        Layout.fillWidth: true
        text: qsTr("登录后可调整默认歌单的显示。")
        wrapMode: Text.Wrap
        color: Theme.floatingSecondaryText
        font: Theme.font(12, Theme.regularWeight)
    }
}
