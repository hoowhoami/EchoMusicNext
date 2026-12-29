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
        implicitHeight: artist ? 108 : modelData.resourceId ? Math.max(28, label.implicitHeight) + 16 : Math.max(Theme.layoutOptionHeight, label.implicitHeight + 22)
        EchoCardButton {
            id: activate
            cornerRadius: Theme.controlRadius
            objectName: "shortcutCandidate-" + option.modelData.key
            anchors.fill: parent
            enabled: option.available
            hoverEnabled: true
            Accessible.name: option.modelData.title
            onClicked: if (popup.layout.openShortcut(popup.router, option.modelData.key))
                popup.surface.close()
            background: Rectangle {
                radius: activate.cornerRadius
                color: activate.hovered && activate.enabled ? Theme.floating.hover : Theme.floating.mutedSurface
                EchoDashedFrame {
                    anchors.fill: parent
                    solid: true
                    strokeColor: Theme.floating.accent
                    radius: activate.cornerRadius
                    thickness: activate.visualFocus ? 2 : 0
                    visible: activate.visualFocus
                }
            }
            contentItem: Item {}
        }
        RowLayout {
            objectName: "shortcutCandidateContent"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: option.modelData.resourceId ? 8 : Theme.layoutOptionInset
            anchors.rightMargin: anchors.leftMargin
            spacing: Theme.layoutOptionSpacing
            visible: !option.artist
            Loader {
                active: !option.artist
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: option.modelData.resourceId ? 28 : Theme.layoutOptionIconSize
                Layout.preferredHeight: width
                sourceComponent: option.modelData.resourceId ? artwork : icon
                Component {
                    id: icon
                    EchoIcon {
                        objectName: "shortcutCandidateIcon"
                        name: option.modelData.glyph
                        color: option.modelData.pinned || !option.available ? Theme.floatingSecondaryText : Theme.floatingText
                    }
                }
                Component {
                    id: artwork
                    EchoCover {
                        objectName: "shortcutCandidateCover"
                        implicitWidth: 28
                        implicitHeight: implicitWidth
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
                objectName: "shortcutCandidateLabel"
                Layout.alignment: Qt.AlignVCenter
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: option.modelData.title
                wrap: true
                fillTextWidth: true
                color: option.modelData.pinned || !option.available ? Theme.floatingSecondaryText : Theme.floatingText
                font: Theme.font(Theme.layoutOptionFontSize, Theme.regularWeight)
            }
            Item {
                Layout.preferredWidth: Theme.layoutOptionActionSize
                Layout.preferredHeight: Theme.layoutOptionActionSize
            }
        }
        Loader {
            active: option.artist
            anchors.fill: parent
            sourceComponent: ColumnLayout {
                spacing: 6
                Item {
                    Layout.preferredHeight: 12
                }
                EchoCover {
                    objectName: "shortcutCandidateCover"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 44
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
                    font: Theme.font(Theme.layoutOptionFontSize, Theme.regularWeight)
                }
                Item {
                    Layout.fillHeight: true
                }
            }
        }
        EchoIconButton {
            objectName: "shortcutCandidateToggle-" + option.modelData.key
            anchors.right: parent.right
            anchors.rightMargin: option.artist ? 4 : Theme.layoutOptionInset
            anchors.top: option.artist ? parent.top : undefined
            anchors.topMargin: 4
            anchors.verticalCenter: option.artist ? undefined : parent.verticalCenter
            width: Theme.layoutOptionActionSize
            height: Theme.layoutOptionActionSize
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
        spacing: Theme.layoutOptionGap
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: width
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: popup.surface
            view: shortcutView
            resourceActive: popup.resourceActive
        }
        header: Label {
            width: shortcutView.width
            bottomPadding: 8
            text: qsTr("可添加功能")
            color: Theme.floatingText
            font: Theme.font(13, Theme.semiboldWeight)
        }
        delegate: RowLayout {
            id: optionRow
            required property int index
            width: shortcutView.width
            spacing: 8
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
            width: shortcutView.width
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 16
                spacing: 10
                Label {
                    objectName: "shortcutArtistsHeading"
                    text: qsTr("常听艺人")
                    color: Theme.floatingText
                    font: Theme.font(14, Theme.semiboldWeight)
                }
                GridLayout {
                    Layout.fillWidth: true
                    visible: popup.artists.length > 0
                    columns: shortcutView.width >= 400 ? 3 : 2
                    columnSpacing: 8
                    rowSpacing: 8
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
                    Layout.topMargin: 8
                    Layout.bottomMargin: 8
                    text: popup.layout.historyLoading ? qsTr("正在加载播放记录…") : popup.layout.historyError.length ? qsTr("暂时无法加载播放记录，请稍后重试") : qsTr("播放歌曲后，常听艺人会出现在这里")
                    wrapMode: Text.Wrap
                    color: Theme.floatingSecondaryText
                    font: Theme.font(Theme.layoutOptionFontSize, Theme.regularWeight)
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 16
                spacing: 10
                Label {
                    objectName: "shortcutPlaylistsHeading"
                    text: qsTr("最近常听")
                    color: Theme.floatingText
                    font: Theme.font(14, Theme.semiboldWeight)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: popup.playlists.length > 0
                    spacing: 6
                    Repeater {
                        model: popup.playlists
                        delegate: ShortcutOption {}
                    }
                }
                Label {
                    objectName: "shortcutPlaylistsEmpty"
                    visible: popup.playlists.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    Layout.bottomMargin: 8
                    text: qsTr("播放过的歌单会出现在这里")
                    wrapMode: Text.Wrap
                    color: Theme.floatingSecondaryText
                    font: Theme.font(Theme.layoutOptionFontSize, Theme.regularWeight)
                }
            }
        }
    }
}
