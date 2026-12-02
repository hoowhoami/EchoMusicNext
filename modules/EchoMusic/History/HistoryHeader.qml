pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music

// History header with themed artwork, count and page actions.
// The page owns tab routes and content.
SongDetailHeader {
    id: header
    required property HistoryService service
    property bool showStatsShare: false
    property string countHint: ""
    property bool countLoading: false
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
        RowLayout {
            spacing: 6
            Item {
                implicitWidth: header.countLoading ? 84 : countLabel.implicitWidth
                implicitHeight: countLabel.implicitHeight
                EchoTextTagRow {
                    id: countLabel
                    objectName: "historySongCount"
                    anchors.fill: parent
                    visible: !header.countLoading
                    text: qsTr("%1 首歌曲").arg(header.collection.totalCount)
                    color: Theme.secondaryText
                    font: Theme.font(11, Theme.semiboldWeight)
                }
                EchoSkeleton {
                    objectName: "historySongCountLoading"
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 12
                    variant: EchoSkeleton.Text
                    visible: header.countLoading
                    animate: header.resourceActive
                }
            }
            Item {
                visible: header.countHint.length > 0
                implicitWidth: 18
                implicitHeight: countLabel.implicitHeight
                EchoIconButton {
                    objectName: "historyCountHint"
                    y: countLabel.firstLineInkCenter - height / 2
                    width: 18
                    height: 18
                    padding: 2
                    visualContentActive: header.resourceActive && visible
                    hoverBackground: false
                    glyph: "info-circle"
                    text: header.countHint
                    foreground: hovered || visualFocus ? Theme.accent : Theme.secondaryText
                }
            }
            Item {
                Layout.fillWidth: true
            }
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
