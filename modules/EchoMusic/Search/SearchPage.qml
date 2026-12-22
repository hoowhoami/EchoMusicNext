pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Search

EchoPageScrollContainer {
    id: page
    objectName: "searchPage"
    required property SearchModel service
    dataRecovering: service.cacheRecovering
    property real viewportWidth: width
    // Shell zoom factor for the context menu; the route page forwards it.
    property real uiScale: 1
    /// The row with an open context menu retains its context-target fill.
    property string menuSongId: ""
    // Open at the pointer or keyboard-reported row edge in scene coordinates.
    function showSongMenu(id: string, sceneX: real, sceneY: real): void {
        page.menuSongId = id;
        songMenuOwner.open({
            songId: id,
            x: sceneX,
            y: sceneY
        });
    }
    property bool resultNavigationAvailable: false
    signal resultOpenRequested(string id)
    signal kindPicked(int kind)
    readonly property bool hasQuery: service.keyword.length > 0
    readonly property bool songs: service.kind === SearchModel.Song || service.kind === SearchModel.Lyric
    readonly property bool initialLoading: hasQuery && service.state === SearchModel.Loading && service.count === 0
    // The view intentionally detaches its role model while showing skeletons.
    // Use the real initial-load completion for the same grouped insertion;
    // a cached page whose data is already present does not replay this path.
    onInitialLoadingChanged: if (!initialLoading && pageActive && showResults && songs)
        initialInsert.restart()
    Timer {
        id: initialInsert
        interval: 0
        onTriggered: if (page.pageActive && page.showResults && page.songs)
            songList.animateInsertion()
    }
    readonly property bool initialError: hasQuery && service.state === SearchModel.Error && service.count === 0
    readonly property bool showResults: hasQuery && !initialLoading && !initialError
    readonly property bool emptyResultsReady: service.results.count === 0 && !service.hasMore && service.state === SearchModel.Ready && !service.cacheRecovering
    readonly property bool showAlbum: viewportWidth >= 768
    scrollView: showResults ? (songs ? songList : grid) : staticScroll
    coordinatedViews: [songList, grid]
    resetViews: [staticScroll]
    stickyHeaders: [regularHeader, toolbar]
    readonly property bool pinned: hasQuery && scrollTop >= headerHeight - toolbar.stickyTop
    Timer {
        id: preloadTask
        interval: 0
        onTriggered: page.checkPreload()
    }
    onPageActiveChanged: if (!pageActive) {
        initialInsert.stop();
        preloadTask.stop();
    }
    onScrolled: schedulePreload()
    readonly property real headerHeight: regularHeader.implicitHeight
    readonly property real resultStart: headerHeight + toolbar.height + (songs ? 0 : 16)
    property string lastKeyword: ""
    property real modelResetOffset: 0
    onPositionCommitted: modelRestoreTask.stop()
    // A category reset changes both the proxy rows and the active view. Their
    // synchronous fixups must not become the page's new shared scroll offset.
    // Restore after that transaction and native layout, within this page's life.
    Timer {
        id: modelRestoreTask
        interval: 0
        property bool settling: false
        onTriggered: {
            if (!page.pageActive || !page.showResults || page.dataRecovering)
                return;
            // EchoViewPoolGuard reattaches changed models on an owned zero
            // timer. Let that queued projection retire before restoring once.
            if (settling) {
                settling = false;
                restart();
                return;
            }
            if (page.scrollView.moving || page.scrollView.EchoWheelScroll.running)
                return;
            if (page.songs)
                songList.forceLayout();
            else
                grid.forceLayout();
            page.scrollTo(page.modelResetOffset);
        }
    }
    // Equivalent to the original intersection observer's 240px bottom margin.
    // Pagination errors inhibit automatic replay; only the retry action resumes.
    function checkPreload() {
        if (!pageActive || !showResults || !service.hasMore || service.errorMessage.length || service.state !== SearchModel.Ready)
            return;
        const view = songs ? songList : grid;
        if (view.footerItem && view.footerItem.y - view.contentY <= view.height + 240)
            service.loadMore();
    }
    function schedulePreload() {
        if (pageActive)
            preloadTask.restart();
    }
    Connections {
        target: page.service
        function onModelAboutToBeReset() {
            if (page.pageActive && !page.dataRecovering && !modelRestoreTask.running)
                page.modelResetOffset = page.scrollTop;
        }
        function onModelReset() {
            if (page.pageActive && !page.dataRecovering) {
                modelRestoreTask.settling = true;
                modelRestoreTask.restart();
            }
        }
        function onChanged() {
            if (page.lastKeyword !== page.service.keyword) {
                page.lastKeyword = page.service.keyword;
                modelRestoreTask.stop();
                page.modelResetOffset = 0;
                page.resetPosition();
            }
            page.schedulePreload();
        }
    }
    Flickable {
        id: staticScroll
        anchors.fill: parent
        visible: !page.showResults
        contentWidth: width
        contentHeight: Math.max(height, staticContent.height + 40)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: EchoPageScrollBar {
            objectName: "discoveryScrollbar"
            view: staticScroll
            container: page
            viewActive: staticScroll.visible
        }
        Item {
            id: staticContent
            width: staticScroll.width
            height: page.hasQuery ? page.resultStart + (page.initialLoading ? skeleton.implicitHeight : 320) : page.headerHeight
            SearchResultsSkeleton {
                id: skeleton
                x: Theme.pageHorizontalInset
                y: page.resultStart
                width: Math.max(0, parent.width - x * 2)
                visible: page.initialLoading
                songs: page.songs
                showToolbar: false
                video: page.service.kind === SearchModel.Mv
                geometry: songList.geometry
                showAlbum: page.showAlbum
                pageActive: page.pageActive && visible
            }
            Column {
                visible: page.initialError
                x: Theme.pageHorizontalInset
                y: page.resultStart + 130
                width: parent.width - Theme.pageHorizontalInset * 2
                spacing: 16
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: page.service.errorMessage
                    color: Theme.secondaryText
                    font: Theme.font(14, Theme.mediumWeight)
                }
                EchoSoftButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("重新搜索")
                    onClicked: page.service.retry()
                }
            }
        }
    }
    SongList {
        id: songList
        objectName: "searchResults"
        x: Theme.pageHorizontalInset
        width: parent.width - Theme.pageHorizontalInset * 2
        height: parent.height
        visible: page.showResults && page.songs
        model: visible && page.pageActive ? page.service.results : null
        pageActive: page.pageActive && visible
        pageContainer: page
        playbackAvailable: true
        activeTrackId: page.service.currentTrackId
        playing: page.service.playing
        playbackLoading: page.service.playbackLoading
        showOriginal: true
        actionsAvailable: true
        menuSongId: page.menuSongId
        favoriteLookup: id => page.service.favoriteRevision >= 0 && page.service.isFavorite(id)
        onPlayRequested: id => page.service.playSong(id)
        onActivateRequested: id => page.service.activateSong(id)
        onFavoriteRequested: id => page.service.toggleFavorite(id)
        onDetailsRequested: id => page.service.openDetails(id)
        onCommentsRequested: id => page.service.openComments(id)
        onArtistRequested: id => page.service.openArtist(id)
        onAlbumRequested: id => page.service.openAlbum(id)
        onMvRequested: id => page.service.openMv(id)
        onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        showAlbum: page.showAlbum
        topMargin: page.resultStart
        footer: Item {
            width: songList.width
            height: (page.service.results.count === 0 ? 180 : 0) + status.implicitHeight
            Text {
                objectName: "searchSongsEmptyText"
                anchors.horizontalCenter: parent.horizontalCenter
                y: 80
                visible: page.emptyResultsReady
                text: page.service.count > 0 && page.service.results.query.trim().length ? qsTr("未找到匹配歌曲") : qsTr("暂无搜索结果")
                color: Theme.secondaryText
                font: Theme.decoratedFont(14, Theme.regularWeight, 0, true, false)
            }
            SearchStatus {
                id: status
                continuousSongs: true
                width: parent.width
                height: implicitHeight
                y: page.service.results.count === 0 ? 180 : 0
                service: page.service
                listPadding: 48
            }
        }
    }
    EchoSpinner {
        objectName: "searchMoreSpinner"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        width: 18
        height: 18
        visible: page.pageActive && page.showResults && page.songs && (page.service.state === SearchModel.Loading || page.service.state === SearchModel.LoadingMore)
        resourceActive: visible
    }
    ContentGrid {
        id: grid
        objectName: "searchResultGrid"
        x: Theme.pageHorizontalInset
        width: parent.width - Theme.pageHorizontalInset * 2 + 20
        height: parent.height
        visible: page.showResults && !page.songs
        sourceModel: visible && page.pageActive ? page.service.results : null
        pageActive: page.pageActive && visible
        pageContainer: page
        artist: page.service.kind === SearchModel.Artist
        video: page.service.kind === SearchModel.Mv
        loading: page.service.state === SearchModel.Loading
        loadingMore: page.service.state === SearchModel.LoadingMore
        navigationAvailable: page.resultNavigationAvailable
        onOpenRequested: id => page.resultOpenRequested(id)
        topMargin: page.resultStart
        footer: Item {
            width: grid.width - 20
            height: (page.service.results.count === 0 ? 320 : 0) + gridStatus.implicitHeight
            Text {
                objectName: "searchGridEmptyText"
                anchors.horizontalCenter: parent.horizontalCenter
                y: 150
                visible: page.emptyResultsReady
                text: qsTr("暂无搜索结果")
                color: Theme.secondaryText
                font: Theme.font(14, Theme.regularWeight)
            }
            SearchStatus {
                id: gridStatus
                width: parent.width
                height: implicitHeight
                y: page.service.results.count === 0 ? 320 : 0
                service: page.service
                listPadding: 24
            }
        }
    }
    // Header/toolbar live outside recycled content, so keyboard focus and filter
    // input survive delegate pooling and category model resets.
    EchoPageStickyHeader {
        id: regularHeader
        container: page
        sticky: page.hasQuery && page.songs
        implicitHeight: inlineHeading.implicitHeight
        height: sticky ? Math.max(56, implicitHeight - page.scrollTop) : implicitHeight
        visible: true
        SearchHeader {
            id: inlineHeading
            anchors.fill: parent
            keyword: page.service.keyword
            showPlay: regularHeader.sticky
            pinned: page.pinned
            playable: page.service.results.count > 0
            onPlayRequested: page.service.playAll()
        }
    }
    EchoPageStickyHeader {
        id: toolbar
        objectName: "searchSongToolbar"
        container: page
        leftInset: Theme.pageHorizontalInset
        rightInset: Theme.pageHorizontalInset
        height: songToolbar.implicitHeight
        flowPosition: page.headerHeight
        stickyTop: regularHeader.sticky ? 56 : 0
        visible: page.hasQuery
        SearchSongToolbar {
            id: songToolbar
            anchors.fill: parent
            service: page.service
            showSongHeader: page.showResults
            onReturnRequested: page.returnToTop()
            onKindPicked: kind => page.kindPicked(kind)
            onLocateRequested: {
                const index = page.service.results.indexOf(page.service.currentTrackId);
                if (index >= 0)
                    EchoListPositioning.positionIfNeeded(songList, index, ListView.Center, page);
            }
            showAlbum: page.showAlbum
            geometry: songList.geometry
        }
    }
    EchoPopupLoader {
        id: songMenuOwner
        objectName: "searchSongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.uiScale
                commands: page.service
                onClosed: page.menuSongId = ""
            }
        }
    }
}
