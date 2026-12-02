pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    typeLabel: "PURCHASED"
    subtitle: qsTr("浏览您已购买的单曲和专辑，随时畅听。")
    coverIconPath: "M6.331 8H17.67a2 2 0 0 1 1.977 2.304l-1.255 8.152A3 3 0 0 1 15.426 21H8.574a3 3 0 0 1-2.965-2.544l-1.255-8.152A2 2 0 0 1 6.331 8M9 11V6a3 3 0 0 1 6 0v5"
    tabLabels: [qsTr("单曲"), qsTr("专辑")]
    currentTab: cards ? 1 : 0
    showSearch: true
    searchPlaceholder: cards ? qsTr("搜索专辑...") : qsTr("搜索歌曲...")
    heading: qsTr("已购音乐")
    cards: routeQuery.tab === "albums"
}
