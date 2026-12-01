pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music

// History header with themed artwork, count and clear action.
// The page owns tab routes and content.
SongDetailHeader {
    id: header
    required property HistoryService service
    property bool showStatsShare: false
    property string descriptionText: qsTr("记录过往播放轨迹，快速回溯曾听过的歌曲与内容。")
    property SongCatalogModel collection: service.songs
    signal shareRequested
    heading: qsTr("播放历史")
    typeLabel: "HISTORY"
    playable: header.collection.count > 0
    coverComponent: Component {
        ThemedIconCover {
            cornerRadius: Theme.mediaRadius / header.coverScale
            resourceActive: header.resourceActive
            iconPath: "M3 12a9 9 0 1 0 18 0a9 9 0 0 0-18 0M12 7v5l3 3"
        }
    }
    // Place the explanatory line before the song count.
    detailsComponent: Component {
        EchoTextTagRow {
            objectName: "historyDescription"
            text: header.descriptionText
            color: Theme.secondaryText
            font: Theme.font(13, Theme.semiboldWeight)
            fillTextWidth: true
        }
    }
    secondaryDetailsComponent: Component {
        EchoTextTagRow {
            objectName: "historySongCount"
            text: qsTr("%1 首歌曲").arg(header.collection.totalCount)
            color: Theme.secondaryText
            font: Theme.font(11, Theme.semiboldWeight)
            fillTextWidth: true
        }
    }
    additionalActions: Component {
        RowLayout {
            EchoSoftButton {
                objectName: "historyStatsShareAction"
                visible: header.showStatsShare
                text: qsTr("分享")
                glyph: "share"
                enabled: !header.service.statsShare.busy
                onClicked: header.shareRequested()
            }
        }
    }
    collapsedActions: Component {
        RowLayout {
            EchoIconButton {
                objectName: "historyStatsShareCollapsed"
                visible: header.showStatsShare
                glyph: "share"
                text: qsTr("分享")
                enabled: !header.service.statsShare.busy
                onClicked: header.shareRequested()
            }
        }
    }
}
