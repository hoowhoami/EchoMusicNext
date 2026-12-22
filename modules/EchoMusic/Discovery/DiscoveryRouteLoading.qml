pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music
import EchoMusic.Controls

// These covers are local themed artwork, independent of the requested catalog.
SongDetailSkeleton {
    id: loading
    property string pageName: ""
    listTools: pageName === "ranking" ? rankAction : null
    additionalActions: pageName === "recommend-songs" ? historyAction : null
    Component {
        id: rankAction
        EchoFilterButton {
            objectName: "loading-discoveryChooseRank"
            text: qsTr("排行榜选择")
        }
    }
    Component {
        id: historyAction
        EchoSelect {
            implicitWidth: 140
            displayText: qsTr("历史推荐")
        }
    }
    artworkComponent: pageName === "ranking" || pageName === "recommend-songs" ? datedCover : pageName === "new-song" || pageName === "recommendation-detail" ? giftCover : null
    Component {
        id: datedCover
        DiscoveryThemedCover {
            ranking: loading.pageName === "ranking"
            day: Qt.formatDate(new Date(), "d")
            resourceActive: loading.resourceActive
        }
    }
    Component {
        id: giftCover
        FreeListenCover {
            resourceActive: loading.resourceActive
        }
    }
}
