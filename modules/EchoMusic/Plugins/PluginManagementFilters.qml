pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Known marketplace controls share wrapping and dimensions before data arrives.
Flow {
    id: filters
    property bool compactLayout: false
    property bool interactive: true
    property string searchText: ""
    property var sourceOptions: []
    property var sourceValue: ""
    property bool updateVisible: false
    property bool updating: false
    property bool busy: false
    property bool catalogLoading: false
    property string updateLabel: ""
    signal searchEdited(string text)
    signal sourceEdited(var value)
    signal sourcesRequested
    signal updateRequested
    spacing: 10
    EchoTextField {
        objectName: "pluginMarketplaceSearch"
        width: filters.compactLayout ? parent.width : Math.min(352, parent.width)
        enabled: filters.interactive
        clearable: true
        placeholderText: qsTr("搜索插件、作者或标签")
        text: filters.searchText
        onTextEdited: filters.searchEdited(text)
    }
    RowLayout {
        width: filters.compactLayout ? parent.width : Math.min(318, parent.width)
        spacing: 10
        EchoSelect {
            objectName: "pluginMarketplaceSource"
            Layout.preferredWidth: parent.width - 46
            enabled: filters.interactive
            options: filters.sourceOptions
            value: filters.sourceValue
            placeholder: qsTr("全部源")
            Accessible.name: qsTr("筛选插件源")
            onValueEdited: nextValue => filters.sourceEdited(nextValue)
        }
        PluginActionButton {
            objectName: "pluginSourceManage"
            iconOnly: true
            glyph: "cloud"
            text: qsTr("管理插件源")
            tooltipText: text
            enabled: filters.interactive
            onClicked: filters.sourcesRequested()
        }
    }
    PluginActionButton {
        objectName: "pluginUpdateAll"
        visible: filters.updateVisible
        accent: true
        implicitHeight: 36
        leftPadding: 16
        rightPadding: 16
        font: Theme.font(12, Theme.blackWeight)
        text: filters.updateLabel
        glyph: "arrow-bar-down"
        loading: filters.updating
        enabled: filters.interactive && !filters.busy && !filters.catalogLoading
        onClicked: filters.updateRequested()
    }
}
