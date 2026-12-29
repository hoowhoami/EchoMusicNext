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
    required property HistoryService service
    readonly property list<string> tabKeys: ["songs", "rank", "stats", "album", "audiobook", "artist", "playlist"]
    readonly property string activeTab: tabKeys.includes(context.query.tab) ? context.query.tab : "songs"
    readonly property bool resumeTab: tabKeys.indexOf(activeTab) >= 3
    readonly property var resume: service.actions.resume
    function activateResume(): void {
        if (resumeTab && pageActive && resume)
            resume.kind = activeTab;
    }
    readonly property bool allTimeSelected: context.query.period === "all"
    readonly property bool onlineSelected: activeTab === "rank"
    readonly property HistoryOnlineSource onlineSource: allTimeSelected ? service.allRank : service.weekRank
    readonly property SongCatalogModel currentSongs: onlineSelected ? onlineSource.songs : activeTab === "stats" ? service.songs : service.recent.songs
    readonly property SongCatalogActions currentActions: onlineSelected ? onlineSource.actions : activeTab === "stats" ? service.actions : service.recent.actions
    readonly property CatalogSongList activeSongList: activeTab === "rank" ? allTimeSelected ? allRankList : weekRankList : songList
    readonly property real expandedHeaderHeight: 176
    readonly property real toolbarHeight: 56 + (page.activeTab !== "stats" && !page.resumeTab ? 44 : 0)
    readonly property var stats: service.stats
    // The window width is also supplied to image export; chart columns adapt
    // to their actual available width, including sidebar and application zoom.
    readonly property real responsiveWidth: Window.window ? Window.window.width / settings.uiScale : width
    property bool statsRequested: false
    objectName: "historyPage"
    function selectTab(tab: string): void {
        const query = Object.assign({}, page.context.query);
        query.tab = tab;
        page.router.replaceQuery(query);
    }
    function selectFilter(value: string): void {
        const query = Object.assign({}, page.context.query);
        query.period = value;
        page.router.replaceQuery(query);
    }
    // Open at the pointer or keyboard-reported row edge in scene coordinates.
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
    Component.onCompleted: {
        if (page.activeTab === "stats")
            statsRequested = true;
        activateResume();
    }
    onPageActiveChanged: {
        activateResume();
        if (!page.pageActive) {
            page.service.statsShare.cancel();
            removeOwner.close();
            songMenuOwner.close();
        }
    }
    onActiveTabChanged: {
        activateResume();
        if (page.activeTab === "stats")
            statsRequested = true;
        songMenuOwner.close();
        batchOwner.close();
        removeOwner.close();
        page.service.statsShare.cancel();
    }
    onCurrentSongsChanged: {
        songMenuOwner.close();
        batchOwner.close();
    }
    Connections {
        target: page.service
        function onRecordPromoted(): void {
            songList.animateInsertion();
        }
    }
    EchoPageScrollContainer {
        id: viewport
        anchors.fill: parent
        pageActive: page.pageActive
        scrollView: page.resumeTab ? resumeView : page.activeTab === "stats" ? statsView : page.activeSongList.listView
        coordinatedViews: [songList.listView, weekRankList.listView, allRankList.listView, statsView, resumeView]
        stickyHeaders: [header, toolbar]
        CatalogSongList {
            id: songList
            anchors.fill: parent
            visible: page.activeTab === "songs"
            collection: page.service.recent.songs
            actions: page.service.recent.actions
            pageContainer: viewport
            contentInset: Theme.pageHorizontalInset
            // Tab changes do not change this view's normal-flow extent.
            topMargin: page.expandedHeaderHeight + 56 + 44
            loading: (page.service.loading || page.service.cloudHistory.loading) && !collection.totalCount
            loadingMore: page.service.cloudHistory.loading && collection.totalCount > 0
            errorMessage: page.service.recent.deletionError || page.service.errorMessage || page.service.cloudHistory.errorMessage
            menuSongId: page.menuSongId
            resourceActive: page.pageActive && visible
            onRetryRequested: {
                if (page.service.recent.retryAvailable)
                    page.service.recent.retryDeletion();
                else {
                    page.service.refresh();
                    page.service.cloudHistory.retry();
                }
            }
            onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        }
        OnlineList {
            id: weekRankList
            objectName: "historyWeekRankList"
            anchors.fill: parent
            visible: page.activeTab === "rank" && !page.allTimeSelected
            historySource: page.service.weekRank
        }
        OnlineList {
            id: allRankList
            objectName: "historyAllRankList"
            anchors.fill: parent
            visible: page.activeTab === "rank" && page.allTimeSelected
            historySource: page.service.allRank
        }
        EchoEnter {
            target: songList
            active: page.pageActive && page.activeTab === "songs"
        }
        EchoEnter {
            target: statsView
            active: page.pageActive && page.activeTab === "stats"
        }
        ListView {
            id: resumeView
            objectName: "historyResumeView"
            x: Theme.pageHorizontalInset
            width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
            height: parent.height
            visible: page.resumeTab
            topMargin: page.expandedHeaderHeight + 76
            bottomMargin: 48
            spacing: 8
            boundsBehavior: Flickable.StopAtBounds
            model: visible ? page.resume : null
            reuseItems: true
            delegate: ResumeCard {
                width: resumeView.width
                resume: page.resume
                router: page.router
            }
            footer: Text {
                width: resumeView.width
                height: resumeView.count ? 0 : 180
                visible: !resumeView.count
                text: qsTr("暂无续播记录，可在播放设置中开启「记住播放进度」")
                color: Theme.secondaryText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            ScrollBar.vertical: EchoPageScrollBar {
                view: resumeView
                container: viewport
                viewActive: page.pageActive && page.resumeTab
            }
        }
        ListView {
            id: statsView
            objectName: "historyStatsView"
            x: Theme.pageHorizontalInset
            width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
            height: parent.height
            visible: page.activeTab === "stats"
            // Content padding scrolls with the page body.
            topMargin: page.expandedHeaderHeight + 56 + 20
            bottomMargin: 48
            interactive: true
            boundsBehavior: Flickable.StopAtBounds
            model: page.statsRequested ? 1 : 0
            ScrollBar.vertical: EchoPageScrollBar {
                view: statsView
                container: viewport
                viewActive: page.activeTab === "stats" && page.pageActive
            }
            delegate: Item {
                width: statsView.width
                height: statsColumn.implicitHeight + 20
                HistoryStatsContent {
                    id: statsColumn
                    objectName: "historyStatsContent"
                    width: parent.width
                    viewportWidth: page.responsiveWidth
                    stats: page.stats
                    loading: page.service.loading
                    errorMessage: page.service.errorMessage
                    onRetryRequested: page.service.refresh()
                    onPlayRequested: id => page.service.actions.play(id, false)
                    resourceActive: page.pageActive && page.activeTab === "stats"
                }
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
                    HistoryHeader {
                        id: historyHeader
                        listTools: page.activeTab === "rank" ? rankSelector : null
                        Component {
                            id: rankSelector
                            EchoSelect {
                                objectName: "historySourceFilter"
                                plain: historyHeader.pinnedActions
                                implicitWidth: 108
                                model: [qsTr("最近7天"), qsTr("全部时间")]
                                currentIndex: page.allTimeSelected ? 1 : 0
                                Accessible.name: qsTr("排行时间")
                                onActivated: index => page.selectFilter(index === 0 ? "week" : "all")
                            }
                        }
                        service: page.service
                        scrollTop: viewport.scrollTop
                        resourceActive: page.pageActive
                        collection: page.currentSongs
                        countLoading: page.currentSongs.totalCount === 0 && (page.onlineSelected ? page.onlineSource.loading : page.service.loading || page.service.cloudHistory.loading)
                        showPlaybackActions: page.activeTab !== "stats" && !page.resumeTab
                        showStatsShare: page.activeTab === "stats"
                        heading: page.activeTab === "rank" ? qsTr("听歌排行") : qsTr("播放历史")
                        descriptionText: page.resumeTab ? qsTr("点击记录定位到上次播放的曲目。") : page.activeTab === "rank" ? (page.onlineSource.summary.listen_total !== undefined && page.onlineSource.summary.listen_total !== null ? qsTr("云端累计听歌 %1 次").arg(page.onlineSource.summary.listen_total) : qsTr("酷狗云端听歌排行")) : page.activeTab === "stats" ? qsTr("统计仅包含本机记录的播放次数与收听时长。") : page.service.recent.deleting ? qsTr("正在移除播放历史…") : page.service.cloudHistory.loading ? qsTr("正在合并云端记录 · 本机播放会即时显示") : qsTr("本机与云端记录合并，按最近播放时间展示。")
                        countHint: page.activeTab === "rank" ? qsTr("最多展示 120 首歌曲") : ""
                        onShareRequested: page.service.statsShare.share(page, statsView)
                        onPlayRequested: page.currentActions.play()
                        onBatchRequested: batchOwner.open()
                    }
                }
            }
        }
        EchoPageStickyHeader {
            id: toolbar
            container: viewport
            flowPosition: page.expandedHeaderHeight
            stickyTop: header.height
            height: page.toolbarHeight
            EchoDivider {
                objectName: "historyTabDivider"
                x: Theme.pageHorizontalInset
                y: 55
                width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
                lineColor: Theme.subtleBorder
            }
            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                RowLayout {
                    objectName: "historyTabToolbarRow"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 56
                    Layout.minimumHeight: 56
                    Layout.maximumHeight: 56
                    Layout.fillHeight: false
                    Layout.leftMargin: Theme.pageHorizontalInset
                    Layout.rightMargin: Theme.pageHorizontalInset
                    spacing: 8
                    EchoDetailTabs {
                        onReturnRequested: viewport.returnToTop()
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: 56
                        labels: [qsTr("最近"), qsTr("排行"), qsTr("本机"), qsTr("专辑"), qsTr("有声"), qsTr("歌手"), qsTr("歌单")]
                        counts: [page.service.recent.songs.totalCount === 0 && (!page.service.localLoaded || page.service.loading || page.service.cloudHistory.loading) ? "" : String(page.service.recent.songs.totalCount), page.onlineSource.loaded || page.onlineSource.songs.totalCount > 0 ? String(page.onlineSource.songs.totalCount) : "", ""]
                        objectNames: ["historyTabSongs", "historyTabRank", "historyTabStats", "historyTabAlbum", "historyTabAudiobook", "historyTabArtist", "historyTabPlaylist"]
                        currentIndex: page.tabKeys.indexOf(page.activeTab)
                        onPicked: index => page.selectTab(page.tabKeys[index])
                    }
                    EchoTextField {
                        objectName: "historySongFilter"
                        visible: page.activeTab !== "stats" && !page.resumeTab
                        Layout.preferredWidth: 160
                        Layout.minimumWidth: 80
                        placeholderText: qsTr("搜索歌曲...")
                        text: page.currentSongs.query
                        clearable: true
                        onTextEdited: page.currentSongs.query = text
                    }
                    SongLocateButton {
                        objectName: "historyLocate"
                        visible: page.activeTab !== "stats" && !page.resumeTab
                        onClicked: {
                            const index = page.currentSongs.indexOf(page.currentActions.currentTrackId);
                            if (index >= 0)
                                EchoListPositioning.positionIfNeeded(page.activeSongList.listView, index, ListView.Center, viewport);
                        }
                    }
                    RowLayout {
                        objectName: "historyLatestPlayed"
                        visible: page.activeTab === "stats" && page.responsiveWidth >= 640
                        spacing: 6
                        EchoIcon {
                            Layout.preferredWidth: 14
                            Layout.preferredHeight: 14
                            name: "clock"
                            color: Theme.secondaryText
                        }
                        EchoTextTagRow {
                            text: qsTr("最近 %1").arg(page.stats.latestPlayedLabel || qsTr("未知"))
                            font: Theme.font(12, Theme.semiboldWeight)
                            color: Theme.secondaryText
                        }
                    }
                }
                SongListHeader {
                    visible: page.activeTab !== "stats" && !page.resumeTab
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.pageHorizontalInset
                    Layout.rightMargin: Theme.pageHorizontalInset
                    geometry: page.activeSongList.geometry
                    sortField: page.currentSongs.sortField
                    sortDirection: page.currentSongs.sortDirection
                    trailingLabel: page.activeTab === "rank" ? qsTr("听歌次数") : qsTr("时长")
                    trailingSortable: page.activeTab !== "rank"
                    onSortPicked: field => page.currentSongs.toggleSort(field)
                }
            }
        }
    }
    component OnlineList: CatalogSongList {
        id: onlineView
        required property HistoryOnlineSource historySource
        collection: historySource.songs
        actions: historySource.actions
        pageContainer: viewport
        contentInset: Theme.pageHorizontalInset
        topMargin: page.expandedHeaderHeight + 56 + 44
        resourceActive: page.pageActive && visible
        loading: historySource.loading && collection.totalCount === 0
        loadingMore: historySource.loading && collection.totalCount > 0
        hasMore: historySource.hasMore
        errorMessage: historySource.errorMessage
        listenCountColumn: true
        menuSongId: page.menuSongId
        onResourceActiveChanged: if (historySource)
            historySource.setActive(resourceActive)
        Component.onCompleted: historySource.setActive(resourceActive)
        Component.onDestruction: historySource.setActive(false)
        onLoadMoreRequested: historySource.loadMore()
        onRetryRequested: historySource.retry()
        onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        emptyComponent: Component {
            Item {
                implicitHeight: 156
                Text {
                    anchors.centerIn: parent
                    width: Math.max(0, parent.width - 48)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: !onlineView.historySource.authenticated ? qsTr("登录后查看云端听歌记录") : qsTr("这个时间范围还没有听歌排行")
                    color: Theme.secondaryText
                    font: Theme.font(13, Theme.regularWeight)
                }
            }
        }
    }
    EchoPopupLoader {
        id: batchOwner
        objectName: "historyBatchDrawerOwner"
        hostItem: page
        sourceComponent: Component {
            SongCatalogBatchDrawer {
                id: batch
                actions: page.currentActions
                collection: page.currentSongs
                uiScale: page.settings.uiScale
                property bool submitted: false
                enableRemove: page.activeTab === "songs"
                removeBusy: page.service.recent.deleting
                removeDialogTitle: qsTr("从播放历史移除")
                removeDialogDescription: submitted && page.service.recent.deletionError ? page.service.recent.deletionError : qsTr("确认从本机及当前账号的云端历史移除选中的 %1 首歌曲？云端记录也会从其他设备移除，此操作无法撤销。").arg(collection.selectedCount)
                onRemoveConfirmationOpened: batch.submitted = false
                removeConfirmLabel: submitted && page.service.recent.retryAvailable ? qsTr("重试移除") : qsTr("确认移除")
                onRemoveConfirmed: ids => {
                    if (batch.submitted && page.service.recent.retryAvailable)
                        page.service.recent.retryDeletion();
                    else {
                        batch.submitted = true;
                        page.service.recent.removeMany(ids);
                    }
                }
            }
        }
    }
    Connections {
        target: page.service.recent
        function onRemoved(): void {
            batchOwner.close();
            removeOwner.close();
        }
    }
    EchoPopupLoader {
        id: removeOwner
        objectName: "historyRemoveDialogOwner"
        hostItem: page
        sourceComponent: Component {
            EchoDialog {
                id: removeDialog
                property string historyId: ""
                property bool submitted: false
                heading: qsTr("移除播放历史")
                description: submitted && page.service.recent.deletionError ? page.service.recent.deletionError : qsTr("从本机及当前账号的云端历史移除这首歌曲？其他设备的云端记录也会移除，此操作无法撤销。")
                preferredWidth: 440
                uiScale: page.settings.uiScale
                closable: !page.service.recent.deleting
                footerContent: Component {
                    RowLayout {
                        spacing: 8
                        Item {
                            Layout.fillWidth: true
                        }
                        EchoSoftButton {
                            text: qsTr("取消")
                            enabled: !page.service.recent.deleting
                            onClicked: removeOwner.close()
                        }
                        EchoSoftButton {
                            objectName: "historyRemoveConfirm"
                            text: removeDialog.submitted && page.service.recent.retryAvailable ? qsTr("重试移除") : qsTr("确认移除")
                            danger: true
                            loading: page.service.recent.deleting
                            enabled: !page.service.recent.deleting
                            onClicked: {
                                if (removeDialog.submitted && page.service.recent.retryAvailable)
                                    page.service.recent.retryDeletion();
                                else {
                                    removeDialog.submitted = true;
                                    page.service.recent.remove(removeDialog.historyId);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    EchoPopupLoader {
        id: songMenuOwner
        objectName: "historySongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.settings.uiScale
                commands: page.currentActions
                removeVisible: page.activeTab === "songs"
                removeAfterExtensions: true
                removeLabel: qsTr("从播放历史中移除")
                onRemoveTriggered: removeOwner.open({
                    historyId: songMenu.songId
                })
                onClosed: page.menuSongId = ""
            }
        }
    }
}
