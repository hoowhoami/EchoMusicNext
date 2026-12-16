pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell
import EchoMusic.Library

TableView {
    id: sidebarView
    property EchoGlassSurface glassBackdrop: null
    required property SidebarLayoutModel layout
    required property RouteController router
    property LibraryController library: layout.libraryController
    required property bool collapsed
    property real collapseProgress: collapsed ? 1 : 0
    property real uiScale: 1
    property bool resourceActive: true
    readonly property real playlistIndent: 8
    signal editRequested(string section, Item trigger)
    signal orderRequested(int tab)
    signal createRequested
    signal importRequested
    objectName: "sidebarPlaylistScroll"
    model: layout.sidebarModel
    clip: true
    reuseItems: true
    rowSpacing: 0
    columnSpacing: 0
    animate: false
    pointerNavigationEnabled: false
    keyNavigationEnabled: false
    contentWidth: width
    columnWidthProvider: column => width
    rowHeightProvider: row => rowHeightFor(rowKind(row), row === 0)
    property bool ready: false
    Component.onCompleted: ready = true
    property bool resizePending: false
    property bool resizeAtTop: false
    property bool resizeAtBottom: false
    property var focusAnchor: null
    property bool focusRestoreQueued: false
    readonly property var lifetime: ({
            active: true
        })
    Component.onDestruction: lifetime.active = false
    onCollapsedChanged: if (ready) {
        resizePending = true;
        resizeAtTop = atYBeginning;
        resizeAtBottom = !atYBeginning && atYEnd;
        captureFocus();
    }
    onCollapseProgressChanged: relayout()
    onWidthChanged: relayout()
    onLayoutChanged: {
        scheduleFocusRestore();
        if (collapseProgress === (collapsed ? 1 : 0))
            resizePending = false;
    }
    onMovementStarted: cancelAnchor()
    Connections {
        target: sidebarView.EchoWheelScroll
        function onRunningChanged(): void {
            if (sidebarView.EchoWheelScroll.running)
                sidebarView.cancelAnchor();
        }
    }
    Connections {
        target: sidebarView.focusAnchor ? sidebarView.Window.window : null
        function onActiveFocusItemChanged(): void {
            sidebarView.scheduleFocusRestore();
        }
    }
    function cancelAnchor(): void {
        anchorPending = false;
        resizeAtTop = false;
        resizeAtBottom = false;
        focusAnchor = null;
    }
    function relayout(): void {
        if (!ready)
            return;
        if (resizePending && resizeAtTop)
            scrollToStart();
        else if (resizePending && resizeAtBottom)
            scrollToEnd();
        else
            forceLayout();
    }
    function captureFocus(): void {
        const window = sidebarView.Window.window;
        for (let target = window ? window.activeFocusItem : null; target && target !== sidebarView; target = target.parent) {
            const slot = target as NavigationSlot;
            if (slot) {
                focusAnchor = layout.sidebarAnchor(slot.row);
                return;
            }
        }
    }
    function scheduleFocusRestore(): void {
        if (!focusAnchor || focusRestoreQueued)
            return;
        focusRestoreQueued = true;
        const guard = lifetime;
        Qt.callLater(function () {
            if (!guard.active)
                return;
            focusRestoreQueued = false;
            restoreFocus();
        });
    }
    function restoreFocus(): void {
        if (!focusAnchor)
            return;
        const window = sidebarView.Window.window;
        if (!window || !window.visible)
            return;
        const active = window ? window.activeFocusItem : null;
        if (active && active !== window.contentItem && active !== sidebarView) {
            for (let target = active; target; target = target.parent)
                if (target as NavigationSlot)
                    return;
            if (active !== contentItem) {
                focusAnchor = null;
                return;
            }
        }
        const row = layout.sidebarAnchorRow(focusAnchor);
        if (row < 0) {
            focusAnchor = null;
            return;
        }
        const slot = itemAtRow(row) as NavigationSlot;
        const item = slot ? slot.presentation : null;
        if (item) {
            const shortcut = item as SidebarShortcutEntry;
            const target = shortcut ? shortcut.activation : item;
            target.forceActiveFocus(Qt.TabFocusReason);
            if (!resizePending || collapseProgress === (collapsed ? 1 : 0))
                focusAnchor = null;
        }
    }
    readonly property var metrics: layout.sidebarMetrics
    contentHeight: (metrics.headings * Theme.sidebarSectionHeight + Math.max(0, metrics.headings - 1) * 8 + metrics.status * 80) * (1 - collapseProgress) + metrics.navigation * (Theme.sidebarNavigationHeight + (Theme.sidebarRailHeight - Theme.sidebarNavigationHeight) * collapseProgress + 2) + metrics.playlists * (42 + 2 * collapseProgress)
    function rowExtent(kind: string): real {
        return kind === "heading" ? Theme.sidebarSectionHeight * (1 - collapseProgress) : ["shortcut", "menu", "navigation"].includes(kind) ? Theme.sidebarNavigationHeight + (Theme.sidebarRailHeight - Theme.sidebarNavigationHeight) * collapseProgress : kind === "playlistStatus" ? 80 * (1 - collapseProgress) : 40 + 2 * collapseProgress;
    }
    function rowHeightFor(kind: string, first: bool): real {
        return rowExtent(kind) + (kind === "heading" && !first ? 8 * (1 - collapseProgress) : 0) + (["shortcut", "menu", "navigation", "playlist"].includes(kind) ? 2 : 0);
    }
    function rowKind(row: int): string {
        const section = metrics.sections.find(section => row >= section.first && row < section.first + section.count);
        if (!section)
            return "";
        const local = row - section.first;
        return local === 0 ? "heading" : section.navigation > 0 ? "navigation" : local <= section.playlists ? "playlist" : "playlistStatus";
    }
    function rowAtPosition(x: real, y: real): int {
        return cellAtPosition(x, y, true).y;
    }
    function itemAtRow(row: int): Item {
        return itemAtCell(Qt.point(0, row));
    }
    function scrollToStart(): void {
        if (resizePending) {
            resizeAtTop = true;
            resizeAtBottom = false;
        }
        forceLayout();
        for (let row = 0; row < rows; ++row)
            if (rowHeightProvider(row) > 0) {
                positionViewAtRow(row, TableView.AlignTop);
                return;
            }
    }
    function scrollToEnd(): void {
        if (resizePending) {
            resizeAtBottom = true;
            resizeAtTop = false;
        }
        forceLayout();
        for (let row = rows - 1; row >= 0; --row)
            if (rowHeightProvider(row) > 0) {
                positionViewAtRow(row, TableView.AlignBottom);
                return;
            }
    }
    boundsBehavior: Flickable.StopAtBounds
    property bool anchorPending: false
    property bool anchorAtTop: false
    property var savedAnchor: null
    property real anchorDelta: 0
    function captureAnchor(): void {
        if (anchorPending || moving || sidebarBar.pressed || EchoWheelScroll.running)
            return;
        captureFocus();
        anchorPending = true;
        anchorAtTop = atYBeginning;
        const row = rowAtPosition(width / 2, contentY + 1);
        const item = itemAtRow(row);
        savedAnchor = layout.sidebarAnchor(row);
        anchorDelta = item ? contentY - item.y : 0;
    }
    function restoreAnchor(): void {
        if (!anchorPending)
            return;
        anchorPending = false;
        forceLayout();
        if (anchorAtTop) {
            scrollToStart();
            return;
        }
        const row = layout.sidebarAnchorRow(savedAnchor);
        if (row < 0)
            return;
        positionViewAtRow(row, TableView.AlignTop);
        forceLayout();
        const item = itemAtRow(row);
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
        id: sidebarBar
        objectName: "sidebarScrollBar"
        view: sidebarView
        viewActive: sidebarView.resourceActive
        onPressedChanged: if (pressed)
            sidebarView.cancelAnchor()
    }
    delegate: NavigationSlot {}
    component NavigationSlot: Item {
        id: slot
        objectName: "sidebarNavigationSlot"
        required property int row
        readonly property Item presentation: rowLoader.item as Item
        required property var rowData
        property bool pooled: false
        readonly property string kind: rowData.rowType
        readonly property real sectionGap: kind === "heading" && rowData.first !== true ? 8 * (1 - sidebarView.collapseProgress) : 0
        readonly property real rowExtent: sidebarView.rowExtent(kind)
        implicitWidth: sidebarView.width
        implicitHeight: sidebarView.rowHeightFor(kind, slot.rowData.first === true)
        TableView.onPooled: pooled = true
        TableView.onReused: pooled = false
        Loader {
            id: rowLoader
            onLoaded: sidebarView.scheduleFocusRestore()
            x: slot.kind === "playlist" ? Theme.sidebarOuterInset + 3 * sidebarView.collapseProgress + sidebarView.playlistIndent * (1 - sidebarView.collapseProgress) : Theme.sidebarOuterInset + 5 * sidebarView.collapseProgress
            y: slot.sectionGap
            width: slot.width - x - (slot.kind === "playlist" ? Theme.sidebarOuterInset + 3 * sidebarView.collapseProgress : x)
            height: slot.rowExtent
            sourceComponent: slot.kind === "heading" ? heading : slot.kind === "shortcut" ? shortcut : slot.kind === "menu" ? menu : slot.kind === "playlistStatus" ? playlistStatus : playlist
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
                actions: slot.rowData.playlistTab >= 0 ? playlistActions : null
                onEditRequested: trigger => sidebarView.editRequested(groupKey, trigger)
            }
        }
        Component {
            id: shortcut
            SidebarShortcutEntry {
                glassBackdrop: sidebarView.glassBackdrop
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
                glassBackdrop: sidebarView.glassBackdrop
                resourceActive: sidebarView.resourceActive && !slot.pooled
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
                glassBackdrop: sidebarView.glassBackdrop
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
            id: playlistActions
            SidebarPlaylistHeader {
                service: sidebarView.library
                playlistTab: slot.rowData.playlistTab ?? 0
                uiScale: sidebarView.uiScale
                onOrderRequested: sidebarView.orderRequested(playlistTab)
                onCreateRequested: sidebarView.createRequested()
                onImportRequested: sidebarView.importRequested()
            }
        }
        Component {
            id: playlistStatus
            Label {
                visible: sidebarView.collapseProgress < 1
                opacity: Math.max(0, 1 - sidebarView.collapseProgress * 2)
                text: !sidebarView.library.signedIn ? qsTr("登录同步云端歌单") : sidebarView.library.loading ? qsTr("正在加载歌单…") : slot.rowData.playlistTab === 0 ? qsTr("暂无自建歌单") : qsTr("暂无收藏内容")
                color: Theme.secondaryText
                font: Theme.decoratedFont(12, Theme.regularWeight, 0, true, false)
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }
}
