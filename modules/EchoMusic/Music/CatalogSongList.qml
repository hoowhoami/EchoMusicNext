pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Shared virtual song body for detail/discovery catalogs. It owns only the
// result and loading ListViews; page headers, toolbars and scroll containers
// stay with the page so a second tab can reuse the same viewport.
Item {
    id: root
    objectName: "catalogSongList"
    required property SongCatalogModel collection
    required property SongCatalogActions actions
    required property EchoPageScrollContainer pageContainer
    Binding {
        target: root.pageContainer
        property: "dataRecovering"
        // Several tabs can borrow one viewport; only its current visible body
        // may hold data recovery. Hidden sources must not block another tab.
        when: root.resourceActive && root.visible && root.pageContainer !== null && root.pageContainer.scrollView === root.listView
        value: root.collection.cacheRecovering || (root.collection.querying && root.recoveryPending)
    }
    property bool recoveryPending: false
    // Prioritize the first visible body in the native incubator before starting
    // the rest. This preserves prompt content without synchronous GUI creation.
    property bool firstContentReady: false
    readonly property int firstVisibleRow: Math.max(0, Math.floor((songs.contentY - songs.originY + root.pageContainer.occlusionHeight) / songs.geometry.rowHeight))
    Connections {
        target: root.collection
        function onCacheRecoveryChanged(): void {
            if (root.collection.cacheRecovering)
                root.recoveryPending = true;
        }
        function onChanged(): void {
            if (root.collection.count === 0)
                root.firstContentReady = false;
            if (!root.collection.cacheRecovering && !root.collection.querying)
                root.recoveryPending = false;
        }
    }
    property bool listenCountColumn: false
    property real contentInset: Theme.pageHorizontalInset
    property real topMargin: 0
    property real bottomMargin: 48
    property bool loading: false
    // Refresh keeps usable accepted rows interactive. Initial/recovery reads
    // have no usable source and own the bounded skeleton view instead.
    readonly property bool initialLoading: loading && (collection.totalCount === 0 || collection.cacheRecovering)
    onLoadingChanged: schedulePreload()
    onInitialLoadingChanged: {
        if (!initialLoading && resourceActive && collection.count > 0)
            initialInsert.restart();
        schedulePreload();
    }
    // The catalog owns this one-shot. Destroying a route cancels it before a
    // deferred QML function can outlive its evaluation context.
    Timer {
        id: initialInsert
        interval: 0
        onTriggered: if (root.resourceActive && root.visible && !root.initialLoading && root.collection.count > 0)
            listMotion.promote()
    }
    // A route can be destroyed in the same turn as the first row's Loader.
    // Keep the deferred release with the list, including during a date switch.
    Timer {
        id: releaseRows
        property SongRow firstRow: null
        interval: 0
        onTriggered: {
            const row = firstRow;
            firstRow = null;
            if (row?.contentReady && row.presentationReady && row.resourceActive && root.collection.count > 0)
                root.firstContentReady = true;
        }
    }
    property string errorMessage: ""
    property bool resourceActive: true
    // Only the visible owner of this exact source may claim a locate request.
    Timer {
        interval: 150
        repeat: true
        triggeredOnStart: true
        running: root.resourceActive && root.visible && !!root.actions.resume && !!root.actions.resume.target && root.actions.sourceKey === root.actions.resume.target
        onTriggered: {
            const resume = root.actions.resume;
            if (!resume || !resume.target || resume.target !== root.actions.sourceKey || root.loading || root.loadingMore || root.collection.querying)
                return;
            if (root.collection.query.length) {
                root.collection.query = "";
                return;
            }
            const track = resume.targetTrack;
            const row = root.collection.indexOf(track);
            if (row < 0) {
                if (root.hasMore && !root.errorMessage.length)
                    root.loadMoreRequested();
                return;
            }
            EchoListPositioning.positionIfNeeded(root.listView, row, ListView.Center, root.pageContainer);
            if (resume.located(root.actions.sourceKey))
                root.actions.play(track);
        }
    }
    /// The row with an open context menu retains its context-target fill.
    property string menuSongId: ""
    /// Optional page-specific empty placeholder; null keeps the shared footer.
    property Component emptyComponent: null
    readonly property bool filteredEmpty: collection.totalCount > 0 && collection.query.trim().length > 0
    /// Optional pagination: the page keeps its own re-entrancy guard by only
    /// reporting hasMore while a request is not in flight. Defaults off so
    /// every existing catalog page is unchanged.
    property bool hasMore: false
    property bool loadingMore: false
    signal loadMoreRequested
    property int preloadRowCount: -1
    onHasMoreChanged: schedulePreload()
    onLoadingMoreChanged: schedulePreload()
    onResourceActiveChanged: {
        updatePresentationWindow();
        if (!resourceActive)
            initialInsert.stop();
        schedulePreload();
    }
    onErrorMessageChanged: schedulePreload()
    readonly property string activeTrackId: actions.currentTrackId
    readonly property alias listView: songs
    readonly property SongListGeometry geometry: songs.geometry
    function animateInsertion(): void {
        listMotion.promote();
    }
    signal retryRequested
    signal moreRequested(string id, real sceneX, real sceneY)
    function captureScrollAnchor(): var {
        if (!root.resourceActive || root.pageContainer.scrollView !== songs || root.pageContainer.scrollTop <= 0)
            return ({});
        const index = songs.indexAt(1, Math.max(0, songs.contentY + root.pageContainer.occlusionHeight + 1));
        const item = songs.itemAtIndex(index) as SongRow;
        return item ? {
            id: item.resourceId,
            delta: songs.contentY - item.y
        } : ({});
    }
    function restoreScrollAnchor(anchor): bool {
        if (!anchor.id || root.pageContainer.scrollView !== songs)
            return false;
        const index = root.collection.indexOf(anchor.id);
        if (index < 0)
            return false;
        songs.positionViewAtIndex(index, ListView.Beginning);
        songs.forceLayout();
        const item = songs.itemAtIndex(index);
        if (!item)
            return false;
        songs.contentY = item.y + anchor.delta;
        return true;
    }
    Connections {
        target: root.pageContainer
        enabled: root.resourceActive && songs.visible && root.pageContainer.scrollView === songs
        function onOcclusionHeightChanged(): void {
            root.schedulePreload();
        }
        function onCaptureAnchorRequested(): void {
            root.pageContainer.capturedAnchor = root.captureScrollAnchor();
        }
        function onRestoreAnchorRequested(anchor): void {
            root.pageContainer.anchorRestored = root.restoreScrollAnchor(anchor);
        }
    }
    property SongCatalogModel presentationCollection: null
    function updatePresentationWindow(): void {
        if (presentationCollection && presentationCollection !== collection)
            presentationCollection.clearPresentationWindow(root);
        presentationCollection = collection;
        if (!collection || !songs || !pageContainer)
            return;
        if (!resourceActive || !visible || !songs.visible || songs.width <= 0 || songs.height <= 0 || collection.count <= 0) {
            collection.setPresentationWindow(root, -1, -1);
            return;
        }
        const rowHeight = songs.geometry.rowHeight;
        const first = root.firstVisibleRow;
        const last = Math.max(first, Math.floor((songs.contentY - songs.originY + songs.height - 1) / rowHeight));
        const prefetch = Math.ceil(songs.cacheBuffer / rowHeight);
        collection.setPresentationWindow(root, Math.max(0, first - prefetch), Math.min(collection.count - 1, last + prefetch));
    }
    onCollectionChanged: updatePresentationWindow()
    onVisibleChanged: updatePresentationWindow()
    onWidthChanged: schedulePreload()
    Component.onCompleted: updatePresentationWindow()
    Component.onDestruction: if (presentationCollection)
        presentationCollection.clearPresentationWindow(root)
    function schedulePreload(): void {
        if (root.resourceActive && root.visible && !preloadTimer.running)
            preloadTimer.start();
    }
    Timer {
        id: preloadTimer
        interval: 0
        repeat: false
        onTriggered: {
            root.updatePresentationWindow();
            root.checkLoadMore();
        }
    }
    function checkLoadMore(): void {
        if (!root.resourceActive || !root.hasMore || root.loadingMore || root.loading || root.errorMessage.length > 0 || !songs.visible || songs.height <= 0)
            return;
        if (root.preloadRowCount !== root.collection.count) {
            root.preloadRowCount = root.collection.count;
            songs.forceLayout();
        }
        // Fill short pages and prefetch one viewport before the tail. The
        // domain owner still owns the request/page guard and failure retry.
        const remaining = songs.contentHeight - (songs.contentY - songs.originY + songs.height);
        if (remaining <= Math.max(240, songs.height))
            root.loadMoreRequested();
    }
    Connections {
        target: root.collection
        function onChanged(): void {
            root.schedulePreload();
        }
    }
    ListView {
        id: songs
        objectName: "discoverySongs"
        x: root.contentInset
        width: Math.max(0, parent.width - root.contentInset * 2)
        height: parent.height
        topMargin: root.topMargin
        bottomMargin: root.bottomMargin
        // Keep one role model for the view's entire lifetime. Replacing it
        // with an integer skeleton model races required-role delegate
        // teardown/creation during a successful favorite -> reload.
        model: root.collection
        visible: !root.initialLoading
        reuseItems: true
        EchoViewPoolGuard {
            targetView: songs
            pageContainer: root.pageContainer
        }
        cacheBuffer: 240
        boundsBehavior: Flickable.StopAtBounds
        onContentYChanged: root.schedulePreload()
        onContentHeightChanged: root.schedulePreload()
        onHeightChanged: root.schedulePreload()
        // Loading can change visibility inside a model-count binding.
        // Coalesce this window update after that binding has settled.
        onVisibleChanged: root.schedulePreload()
        ScrollBar.vertical: EchoPageScrollBar {
            view: songs
            container: root.pageContainer
            viewActive: root.resourceActive
        }
        readonly property QtObject _echoUiColumns: songs.geometry
        readonly property SongListGeometry geometry: SongListGeometry {
            rowCount: root.collection.count
        }
        delegate: songDelegate
        EchoListInsertMotion {
            id: listMotion
            view: songs
            active: root.resourceActive && !root.initialLoading
            occlusionHeight: root.pageContainer.occlusionHeight
        }
        Component {
            id: songDelegate
            SongRow {
                id: row
                required privilegeTags
                required qualityLabel
                required catalogPlayable
                required original
                required presentationReady
                deferContentUntilReady: true
                contentRequested: root.collection.count > 0 && (root.firstContentReady || row.index === root.firstVisibleRow)
                // A header change can move the first visible row and complete
                // its Loader synchronously inside the contentRequested binding.
                // Release the remaining delegates after that binding returns.
                onContentReadyChanged: if (contentReady && !root.firstContentReady) {
                    releaseRows.firstRow = row;
                    releaseRows.start();
                }
                property bool pooled: false
                width: songs.width
                trailingText: root.listenCountColumn ? row.extraText : row.durationText
                geometry: songs.geometry
                active: resourceId.length > 0 && root.activeTrackId === resourceId
                playing: root.actions.playing
                playbackLoading: root.actions.playbackLoading
                resourceActive: root.resourceActive && !root.initialLoading && !pooled
                playbackAvailable: !root.initialLoading
                actionsAvailable: true
                favorite: {
                    return root.actions.favoriteRevision >= 0 && root.actions.isFavorite(resourceId);
                }
                ListView.onPooled: pooled = true
                ListView.onReused: pooled = false
                Binding {
                    target: row.contentItem
                    property: "visible"
                    value: row.presentationReady && row.contentReady
                }
                Loader {
                    id: coldPlaceholder
                    // Keep this lightweight tree with its bounded native row
                    // pool. Cold role updates must not rebuild it on every reuse.
                    readonly property bool needed: (!row.presentationReady || !row.contentReady) && row.resourceActive
                    anchors.fill: parent
                    // Latch active from an independent demand signal. Updating
                    // a dependency from onLoaded re-enters active's binding.
                    active: false
                    visible: needed
                    onNeededChanged: if (needed)
                        active = true
                    Component.onCompleted: if (needed)
                        active = true
                    sourceComponent: SongSkeletonRow {
                        geometry: songs.geometry
                        animate: coldPlaceholder.visible && !songs.moving && !songs.EchoWheelScroll.running && !songs.ScrollBar.vertical.pressed
                    }
                }
                contextTarget: root.menuSongId.length > 0 && resourceId === root.menuSongId
                onPlayRequested: id => root.actions.playOrToggle(id)
                onActivateRequested: id => root.actions.play(id, false)
                onFavoriteRequested: id => root.actions.toggleFavorite(id)
                onDetailsRequested: id => root.actions.openDetails(id)
                onCommentsRequested: id => root.actions.openComments(id)
                onArtistRequested: id => root.actions.openArtist(id)
                onAlbumRequested: id => root.actions.openAlbum(id)
                onMvRequested: id => root.actions.openMv(id)
                onMoreRequested: (id, sceneX, sceneY) => root.moreRequested(id, sceneX, sceneY)
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: eventPoint => {
                        const point = row.mapToItem(null, eventPoint.position.x, eventPoint.position.y);
                        root.moreRequested(row.resourceId, point.x, point.y);
                    }
                }
            }
        }
        footer: Item {
            id: catalogFooter
            objectName: "songCatalogEmptyState"
            width: songs.width
            readonly property bool empty: !root.loading && !root.loadingMore && !root.hasMore && !root.collection.querying && !root.collection.cacheRecovering && root.collection.count === 0
            // Partial-result errors appear below populated rows with an inline retry.
            readonly property bool errorState: !root.initialLoading && root.errorMessage.length > 0
            readonly property Item emptyLoaderItem: emptyLoader.item as Item
            visible: empty || errorState
            height: errorState ? errorLoader.implicitHeight : empty ? (emptyLoaderItem ? emptyLoaderItem.implicitHeight : 156) : 0
            Loader {
                id: emptyLoader
                anchors.left: parent.left
                anchors.right: parent.right
                active: catalogFooter.empty && !catalogFooter.errorState && !root.filteredEmpty && root.emptyComponent !== null
                sourceComponent: root.emptyComponent
            }
            ColumnLayout {
                anchors.centerIn: parent
                visible: !emptyLoader.active && catalogFooter.empty && !catalogFooter.errorState
                spacing: 8
                Text {
                    objectName: "songCatalogEmptyText"
                    Layout.maximumWidth: Math.max(0, catalogFooter.width - 48)
                    text: root.filteredEmpty ? qsTr("未找到匹配歌曲") : qsTr("暂无歌曲")
                    textFormat: Text.PlainText
                    color: Theme.secondaryText
                    font: Theme.font(12, Theme.regularWeight)
                }
            }
            Loader {
                id: errorLoader
                anchors.left: parent.left
                anchors.right: parent.right
                active: root.resourceActive && root.visible && catalogFooter.errorState
                sourceComponent: EchoLoadError {
                    message: root.errorMessage
                    onRetryRequested: root.retryRequested()
                }
            }
        }
    }
    EchoSpinner {
        objectName: "catalogMoreSpinner"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        width: 18
        height: 18
        visible: root.resourceActive && !root.initialLoading && (root.loading || root.loadingMore) && root.collection.totalCount > 0 && root.errorMessage.length === 0
        resourceActive: visible
    }
    // A separate, bounded presentation view never receives song roles and
    // has no business state. It releases all eight skeletons when idle.
    ListView {
        id: loadingSongs
        objectName: "catalogLoadingSongs"
        x: songs.x
        width: songs.width
        height: songs.height
        topMargin: songs.topMargin
        bottomMargin: songs.bottomMargin
        contentY: songs.contentY
        visible: root.initialLoading
        model: root.initialLoading && root.visible ? 8 : 0
        interactive: false
        reuseItems: true
        EchoViewPoolGuard {
            targetView: loadingSongs
        }
        cacheBuffer: 0
        delegate: SongSkeletonRow {
            property bool pooled: false
            width: loadingSongs.width
            geometry: songs.geometry
            animate: root.resourceActive && root.initialLoading && !pooled
            ListView.onPooled: pooled = true
            ListView.onReused: pooled = false
        }
    }
}
