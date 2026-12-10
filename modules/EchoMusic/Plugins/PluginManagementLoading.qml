pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// The real page owns all models/actions. This construction surface is read-only.
Item {
    id: loading
    property var routeQuery: ({})
    property string directory: ""
    property bool resourceActive: visible
    readonly property bool marketplace: routeQuery.view === "marketplace"
    clip: true
    ColumnLayout {
        x: Theme.pageHorizontalInset
        y: 16
        width: Math.max(0, loading.width - Theme.pageHorizontalInset * 2)
        spacing: 16
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                radius: Theme.controlRadius
                color: Theme.accent
                EchoIcon {
                    anchors.centerIn: parent
                    width: 20
                    height: 20
                    name: "puzzle"
                    color: Theme.accentForeground
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Label {
                    text: qsTr("插件管理")
                    font: Theme.font(18, Theme.boldWeight)
                    color: Theme.text
                    Layout.preferredHeight: 27
                }
                Label {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 18
                    text: loading.directory
                    font: Theme.font(12, Theme.regularWeight)
                    color: Theme.secondaryText
                    elide: Text.ElideRight
                }
            }
        }
        EchoTabBar {
            Layout.preferredWidth: Math.min(280, parent.width)
            contentSpacing: 7
            labelLetterSpacing: 0
            glyphs: ["puzzle", "cloud"]
            labels: [qsTr("已安装"), qsTr("在线插件")]
            counts: ["-", "-"]
            currentIndex: loading.marketplace ? 1 : 0
            enabled: false
        }
        EchoDivider {
            Layout.fillWidth: true
            lineColor: Theme.subtleBorder
        }
        EchoSkeleton {
            Layout.preferredWidth: Math.min(360, parent.width)
            Layout.preferredHeight: 36
            animate: loading.resourceActive
        }
        Label {
            text: loading.marketplace ? qsTr("在线插件") : qsTr("已安装插件")
            font: Theme.font(14, Theme.boldWeight)
            color: Theme.text
        }
        PluginMarketplaceSkeleton {
            Layout.fillWidth: true
            columns: Math.max(1, Math.floor((width + 14) / 314))
            marketplace: loading.marketplace
            resourceActive: loading.resourceActive
        }
    }
}
