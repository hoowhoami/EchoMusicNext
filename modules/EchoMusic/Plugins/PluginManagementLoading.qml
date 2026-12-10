pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Read-only construction chrome shares the production layout and owns no models.
Item {
    id: loading
    property var routeQuery: ({})
    property string directory: ""
    property bool resourceActive: visible
    readonly property bool marketplace: routeQuery.view === "marketplace"
    clip: true
    PluginManagementHeader {
        id: header
        width: parent.width
        directory: loading.directory
        marketplace: loading.marketplace
        interactive: false
        resourceActive: loading.resourceActive
    }
    ColumnLayout {
        x: Theme.pageHorizontalInset
        y: header.height + 20
        width: Math.max(0, loading.width - Theme.pageHorizontalInset * 2)
        spacing: 14
        Loader {
            Layout.fillWidth: true
            Layout.preferredHeight: item ? (item as Item).implicitHeight : 0
            active: loading.marketplace
            visible: active
            sourceComponent: PluginManagementFilters {
                compactLayout: header.compactLayout
                interactive: false
            }
        }
        RowLayout {
            objectName: "pluginCatalogHeading"
            Layout.fillWidth: true
            Layout.preferredHeight: 21
            Label {
                text: loading.marketplace ? qsTr("在线插件") : qsTr("已安装插件")
                font: Theme.font(14, Theme.boldWeight)
                color: Theme.text
            }
            Item {
                Layout.fillWidth: true
            }
        }
        PluginMarketplaceSkeleton {
            Layout.fillWidth: true
            columns: Math.max(1, Math.floor((width + 14) / 314))
            marketplace: loading.marketplace
            resourceActive: loading.resourceActive
        }
    }
}
