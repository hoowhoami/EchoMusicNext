pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Shell

ColumnLayout {
    id: visibility
    required property SidebarLayoutModel layout
    property bool resourceActive: true
    spacing: 3
    Repeater {
        model: visibility.layout.defaultPlaylistModel
        delegate: SidebarLayoutEntry {
            required property var rowData
            objectName: "sidebarDefaultPlaylist-" + rowData.key
            Layout.fillWidth: true
            Layout.minimumHeight: 40
            Layout.preferredHeight: 40
            Layout.maximumHeight: 40
            entryData: Object.assign({}, rowData, {
                visibilityOnly: true
            })
            reorderable: false
            resourceActive: visibility.resourceActive
            onVisibilityRequested: visibility.layout.toggleHidden(rowData.key)
        }
    }
    Label {
        visible: !visibility.layout.groups.some(group => group.key === "playlists-owned" && group.items.length > 0)
        Layout.fillWidth: true
        text: qsTr("登录后可调整默认歌单的显示。")
        wrapMode: Text.Wrap
        color: Theme.floatingSecondaryText
        font: Theme.font(12, Theme.regularWeight)
    }
}
