pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme
import EchoMusic.Details
import EchoMusic.Library

RoutePage {
    id: page
    required property PlaylistDetailService service
    readonly property PlaylistDetailContext detail: service.contextFor(context)
    readonly property bool commentsActive: String(context.query.tab || "songs") === "comments"
    objectName: "playlistDetailPage"
    onPageActiveChanged: if (!pageActive) {
        batchOwner.close();
        introOwner.close();
        songMenuOwner.close();
        orderDialogOwner.close();
        editDialogOwner.close();
        removeDialogOwner.close();
    }
    // Open at the pointer or keyboard-reported row edge in scene coordinates.
    // Keep the target row highlighted until the menu closes.
    property string menuSongId: ""
    // One open command's local target survives the mutation's synchronous
    // library/detail invalidation before PlaylistOrderModel emits saved().
    property real orderTargetListId: 0
    function showSongMenu(id: string, sceneX: real, sceneY: real): void {
        page.menuSongId = id;
        songMenuOwner.open({
            songId: id,
            x: sceneX,
            y: sceneY
        });
    }
    SongCatalogView {
        id: catalog
        anchors.fill: parent
        visible: !initialSkeleton.active
        collection: page.detail.songs
        actions: page.detail.actions
        resourceActive: page.pageActive && visible
        loading: page.detail.loading && !page.detail.songs.totalCount
        loadingMore: page.detail.loading && page.detail.songs.totalCount > 0
        errorMessage: page.detail.errorMessage
        secondaryActive: page.commentsActive
        secondaryTabCount: page.detail.comments.totalText === "—" ? "" : page.detail.comments.totalText
        onTabPicked: index => page.router.replaceQuery(Object.assign({}, page.context.query, {
                tab: index === 0 ? "songs" : "comments"
            }))
        secondaryBody: Component {
            CommentsView {
                contentInset: Theme.pageHorizontalInset
                controller: page.detail.comments
                pageContainer: catalog.pageContainer
                showSections: false
                topMargin: catalog.expandedHeaderHeight + 76
                resourceActive: page.pageActive && page.commentsActive
                uiScale: page.settings.uiScale
                Component.onCompleted: catalog.secondaryView = listView
                Component.onDestruction: if (catalog.secondaryView === listView)
                    catalog.secondaryView = null
            }
        }
        menuSongId: page.menuSongId
        onRetryRequested: page.detail.reload()
        onMoreRequested: (id, sceneX, sceneY) => page.showSongMenu(id, sceneX, sceneY)
        headerComponent: Component {
            PlaylistDetailHeader {
                id: playlistHeader
                uiScale: page.settings.uiScale
                Component {
                    id: orderAction
                    SongSortButton {
                        objectName: "playlistSongSort"
                        detailHeader: playlistHeader
                        onClicked: {
                            page.orderTargetListId = page.detail.orderListId;
                            orderDialogOwner.open({
                                tracksListId: page.orderTargetListId,
                                tracksTitle: page.detail.detail.title || ""
                            });
                        }
                    }
                }
                listTools: !page.commentsActive && page.detail.orderListId > 0 ? orderAction : null
                detailContext: page.detail
                removalAvailable: page.service.libraryController !== null && page.detail.editListId > 0
                removalBusy: page.service.libraryController !== null && page.service.libraryController.busy
                shareFallbackId: page.context.resourceId
                scrollTop: catalog.scrollTop
                showPlaybackActions: !page.commentsActive
                resourceActive: catalog.resourceActive
                onPlayRequested: page.detail.actions.play()
                onBatchRequested: batchOwner.open()
                onIntroRequested: introOwner.open()
                onEditRequested: editDialogOwner.open({
                    cloudId: page.detail.editListId
                })
                onRemoveRequested: removeDialogOwner.open({
                    cloudId: page.detail.editListId,
                    playlistTitle: page.detail.detail.title || "",
                    owned: true
                })
            }
        }
    }
    EchoEnter {
        target: catalog
        active: page.pageActive && !initialSkeleton.active
    }
    Loader {
        id: initialSkeleton
        anchors.fill: parent
        active: page.detail.loading && !page.detail.detail.global_id
        sourceComponent: SongDetailSkeleton {
            routeQuery: page.context.query
            textTabs: ["comments"]
            tabLabels: [qsTr("歌曲"), qsTr("评论")]
            currentTab: page.commentsActive ? 1 : 0
            typeLabel: "PLAYLIST"
            expandedHeight: catalog.expandedHeaderHeight
            resourceActive: page.pageActive
        }
    }
    EchoPopupLoader {
        id: removeDialogOwner
        objectName: "playlistRemoveDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PlaylistRemoveDialog {
                service: page.service.libraryController
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: editDialogOwner
        objectName: "playlistEditDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PlaylistEditDialog {
                editor: page.service.editor
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: orderDialogOwner
        objectName: "playlistOrderDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PlaylistOrderDialog {
                editor: page.service.order
                tracksMode: true
                uiScale: page.settings.uiScale
            }
        }
    }
    Connections {
        target: page.service.order
        enabled: orderDialogOwner.item !== null
        function onSaved(): void {
            if (page.service.order.mode !== 1 || page.service.order.listId !== page.orderTargetListId)
                return;
            page.detail.songs.clearSort();
            page.detail.songs.query = "";
        }
    }
    EchoPopupLoader {
        id: batchOwner
        objectName: "discoveryBatchDrawerOwner"
        hostItem: page
        sourceComponent: Component {
            SongCatalogBatchDrawer {
                id: batch
                actions: page.detail.actions
                collection: page.detail.songs
                uiScale: page.settings.uiScale
                enableRemove: page.detail.orderListId > 0 && page.detail.complete
                removeBusy: page.detail.removeBusy
                removeDialogTitle: qsTr("从歌单移除")
                removeDialogDescription: qsTr("确认从当前歌单移除选中的 %1 首歌曲？此操作无法撤销。").arg(collection.selectedCount)
                removeConfirmLabel: qsTr("确认移除")
                onRemoveConfirmed: ids => {
                    if (page.detail.removeSongs(ids))
                        batch.close();
                }
            }
        }
    }
    EchoPopupLoader {
        id: introOwner
        hostItem: page
        sourceComponent: Component {
            EchoTextDialog {
                id: intro
                heading: qsTr("歌单介绍")
                text: page.detail.detail.description || ""
                preferredWidth: 520
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: songMenuOwner
        objectName: "playlistSongMenuOwner"
        hostItem: page
        sourceComponent: Component {
            SongContextMenu {
                id: songMenu
                parent: Overlay.overlay
                uiScale: page.settings.uiScale
                commands: page.detail.actions
                removeVisible: page.detail.owned
                onRemoveTriggered: page.detail.removeSong(songMenu.songId)
                onClosed: page.menuSongId = ""
            }
        }
    }
}
