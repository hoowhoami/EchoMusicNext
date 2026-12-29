pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music
import EchoMusic.Playback

// Album header using the shared sliver geometry and album-specific metadata rows.
SongDetailHeader {
    id: header
    required property AlbumDetailContext detailContext
    property bool audiobook: false
    property var router: null
    property string shareId: ""
    readonly property var info: detailContext.detail
    readonly property var artistList: info.artists !== undefined && info.artists !== null ? info.artists : []
    readonly property int songCount: detailContext.songs.totalCount
    readonly property string publishedDate: String(info.published_at || "").trim().split(/[ T]/)[0]
    readonly property string releaseText: publishedDate.length > 0 ? publishedDate + qsTr(" 发行") : ""
    readonly property string audiobookPublicationText: [publishedDate, String(info.publisher || "").trim()].filter(Boolean).join(" · ")
    readonly property var audiobookCategoryTags: [String(info.category || "")].filter(value => value.length > 0)
    EchoTextInkMetrics {
        id: audiobookPublicationDateMetrics
        font: Theme.font(11, Theme.semiboldWeight)
        text: header.audiobook ? header.publishedDate : ""
    }
    readonly property string language: String(info.language || "").trim()
    readonly property string introText: String(info.summary || "").trim() || String(info.description || "").trim()
    readonly property var metadataTags: {
        const result = [];
        const seen = new Set();
        const add = value => {
            const text = String(value || "").trim();
            if (text.length > 0 && !seen.has(text)) {
                seen.add(text);
                result.push(text);
            }
        };
        add(header.language);
        const tags = header.info.tags;
        if (tags && tags.length > 0) {
            for (let i = 0; i < tags.length; ++i)
                add(tags[i]);
        }
        return result;
    }
    readonly property var metadataTagObjectNames: {
        const names = [];
        let tagIndex = 0;
        for (let i = 0; i < header.metadataTags.length; ++i) {
            if (i === 0 && header.language.length > 0 && header.metadataTags[i] === header.language)
                names.push("albumLanguage");
            else
                names.push("albumTag-" + (tagIndex++));
        }
        return names;
    }
    // Artist links require an ID and an available target route.
    // Track registry changes because plugins can register pages.
    property bool artistNavigation: false
    function refreshArtistNavigation(): void {
        header.artistNavigation = !!(header.router && header.router.available("artist-detail"));
    }
    Component.onCompleted: refreshArtistNavigation()
    Connections {
        target: header.router
        ignoreUnknownSignals: true
        function onRegistryChanged(): void {
            header.refreshArtistNavigation();
        }
    }
    additionalActions: Component {
        RowLayout {
            spacing: 8
            EchoSoftButton {
                objectName: "detailCollectButton"
                visible: header.detailContext.collectionAvailable
                text: header.detailContext.collected ? qsTr("已收藏") : qsTr("收藏")
                glyph: header.detailContext.collected ? "heart-filled" : "heart"
                accent: header.detailContext.collected
                enabled: !header.detailContext.collectionBusy
                onClicked: header.detailContext.toggleCollection()
            }

            EchoSoftButton {
                objectName: "detailShareButton"
                visible: !!header.detailContext.actions.sharing
                text: qsTr("分享")
                glyph: "share"
                onClicked: header.detailContext.actions.sharing.shareAlbum(header.shareId, String(header.info.title || ""))
            }
        }
    }
    collapsedActions: Component {
        RowLayout {
            spacing: 8
            EchoIconButton {
                objectName: "detailCollectCollapsed"
                visible: header.detailContext.collectionAvailable
                text: header.detailContext.collected ? qsTr("取消收藏") : qsTr("收藏")
                tooltipText: text
                glyph: header.detailContext.collected ? "heart-filled" : "heart"
                foreground: header.detailContext.collected ? Theme.accentText : Theme.iconMain
                enabled: !header.detailContext.collectionBusy
                onClicked: header.detailContext.toggleCollection()
            }

            EchoIconButton {
                objectName: "detailShareCollapsed"
                visible: !!header.detailContext.actions.sharing
                text: qsTr("分享")
                glyph: "share"
                onClicked: header.detailContext.actions.sharing.shareAlbum(header.shareId, String(header.info.title || ""))
            }
        }
    }
    heading: header.info.title || (header.audiobook ? qsTr("有声") : qsTr("专辑"))
    typeLabel: header.audiobook ? "AUDIOBOOK" : "ALBUM"
    alwaysShowIntro: !header.audiobook
    description: header.introText
    playable: header.detailContext.songs.count > 0
    loading: header.detailContext.detailLoading && !header.info.id
    coverComponent: Component {
        PlaybackAlbumCover {
            objectName: "albumDetailCover"
            coverScope: "cover"
            playback: header.detailContext.playback
            albumController: header.detailContext.artwork
            allowVideo: !header.audiobook && header.progress < .72
            source: header.info.cover_url || ""
            resourceActive: header.resourceActive
            cornerRadius: Theme.mediaRadius / header.coverScale
            placeholderGlyph: "vinyl"
            EchoCoverPreviewButton {
                previewTitle: header.audiobook ? qsTr("有声封面") : qsTr("专辑封面")
                enabled: !header.loading
                uiScale: header.uiScale
            }
        }
    }
    uniformMetadataRows: true
    detailsComponent: Component {
        DetailMetadataRow {
            authors: header.artistList
            avatarSource: header.artistList.length > 0 ? header.artistList[0].avatar_url || "" : ""
            secondaryText: header.audiobook ? header.audiobookPublicationText : header.releaseText
            secondaryMinimumWidth: header.audiobook ? Math.ceil(audiobookPublicationDateMetrics.naturalWidth) : -1
            labels: header.audiobook ? header.audiobookCategoryTags.concat(String(header.info.language || "").length > 0 ? [String(header.info.language)] : []) : header.metadataTags
            authorLinks: header.artistNavigation
            compact: header.width < 680
            resourceActive: header.resourceActive
            rowObjectName: "albumArtistRow"
            avatarObjectName: "albumArtistAvatar"
            authorObjectName: "albumArtistLink"
            secondaryObjectName: "albumPublishLine"
            labelsObjectName: "albumCategoryLine"
            labelObjectName: header.audiobook ? "albumCategoryTag" : "albumTag"
            labelObjectNames: header.audiobook ? (header.audiobookCategoryTags.length > 0 ? ["albumCategoryTag", "albumLanguage"] : ["albumLanguage"]) : header.metadataTagObjectNames
            onAuthorActivated: id => header.router.navigate("artist-detail", {}, id)
        }
    }
    secondaryDetailsComponent: null
    descriptionLeadingComponent: Component {
        EchoTextTagRow {
            objectName: "albumSongCount"
            alignFontBaseline: true
            text: header.audiobook ? qsTr("%1 集").arg(header.songCount) : qsTr("%1 首歌曲").arg(header.songCount)
            color: Theme.secondaryText
            font: Theme.font(11, Theme.semiboldWeight)
            lineHeight: 20
        }
    }
}
