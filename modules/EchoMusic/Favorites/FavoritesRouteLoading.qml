pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    typeLabel: "FAVORITES"
    subtitle: qsTr("集中管理收藏的歌曲、歌手、用户、专辑、有声与视频。")
    tabLabels: [qsTr("歌曲"), qsTr("歌手"), qsTr("用户"), qsTr("专辑"), qsTr("有声"), qsTr("视频")]
    currentTab: Math.max(0, ["songs", "singers", "users", "albums", "audiobooks", "videos"].indexOf(routeQuery.tab || "songs"))
    heading: qsTr("我最喜爱")
    cards: ["singers", "users", "albums", "audiobooks", "videos"].indexOf(routeQuery.tab) >= 0
    artistCards: routeQuery.tab === "singers" || routeQuery.tab === "users"
    videoCards: routeQuery.tab === "videos"
}
