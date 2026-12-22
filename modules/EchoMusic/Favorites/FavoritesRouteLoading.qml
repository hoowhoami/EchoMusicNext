pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music
import EchoMusic.Controls
import QtQuick.Controls.Basic

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    id: favoritesLoading
    typeLabel: "FAVORITES"
    subtitle: qsTr("集中管理收藏的歌曲、歌手、用户、专辑、有声与视频。")
    tabLabels: [qsTr("歌曲"), qsTr("歌手"), qsTr("用户"), qsTr("专辑"), qsTr("有声"), qsTr("视频")]
    currentTab: Math.max(0, ["songs", "singers", "users", "albums", "audiobooks", "videos"].indexOf(routeQuery.tab || "songs"))
    heading: qsTr("我最喜爱")
    showBatchAction: true
    showSearch: true
    showLocate: true
    searchPlaceholder: [qsTr("搜索歌曲..."), qsTr("搜索歌手..."), qsTr("搜索用户..."), qsTr("搜索专辑..."), qsTr("搜索有声..."), qsTr("搜索视频...")][currentTab]
    listTools: cards ? cardSort : classification
    Component {
        id: cardSort
        EchoSelect {
            implicitWidth: 110
            model: [qsTr("默认排序")]
        }
    }
    Component {
        id: classification
        EchoSoftButton {
            text: qsTr("智能分类")
            display: favoritesLoading.width < 600 ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
            glyph: "filter"
            leftPadding: favoritesLoading.width < 430 ? 5 : EchoControlSize.buttonPaddingFor(size)
        }
    }
    cards: ["singers", "users", "albums", "audiobooks", "videos"].indexOf(routeQuery.tab) >= 0
    artistCards: routeQuery.tab === "singers" || routeQuery.tab === "users"
    videoCards: routeQuery.tab === "videos"
}
