pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme

// Purchased songs and albums share underlined count tabs.
// Songs use the shared list; albums use a virtualized grid.
RoutePage {
    id: page
    required property PurchasedService service
    objectName: "purchasedPage"
    readonly property int activeTab: service.tab
    readonly property bool songsTab: page.activeTab === 0
    readonly property real expandedHeaderHeight: 176
    readonly property real toolbarRowHeight: 56
    readonly property real toolbarHeight: page.toolbarRowHeight + (page.songsTab ? 44 : 0)
    property string menuSongId: ""
    property bool songsPositionInitialized: false
    property bool albumsPositionInitialized: false
    property bool contentReady: false
    EchoPageState.properties: ["songsPositionInitialized", "albumsPositionInitialized"]
    function initializePositions(): void {
        if (!contentReady)
            return;
        // The first insertion replaces an empty footer. ListView can preserve
        // that footer's old anchor; the first actual rows must start in view.
        if (!songsPositionInitialized && page.service.songs.count > 0) {
            songsPositionInitialized = true;
            songList.listView.forceLayout();
            if (page.songsTab)
                viewport.resetPosition();
            else
                songList.listView.positionViewAtBeginning();
        }
        if (!albumsPositionInitialized && page.service.albums.count > 0) {
            albumsPositionInitialized = true;
            albumsGrid.forceLayout();
            if (!page.songsTab)
                viewport.resetPosition();
            else
                albumsGrid.positionViewAtBeginning();
        }
    }
    Component.onCompleted: {
        EchoPageState.restore();
        contentReady = true;
        initializePositions();
    }
    Connections {
        target: page.service.songs
        function onChanged(): void {
            page.initializePositions();
        }
    }
    Connections {
        target: page.service.albums
        function onChanged(): void {
            page.initializePositions();
        }
    }
    function showSongMenu(id: string, sceneX: real, sceneY: real): void {
        page.menuSongId = id;
        songMenuOwner.open({
            songId: id,
            x: sceneX,
            y: sceneY
        });
    }
    onPageActiveChanged: if (!pageActive) {
        batchOwner.close();
        songMenuOwner.close();
    }
    EchoPageScrollContainer {
        id: viewport
        anchors.fill: parent
        visible: page.service.signedIn
        pageActive: page.pageActive
        scrollView: page.songsTab ? songList.listView : albumsGrid
        coordinatedViews: [songList.listView, albumsGrid]
        resetViews: [songList.listView, albumsGrid]
        stickyHeaders: [header, toolbar]
        EchoPageStickyHeader {
            id: header
            container: viewport
            flowPosition: 0
            height: (heading.item as Item)?.implicitHeight ?? page.expandedHeaderHeight
            Loader {
                id: heading
                anchors.fill: parent
                sourceComponent: Component {
                    SongDetailHeader {
                        id: purchasedHeader
                        heading: qsTr("已购音乐")
                        typeLabel: "PURCHASED"
                        subtitle: qsTr("浏览您已购买的单曲和专辑，随时畅听。")
                        playable: page.service.songs.count > 0
                        showPlaybackActions: page.songsTab
                        resourceActive: page.pageActive
                        scrollTop: viewport.scrollTop
                        coverComponent: Component {
                            ThemedIconCover {
                                cornerRadius: Theme.mediaRadius / purchasedHeader.coverScale
                                iconPath: "M6.331 8H17.67a2 2 0 0 1 1.977 2.304l-1.255 8.152A3 3 0 0 1 15.426 21H8.574a3 3 0 0 1-2.965-2.544l-1.255-8.152A2 2 0 0 1 6.331 8M9 11V6a3 3 0 0 1 6 0v5"
                            }
                        }
                        secondaryDetailsComponent: Component {
                            Flow {
                                objectName: "purchasedDetailMetadata"
                                spacing: 12
                                EchoButtonContent {
                                    objectName: "purchasedDetailCount"
                                    width: Math.min(parent.width, implicitWidth + 4)
                                    height: implicitHeight
                                    horizontalAlignment: Qt.AlignLeft
                                    glyph: "shopping-bag"
                                    glyphSize: 12
                                    spacing: 6
                                    lineHeight: 16.5
                                    text: qsTr("%1 首歌曲").arg(page.service.songsTotal)
                                    font: Theme.font(11, Theme.semiboldWeight)
                                    color: Theme.secondaryText
                                }
                                Repeater {
                                    model: page.service.albumsTotal > 0 ? [qsTr("%1 张专辑").arg(page.service.albumsTotal)] : []
                                    delegate: EchoTextTagRow {
                                        required property string modelData
                                        objectName: "purchasedDetailMetadataField"
                                        width: Math.min(parent.width, implicitWidth + 4)
                                        height: implicitHeight
                                        text: modelData
                                        lineHeight: 16.5
                                        font: Theme.font(11, Theme.semiboldWeight)
                                        color: Theme.secondaryText
                                    }
                                }
                            }
                        }
                        onPlayRequested: page.service.actions.play()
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
                objectName: "purchasedTabDivider"
                x: Theme.pageHorizontalInset
                y: page.toolbarRowHeight - 1
                width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
                lineColor: Theme.subtleBorder
            }
            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                RowLayout {
                    objectName: "purchasedTabToolbarRow"
                    Layout.fillWidth: true
                    Layout.preferredHeight: page.toolbarRowHeight
                    Layout.minimumHeight: page.toolbarRowHeight
                    Layout.maximumHeight: page.toolbarRowHeight
                    Layout.fillHeight: false
                    Layout.leftMargin: Theme.pageHorizontalInset
                    Layout.rightMargin: Theme.pageHorizontalInset
                    spacing: 8
                    EchoDetailTabs {
                        onReturnRequested: viewport.returnToTop()
                        Layout.preferredHeight: 56
                        labels: [qsTr("单曲"), qsTr("专辑")]
                        // Always show both count badges.
                        counts: [String(page.service.songsTotal), String(page.service.albumsTotal)]
                        objectNames: ["purchasedTabSongs", "purchasedTabAlbums"]
                        currentIndex: page.activeTab
                        onPicked: index => page.service.selectTab(index)
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    EchoTextField {
                        objectName: "purchasedSongFilter"
                        visible: page.songsTab
                        Layout.preferredWidth: 160
                        Layout.minimumWidth: 80
                        placeholderText: qsTr("搜索歌曲...")
                        text: page.service.songs.query
                        clearable: true
                        onTextEdited: page.service.songs.query = text
                    }
                    EchoTextField {
                        objectName: "purchasedAlbumFilter"
                        visible: !page.songsTab
                        Layout.preferredWidth: 160
                        Layout.minimumWidth: 80
                        placeholderText: qsTr("搜索专辑...")
                        text: page.service.albums.query
                        clearable: true
                        onTextEdited: page.service.albums.query = text
                    }
                    SongLocateButton {
                        objectName: "purchasedLocate"
                        visible: page.songsTab
                        onClicked: {
                            const index = page.service.songs.indexOf(page.service.actions.currentTrackId);
                            if (index >= 0)
                                EchoListPositioning.positionIfNeeded(songList.listView, index, ListView.Center, songList.pageContainer);
                        }
                    }
                }
                SongListHeader {
                    visible: page.songsTab
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.pageHorizontalInset
                    Layout.rightMargin: Theme.pageHorizontalInset
                    geometry: songList.geometry
                    sortField: page.service.songs.sortField
                    sortDirection: page.service.songs.sortDirection
                    onSortPicked: field => page.service.songs.toggleSort(field)
                }
            }
        }
        CatalogSongList {
            id: songList
            anchors.fill: parent
            visible: page.songsTab
            collection: page.service.songs
            actions: page.service.actions
            pageContainer: viewport
            contentInset: Theme.pageHorizontalInset
            // Hidden song views retain their own column-header space.
            topMargin: page.expandedHeaderHeight + page.toolbarRowHeight + 44
            loading: page.service.songsLoading && page.service.songs.totalCount === 0
            loadingMore: page.service.songsLoading && page.service.songs.totalCount > 0
            errorMessage: page.service.errorMessage
            resourceActive: page.pageActive && visible
            menuSongId: page.menuSongId
            emptyComponent: purchasedSongEmpty
            onRetryRequested: page.service.loadMore()
            onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        }
        ContentGrid {
            id: albumsGrid
            objectName: "purchasedAlbumsGrid"
            visible: !page.songsTab
            x: Theme.pageHorizontalInset
            width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2 + 20)
            height: parent.height
            topMargin: page.expandedHeaderHeight + page.toolbarRowHeight + 16
            bottomMargin: 48
            pageActive: page.pageActive
            pageContainer: viewport
            sourceModel: page.service.albums
            loadedItemCount: page.service.albums.totalCount
            loading: page.service.albumsLoading && loadedItemCount === 0
            loadingMore: page.service.albumsLoading && loadedItemCount > 0
            hasMore: page.service.hasMore
            errorMessage: page.service.errorMessage
            onLoadMoreRequested: page.service.loadMore()
            navigationAvailable: page.router.available("album-detail")
            onOpenRequested: id => page.router.navigate("album-detail", {}, id)
            footer: Item {
                id: albumsFooter
                width: albumsGrid.width - 20
                readonly property int rows: page.service.albums.count
                // Reserve room for continuation feedback separately from the empty state.
                readonly property bool hasError: page.service.errorMessage.length > 0 && !page.service.albumsLoading
                readonly property bool emptyState: albumsFooter.rows === 0 && albumsGrid.visible && !albumsGrid.loading && !albumsGrid.loadingMore && !albumsGrid.hasMore && !page.service.albums.querying && !hasError
                readonly property bool showMore: page.service.hasMore && !albumsGrid.loading && albumsGrid.visible
                height: albumsFooter.hasError ? 160 : albumsFooter.emptyState ? (albumsFooter.showMore ? 384 : 320) : albumsFooter.rows > 0 && albumsFooter.showMore ? 64 : 0
                ColumnLayout {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 24
                    width: Math.min(420, parent.width - Theme.pageHorizontalInset * 2)
                    visible: albumsFooter.hasError
                    Label {
                        Layout.fillWidth: true
                        text: page.service.errorMessage
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: Theme.secondaryText
                    }
                    EchoSoftButton {
                        objectName: "purchasedAlbumsRetry"
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("重试")
                        onClicked: page.service.loadMore()
                    }
                }
                ColumnLayout {
                    visible: albumsFooter.emptyState
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 56
                    spacing: 0
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        implicitWidth: 64
                        implicitHeight: 64
                        radius: Theme.cardRadius
                        color: Theme.withAlpha(Theme.accent, .1)
                        EchoIcon {
                            anchors.centerIn: parent
                            width: 28
                            height: 28
                            name: "shopping-bag"
                            color: Theme.accentText
                        }
                    }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 16
                        text: page.service.albums.totalCount > 0 && page.service.albums.query.trim().length ? qsTr("未找到匹配专辑") : qsTr("暂无已购专辑")
                        color: Theme.text
                        font: Theme.font(18, Theme.semiboldWeight)
                    }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 8
                        text: page.service.albums.totalCount > 0 && page.service.albums.query.trim().length ? qsTr("试试其它搜索关键词") : qsTr("购买的专辑会展示在这里")
                        color: Theme.secondaryText
                        font: Theme.font(13, Theme.mediumWeight)
                    }
                }
            }
        }
        EchoEnter {
            target: songList
            active: page.pageActive && page.songsTab
        }
        EchoEnter {
            target: albumsGrid
            active: page.pageActive && !page.songsTab
        }
    }
    Component {
        id: purchasedSongEmpty
        Item {
            objectName: "purchasedSongsEmptyState"
            implicitHeight: 320
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(420, Math.max(0, parent.width - Theme.pageHorizontalInset * 2))
                spacing: 0
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 64
                    implicitHeight: 64
                    radius: Theme.cardRadius
                    color: Theme.withAlpha(Theme.accent, .1)
                    EchoIcon {
                        anchors.centerIn: parent
                        width: 28
                        height: 28
                        name: "shopping-bag"
                        color: Theme.accentText
                    }
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 16
                    text: qsTr("暂无已购单曲")
                    color: Theme.text
                    font: Theme.font(18, Theme.semiboldWeight)
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 8
                    text: qsTr("购买的单曲会展示在这里")
                    color: Theme.secondaryText
                    font: Theme.font(13, Theme.mediumWeight)
                }
            }
        }
    }
    // Signed-out state.
    Item {
        anchors.fill: parent
        visible: !page.service.signedIn
        Rectangle {
            anchors.centerIn: parent
            width: 72
            height: 72
            radius: Theme.dialogRadius
            color: Theme.withAlpha(Theme.accent, .1)
            EchoIcon {
                anchors.centerIn: parent
                width: 32
                height: 32
                name: "shopping-bag"
                color: Theme.accentText
            }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.verticalCenter
            anchors.topMargin: 58
            text: qsTr("登录后查看已购音乐")
            color: Theme.text
            font: Theme.font(22, Theme.semiboldWeight)
        }
    }
    EchoPopupLoader {
        id: batchOwner
        objectName: "purchasedBatchDrawerOwner"
        hostItem: page
        sourceComponent: Component {
            SongCatalogBatchDrawer {
                id: batch
                actions: page.service.actions
                collection: page.service.songs
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: songMenuOwner
        objectName: "purchasedSongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.settings.uiScale
                commands: page.service.actions
                onClosed: page.menuSongId = ""
            }
        }
    }
}
