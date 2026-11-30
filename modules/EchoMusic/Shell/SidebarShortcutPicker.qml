pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

Item {
    id: popup
    component ShortcutOption: Item {
        id: option
        required property var modelData
        property bool artist: false
        readonly property bool available: modelData.plugin ? popup.layout.entryEnabled(modelData.key) : popup.router.available(modelData.route)
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: artist ? 142 : modelData.resourceId ? Math.max(36, label.implicitHeight) + 20 : Math.max(23, label.implicitHeight) + 30
        EchoActionButton {
            id: activate
            objectName: "shortcutCandidate-" + option.modelData.key
            anchors.fill: parent
            enabled: option.available
            hoverEnabled: true
            Accessible.name: option.modelData.title
            onClicked: if (popup.layout.openShortcut(popup.router, option.modelData.key))
                popup.surface.close()
            background: Rectangle {
                radius: Theme.controlRadius
                color: activate.hovered && activate.enabled ? Theme.floating.hover : Theme.floating.mutedSurface
                EchoDashedFrame {
                    anchors.fill: parent
                    solid: true
                    strokeColor: Theme.floating.accent
                    radius: Theme.controlRadius
                    thickness: activate.visualFocus ? 2 : 0
                    visible: activate.visualFocus
                }
            }
            contentItem: Item {}
        }
        RowLayout {
            anchors.fill: parent
            anchors.margins: option.modelData.resourceId ? 10 : 15
            spacing: 12
            visible: !option.artist
            Loader {
                Layout.preferredWidth: option.modelData.resourceId ? 36 : 23
                Layout.preferredHeight: width
                sourceComponent: option.modelData.resourceId ? artwork : icon
                Component {
                    id: icon
                    EchoIcon {
                        name: option.modelData.glyph
                        color: option.modelData.pinned || !option.available ? Theme.floatingSecondaryText : Theme.floatingText
                    }
                }
                Component {
                    id: artwork
                    EchoCover {
                        source: option.modelData.cover || ""
                        coverAlt: option.modelData.title
                        cornerRadius: 5
                        resourceActive: popup.resourceActive
                        colors: Theme.floating
                    }
                }
            }
            EchoTextTagRow {
                id: label
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: option.modelData.title
                wrap: true
                fillTextWidth: true
                color: option.modelData.pinned || !option.available ? Theme.floatingSecondaryText : Theme.floatingText
                font: Theme.font(14, Theme.regularWeight)
            }
            Item {
                Layout.preferredWidth: 24
                Layout.preferredHeight: 24
            }
        }
        Loader {
            active: option.artist
            anchors.fill: parent
            sourceComponent: ColumnLayout {
                spacing: 10
                Item {
                    Layout.preferredHeight: 20
                }
                EchoCover {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 64
                    Layout.preferredHeight: 64
                    source: option.modelData.cover || ""
                    coverAlt: option.modelData.title
                    circular: true
                    placeholderGlyph: "user"
                    resourceActive: popup.resourceActive
                    colors: Theme.floating
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    text: option.modelData.title
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.floatingText
                    font: Theme.font(14, Theme.regularWeight)
                }
                Item {
                    Layout.fillHeight: true
                }
            }
        }
        EchoIconButton {
            objectName: "shortcutCandidateToggle-" + option.modelData.key
            anchors.right: parent.right
            anchors.rightMargin: option.artist ? 6 : 12
            anchors.top: option.artist ? parent.top : undefined
            anchors.topMargin: 6
            anchors.verticalCenter: option.artist ? undefined : parent.verticalCenter
            width: 30
            height: 30
            padding: 6
            enabled: option.modelData.pinned ? popup.layout.shortcuts.length > 1 : option.available
            glyph: option.modelData.pinned ? "minus" : "plus"
            text: (option.modelData.pinned ? qsTr("移除") : qsTr("添加")) + option.modelData.title + qsTr("入口")
            colors: Theme.floating
            onClicked: popup.layout.toggleShortcut(option.modelData.key)
        }
    }
    required property SidebarLayoutModel layout
    required property RouteController router
    required property Popup surface
    property bool resourceActive: true
    readonly property var artists: layout.frequentArtists.filter(entry => !entry.pinned)
    readonly property var playlists: layout.recentPlaylists.filter(entry => !entry.pinned)
    Component.onCompleted: layout.browseResources(resourceActive)
    Component.onDestruction: layout.browseResources(false)
    onResourceActiveChanged: layout.browseResources(resourceActive)
    ListView {
        id: shortcutView
        objectName: "shortcutPickerView"
        anchors.fill: parent
        cacheBuffer: 60
        reuseItems: true
        EchoViewPoolGuard {
            targetView: shortcutView
        }
        property var catalog: popup.layout.shortcutCatalog.filter(entry => !entry.pinned)
        readonly property int columns: width >= 440 ? 2 : 1
        model: Math.ceil(catalog.length / columns)
        spacing: 10
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: width
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: popup.surface
            view: shortcutView
            resourceActive: popup.resourceActive
        }
        header: Label {
            width: shortcutView.width - 24
            bottomPadding: 8
            text: qsTr("可添加功能")
            color: Theme.floatingText
            font: Theme.font(13, Theme.semiboldWeight)
        }
        delegate: RowLayout {
            id: optionRow
            required property int index
            width: shortcutView.width - 24
            spacing: 10
            uniformCellSizes: true
            ShortcutOption {
                modelData: shortcutView.catalog[optionRow.index * shortcutView.columns]
            }
            Loader {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: active
                active: shortcutView.columns === 2 && optionRow.index * 2 + 1 < shortcutView.catalog.length
                sourceComponent: ShortcutOption {
                    modelData: shortcutView.catalog[optionRow.index * 2 + 1]
                    width: parent.width
                }
            }
        }
        footer: ColumnLayout {
            width: shortcutView.width - 24
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 30
                spacing: 16
                Label {
                    objectName: "shortcutArtistsHeading"
                    text: qsTr("常听艺人")
                    color: Theme.floatingText
                    font: Theme.font(17, Theme.semiboldWeight)
                }
                GridLayout {
                    Layout.fillWidth: true
                    visible: popup.artists.length > 0
                    columns: shortcutView.width >= 400 ? 3 : 2
                    columnSpacing: 12
                    rowSpacing: 12
                    Repeater {
                        model: popup.artists
                        delegate: ShortcutOption {
                            artist: true
                        }
                    }
                }
                Label {
                    objectName: "shortcutArtistsEmpty"
                    visible: popup.artists.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: 18
                    Layout.bottomMargin: 18
                    text: popup.layout.historyLoading ? qsTr("正在加载播放记录…") : popup.layout.historyError.length ? qsTr("暂时无法加载播放记录，请稍后重试") : qsTr("播放歌曲后，常听艺人会出现在这里")
                    wrapMode: Text.Wrap
                    color: Theme.floatingSecondaryText
                    font: Theme.font(13, Theme.regularWeight)
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 30
                spacing: 16
                Label {
                    objectName: "shortcutPlaylistsHeading"
                    text: qsTr("最近常听")
                    color: Theme.floatingText
                    font: Theme.font(17, Theme.semiboldWeight)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: popup.playlists.length > 0
                    spacing: 4
                    Repeater {
                        model: popup.playlists
                        delegate: ShortcutOption {}
                    }
                }
                Label {
                    objectName: "shortcutPlaylistsEmpty"
                    visible: popup.playlists.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: 18
                    Layout.bottomMargin: 18
                    text: qsTr("播放过的歌单会出现在这里")
                    wrapMode: Text.Wrap
                    color: Theme.floatingSecondaryText
                    font: Theme.font(13, Theme.regularWeight)
                }
            }
        }
    }
}
