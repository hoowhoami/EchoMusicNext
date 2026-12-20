pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

Item {
    id: header
    property string objectNamePrefix: ""
    objectName: header.objectNamePrefix + "songDetailHeader"
    property real scrollTop: 0
    property string heading: ""
    property bool headingLoading: false
    property string typeLabel: ""
    property string subtitle: ""
    property string metadata: ""
    property string description: ""
    property bool alwaysShowIntro: false
    property bool uniformMetadataRows: descriptionLeadingComponent !== null
    // Detail metadata and introductions share one font-size recipe.
    property font descriptionFont: Theme.font(uniformMetadataRows ? 11 : 12, Theme.regularWeight)
    property string day: ""
    property bool ranking: false
    property bool selectionExpanded: false
    property bool playable: false
    property bool resourceActive: true
    property bool coverRound: false
    property Component coverComponent
    property Component detailsComponent
    property Component secondaryDetailsComponent: metadata.length > 0 ? defaultMetadata : null
    property Component tertiaryDetailsComponent
    // Optional count/metadata preceding the shared elided introduction.
    property Component descriptionLeadingComponent
    property Component collapsedActions
    property Component additionalActions
    property bool showPlaybackActions: true
    /// Pages control the visibility of the shared header actions.
    property bool showBatchAction: true
    property bool compactExpandedActions: width < 560
    readonly property bool actionsBelowCover: width < 530
    property Component leadingActions
    property bool loading: false
    // Shared detail pages retain both metadata rows at the compact size,
    // independent of whether optional introduction text has arrived.
    readonly property bool hasDescriptionRow: uniformMetadataRows || descriptionLeadingComponent !== null || description.length > 0
    property real expandedHeight: uniformMetadataRows ? 176 : 176 + (hasDescriptionRow ? 28 : 0)
    readonly property real progress: Math.max(0, Math.min(1, scrollTop / (expandedHeight - 56)))
    property real coverSize: expandedHeight - 26
    readonly property real expandedCover: actionsBelowCover ? Math.min(coverSize - 48, Math.max(64, (width - 48) * .26)) : coverSize
    readonly property real coverScale: (expandedCover * (1 - progress) + 32 * progress) / coverSize
    signal playRequested
    signal batchRequested
    signal selectRequested
    signal introRequested
    implicitHeight: expandedHeight - (expandedHeight - 56) * progress
    // Main owns the composited skin/material and atmosphere. EchoMusic's
    // final page-sticky-item rule makes the sliver transparent; painting
    // bg-main here would erase that material directly below the titlebar.
    RowLayout {
        id: headerRow
        anchors.fill: parent
        anchors.leftMargin: Theme.pageHorizontalInset
        anchors.rightMargin: Theme.pageHorizontalInset
        spacing: 20 - header.progress * 8
        Item {
            id: coverSlot
            objectName: header.objectNamePrefix + "songDetailCoverSlot"
            Layout.preferredWidth: header.coverSize * header.coverScale
            Layout.preferredHeight: header.coverSize * header.coverScale
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 10 + 2 * header.progress
            Loader {
                width: header.coverSize
                height: width
                scale: header.coverScale
                transformOrigin: Item.TopLeft
                sourceComponent: header.coverComponent
                EchoSkeleton {
                    objectName: header.objectNamePrefix + "songDetailCoverSkeleton"
                    anchors.fill: parent
                    variant: header.coverRound ? EchoSkeleton.Circle : EchoSkeleton.Block
                    visible: header.loading
                    animate: visible && header.resourceActive
                }
            }
        }
        ColumnLayout {
            // Preserve the header and sticky scroll heights when the action
            // row extends underneath the smaller artwork.
            // Collapsed columns share a 32px slot at y=12.
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.fillHeight: false
            Layout.preferredHeight: header.coverSize * (1 - header.progress) + 32 * header.progress
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 10 + 2 * header.progress
            Layout.bottomMargin: 16 * (1 - header.progress)
            spacing: 0
            EchoTextTagRow {
                id: titleLine
                objectName: header.objectNamePrefix + "songDetailTitleRow"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: header.heading
                color: Theme.text
                font: Theme.font(24 - 6.5 * header.progress, Theme.boldWeight)
                lineHeight: font.pixelSize * 1.25
                // Keep the glyph row centered in that slot using shared ink
                // metrics, rather than retaining the expanded top alignment.
                Layout.preferredHeight: lineHeight + (32 - lineHeight) * header.progress
                Layout.alignment: Qt.AlignTop
                textItem.objectName: header.objectNamePrefix + "songDetailTitleText"
                fillTextWidth: true
                spacing: 12
                // DetailPageSliverHeader's justify-between title row keeps
                // the shared type-badge at its right edge, including for long
                // titles. Opacity fades without changing the reserved width.
                EchoTag {
                    objectName: header.objectNamePrefix + "songDetailTypeTag"
                    visible: header.typeLabel.length > 0 && (!header.actionsBelowCover || header.progress < .72)
                    text: header.typeLabel.toUpperCase()
                    tone: EchoTag.Accent
                    font: Theme.spacedFont(10, Theme.semiboldWeight, .3)
                    opacity: Math.max(0, 1 - header.progress * 3.5)
                }
            }
            ColumnLayout {
                id: detailsArea
                enabled: header.progress <= .4
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                visible: header.progress < .72
                opacity: Math.max(0, 1 - header.progress * 3.5)
                spacing: 0
                // All current EchoMusic detail pages opt into space-evenly.
                // Each metadata row must be a separate slot, including the
                // default subtitle/metadata, so new pages inherit that rule.
                Item {
                    Layout.fillHeight: true
                    Layout.preferredHeight: 0
                }
                Loader {
                    id: primaryDetails
                    objectName: header.objectNamePrefix + "songDetailPrimaryDetails"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: false
                    active: header.detailsComponent !== null || header.subtitle.length > 0
                    visible: active
                    sourceComponent: header.detailsComponent ? header.detailsComponent : defaultDetails
                }
                Item {
                    visible: primaryDetails.active && (secondaryDetails.active || tertiaryDetails.active || introduction.visible)
                    Layout.fillHeight: true
                    Layout.preferredHeight: 0
                }
                Loader {
                    id: secondaryDetails
                    objectName: header.objectNamePrefix + "songDetailSecondaryDetails"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: false
                    active: header.secondaryDetailsComponent !== null
                    visible: active
                    sourceComponent: header.secondaryDetailsComponent
                }
                Item {
                    visible: secondaryDetails.active && (tertiaryDetails.active || introduction.visible)
                    Layout.fillHeight: true
                    Layout.preferredHeight: 0
                }
                Loader {
                    id: tertiaryDetails
                    objectName: header.objectNamePrefix + "songDetailTertiaryDetails"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: false
                    active: header.tertiaryDetailsComponent !== null
                    visible: active
                    sourceComponent: header.tertiaryDetailsComponent
                }
                Item {
                    visible: tertiaryDetails.active && introduction.visible
                    Layout.fillHeight: true
                    Layout.preferredHeight: 0
                }
                RowLayout {
                    id: introduction
                    objectName: header.objectNamePrefix + "songDetailDescription"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: false
                    Layout.minimumHeight: header.uniformMetadataRows ? 20 : 0
                    Layout.maximumHeight: header.uniformMetadataRows ? 20 : Number.POSITIVE_INFINITY
                    visible: header.uniformMetadataRows || descriptionLeading.active || preview.text.length > 0
                    spacing: 8
                    // Overflow is a layout input. Derive its budget from the
                    // anchored header and intrinsic content, never arranged
                    // child width/visibility inside this row.
                    readonly property real availableWidth: Math.max(0, headerRow.width - coverSlot.Layout.preferredWidth - headerRow.spacing - (descriptionLeading.active ? descriptionLeading.naturalWidth + spacing : 0))
                    Loader {
                        id: descriptionLeading
                        objectName: header.objectNamePrefix + "songDetailDescriptionLeading"
                        Layout.fillHeight: false
                        Layout.alignment: Qt.AlignBaseline
                        readonly property real naturalWidth: {
                            const content = item as Item;
                            return content ? content.implicitWidth : 0;
                        }
                        baselineOffset: {
                            const content = item as Item;
                            // Loader content starts at its origin. Feeding its
                            // arranged y back into the parent's baseline can
                            // recursively invalidate the layout during polish.
                            return content ? content.baselineOffset : 0;
                        }
                        active: header.descriptionLeadingComponent !== null
                        visible: active
                        sourceComponent: header.descriptionLeadingComponent
                    }
                    EchoTextTagRow {
                        id: preview
                        objectName: header.objectNamePrefix + "songDetailDescriptionPreview"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.fillHeight: false
                        Layout.alignment: header.uniformMetadataRows && text.length > 0 ? Qt.AlignBaseline : Qt.AlignVCenter
                        // Retain the elastic slot when empty so the count row
                        // has the same width/line box as an introduced page.
                        text: header.description.replace(/\s+/g, " ").trim()
                        font: header.descriptionFont
                        alignFontBaseline: header.uniformMetadataRows
                        color: Theme.secondaryText
                        lineHeight: 20
                        fillTextWidth: true
                    }
                    TextMetrics {
                        id: introductionMetrics
                        font: preview.font
                        text: preview.text
                    }
                    EchoActionButton {
                        id: detailsAction
                        objectName: header.objectNamePrefix + "songDetailDescriptionAction"
                        // Measure overflow against the full line before reserving button space.
                        visible: header.alwaysShowIntro || (preview.text.length > 0 && introductionMetrics.advanceWidth > introduction.availableWidth)
                        text: qsTr("查看详情")
                        Accessible.name: qsTr("查看完整简介")
                        font: Theme.font(11, Theme.semiboldWeight)
                        padding: 0
                        Layout.fillHeight: false
                        Layout.alignment: header.uniformMetadataRows ? Qt.AlignBaseline : Qt.AlignVCenter
                        baselineOffset: topPadding + (contentItem ? contentItem.baselineOffset : 0)
                        hoverEnabled: true
                        enabled: header.progress <= .4
                        onClicked: header.introRequested()
                        contentItem: EchoTextTagRow {
                            text: detailsAction.text
                            font: detailsAction.font
                            alignFontBaseline: header.uniformMetadataRows
                            lineHeight: 20
                            color: Theme.accentText
                        }
                        background: Rectangle {
                            color: "transparent"
                            radius: Theme.detailRadius
                            EchoDashedFrame {
                                anchors.fill: parent
                                solid: true
                                strokeColor: Theme.accent
                                radius: Theme.detailRadius
                                visible: detailsAction.visualFocus
                            }
                        }
                    }
                }
                Item {
                    Layout.fillHeight: true
                    Layout.preferredHeight: 0
                }
            }
            Item {
                enabled: header.progress <= .4
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: actions.implicitHeight
                Layout.fillHeight: false
                visible: header.progress < .72
                opacity: Math.max(0, 1 - header.progress * 3.5)
                RowLayout {
                    id: actions
                    objectName: header.objectNamePrefix + "songDetailActions"
                    anchors.fill: parent
                    anchors.leftMargin: header.actionsBelowCover ? -coverSlot.width - headerRow.spacing : 0
                    spacing: header.width < 380 ? 4 : 8
                    Loader {
                        visible: header.leadingActions !== null
                        sourceComponent: header.leadingActions
                        Layout.fillHeight: false
                    }
                    EchoSoftButton {
                        objectName: header.objectNamePrefix + "catalogPlayAll"
                        display: header.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        visible: header.showPlaybackActions
                        text: qsTr("播放")
                        glyph: "play"
                        accent: true
                        enabled: header.playable
                        onClicked: header.playRequested()
                    }
                    EchoSoftButton {
                        objectName: header.objectNamePrefix + "catalogBatch"
                        display: header.compactExpandedActions ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        visible: header.showPlaybackActions && header.showBatchAction
                        text: qsTr("批量")
                        glyph: "list"
                        enabled: header.playable
                        onClicked: header.batchRequested()
                    }
                    Loader {
                        sourceComponent: header.additionalActions
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }
            }
        }
        RowLayout {
            visible: header.progress >= .72
            spacing: 8
            EchoFilterButton {
                objectName: header.objectNamePrefix + "catalogRankFilter"
                visible: header.ranking
                expanded: header.selectionExpanded
                text: qsTr("榜单")
                Accessible.name: qsTr("选择排行榜")
                onClicked: header.selectRequested()
            }
            EchoIconButton {
                visible: header.showPlaybackActions
                glyph: "play"
                text: qsTr("播放")
                foreground: Theme.accentText
                enabled: header.playable
                onClicked: header.playRequested()
            }
            EchoIconButton {
                visible: header.showPlaybackActions && header.showBatchAction
                glyph: "list"
                text: qsTr("批量")
                enabled: header.playable
                onClicked: header.batchRequested()
            }
            Loader {
                sourceComponent: header.collapsedActions
            }
        }
    }
    EchoSkeleton {
        objectName: header.objectNamePrefix + "songDetailTitleSkeleton"
        parent: titleLine.textBox
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(420, parent.width * .72)
        height: titleLine.lineHeight * .8
        variant: EchoSkeleton.Text
        visible: header.headingLoading
        animate: header.resourceActive
    }
    Component {
        id: defaultDetails
        EchoTextTagRow {
            text: header.subtitle
            color: Theme.secondaryText
            font: Theme.font(13, Theme.semiboldWeight)
            fillTextWidth: true
        }
    }
    Component {
        id: defaultMetadata
        EchoTextTagRow {
            text: header.metadata
            color: Theme.secondaryText
            font: Theme.font(11, Theme.semiboldWeight)
            fillTextWidth: true
        }
    }
}
