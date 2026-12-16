pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.Theme

Item {
    id: entry
    property EchoGlassSurface glassBackdrop: null
    required property SidebarLayoutModel layout
    required property RouteController router
    required property string routeName
    required property string entryKey
    required property string title
    required property string glyph
    property string cover: ""
    property string resourceId: ""
    required property int entryIndex
    property bool collapsed: false
    property real collapseProgress: collapsed ? 1 : 0
    property bool resourceActive: true
    readonly property alias activation: activate
    objectName: "sidebarShortcut-" + entryKey
    EchoNavigationButton {
        id: activate
        glassBackdrop: entry.glassBackdrop
        resourceActive: entry.resourceActive
        anchors.fill: parent
        selected: entry.router.current && entry.router.current.name === entry.routeName && entry.router.current.resourceId === entry.resourceId
        collapseProgress: entry.collapseProgress
        text: entry.title
        labelObjectName: "sidebarShortcutLabel"
        glyph: entry.glyph
        glyphSize: 18 + entry.collapseProgress
        glyphObjectName: "sidebarShortcutIcon"
        leadingContent: entry.resourceId.length ? resourceCover : null
        enabled: entry.layout.isPlugin(entry.entryKey) ? entry.layout.entryEnabled(entry.entryKey) : entry.router.available(entry.routeName)
        Accessible.name: entry.title + (entry.entryIndex === 0 ? qsTr("（首页）") : "")
        onClicked: entry.layout.openShortcut(entry.router, entry.entryKey)
    }
    Component {
        id: resourceCover
        Item {
            EchoCover {
                objectName: "sidebarShortcutResourceCover"
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                width: activate.glyphSize
                height: width
                source: entry.cover
                coverAlt: entry.title
                circular: entry.routeName === "artist-detail"
                cornerRadius: circular ? width / 2 : Theme.mediaRadius * width / Theme.sidebarLeadingWidth
                placeholderGlyph: circular ? "user" : "playlist-add"
                resourceActive: entry.resourceActive
            }
        }
    }

    EchoToolTip {
        parent: activate
        text: activate.Accessible.name
        requestedVisible: entry.collapsed && activate.hovered && activate.enabled
    }
}
