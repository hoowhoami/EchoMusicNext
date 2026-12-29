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
    required property DetailsService service
    readonly property SongDetailContext detail: service.songFor(context)
    readonly property bool music: !context.query.type || context.query.type === "music"
    readonly property bool commentTab: context.name === "song-comments" || !music
    readonly property bool canViewComments: !commentTab && (detail.songId.length > 0 || detail.songHash.length > 0)
    objectName: "songDetailPage"
    function viewComments(): void {
        if (!pageActive || !canViewComments)
            return;
        const query = Object.assign({}, context.query, {
            type: "music",
            hash: detail.songHash,
            mixSongId: detail.songId,
            title: detail.detail.title || "",
            artist: detail.detail.artist || "",
            album: detail.detail.album || "",
            cover: detail.detail.cover_url || ""
        });
        router.navigate("song-comments", query, detail.songId || detail.songHash);
    }
    function countText(value: var): string {
        if (value === undefined || value === null || !Number.isFinite(Number(value)))
            return "—";
        const number = Number(value);
        return number < 10000 ? String(number) : (number / 10000).toFixed(number >= 100000 ? 0 : 1).replace(/\.0$/, "") + "w";
    }
    function syncCommentTab(): void {
        const tabs = ["all", "classify", "hotword", "hot", "new"];
        const index = tabs.indexOf(String(context.query.commentTab || "all"));
        if (index >= 0 && detail.comments.tab !== index)
            detail.comments.tab = index;
    }
    Component.onCompleted: syncCommentTab()
    Connections {
        target: page.context
        function onQueryChanged(): void {
            page.syncCommentTab();
        }
    }
    EchoPageScrollContainer {
        id: viewport
        anchors.fill: parent
        pageActive: page.pageActive
        backToTopThreshold: 360
        scrollView: comments.listView
        stickyHeaders: [header]
        CommentsView {
            id: comments
            contentInset: Theme.pageHorizontalInset
            anchors.fill: parent
            controller: page.detail.comments
            pageContainer: viewport
            topMargin: heading.expandedHeight + (page.commentTab ? 2 : 20)
            sectionTopMargin: 8
            showComments: page.commentTab
            showSections: page.music
            onSectionPicked: index => page.router.replaceQuery(Object.assign({}, page.context.query, {
                    commentTab: ["all", "classify", "hotword", "hot", "new"][index]
                }))
            resourceActive: page.pageActive
            uiScale: page.settings.uiScale
            detailContent: Component {
                SongDetailContent {
                    width: comments.listView.width
                    detail: page.detail
                    router: page.router
                    resourceActive: page.pageActive
                }
            }
        }
        EchoPageStickyHeader {
            id: header
            objectName: "songPageHeader"
            container: viewport
            flowPosition: 0
            height: heading.implicitHeight
            SongDetailHeader {
                id: heading
                uiScale: page.settings.uiScale
                anchors.fill: parent
                heading: page.detail.detail.title || (page.music ? qsTr("歌曲") : qsTr("评论"))
                typeLabel: page.commentTab ? "COMMENT" : "SONG"
                subtitle: page.detail.detail.artist || ""
                scrollTop: viewport.scrollTop
                resourceActive: page.pageActive
                loading: page.detail.loading && !String(page.detail.detail.title || "").length
                readonly property bool hasSong: page.detail.songs.count > 0
                playable: hasSong && !page.detail.loading
                showBatchAction: false
                showPlaybackActions: page.music
                coverComponent: Component {
                    EchoCover {
                        source: page.detail.detail.cover_url || ""
                        resourceActive: page.pageActive
                        cornerRadius: Theme.mediaRadius / heading.coverScale
                        EchoCoverPreviewButton {
                            previewTitle: qsTr("歌曲封面")
                            enabled: !heading.loading
                            uiScale: heading.uiScale
                        }
                    }
                }
                detailsComponent: Component {
                    Item {
                        id: identityFrame
                        implicitWidth: artistNames.implicitWidth + (albumLink.visible ? Math.ceil(albumLink.implicitWidth) + (identitySeparator.visible ? identitySeparator.implicitWidth + 16 : 0) : 0)
                        implicitHeight: Math.max(artistNames.implicitHeight, albumLink.implicitHeight)
                        // Album readability is independent of the number of artists.
                        // Short names fit fully; long albums keep their own bounded slot.
                        readonly property real albumBudget: albumLink.visible ? Math.min(Math.ceil(albumLink.implicitWidth), Math.max(Math.ceil(singleAlbumMetrics.advanceWidth + albumLink.leftPadding + albumLink.rightPadding), width / 3)) : 0
                        readonly property real artistBudget: Math.max(0, width - albumBudget - (identitySeparator.visible ? identitySeparator.implicitWidth + 16 : 0))
                        TextMetrics {
                            id: singleAlbumMetrics
                            font: albumLink.font
                            text: qsTr("单曲")
                        }
                        RowLayout {
                            anchors.fill: parent
                            spacing: 0
                            EchoArtistLinks {
                                id: artistNames
                                objectName: "songArtistLink"
                                visible: artists.length > 0
                                availableWidth: identityFrame.artistBudget
                                Layout.preferredWidth: Math.ceil(contentWidth)
                                Layout.maximumWidth: Math.ceil(contentWidth)
                                Layout.minimumWidth: 0
                                artists: page.detail.artistLinks
                                font: Theme.font(13, Theme.semiboldWeight)
                                color: Theme.accentText
                                lineHeight: 20
                                requireCompleteName: true
                                resourceActive: page.pageActive
                                onArtistRequested: id => page.router.navigate("artist-detail", {}, id)
                            }
                            EchoTextTagRow {
                                id: identitySeparator
                                visible: page.music && artistNames.visible
                                Layout.leftMargin: 8
                                text: "•"
                                font: Theme.font(13, Theme.semiboldWeight)
                                lineHeight: 20
                                color: Theme.secondaryText
                            }
                            Item {
                                id: albumSlot
                                Layout.leftMargin: identitySeparator.visible ? 8 : 0
                                Layout.preferredWidth: identityFrame.albumBudget
                                Layout.minimumWidth: identityFrame.albumBudget
                                Layout.maximumWidth: identityFrame.albumBudget
                                implicitWidth: Math.ceil(albumLink.implicitWidth)
                                implicitHeight: albumLink.implicitHeight
                                visible: page.music
                                EchoSoftButton {
                                    id: albumLink
                                    objectName: "songAlbumLink"
                                    readonly property EchoButtonContent labelContent: contentItem as EchoButtonContent
                                    anchors.fill: parent
                                    text: page.detail.detail.album || qsTr("单曲")
                                    plain: true
                                    leftPadding: 0
                                    rightPadding: 0
                                    implicitHeight: 20
                                    font: Theme.font(13, Theme.semiboldWeight)
                                    foreground: enabled ? Theme.accentText : Theme.secondaryText
                                    enabled: page.detail.albumNavigationId.length > 0
                                    onClicked: page.router.navigate("album-detail", {}, page.detail.albumNavigationId)
                                }
                                HoverHandler {
                                    id: albumHover
                                }
                                EchoToolTip {
                                    objectName: "songAlbumToolTip"
                                    parent: albumSlot
                                    requestedVisible: albumHover.hovered && albumLink.labelContent !== null && albumLink.labelContent.truncated
                                    text: albumLink.text
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                            }
                        }
                    }
                }
                secondaryDetailsComponent: Component {
                    Flow {
                        objectName: "songHeaderMetadata"
                        visible: page.music
                        spacing: 8
                        EchoTextTagRow {
                            text: qsTr("%1 收藏").arg(page.countText(page.detail.detail.favorite_count))
                            font: Theme.font(11, Theme.semiboldWeight)
                            lineHeight: 20
                            color: Theme.secondaryText
                            EchoTextTagRow {
                                text: "•"
                                font: Theme.font(11, Theme.semiboldWeight)
                                lineHeight: 20
                                color: Theme.secondaryText
                            }
                        }
                        EchoSoftButton {
                            objectName: "songCommentsLink"
                            readonly property string countLabel: page.countText(page.detail.detail.comment_count)
                            text: enabled && countLabel === "—" ? qsTr("查看评论") : qsTr("%1 评论").arg(countLabel)
                            Accessible.name: enabled && countLabel !== "—" ? qsTr("查看评论，共 %1 条").arg(countLabel) : text
                            enabled: page.canViewComments
                            plain: true
                            opacity: 1
                            leftPadding: 0
                            implicitHeight: 20
                            font: Theme.font(11, Theme.semiboldWeight)
                            foreground: enabled ? Theme.accentText : Theme.secondaryText
                            glyph: enabled ? "chevron-right" : ""
                            glyphSize: 12
                            glyphAfterText: true
                            onClicked: page.viewComments()
                        }
                    }
                }
                additionalActions: Component {
                    RowLayout {
                        spacing: 8
                        EchoSoftButton {
                            display: heading.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                            text: qsTr("添加到")
                            glyph: "list"
                            enabled: heading.playable
                            onClicked: page.detail.actions.addSong(page.detail.songId)
                        }
                        EchoSoftButton {
                            display: heading.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                            text: qsTr("分享")
                            glyph: "share"
                            enabled: heading.hasSong
                            onClicked: page.detail.actions.shareSong(page.detail.songId)
                        }
                    }
                }
                collapsedActions: Component {
                    RowLayout {
                        visible: page.music
                        spacing: 8
                        EchoIconButton {
                            objectName: "songAddCollapsed"
                            text: qsTr("添加到")
                            glyph: "list"
                            enabled: heading.playable
                            onClicked: page.detail.actions.addSong(page.detail.songId)
                        }
                        EchoIconButton {
                            objectName: "songCommentsCollapsed"
                            visible: page.canViewComments
                            text: qsTr("查看评论")
                            glyph: "message-circle"
                            onClicked: page.viewComments()
                        }
                        EchoIconButton {
                            objectName: "songShareCollapsed"
                            text: qsTr("分享")
                            glyph: "share"
                            enabled: heading.hasSong
                            onClicked: page.detail.actions.shareSong(page.detail.songId)
                        }
                    }
                }
                onPlayRequested: page.detail.actions.play()
            }
        }
    }
}
