pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Music

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    heading: qsTr("我最喜爱")
    cards: ["singers", "users", "albums", "videos"].indexOf(routeQuery.tab) >= 0
    artistCards: routeQuery.tab === "singers" || routeQuery.tab === "users"
    videoCards: routeQuery.tab === "videos"
}
