pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell
import EchoMusic.Library

ListView {
    id: sidebarView
    required property SidebarLayoutModel layout
    required property RouteController router
    property LibraryController library: layout.libraryController
    required property bool collapsed
    property real collapseProgress: collapsed ? 1 : 0
    property real uiScale: 1
    property bool resourceActive: true
    readonly property real playlistIndent: 8
    signal editRequested(string section)
    signal orderRequested
    signal createRequested
    signal importRequested
    objectName: "sidebarPlaylistScroll"
    model: layout.sidebarModel
    clip: true
    reuseItems: true
    cacheBuffer: 120
    spacing: 0
    boundsBehavior: Flickable.StopAtBounds
    property bool anchorPending: false
    property bool anchorAtTop: false
    property var savedAnchor: null
    property real anchorDelta: 0
    function captureAnchor(): void {
        if (anchorPending || moving)
            return;
        anchorPending = true;
        anchorAtTop = atYBeginning;
        const row = indexAt(width / 2, contentY + 1);
        const item = itemAtIndex(row);
        savedAnchor = layout.sidebarAnchor(row);
        anchorDelta = item ? contentY - item.y : 0;
    }
    function restoreAnchor(): void {
        if (!anchorPending)
            return;
        anchorPending = false;
        forceLayout();
        if (anchorAtTop) {
            positionViewAtBeginning();
            return;
        }
        const row = layout.sidebarAnchorRow(savedAnchor);
        if (row < 0)
            return;
        positionViewAtIndex(row, ListView.Beginning);
        forceLayout();
        const item = itemAtIndex(row);
        if (item)
            contentY = item.y + anchorDelta;
    }
    Connections {
        target: sidebarView.layout.sidebarModel
        function onRowsAboutToBeInserted(): void {
            sidebarView.captureAnchor();
        }
        function onRowsAboutToBeRemoved(): void {
            sidebarView.captureAnchor();
        }
        function onRowsAboutToBeMoved(): void {
            sidebarView.captureAnchor();
        }
        function onModelAboutToBeReset(): void {
            sidebarView.captureAnchor();
        }
        function onRowsInserted(): void {
            Qt.callLater(sidebarView.restoreAnchor);
        }
        function onRowsRemoved(): void {
            Qt.callLater(sidebarView.restoreAnchor);
        }
        function onRowsMoved(): void {
            Qt.callLater(sidebarView.restoreAnchor);
        }
        function onModelReset(): void {
            Qt.callLater(sidebarView.restoreAnchor);
        }
    }
    ScrollBar.vertical: EchoPageScrollBar {
        objectName: "sidebarScrollBar"
        view: sidebarView
        viewActive: sidebarView.resourceActive
    }
    delegate: Item {
        id: slot
        required property var rowData
        property bool pooled: false
        readonly property string kind: rowData.rowType
        readonly property real sectionGap: kind === "heading" && rowData.first !== true ? 8 * (1 - sidebarView.collapseProgress) : 0
        readonly property real rowExtent: kind === "heading" ? Theme.sidebarSectionHeight * (1 - sidebarView.collapseProgress) : kind === "shortcut" ? Theme.sidebarRailHeight : kind === "menu" ? Theme.sidebarNavigationHeight + (Theme.sidebarRailHeight - Theme.sidebarNavigationHeight) * sidebarView.collapseProgress : kind === "playlistToolbar" ? 24 + 6 * sidebarView.collapseProgress : kind === "playlistStatus" ? 80 * (1 - sidebarView.collapseProgress) : 40 + 2 * sidebarView.collapseProgress
        width: sidebarView.width
        height: sectionGap + rowExtent + (["shortcut", "menu", "playlist"].includes(kind) ? 2 : kind === "playlistToolbar" ? 8 : 0)
        ListView.onPooled: pooled = true
        ListView.onReused: pooled = false
        Loader {
            x: slot.kind === "playlistToolbar" ? (Theme.sidebarOuterInset + Theme.sidebarRowPadding + sidebarView.playlistIndent) * (1 - sidebarView.collapseProgress) + 8 * sidebarView.collapseProgress : slot.kind === "playlist" ? Theme.sidebarOuterInset + 3 * sidebarView.collapseProgress + sidebarView.playlistIndent * (1 - sidebarView.collapseProgress) : Theme.sidebarOuterInset + 5 * sidebarView.collapseProgress
            y: slot.sectionGap
            width: slot.width - x - (slot.kind === "playlistToolbar" ? Theme.sidebarActionInset + (8 - Theme.sidebarActionInset) * sidebarView.collapseProgress : slot.kind === "playlist" ? Theme.sidebarOuterInset + 3 * sidebarView.collapseProgress : x)
            height: slot.rowExtent
            sourceComponent: slot.kind === "heading" ? heading : slot.kind === "shortcut" ? shortcut : slot.kind === "menu" ? menu : slot.kind === "playlistToolbar" ? toolbar : slot.kind === "playlistStatus" ? playlistStatus : playlist
        }
        Component {
            id: heading
            SidebarSectionHeader {
                objectName: "sidebarGroup-" + slot.rowData.section
                groupKey: slot.rowData.section
                text: slot.rowData.title
                groupCollapsed: slot.rowData.collapsed === true
                collapsible: slot.rowData.collapsible !== false
                editable: slot.rowData.editable !== false
                collapseProgress: sidebarView.collapseProgress
                onClicked: if (collapsible)
                    sidebarView.layout.toggleCollapsed(groupKey)
                onEditRequested: sidebarView.editRequested(groupKey)
            }
        }
        Component {
            id: shortcut
            SidebarShortcutEntry {
                layout: sidebarView.layout
                router: sidebarView.router
                routeName: slot.rowData.route || ""
                entryKey: slot.rowData.key
                title: slot.rowData.title
                glyph: slot.rowData.glyph || ""
                cover: slot.rowData.cover || ""
                resourceId: slot.rowData.resourceId || ""
                entryIndex: slot.rowData.entryIndex
                collapsed: sidebarView.collapsed
                collapseProgress: sidebarView.collapseProgress
                resourceActive: sidebarView.resourceActive && !slot.pooled
            }
        }
        Component {
            id: menu
            EchoNavigationButton {
                id: menuButton
                objectName: "sidebarMenu-" + slot.rowData.key
                labelObjectName: "sidebarMenuLabel"
                collapseProgress: sidebarView.collapseProgress
                text: slot.rowData.title
                glyph: slot.rowData.glyph || ""
                glyphSize: 18 + sidebarView.collapseProgress
                selected: sidebarView.router.current && sidebarView.router.current.name === slot.rowData.route
                enabled: slot.rowData.plugin === true ? sidebarView.layout.entryEnabled(slot.rowData.key) : sidebarView.router.available(slot.rowData.route)
                onClicked: if (!sidebarView.layout.activate(slot.rowData.key))
                    sidebarView.router.navigate(slot.rowData.route)
                EchoToolTip {
                    parent: menuButton
                    text: slot.rowData.title
                    requestedVisible: menuButton.enabled && menuButton.hovered && sidebarView.collapsed
                }
            }
        }
        Component {
            id: playlist
            SidebarPlaylistRow {
                title: slot.rowData.title
                coverUrl: slot.rowData.coverUrl
                cloudListId: slot.rowData.cloudListId
                globalId: slot.rowData.globalId
                creatorGlobalId: slot.rowData.creatorGlobalId
                kind: slot.rowData.kind
                defaultKind: slot.rowData.defaultKind
                collapsed: sidebarView.collapsed
                collapseProgress: sidebarView.collapseProgress
                busy: sidebarView.library.busy
                resourceActive: sidebarView.resourceActive && !slot.pooled
                selected: sidebarView.router.current && sidebarView.router.current.name === "playlist-detail" && sidebarView.router.current.resourceId === (kind === "owned" ? globalId : creatorGlobalId)
                onOpenRequested: cloudId => sidebarView.library.openPlaylist(cloudId)
                playbackBusy: sidebarView.library.pendingPlayListId === cloudListId
                onPlayRequested: cloudId => sidebarView.library.playPlaylist(cloudId)
            }
        }
        Component {
            id: toolbar
            SidebarPlaylistHeader {
                service: sidebarView.library
                collapsed: sidebarView.collapsed
                collapseProgress: sidebarView.collapseProgress
                uiScale: sidebarView.uiScale
                onOrderRequested: sidebarView.orderRequested()
                onCreateRequested: sidebarView.createRequested()
                onImportRequested: sidebarView.importRequested()
            }
        }
        Component {
            id: playlistStatus
            Label {
                visible: sidebarView.collapseProgress < 1
                opacity: Math.max(0, 1 - sidebarView.collapseProgress * 2)
                text: !sidebarView.library.signedIn ? qsTr("登录同步云端歌单") : sidebarView.library.loading ? qsTr("正在加载歌单…") : sidebarView.library.tab === 0 ? qsTr("暂无自建歌单") : qsTr("暂无收藏内容")
                color: Theme.secondaryText
                font: Theme.decoratedFont(12, Theme.regularWeight, 0, true, false)
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }
}
