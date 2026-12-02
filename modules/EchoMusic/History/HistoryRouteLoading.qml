pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Music

// Decorative only. Query values select the existing shared loading recipe;
// the real page and its service retain all data and request ownership.
SongDetailSkeleton {
    heading: routeQuery.tab === "rank" ? qsTr("听歌排行") : qsTr("播放历史")
    typeLabel: "HISTORY"
    subtitle: routeQuery.tab === "rank" ? qsTr("酷狗云端听歌排行") : routeQuery.tab === "stats" ? qsTr("统计仅包含本机记录的播放次数与收听时长。") : qsTr("本机与云端记录合并，按最近播放时间展示。")
    coverIconPath: "M3 12a9 9 0 1 0 18 0a9 9 0 0 0-18 0M12 7v5l3 3"
    tabLabels: [qsTr("最近播放"), qsTr("听歌排行"), qsTr("本机统计")]
    currentTab: routeQuery.tab === "rank" ? 1 : routeQuery.tab === "stats" ? 2 : 0
    showSearch: routeQuery.tab !== "stats"
    showColumnHeader: routeQuery.tab !== "stats"
    showPlaybackActions: routeQuery.tab !== "stats"
    secondaryActionText: routeQuery.tab === "stats" ? qsTr("分享") : ""
    secondaryActionGlyph: "share"
    rankPeriod: routeQuery.tab === "rank"
    trailingLabel: rankPeriod ? qsTr("听歌次数") : qsTr("时长")
    trailingSortable: !rankPeriod
    bodyComponent: routeQuery.tab === "stats" ? statsBody : null
    Component {
        id: statsBody
        ColumnLayout {
            spacing: 24
            EchoSkeleton {
                Layout.fillWidth: true
                Layout.preferredHeight: 220
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 24
                EchoSkeleton {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                }
                EchoSkeleton {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                }
            }
        }
    }
}
