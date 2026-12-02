pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music

// These covers are local themed artwork, independent of the requested catalog.
SongDetailSkeleton {
    id: loading
    property string pageName: ""
    artworkComponent: pageName === "ranking" || pageName === "recommend-songs" ? datedCover : pageName === "free-listen" || pageName === "recommendation-detail" ? giftCover : null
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
