pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme

Item {
    id: loading
    required property var routeQuery
    clip: true
    SongListGeometry {
        id: loadingGeometry
    }
    ColumnLayout {
        x: Theme.pageHorizontalInset
        y: 24
        width: Math.max(0, loading.width - Theme.pageHorizontalInset * 2)
        spacing: 16
        Label {
            Layout.fillWidth: true
            text: qsTr("搜索")
            elide: Text.ElideRight
            color: Theme.text
            font: Theme.font(24, Theme.boldWeight)
        }
        EchoSkeleton {
            Layout.preferredWidth: Math.min(260, parent.width)
            Layout.preferredHeight: 16
            variant: EchoSkeleton.Text
        }
        SearchResultsSkeleton {
            objectName: "searchRouteResultsSkeleton"
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            geometry: loadingGeometry
            songs: !loading.routeQuery.tab || loading.routeQuery.tab === "song" || loading.routeQuery.tab === "lyric"
            video: loading.routeQuery.tab === "mv"
            lyricColumn: loading.routeQuery.tab === "lyric"
            showAlbum: loading.width >= 768
        }
    }
}
