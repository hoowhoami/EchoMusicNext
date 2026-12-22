pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Music
import EchoMusic.Theme
import EchoMusic.Search

// Query text and search controls are known before result data is available.
Item {
    id: loading
    required property var routeQuery
    readonly property int kind: Math.max(0, ["song", "album", "author", "special", "lyric", "mv", "audiobook"].indexOf(routeQuery.tab || "song"))
    clip: true
    SongListGeometry {
        id: loadingGeometry
    }
    ColumnLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 0
        SearchHeader {
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            objectNamePrefix: "loading-"
            showPlay: loading.kind === SearchModel.Song || loading.kind === SearchModel.Lyric
            keyword: String(loading.routeQuery.q || "")
        }
        SearchSongToolbar {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.pageHorizontalInset
            Layout.rightMargin: Theme.pageHorizontalInset
            Layout.preferredHeight: implicitHeight
            objectNamePrefix: "loading-"
            service: null
            kind: loading.kind
            geometry: loadingGeometry
            showSongHeader: false
            showAlbum: loading.width >= 768
        }
        SearchResultsSkeleton {
            objectName: "searchRouteResultsSkeleton"
            Layout.fillWidth: true
            Layout.leftMargin: Theme.pageHorizontalInset
            Layout.rightMargin: Theme.pageHorizontalInset
            Layout.preferredHeight: implicitHeight
            geometry: loadingGeometry
            showToolbar: false
            songs: loading.kind === SearchModel.Song || loading.kind === SearchModel.Lyric
            video: loading.kind === SearchModel.Mv
            showAlbum: loading.width >= 768
        }
    }
}
