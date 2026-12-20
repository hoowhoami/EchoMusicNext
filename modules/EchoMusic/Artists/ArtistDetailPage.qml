pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme

RoutePage {
    id: page
    required property ArtistDetailService service
    readonly property ArtistDetailContext detail: service.contextFor(context)
    readonly property list<string> tabKeys: ["songs", "albums", "words"]
    readonly property list<string> tabLabels: [qsTr("歌曲"), qsTr("专辑"), qsTr("热词")]
    readonly property int tabIndex: Math.max(0, tabKeys.indexOf(String(context.query.tab || "songs")))
    readonly property string activeTab: tabKeys[tabIndex]
    readonly property ArtistSection feed: activeTab === "words" ? detail.wordSection : null
    readonly property bool songTab: activeTab === "songs" || !!feed
    readonly property SongCatalogActions currentActions: feed ? feed.actions : detail.actions
    readonly property SongCatalogModel currentSongs: feed ? feed.songs : detail.songs
    readonly property CatalogSongList currentList: activeTab === "words" ? wordList : songList
    readonly property real expandedHeaderHeight: (heading.item as SongDetailHeader)?.expandedHeight ?? 176
    readonly property bool compactToolbar: width < 740
    readonly property real songToolbarRowHeight: 56
    readonly property real tableTop: expandedHeaderHeight + songToolbarRowHeight
    objectName: "artistDetailPage"
    function ensureTabData(): void {
        if (page.activeTab === "albums")
            page.detail.ensureAlbums();
    }
    function selectTab(tab: string): void {
        const query = Object.assign({}, page.context.query);
        query.tab = tab;
        page.router.replaceQuery(query);
    }
    // Open at the pointer or trailing action edge in scene coordinates.
    // Keep the target row highlighted until the menu closes.
    property string menuSongId: ""
    function showSongMenu(id: string, sceneX: real, sceneY: real): void {
        page.menuSongId = id;
        songMenuOwner.open({
            songId: id,
            x: sceneX,
            y: sceneY
        });
    }
    onPageActiveChanged: {
        if (!page.pageActive) {
            batchOwner.close();
            introOwner.close();
            memoryOwner.close();
            songMenuOwner.close();
        } else
            ensureTabData();
    }
    onActiveTabChanged: {
        batchOwner.close();
        songMenuOwner.close();
        ensureTabData();
    }
    // Consume a song-detail link once. Back navigation must not reopen a dismissed dialog.
    readonly property bool openMemoryLink: page.pageActive && memoryOwner.available && context.query.dialog === "memory"
    function consumeMemoryLink(): void {
        if (!openMemoryLink)
            return;
        memoryOwner.open();
        const query = Object.assign({}, page.context.query);
        delete query.dialog;
        page.router.replaceQuery(query);
    }
    onOpenMemoryLinkChanged: if (openMemoryLink)
        Qt.callLater(consumeMemoryLink)
    Component.onCompleted: ensureTabData()
    EchoPageScrollContainer {
        id: viewport
        objectName: "artistDetailViewport"
        visible: !initialSkeleton.active
        anchors.fill: parent
        pageActive: page.pageActive
        scrollView: page.activeTab === "albums" ? albumGrid : page.currentList.listView
        coordinatedViews: [songList.listView, albumGrid, wordList.listView]
        stickyHeaders: [header, toolbar, tableHeader]
        CatalogSongList {
            id: songList
            anchors.fill: parent
            visible: page.activeTab === "songs"
            collection: page.detail.songs
            actions: page.detail.actions
            pageContainer: viewport
            contentInset: Theme.pageHorizontalInset
            // Each view reserves its own toolbar extent even while hidden.
            // Switching tabs must not move Qt's origin before scroll restoration.
            topMargin: page.tableTop + tableHeader.height
            loading: page.detail.songsLoading && !page.detail.songs.totalCount
            loadingMore: page.detail.songsLoading && page.detail.songs.totalCount > 0
            errorMessage: page.detail.errorMessage
            menuSongId: page.menuSongId
            resourceActive: page.pageActive && visible
            onRetryRequested: page.detail.reload()
            onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        }
        FeedList {
            id: wordList
            objectName: "artistWordList"
            overviewHeight: cloud.implicitHeight
            section: page.detail.wordSection
            visible: page.activeTab === "words"
            emptyComponent: Component {
                EchoTextLine {
                    implicitHeight: 120
                    text: qsTr("暂无热词歌曲")
                    color: Theme.secondaryText
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
        GridView {
            id: albumGrid
            objectName: "artistAlbumGrid"
            // Align cards with the shared page gutter; compensate for the trailing
            // virtual cell gap without adding another right inset.
            x: Theme.pageHorizontalInset
            width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2 + 20)
            height: parent.height
            visible: page.activeTab === "albums"
            topMargin: page.expandedHeaderHeight + page.songToolbarRowHeight + 16
            bottomMargin: 48
            clip: true
            reuseItems: true
            EchoViewPoolGuard {
                targetView: albumGrid
            }
            cacheBuffer: cellHeight * 3
            boundsBehavior: Flickable.StopAtBounds
            model: page.detail.albums
            readonly property int columns: Math.max(1, Math.floor(width / (180 + 20)))
            readonly property real cardWidth: Math.max(1, width / columns - 20)
            readonly property real cardHeight: cardWidth + 70
            cellWidth: cardWidth + 20
            cellHeight: cardHeight + 20
            ScrollBar.vertical: EchoPageScrollBar {
                view: albumGrid
                container: viewport
                viewActive: page.activeTab === "albums" && page.pageActive
            }
            header: Item {
                width: albumGrid.width - 20
                height: 52
                RowLayout {
                    anchors.fill: parent
                    anchors.bottomMargin: 16
                    spacing: 12
                    EchoSelect {
                        objectName: "artistAlbumSort"
                        model: [qsTr("最热"), qsTr("最新")]
                        currentIndex: page.detail.albumSort === "new" ? 1 : 0
                        implicitWidth: 108
                        onActivated: index => page.detail.setAlbumSort(index === 1 ? "new" : "hot")
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    EchoTextTagRow {
                        objectName: "artistAlbumTotal"
                        text: qsTr("共 %1 张").arg(Number(page.detail.detail.album_count || 0) || page.detail.albums.totalCount)
                        font: Theme.font(11, Theme.regularWeight)
                        color: Theme.secondaryText
                    }
                }
            }
            delegate: ContentCard {
                id: albumCard
                property bool pooled: false
                width: albumGrid.cardWidth
                height: albumGrid.cardHeight
                navigationAvailable: page.router.available("album-detail")
                resourceActive: page.pageActive && albumGrid.visible && !pooled
                GridView.onPooled: pooled = true
                GridView.onReused: pooled = false
                onOpenRequested: id => page.router.navigate("album-detail", {}, id)
            }
            footer: Item {
                objectName: "artistAlbumEmptyState"
                width: albumGrid.width
                visible: !page.detail.albumsLoading && !page.detail.albums.querying && page.detail.albums.count === 0
                height: visible ? 156 : 0
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 8
                    Text {
                        objectName: "artistAlbumEmptyText"
                        text: page.detail.albumError.length > 0 ? page.detail.albumError : page.detail.albums.totalCount > 0 && page.detail.albums.query.trim().length ? qsTr("未找到匹配专辑") : qsTr("暂无专辑")
                        textFormat: Text.PlainText
                        color: Theme.secondaryText
                        font: Theme.font(12, Theme.regularWeight)
                    }
                    EchoSoftButton {
                        Layout.alignment: Qt.AlignHCenter
                        visible: page.detail.albumError.length > 0
                        text: qsTr("重新加载")
                        onClicked: page.detail.ensureAlbums()
                    }
                }
            }
        }
        EchoEnter {
            target: songList
            active: page.pageActive && page.activeTab === "songs"
        }
        EchoEnter {
            target: albumGrid
            active: page.pageActive && page.activeTab === "albums"
        }
        GridView {
            id: albumLoading
            objectName: "artistAlbumLoading"
            x: albumGrid.x
            y: 0
            width: albumGrid.width
            height: albumGrid.height
            topMargin: albumGrid.topMargin
            visible: page.activeTab === "albums" && page.detail.albumsLoading && page.detail.albums.count === 0
            interactive: false
            model: visible ? 8 : 0
            readonly property int columns: albumGrid.columns
            readonly property real cardWidth: albumGrid.cardWidth
            readonly property real cardHeight: albumGrid.cardHeight
            cellWidth: cardWidth + 20
            cellHeight: cardHeight + 20
            delegate: ContentSkeleton {
                width: albumLoading.cardWidth
                height: albumLoading.cardHeight
                resourceActive: albumLoading.visible && page.pageActive
            }
        }
        EchoPageStickyHeader {
            id: header
            container: viewport
            flowPosition: 0
            height: (heading.item as Item)?.implicitHeight ?? page.expandedHeaderHeight
            Loader {
                id: heading
                anchors.fill: parent
                sourceComponent: Component {
                    ArtistDetailHeader {
                        detailContext: page.detail
                        shareId: String(page.detail.detail.id || page.context.resourceId)
                        scrollTop: viewport.scrollTop
                        resourceActive: page.pageActive
                        showPlaybackActions: page.songTab
                        playable: page.currentSongs.count > 0
                        onPlayRequested: page.currentActions.play()
                        onBatchRequested: batchOwner.open()
                        onIntroRequested: introOwner.open()
                        onMemoryRequested: memoryOwner.open()
                    }
                }
            }
        }
        EchoPageStickyHeader {
            id: toolbar
            container: viewport
            flowPosition: page.expandedHeaderHeight
            stickyTop: header.height
            height: page.songToolbarRowHeight
            EchoDivider {
                objectName: "artistTabDivider"
                x: Theme.pageHorizontalInset
                y: page.songToolbarRowHeight - 1
                width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
                lineColor: Theme.subtleBorder
            }
            RowLayout {
                id: tabTools
                objectName: "artistTabToolbarRow"
                readonly property real searchSpace: width - tabs.implicitWidth - locate.implicitWidth - 2 * spacing - (sortLoader.visible ? sortLoader.implicitWidth + spacing : 0)
                anchors.fill: parent
                anchors.leftMargin: Theme.pageHorizontalInset
                anchors.rightMargin: Theme.pageHorizontalInset
                spacing: page.compactToolbar ? 4 : 8
                EchoDetailTabs {
                    id: tabs
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    Layout.minimumWidth: 0
                    spacing: page.feed && page.width < 360 ? 4 : page.compactToolbar ? 10 : 32
                    onReturnRequested: viewport.returnToTop()
                    Layout.preferredHeight: 56
                    labels: page.tabLabels
                    counts: {
                        if (page.compactToolbar)
                            return [];
                        const songs = page.detail.songs.totalCount;
                        const albums = page.detail.albums.totalCount;
                        return [songs > 0 ? String(songs) : "", albums > 0 ? String(albums) : "", page.detail.wordSection.facts.total ?? ""];
                    }
                    objectNames: ["artistTabSongs", "artistTabAlbums", "artistTabWords"]
                    currentIndex: page.tabIndex
                    onPicked: index => page.selectTab(page.tabKeys[index])
                }
                Loader {
                    id: sortLoader
                    visible: page.activeTab === "songs"
                    sourceComponent: Component {
                        EchoSelect {
                            objectName: "artistSongSort"
                            model: [qsTr("最新"), qsTr("最热")]
                            currentIndex: page.detail.sort === "hot" ? 1 : 0
                            implicitWidth: page.compactToolbar ? 88 : 108
                            onActivated: index => page.detail.setSort(index === 1 ? "hot" : "new")
                        }
                    }
                }
                EchoTextField {
                    objectName: "artistSongFilter"
                    visible: page.songTab
                    Layout.preferredWidth: Math.max(Layout.minimumWidth, Math.min(160, tabTools.searchSpace))
                    Layout.minimumWidth: page.compactToolbar ? 64 : 80
                    placeholderText: page.compactToolbar || width < 120 ? qsTr("搜索") : qsTr("搜索歌曲...")
                    text: page.currentSongs.query
                    clearable: !page.compactToolbar || text.length > 0
                    onTextEdited: page.currentSongs.query = text
                }
                SongLocateButton {
                    id: locate
                    objectName: "artistLocate"
                    visible: page.songTab
                    onClicked: {
                        const index = page.currentSongs.indexOf(page.currentActions.currentTrackId);
                        if (index >= 0)
                            EchoListPositioning.positionIfNeeded(page.currentList.listView, index, ListView.Center, viewport);
                    }
                }
                EchoTextField {
                    objectName: "artistAlbumFilter"
                    visible: page.activeTab === "albums"
                    Layout.preferredWidth: 160
                    Layout.minimumWidth: 80
                    placeholderText: qsTr("搜索专辑...")
                    text: page.detail.albums.query
                    clearable: true
                    onTextEdited: page.detail.albums.query = text
                }
            }
        }
        EchoPageStickyHeader {
            container: viewport
            sticky: false
            flowPosition: page.tableTop
            leftInset: Theme.pageHorizontalInset
            rightInset: Theme.pageHorizontalInset
            height: page.currentList.topMargin - page.tableTop - tableHeader.height
            visible: !!page.feed && height > 0
            ArtistWordCloud {
                id: cloud
                anchors.fill: parent
                visible: page.activeTab === "words"
                section: page.detail.wordSection
                onPicked: index => {
                    section.selectWord(index);
                    viewport.returnToTop();
                }
            }
        }
        EchoPageStickyHeader {
            id: tableHeader
            container: viewport
            visible: page.songTab
            flowPosition: page.currentList.topMargin - height
            stickyTop: header.height + page.songToolbarRowHeight
            leftInset: Theme.pageHorizontalInset
            rightInset: Theme.pageHorizontalInset
            height: 44
            SongListHeader {
                anchors.fill: parent
                geometry: page.currentList.geometry
                sortField: page.currentSongs.sortField
                sortDirection: page.currentSongs.sortDirection
                onSortPicked: field => page.currentSongs.toggleSort(field)
            }
        }
    }
    component FeedList: CatalogSongList {
        required property ArtistSection section
        anchors.fill: parent
        collection: section.songs
        actions: section.actions
        pageContainer: viewport
        required property real overviewHeight
        property real reservedHeight: 0
        // The first response and responsive wrapping can change the margin
        // after Qt has restored this tab's scroll position.
        onOverviewHeightChanged: {
            if (visible)
                viewport.preservePosition(() => reservedHeight = overviewHeight);
            else
                reservedHeight = overviewHeight;
        }
        topMargin: page.tableTop + reservedHeight + tableHeader.height
        loading: section.loading && !collection.totalCount
        loadingMore: section.loading && collection.totalCount > 0
        hasMore: section.hasMore
        errorMessage: section.errorMessage
        menuSongId: page.menuSongId
        resourceActive: page.pageActive && visible
        onLoadMoreRequested: section.more()
        onRetryRequested: section.retry()
        onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
    }
    Loader {
        id: initialSkeleton
        anchors.fill: parent
        active: page.detail.detailLoading && !page.detail.detail.id
        sourceComponent: SongDetailSkeleton {
            routeQuery: page.context.query
            tabLabels: page.tabLabels
            currentTab: page.tabIndex
            cards: page.activeTab === "albums"
            showSearch: page.songTab || page.activeTab === "albums"
            expandedHeight: page.expandedHeaderHeight
            typeLabel: "ARTIST"
            coverRound: true
            resourceActive: page.pageActive
        }
    }
    EchoPopupLoader {
        id: batchOwner
        objectName: "artistBatchDrawerOwner"
        hostItem: page
        sourceComponent: Component {
            SongCatalogBatchDrawer {
                id: batch
                actions: page.currentActions
                collection: page.currentSongs
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: introOwner
        objectName: "artistIntroDialogOwner"
        hostItem: page
        onVisibleChanged: page.detail.profileSection.setDialogVisible(visible)
        sourceComponent: ArtistProfile {
            detail: page.detail
            router: page.router
            uiScale: page.settings.uiScale
        }
    }
    EchoPopupLoader {
        id: memoryOwner
        objectName: "artistMemoryDialogOwner"
        hostItem: page
        onVisibleChanged: page.detail.memorySection.setDialogVisible(visible)
        sourceComponent: ArtistMemoryDialog {
            detail: page.detail
            uiScale: page.settings.uiScale
        }
    }
    EchoPopupLoader {
        id: songMenuOwner
        objectName: "artistSongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.settings.uiScale
                commands: page.currentActions
                onClosed: page.menuSongId = ""
            }
        }
    }
}
