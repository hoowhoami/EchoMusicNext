pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Favorites

EchoDialog {
    id: dialog
    objectName: "favoriteClassificationDialog"
    required property FavoriteClassifications categories
    required property int favoriteCount
    heading: qsTr("智能分类")
    preferredWidth: 580
    maximumHeight: 640
    windowHeightMargin: 96
    flushBody: true
    // Freeze the footer through the exit transition. Applying a category
    // changes the selection before the popup has finished closing.
    property string currentName: ""
    readonly property bool filtered: currentName.length > 0
    loadingText: qsTr("正在整理…")
    onAboutToShow: {
        currentName = categories.selectedName;
        categories.open();
    }
    onAboutToHide: categories.close()
    headerActions: categories.organizing ? progress : null
    Component {
        id: progress
        RowLayout {
            objectName: "favoriteClassificationLoading"
            spacing: 6
            EchoSpinner {
                Layout.preferredWidth: 16
                Layout.preferredHeight: 16
                color: Theme.floating.accentText
            }
            EchoTextLine {
                objectName: "favoriteClassificationProgress"
                readonly property int done: dialog.categories.processedCount
                readonly property int total: dialog.categories.totalCount
                text: done < total && dialog.width >= 390 ? qsTr("正在整理… %1 / %2 首").arg(done).arg(total) : dialog.loadingText
                color: Theme.floatingSecondaryText
                font: Theme.font(12, Theme.mediumWeight)
            }
        }
    }
    footerContent: ColumnLayout {
        spacing: 12
        EchoDivider {
            Layout.fillWidth: true
            lineColor: Theme.floating.subtleBorder
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            EchoIcon {
                name: dialog.filtered ? "filter" : "heart-filled"
                color: Theme.floating.accentText
                Layout.preferredWidth: 16
                Layout.preferredHeight: 16
            }
            EchoTextLine {
                text: dialog.filtered ? qsTr("当前分类") : qsTr("收藏歌曲")
                font: Theme.font(12, Theme.mediumWeight)
                color: Theme.floatingSecondaryText
            }
            EchoTextLine {
                objectName: "favoriteCurrentClassification"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: dialog.filtered ? dialog.currentName : qsTr("%1 首").arg(dialog.favoriteCount)
                font: Theme.font(13, Theme.semiboldWeight)
                color: Theme.floatingText
            }
            EchoSoftButton {
                objectName: "favoriteAllSongs"
                text: qsTr("全部歌曲")
                glyph: dialog.filtered ? "list" : "check"
                accent: !dialog.filtered
                Accessible.selected: !dialog.filtered
                colors: Theme.floating
                onClicked: dialog.categories.choose("")
            }
        }
    }
    body: ColumnLayout {
        spacing: 0
        Loader {
            active: dialog.categories.error.length > 0
            visible: active
            Layout.fillWidth: true
            Layout.rightMargin: 24
            sourceComponent: EchoLoadError {
                message: dialog.categories.error
                onRetryRequested: dialog.categories.retry()
            }
        }
        Loader {
            active: dialog.categories.organizing && !list.count
            visible: active
            Layout.fillWidth: true
            Layout.rightMargin: 24
            Layout.preferredHeight: dialog.bodyHeightLimit
            sourceComponent: ColumnLayout {
                spacing: 10
                Repeater {
                    model: Math.max(1, Math.floor((dialog.bodyHeightLimit + 10) / 82))
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Repeater {
                            model: 2
                            EchoSkeleton {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 72
                                color: Theme.floating.mutedSurface
                            }
                        }
                    }
                }
                Item {
                    Layout.fillHeight: true
                }
            }
        }
        EchoTextLine {
            visible: !dialog.categories.organizing && !dialog.categories.error.length && !list.count
            text: qsTr("暂无智能分类，试试多收藏一些歌曲")
            color: Theme.floatingSecondaryText
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
            Layout.rightMargin: 24
            Layout.preferredHeight: 116
        }
        EchoBoundedListView {
            id: list
            objectName: "favoriteClassificationRows"
            visible: count > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            minimumViewportHeight: dialog.categories.organizing ? dialog.bodyHeightLimit : 0
            maximumViewportHeight: dialog.bodyHeightLimit
            clip: true
            reuseItems: true
            // Mount the adjacent card synchronously. An asynchronous buffer
            // can otherwise change the estimated extent on touchpad ScrollEnd.
            cacheBuffer: 0
            displayMarginBeginning: cardHeight
            displayMarginEnd: cardHeight
            readonly property font nameFont: Theme.font(14, Theme.semiboldWeight)
            readonly property font countFont: Theme.font(12, Theme.mediumWeight)
            readonly property int cardHeight: 16 + Math.max(56, Math.ceil(nameFont.pixelSize * 1.5) + 4 + Math.ceil(countFont.pixelSize * 1.5))
            model: dialog.categories
            // Each popup has a fresh body. Later model updates belong to
            // the current viewport, even when a different row is selected.
            Component.onCompleted: Qt.callLater(() => {
                const selected = dialog.categories.selectedRow;
                if (selected >= 0 && selected < count)
                    positionViewAtIndex(selected, ListView.Center);
            })
            spacing: 10
            boundsBehavior: Flickable.StopAtBounds
            boundsMovement: Flickable.StopAtBounds
            ScrollBar.vertical: EchoScrollBar {}
            delegate: Item {
                id: row
                required property var classificationRow
                property bool pooled: false
                ListView.onPooled: pooled = true
                ListView.onReused: pooled = false
                width: Math.max(0, list.width - 24)
                // A pooled row may switch between a heading and a plain row.
                // Its extent must be correct before the next layout polish.
                readonly property bool heading: classificationRow.title.length > 0
                height: list.cardHeight + (heading ? 6 + Math.ceil(titleLine.lineHeight) + 8 : 0)
                EchoTextLine {
                    id: titleLine
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    width: parent.width
                    height: Math.ceil(lineHeight)
                    visible: row.heading
                    text: row.classificationRow.title
                    color: Theme.floatingText
                    font: Theme.font(14, Theme.boldWeight)
                }
                RowLayout {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: list.cardHeight
                    spacing: 12
                    Repeater {
                        model: row.classificationRow.cards
                        delegate: EchoActionButton {
                            id: tile
                            required property var modelData
                            objectName: "favoriteClassificationCard-" + modelData.key
                            readonly property bool selected: dialog.categories.selectedKey === modelData.key
                            readonly property bool pending: dialog.categories.pendingKey === modelData.key
                            readonly property bool failed: dialog.categories.failedKey === modelData.key
                            enabled: !pending
                            readonly property real firstId: modelData.first
                            readonly property bool activeCover: dialog.visible && !row.pooled && firstId > 0
                            property string artwork: ""
                            function updateCover(): void {
                                if (activeCover)
                                    dialog.categories.requestCover(firstId);
                                artwork = activeCover ? dialog.categories.cover(firstId) : "";
                            }
                            onActiveCoverChanged: updateCover()
                            onFirstIdChanged: updateCover()
                            Component.onCompleted: updateCover()
                            Connections {
                                target: dialog.categories
                                function onCoverChanged(id: real): void {
                                    if (tile.firstId === id)
                                        tile.updateCover();
                                }
                            }
                            Layout.preferredWidth: Math.max(0, (row.width - 12) / 2)
                            Layout.minimumWidth: 0
                            Layout.preferredHeight: list.cardHeight
                            padding: 8
                            leftPadding: 14
                            Accessible.name: qsTr("%1，%2 首").arg(modelData.name).arg(modelData.count)
                            Accessible.selected: selected
                            Accessible.description: failed ? dialog.categories.cardError : pending ? qsTr("正在加载…") : ""
                            Loader {
                                active: tile.failed
                                sourceComponent: EchoToolTip {
                                    parent: tile
                                    requestedVisible: tile.hovered
                                    text: dialog.categories.cardError
                                }
                            }
                            onClicked: dialog.categories.choose(modelData.key)
                            background: EchoActionBackground {
                                radius: Theme.cardRadius
                                colors: Theme.floating
                                accent: tile.selected
                                pressed: tile.down
                                highlighted: tile.hovered || tile.visualFocus
                                border.width: tile.visualFocus ? 2 : tile.selected ? 1 : 0
                                border.color: Theme.floating.accent
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 4
                                    EchoTextLine {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: tile.modelData.name
                                        font: list.nameFont
                                        color: tile.selected ? Theme.floating.accentText : Theme.floatingText
                                    }
                                    EchoTextLine {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: tile.pending ? qsTr("正在加载…") : tile.failed ? qsTr("加载失败，点击重试") : qsTr("%1 首").arg(tile.modelData.count)
                                        font: list.countFont
                                        color: tile.failed ? Theme.floating.dangerText : Theme.floatingSecondaryText
                                    }
                                }
                                Item {
                                    Layout.preferredWidth: 56
                                    Layout.preferredHeight: 56
                                    EchoCover {
                                        objectName: "classificationCover"
                                        anchors.fill: parent
                                        visible: !tile.pending
                                        colors: Theme.floating
                                        source: tile.artwork
                                        resourceActive: tile.activeCover
                                    }
                                    Loader {
                                        anchors.centerIn: parent
                                        active: tile.pending && !row.pooled
                                        sourceComponent: EchoSpinner {
                                            objectName: "favoriteCardSpinner"
                                            color: Theme.floating.accentText
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Item {
                        visible: row.classificationRow.cards.length === 1
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }
}
