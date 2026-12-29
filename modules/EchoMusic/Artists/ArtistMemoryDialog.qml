pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music

EchoDialog {
    id: dialog
    objectName: "artistMemoryDialog"
    required property ArtistDetailContext detail
    readonly property ArtistSection section: detail.memorySection
    readonly property SongCatalogModel songs: section.songs
    heading: qsTr("听歌足迹")
    preferredWidth: 840
    maximumHeight: 820
    windowHeightMargin: 64
    flushBody: true
    body: Item {
        implicitHeight: dialog.section.signedIn ? 635 : 108
        GridView {
            id: grid
            objectName: "artistMemoryList"
            anchors.fill: parent
            anchors.rightMargin: 24
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            reuseItems: true
            currentIndex: -1
            model: dialog.songs
            readonly property real scaleFactor: Theme.store.globalFontSizeScale / 100
            readonly property int columns: Math.max(1, Math.floor(width / (150 * scaleFactor)))
            cellWidth: Math.max(1, Math.floor(width / columns))
            cellHeight: Math.ceil(36 * scaleFactor)
            cacheBuffer: cellHeight * 2
            // Materialize just the visible song titles and the delegate buffer.
            readonly property int first: Math.max(0, Math.floor(contentY / cellHeight) - 2) * columns
            readonly property int last: Math.min(count - 1, first + (Math.ceil(height / cellHeight) + 6) * columns - 1)
            function updateWindow(): void {
                dialog.songs.setPresentationWindow(grid, dialog.visible ? first : -1, last);
            }
            onFirstChanged: updateWindow()
            onLastChanged: updateWindow()
            onVisibleChanged: updateWindow()
            Component.onCompleted: updateWindow()
            // Wait for GridView to lay out appended rows before testing its tail.
            // Fill a short first page, then fetch within two rows of the end.
            readonly property bool needsPage: dialog.opened && visible && height > 0 && width > 0 && count > 0 && dialog.section.hasMore && !dialog.section.loading && !dialog.section.errorMessage && (atYEnd || (!atYBeginning && contentHeight - (contentY - originY) - height <= 2 * cellHeight))
            Timer {
                interval: 0
                running: grid.needsPage
                onTriggered: {
                    grid.forceLayout();
                    if (grid.needsPage)
                        dialog.section.more();
                }
            }
            EchoViewPoolGuard {
                targetView: grid
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: dialog
                view: grid
            }
            header: ColumnLayout {
                width: grid.width
                spacing: 10
                ArtistMemoryOverview {
                    Layout.fillWidth: true
                    section: dialog.section
                    detail: dialog.detail
                    resourceActive: dialog.visible
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: grid.count > 0
                    Layout.bottomMargin: 8
                    spacing: 6
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: qsTr("全部歌曲")
                        color: Theme.floating.text
                        font: Theme.font(15, Theme.semiboldWeight)
                    }
                    Rectangle {
                        implicitWidth: 8
                        implicitHeight: 8
                        radius: 4
                        color: Theme.floating.accent
                    }
                    EchoTextLine {
                        text: qsTr("听过的歌")
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.floating.secondaryText
                    }
                }
            }
            delegate: Item {
                id: song
                required property int index
                required property string title
                required property string resourceId
                required property bool artistListened
                objectName: "artistMemorySong-" + index
                width: grid.cellWidth
                height: grid.cellHeight
                EchoCardButton {
                    id: entry
                    cornerRadius: Theme.controlRadius
                    width: Math.min(song.width - 6, implicitWidth)
                    height: song.height - 6
                    horizontalPadding: 10
                    verticalPadding: 0
                    hoverEnabled: true
                    text: song.title
                    Accessible.name: song.artistListened ? qsTr("%1，已听过").arg(song.title) : song.title
                    enabled: song.resourceId.length > 0 && song.title.length > 0
                    onClicked: dialog.section.actions.playNow(song.resourceId)
                    background: Rectangle {
                        radius: entry.cornerRadius
                        color: song.artistListened ? Theme.withAlpha(Theme.floating.accent, entry.hovered ? .2 : .12) : entry.hovered ? Theme.floating.mutedSurface : "transparent"
                    }
                    contentItem: EchoTextLine {
                        id: label
                        text: song.title
                        font: Theme.font(13, song.artistListened ? Theme.semiboldWeight : Theme.regularWeight)
                        color: song.artistListened || entry.hovered ? Theme.floating.accentText : Theme.floating.text
                    }
                    EchoToolTip {
                        parent: entry
                        requestedVisible: entry.hovered && label.isTruncated()
                        text: entry.text
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: point => menuOwner.open({
                                songId: song.resourceId,
                                x: point.scenePosition.x,
                                y: point.scenePosition.y
                            })
                    }
                }
            }
            footer: ColumnLayout {
                width: grid.width
                spacing: 10
                EchoSpinner {
                    visible: dialog.section.loading
                    Layout.alignment: Qt.AlignHCenter
                    resourceActive: dialog.visible && visible
                }
                Loader {
                    Layout.fillWidth: true
                    active: dialog.section.errorMessage.length > 0
                    visible: active
                    sourceComponent: EchoLoadError {
                        message: dialog.section.errorMessage
                        onRetryRequested: dialog.section.retry()
                    }
                }
                EchoTextLine {
                    visible: !grid.count && !dialog.section.loading && !dialog.section.errorMessage
                    Layout.alignment: Qt.AlignHCenter
                    text: dialog.section.signedIn ? qsTr("暂无歌曲") : qsTr("登录后查看足迹")
                    color: Theme.floating.secondaryText
                }
            }
            EchoPopupLoader {
                id: menuOwner
                hostItem: grid
                sourceComponent: SongContextMenu {
                    uiScale: dialog.uiScale
                    commands: dialog.section.actions
                }
            }
        }
    }
}
