pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// Render the known page chrome immediately. Only unknown metadata and the
// bounded content region are placeholders; this view never owns song data.
Item {
    id: skeleton
    objectName: "songDetailSkeleton"
    enabled: false
    property var routeQuery: ({})
    property string typeLabel: ""
    property string heading: ""
    property string subtitle: ""
    property string coverIconPath: ""
    property Component artworkComponent: null
    property bool showCover: true
    property list<string> cardTabs: []
    property list<string> textTabs: []
    readonly property bool textContent: textTabs.indexOf(String(routeQuery.tab)) >= 0
    property bool spinnerContent: false
    property string loadingText: qsTr("正在加载...")
    property bool cards: cardTabs.indexOf(String(routeQuery.tab)) >= 0
    property bool artistCards: false
    property bool videoCards: false
    property bool coverRound: false
    property real expandedHeight: 176
    property real coverSize: expandedHeight - 26
    property bool resourceActive: true
    property list<string> tabLabels: [qsTr("歌曲")]
    property list<string> tabKeys: []
    property int currentTab: Math.max(0, tabKeys.indexOf(String(routeQuery.tab || "songs")))
    property list<string> filterLabels: []
    property bool showPlaybackActions: !cards && !textContent && !spinnerContent
    property bool showBatchAction: showPlaybackActions
    property bool showSearch: (!cards || typeLabel === "ARTIST") && !textContent && !spinnerContent
    property bool showLocate: showSearch && !cards
    property bool showAlbum: true
    readonly property bool uniformMetadataRows: ["PLAYLIST", "ALBUM", "ARTIST"].indexOf(typeLabel) >= 0
    property bool showColumnHeader: !cards && !textContent && !spinnerContent
    property bool rankPeriod: false
    property Component listTools: rankPeriod ? rankSelector : typeLabel === "ARTIST" && currentTab !== 2 ? artistSelector : null
    property Component additionalActions: secondaryActionText.length ? extraAction : null
    property string secondaryActionText: ""
    property string secondaryActionGlyph: ""
    property Component bodyComponent: null
    property string searchPlaceholder: cards ? videoCards ? qsTr("搜索MV...") : qsTr("搜索专辑...") : qsTr("搜索歌曲...")
    property string trailingLabel: qsTr("时长")
    property bool trailingSortable: true
    readonly property real inset: Theme.pageHorizontalInset
    readonly property bool constructionSurface: objectName === "routeLoadingSurface"
    readonly property bool hasToolbar: tabLabels.length > 0 || showSearch || rankPeriod
    SongListGeometry {
        id: skeletonGeometry
    }
    EchoPageScrollContainer {
        id: viewport
        anchors.fill: parent
        pageActive: skeleton.resourceActive
        scrollView: body
        Flickable {
            id: body
            anchors.fill: parent
            contentWidth: width
            contentHeight: content.implicitHeight + 48
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: EchoPageScrollBar {
                view: body
                container: viewport
                viewActive: skeleton.resourceActive
            }
            ColumnLayout {
                id: content
                width: body.width
                spacing: 0
                SongDetailHeader {
                    id: header
                    visible: skeleton.showCover
                    Layout.fillWidth: true
                    Layout.preferredHeight: implicitHeight
                    objectNamePrefix: "loading-"
                    expandedHeight: skeleton.expandedHeight
                    coverSize: skeleton.coverSize
                    heading: skeleton.heading
                    headingLoading: skeleton.heading.length === 0
                    typeLabel: skeleton.typeLabel
                    subtitle: skeleton.subtitle
                    resourceActive: skeleton.resourceActive
                    coverRound: skeleton.coverRound
                    showPlaybackActions: skeleton.showPlaybackActions
                    showBatchAction: skeleton.showBatchAction
                    playable: false
                    additionalActions: skeleton.additionalActions
                    listTools: skeleton.listTools
                    coverComponent: skeleton.artworkComponent ? skeleton.artworkComponent : skeleton.coverIconPath.length ? fixedArtwork : unknownArtwork
                    detailsComponent: skeleton.subtitle.length ? null : unknownDetails
                    uniformMetadataRows: skeleton.uniformMetadataRows
                    actionsBelowCover: width < (skeleton.typeLabel === "ARTIST" && skeleton.currentTab === 0 ? 620 : 530)
                    compactExpandedActions: width < (skeleton.typeLabel === "ARTIST" && skeleton.currentTab === 0 ? 900 : skeleton.typeLabel === "PLAYLIST" ? 680 : skeleton.typeLabel === "FAVORITES" ? 600 : 560)
                    secondaryDetailsComponent: skeleton.uniformMetadataRows ? null : unknownCount
                    descriptionLeadingComponent: skeleton.uniformMetadataRows ? unknownCount : null
                }
                ColumnLayout {
                    visible: !skeleton.showCover
                    Layout.fillWidth: true
                    Layout.preferredHeight: skeleton.filterLabels.length ? 152 : 72
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    Layout.topMargin: 16
                    spacing: 16
                    Label {
                        Layout.fillWidth: true
                        text: skeleton.heading
                        color: Theme.text
                        font: Theme.spacedFont(24, Theme.semiboldWeight, -.6)
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        visible: skeleton.filterLabels.length > 0
                        spacing: 12
                        Repeater {
                            model: skeleton.filterLabels
                            EchoFilterButton {
                                required property string modelData
                                text: modelData
                            }
                        }
                    }
                    Item {
                        Layout.fillHeight: true
                    }
                }
                Item {
                    objectName: "loadingCatalogToolbar"
                    visible: skeleton.hasToolbar
                    Layout.fillWidth: true
                    Layout.preferredHeight: 56
                    Layout.minimumHeight: 56
                    Layout.maximumHeight: 56
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    RowLayout {
                        anchors.fill: parent
                        spacing: 8
                        EchoDetailTabs {
                            objectName: "loadingCatalogTabs"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            objectNamePrefix: "loading-"
                            Layout.preferredHeight: 56
                            labels: skeleton.tabLabels
                            currentIndex: skeleton.currentTab
                        }
                        EchoTextField {
                            objectName: "loadingCatalogFilter"
                            visible: skeleton.showSearch
                            Layout.preferredWidth: 160
                            Layout.minimumWidth: 80
                            placeholderText: skeleton.searchPlaceholder
                            clearable: true
                        }
                        SongLocateButton {
                            objectName: "loadingCatalogLocate"
                            visible: skeleton.showLocate
                        }
                    }
                    EchoDivider {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        lineColor: Theme.subtleBorder
                    }
                }
                SongListHeader {
                    visible: skeleton.showColumnHeader
                    objectNamePrefix: "loading-"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    geometry: skeletonGeometry
                    showAlbum: skeleton.showAlbum
                    trailingLabel: skeleton.trailingLabel
                    trailingSortable: skeleton.trailingSortable
                }
                Loader {
                    active: skeleton.bodyComponent !== null
                    visible: active
                    sourceComponent: skeleton.bodyComponent
                    Layout.fillWidth: true
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    Layout.topMargin: 20
                    Layout.preferredHeight: (item as Item)?.implicitHeight ?? 0
                }
                ColumnLayout {
                    visible: skeleton.textContent
                    Layout.fillWidth: true
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    Layout.topMargin: 20
                    spacing: 24
                    Repeater {
                        model: skeleton.textContent ? 3 : 0
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            EchoSkeleton {
                                Layout.preferredWidth: 36
                                Layout.preferredHeight: 36
                                variant: EchoSkeleton.Circle
                                animate: skeleton.resourceActive
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                EchoSkeleton {
                                    Layout.preferredWidth: 100
                                    Layout.preferredHeight: 12
                                    variant: EchoSkeleton.Text
                                    animate: skeleton.resourceActive
                                }
                                EchoSkeleton {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 14
                                    variant: EchoSkeleton.Text
                                    animate: skeleton.resourceActive
                                }
                                EchoSkeleton {
                                    Layout.preferredWidth: parent.width * .7
                                    Layout.preferredHeight: 14
                                    variant: EchoSkeleton.Text
                                    animate: skeleton.resourceActive
                                }
                            }
                        }
                    }
                }
                Item {
                    visible: skeleton.spinnerContent
                    Layout.fillWidth: true
                    Layout.preferredHeight: 320
                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 12
                        EchoSpinner {
                            Layout.alignment: Qt.AlignHCenter
                            resourceActive: skeleton.resourceActive
                        }
                        Label {
                            text: skeleton.loadingText
                            font: Theme.font(13, Theme.regularWeight)
                            color: Theme.secondaryText
                        }
                    }
                }
                ContentGrid {
                    visible: skeleton.cards && skeleton.bodyComponent === null
                    Layout.fillWidth: true
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: Math.max(0, skeleton.inset - 20)
                    Layout.preferredHeight: (cardHeight + 20) * 2
                    Layout.topMargin: 16
                    loading: skeleton.cards
                    artist: skeleton.artistCards
                    video: skeleton.videoCards
                    pageActive: skeleton.resourceActive
                    interactive: false
                }
                ColumnLayout {
                    visible: !skeleton.cards && !skeleton.textContent && !skeleton.spinnerContent && skeleton.bodyComponent === null
                    Layout.fillWidth: true
                    Layout.leftMargin: skeleton.inset
                    Layout.rightMargin: skeleton.inset
                    spacing: 0
                    Repeater {
                        model: skeleton.cards || skeleton.textContent || skeleton.spinnerContent || skeleton.bodyComponent !== null ? 0 : 8
                        SongSkeletonRow {
                            Layout.fillWidth: true
                            Layout.preferredHeight: skeletonGeometry.rowHeight
                            geometry: skeletonGeometry
                            showAlbum: skeleton.showAlbum
                            animate: skeleton.resourceActive
                        }
                    }
                }
            }
        }
    }
    Component {
        id: rankSelector
        EchoSelect {
            implicitWidth: 108
            model: [qsTr("最近7天"), qsTr("全部时间")]
            currentIndex: skeleton.routeQuery.period === "all" ? 1 : 0
        }
    }
    Component {
        id: artistSelector
        RowLayout {
            spacing: header.actionSpacing
            EchoSoftButton {
                objectName: "loading-artistMemoryButton"
                visible: skeleton.currentTab === 0
                text: qsTr("听歌足迹")
                glyph: "clock"
                display: header.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                leftPadding: header.tightActions ? 5 : EchoControlSize.buttonPaddingFor(size)
            }
            EchoSkeleton {
                implicitWidth: skeleton.width < 740 ? 88 : 108
                implicitHeight: EchoControlSize.heightFor(EchoControlSize.Standard)
                animate: skeleton.resourceActive
            }
        }
    }
    Component {
        id: extraAction
        EchoSoftButton {
            objectName: "loadingSecondaryAction"
            text: skeleton.secondaryActionText
            glyph: skeleton.secondaryActionGlyph
            enabled: false
        }
    }
    Component {
        id: fixedArtwork
        ThemedIconCover {
            objectName: "loadingFixedArtwork"
            iconPath: skeleton.coverIconPath
            cornerRadius: skeleton.coverRound ? width / 2 : Theme.mediaRadius
            resourceActive: skeleton.resourceActive
        }
    }
    Component {
        id: unknownArtwork
        EchoSkeleton {
            objectName: (skeleton.constructionSurface ? "construction-" : "") + "songDetailInitialCoverSkeleton"
            radius: skeleton.coverRound ? width / 2 : Theme.mediaRadius
            animate: skeleton.resourceActive
        }
    }
    Component {
        id: unknownDetails
        Item {
            implicitHeight: 20
            EchoSkeleton {
                width: Math.min(200, parent.width * .6)
                height: 13
                anchors.verticalCenter: parent.verticalCenter
                variant: EchoSkeleton.Text
                animate: skeleton.resourceActive
            }
        }
    }
    Component {
        id: unknownCount
        Item {
            implicitWidth: 84
            implicitHeight: skeleton.uniformMetadataRows ? 20 : 16.5
            EchoSkeleton {
                objectName: "loadingSongCount"
                width: 84
                height: 12
                anchors.verticalCenter: parent.verticalCenter
                variant: EchoSkeleton.Text
                animate: skeleton.resourceActive
            }
        }
    }
}
