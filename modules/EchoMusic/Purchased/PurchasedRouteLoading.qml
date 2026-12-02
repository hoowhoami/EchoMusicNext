pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    heading: qsTr("已购音乐")
    cards: routeQuery.tab === "albums"
}
