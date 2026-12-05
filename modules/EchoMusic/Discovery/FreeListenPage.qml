pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music

// Free-listening catalog owned by DiscoveryService.
// Uses the shared song tab, playback, refresh and batch actions.
RoutePage {
    id: page
    objectName: "freeListenPage"
    required property DiscoveryService service
    property bool recommendationMode: false
    readonly property bool newSongs: context.name === "new-song" || context.resourceId === "new"
    readonly property RecommendationCard parentCard: recommendationMode ? service.recommendationCard(newSongs ? "new" : context.resourceId) : null
    readonly property bool groupMode: recommendationMode && context.query.group !== undefined
    readonly property RecommendationFeed feed: recommendationMode && (context.resourceId === "3103" && context.query.tag !== undefined) ? service.recommendationFeed(context) : null
    readonly property RecommendationCard card: !feed && groupMode && parentCard ? parentCard.groupCard(Number(context.query.group), context) : parentCard
    readonly property SongCatalogModel collection: feed ? feed.collection : card ? card.collection : service.freeListen
    readonly property SongCatalogActions actions: feed ? feed.actions : card ? card.actions : service.actions(page.collection)
    // Keep catalog loading distinct from the UI extension host state.
    readonly property int catalogStatus: feed ? feed.status : card ? card.status : service.states[DiscoveryService.FreeListen]
    readonly property bool loading: page.catalogStatus === DiscoveryService.Loading || page.catalogStatus === DiscoveryService.Idle
    readonly property string errorMessage: feed ? feed.errorMessage : page.catalogStatus === DiscoveryService.Error ? (card ? card.errorMessage : service.errors[DiscoveryService.FreeListen]) : ""
    // Use unfiltered row count for the toolbar so a search with no matches
    // keeps the search box reachable.
    readonly property bool hasResult: page.collection.totalCount > 0
    readonly property bool searching: page.collection.query.trim().length > 0
    function refresh(): void {
        // Clear the writable query property before refreshing.
        // setQuery is not a QML-invokable method.
        page.collection.query = "";
        if (page.feed)
            page.feed.refresh();
        else if (page.card)
            page.service.refreshCard(page.parentCard.key);
        else
            page.service.loadFreeListen();
    }
    // Open at the pointer or trailing action edge in scene coordinates.
    // Keep the target row highlighted until the menu closes.
    property string menuSongId: ""
    function openSongMenu(id: string, sceneX: real, sceneY: real): void {
        page.menuSongId = id;
        songMenuOwner.open({
            songId: id,
            x: sceneX,
            y: sceneY
        });
    }
    Component.onCompleted: if (card && !feed)
        service.activateCard(parentCard.key, pageActive)
    Component.onDestruction: if (card && !feed)
        service.activateCard(parentCard.key, false)
    onPageActiveChanged: {
        if (card && !feed)
            service.activateCard(parentCard.key, pageActive);
        if (!pageActive) {
            songMenuOwner.close();
            batchOwner.close();
        }
    }

    Component {
        id: heading
        SongDetailHeader {
            id: freeListenHeader
            heading: page.feed ? page.feed.title : page.card ? page.card.title : qsTr("免费听")
            typeLabel: page.card ? "RECOMMEND" : "FREE"
            subtitle: page.feed ? page.feed.subtitle : page.card ? page.card.subtitle : qsTr("概念版免费听推荐流，跟着推着听")
            day: ""
            playable: page.collection.count > 0
            resourceActive: page.pageActive
            scrollTop: catalog.scrollTop
            coverComponent: Component {
                FreeListenCover {
                    cornerRadius: Theme.mediaRadius / freeListenHeader.coverScale
                }
            }
            secondaryDetailsComponent: Component {
                Flow {
                    objectName: "freeListenDetailMetadata"
                    spacing: 8
                    EchoButtonContent {
                        objectName: "freeListenDetailCount"
                        visible: !page.loading
                        width: Math.min(parent.width, implicitWidth + 4)
                        height: implicitHeight
                        horizontalAlignment: Qt.AlignLeft
                        glyph: "play"
                        glyphSize: 12
                        spacing: 6
                        lineHeight: 16.5
                        text: qsTr("%1 首歌曲").arg(page.collection.totalCount)
                        font: Theme.font(11, Theme.semiboldWeight)
                        color: Theme.secondaryText
                    }
                }
            }
            onPlayRequested: page.actions.play()
            onBatchRequested: batchOwner.open()
        }
    }

    SongCatalogView {
        id: catalog
        anchors.fill: parent
        collection: page.collection
        actions: page.actions
        headerComponent: heading
        songTabLabel: qsTr("歌曲")
        menuSongId: page.menuSongId
        showSortHeader: false
        showToolbar: page.newSongs || page.hasResult
        showSongTab: !page.newSongs
        extraTabs: page.newSongs ? newSongTabs : null
        scrollStateKey: page.newSongs ? "new-song-tab-" + page.card.tab : "page-scroll"
        loading: page.loading
        hasMore: !page.searching && (page.feed ? page.feed.hasMore : page.newSongs && page.card.hasMore)
        loadingMore: page.feed ? page.feed.loadingMore : page.newSongs && page.card.loadingMore
        onLoadMoreRequested: if (page.feed)
            page.feed.loadMore()
        else if (page.newSongs)
            page.card.loadMore()
        errorMessage: page.errorMessage
        resourceActive: page.pageActive
        emptyComponent: emptyCard
        onRetryRequested: page.feed ? page.feed.retry() : page.newSongs ? page.card.retryPage() : page.refresh()
        onMoreRequested: (id, sceneX, sceneY) => page.openSongMenu(id, sceneX, sceneY)
    }

    Component {
        id: newSongTabs
        EchoDetailTabs {
            objectName: "newSongTabs"
            implicitHeight: 56
            labels: [qsTr("全部"), qsTr("华语"), qsTr("欧美"), qsTr("韩国"), qsTr("日本")]
            counts: page.card.tabCounts
            objectNames: ["newSongTabAll", "newSongTabChinese", "newSongTabWestern", "newSongTabKorean", "newSongTabJapanese"]
            currentIndex: page.card.tab
            onPicked: index => page.card.selectTab(index)
        }
    }

    // Page-specific empty card; other catalog pages keep the shared default.
    Component {
        id: emptyCard
        Item {
            objectName: "freeListenEmptyState"
            implicitHeight: 240
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(420, Math.max(0, parent.width - 48))
                spacing: 0
                EchoIcon {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 34
                    Layout.preferredHeight: 34
                    name: "music-discount"
                    color: Theme.iconSecondary
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 14
                    text: page.searching ? qsTr("未找到相关歌曲") : page.errorMessage.length > 0 ? (page.card ? qsTr("暂时无法加载推荐内容") : qsTr("暂时无法加载免费听推荐")) : qsTr("这次没拿到推荐内容")
                    color: Theme.text
                    font: Theme.font(14, Theme.semiboldWeight)
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 6
                    Layout.fillWidth: true
                    visible: !page.searching && !page.card
                    text: page.errorMessage.length > 0 ? qsTr("内容还没能加载出来，请稍后重试。") : qsTr("免费听来自概念版接口，返回空列表时通常是上游临时不可用，稍后重试即可。")
                    color: Theme.secondaryText
                    font: Theme.font(12, Theme.regularWeight)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
                EchoSoftButton {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 20
                    visible: !page.searching && !page.card && page.errorMessage.length > 0
                    text: qsTr("重试")
                    glyph: "refresh"
                    onClicked: page.refresh()
                }
            }
        }
    }

    EchoPopupLoader {
        id: batchOwner
        objectName: "freeListenBatchDrawerOwner"
        hostItem: page
        sourceComponent: Component {
            SongCatalogBatchDrawer {
                actions: page.actions
                collection: page.collection
                uiScale: page.settings.uiScale
            }
        }
    }

    EchoPopupLoader {
        id: songMenuOwner
        objectName: "freeListenSongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.settings.uiScale
                commands: page.actions
                onClosed: page.menuSongId = ""
            }
        }
    }
}
