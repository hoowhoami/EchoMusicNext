pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Library

Item {
    id: header
    required property LibraryController service
    required property int playlistTab
    property real uiScale: 1
    signal orderRequested
    signal createRequested
    signal importRequested
    objectName: playlistTab === 0 ? "sidebarPlaylistHeader" : "sidebarCollectedPlaylistHeader"
    implicitHeight: 24
    implicitWidth: playlistTab === 0 ? 76 : 50
    // Keep the three toolbar glyphs on the same 12px source grid. A 13px
    // refresh box requires fractional resampling at common display scales.
    component PlaylistAction: EchoIconButton {
        implicitWidth: 24
        implicitHeight: 24
        padding: 6
    }
    RowLayout {
        anchors.fill: parent
        spacing: 2
        PlaylistAction {
            glyph: "arrows-sort"
            text: qsTr("调整歌单顺序")
            tooltipText: text
            objectName: header.playlistTab === 0 ? "sidebarPlaylistOrder" : "sidebarCollectedPlaylistOrder"
            enabled: header.service.signedIn && !header.service.busy
            onClicked: header.orderRequested()
        }
        PlaylistAction {
            objectName: header.playlistTab === 0 ? "sidebarPlaylistRefresh" : "sidebarCollectedPlaylistRefresh"
            glyph: "refresh"
            text: qsTr("刷新歌单")
            enabled: header.service.signedIn && !header.service.busy
            onClicked: header.service.reload()
        }
        Repeater {
            model: header.playlistTab === 0 ? 1 : 0
            delegate: PlaylistAction {
                id: addTrigger
                objectName: "sidebarPlaylistAdd"
                glyph: "plus"
                text: qsTr("添加歌单")
                enabled: header.service.signedIn && !header.service.busy
                onClicked: addMenuOwner.toggle({
                    triggerItem: this
                })
            }
        }
    }

    EchoPopupLoader {
        id: addMenuOwner
        objectName: "sidebarPlaylistAddMenuOwner"
        hostItem: header
        sourceComponent: Component {
            EchoAnchoredPopup {
                id: addMenu
                objectName: "sidebarPlaylistAddMenu"
                anchorItem: header
                uiScale: header.uiScale
                preferredWidth: 248
                sideOffset: 6
                padding: 8
                contentItem: ColumnLayout {
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 10
                        Layout.topMargin: 4
                        Layout.bottomMargin: 6
                        text: qsTr("添加歌单")
                        font: Theme.spacedFont(11, Theme.semiboldWeight, 0.55)
                        color: Theme.floatingSecondaryText
                    }
                    Repeater {
                        model: [qsTr("新建空歌单"), qsTr("导入外部歌单")]
                        delegate: ItemDelegate {
                            id: action
                            containmentMask: EchoRoundedHitMask {
                                target: action
                                radius: Theme.cardRadius
                            }
                            EchoActionCursor {}
                            required property int index
                            required property string modelData
                            objectName: index === 0 ? "sidebarPlaylistNew" : "sidebarPlaylistImport"
                            Layout.fillWidth: true
                            implicitHeight: 48
                            padding: 8
                            Accessible.name: modelData
                            background: Rectangle {
                                radius: Theme.cardRadius
                                color: action.hovered ? Theme.withAlpha(Theme.floating.accent, 0.1) : "transparent"
                            }
                            contentItem: RowLayout {
                                spacing: 12
                                Rectangle {
                                    objectName: "sidebarPlaylistActionIcon"
                                    Layout.minimumWidth: 32
                                    Layout.preferredWidth: 32
                                    Layout.maximumWidth: 32
                                    Layout.preferredHeight: 32
                                    radius: Theme.cardRadius
                                    color: Theme.withAlpha(Theme.floating.accent, action.hovered ? 0.2 : 0.12)
                                    EchoIcon {
                                        anchors.centerIn: parent
                                        name: action.index === 0 ? "playlist-add" : "external-link"
                                        width: 16
                                        height: 16
                                        color: Theme.floating.accentText
                                    }
                                }
                                // Preserve fractional leading-tight line boxes without
                                // rounding both lines separately in a nested layout.
                                Column {
                                    id: textColumn
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 0
                                    Layout.minimumWidth: 0
                                    spacing: 2
                                    EchoTextTagRow {
                                        objectName: "sidebarPlaylistActionTitle"
                                        width: textColumn.width
                                        fillTextWidth: true
                                        text: action.modelData
                                        font: Theme.font(13, Theme.mediumWeight)
                                        lineHeight: 16.25
                                        color: Theme.floatingText
                                    }
                                    EchoTextTagRow {
                                        objectName: "sidebarPlaylistActionDescription"
                                        width: textColumn.width
                                        fillTextWidth: true
                                        text: action.index === 0 ? qsTr("自定义名称从零开始") : qsTr("链接 / 截图")
                                        font: Theme.font(11, Theme.regularWeight)
                                        lineHeight: 13.75
                                        color: Theme.floatingSecondaryText
                                    }
                                }
                            }
                            onClicked: {
                                addMenu.close();
                                if (index === 0)
                                    header.createRequested();
                                else
                                    header.importRequested();
                            }
                        }
                    }
                }
            }
        }
    }
}
