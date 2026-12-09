pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Pure presentation for RouteHost; no service, request or page-state ownership.
Item {
    id: loading
    property var routeQuery: ({})
    property string subtitle: ""
    property bool resourceActive: visible
    clip: true
    ColumnLayout {
        x: Theme.pageHorizontalInset
        y: 24
        width: Math.max(0, loading.width - Theme.pageHorizontalInset * 2)
        spacing: 32
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            spacing: 5
            Label {
                Layout.fillWidth: true
                text: qsTr("歌曲推荐")
                elide: Text.ElideRight
                font: Theme.spacedFont(24, Theme.semiboldWeight, -.6)
                color: Theme.text
            }
            Label {
                Layout.fillWidth: true
                text: loading.subtitle
                elide: Text.ElideRight
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.secondaryText
            }
        }
        Repeater {
            model: 2
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 32 + 28 + 16 + previews.height
                radius: Theme.cardRadius
                color: Theme.withAlpha(Theme.text, Theme.dark ? .06 : .035)
                EchoSkeleton {
                    x: 16
                    y: 22
                    width: Math.min(180, parent.width - 32)
                    height: 16
                    variant: EchoSkeleton.Text
                    animate: loading.resourceActive
                }
                RecommendationSkeleton {
                    id: previews
                    x: 16
                    y: 60
                    width: Math.max(0, parent.width - 32)
                    height: Math.ceil(6 / songColumns) * 84
                    songColumns: width >= 652 ? 2 : 1
                    resourceActive: loading.resourceActive
                }
            }
        }
    }
}
