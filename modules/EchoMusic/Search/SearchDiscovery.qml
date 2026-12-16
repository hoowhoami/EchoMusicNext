pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Search

ColumnLayout {
    id: discovery
    objectName: "searchDiscoveryPanel"
    required property SearchModel service
    property ThemeColors colors: Theme.floating
    property bool pageActive: true
    property bool historyExpanded: false
    onPageActiveChanged: if (!pageActive)
        historyExpanded = false
    signal keywordPicked(string keyword)
    signal historyEdited
    spacing: 16
    ColumnLayout {
        Layout.fillWidth: true
        visible: !discovery.service.discoveryLoading && discovery.service.searchHistory.length > 0
        spacing: 12
        RowLayout {
            Layout.fillHeight: false
            spacing: 5
            Layout.fillWidth: true
            Text {
                textFormat: Text.PlainText
                text: qsTr("历史搜索")
                color: discovery.colors.text
                font: Theme.font(15, Theme.semiboldWeight)
            }
            Item {
                Layout.fillWidth: true
            }
            EchoIconButton {
                colors: discovery.colors
                objectName: "searchHistoryClear"
                glyph: "trash"
                text: qsTr("清空搜索历史")
                padding: 6
                tooltipText: text
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                onClicked: {
                    discovery.service.clearHistory();
                    discovery.historyEdited();
                }
            }
        }
        Item {
            id: historyViewport
            objectName: "searchHistoryViewport"
            Layout.fillWidth: true
            readonly property real rowHeight: 28
            readonly property real rowSpacing: 8
            readonly property real collapsedHeight: rowHeight * 2 + rowSpacing
            readonly property bool canExpand: chips.implicitHeight > collapsedHeight + 0.5
            implicitHeight: discovery.historyExpanded ? chips.implicitHeight : Math.min(chips.implicitHeight, collapsedHeight)
            // Hidden rows are transparent and disabled; keep corner actions
            // outside the row bounds without clipping their hit area.
            onCanExpandChanged: if (!canExpand)
                discovery.historyExpanded = false
            Flow {
                id: chips
                objectName: "searchHistoryFlow"
                // Keep the action lane independent of measured Flow geometry.
                // This avoids width/height feedback at the two-row boundary.
                width: Math.max(0, historyViewport.width - (discovery.service.searchHistory.length > 2 ? 36 : 0))
                spacing: historyViewport.rowSpacing
                // History is bounded at twenty domain records, not a result list.
                Repeater {
                    model: discovery.service.searchHistory
                    delegate: EchoActionButton {
                        id: chip
                        objectName: "searchHistoryChip"
                        required property string modelData
                        readonly property bool shown: discovery.historyExpanded || y + height <= historyViewport.collapsedHeight + 0.5
                        text: modelData
                        implicitHeight: historyViewport.rowHeight
                        implicitWidth: Math.max(0, Math.min(chips.width, 240, chipContent.implicitWidth + leftPadding + rightPadding))
                        leftPadding: 12
                        rightPadding: 4
                        topPadding: 4
                        bottomPadding: 4
                        hoverEnabled: true
                        opacity: shown ? 1 : 0
                        enabled: discovery.pageActive && shown
                        Accessible.name: text
                        Accessible.ignored: !shown
                        onClicked: discovery.keywordPicked(modelData)
                        background: Rectangle {
                            color: chip.hovered || chip.visualFocus ? discovery.colors.hover : "transparent"
                            radius: Theme.buttonRadius(width, height)
                            EchoGlassButton {
                                anchors.fill: parent
                                presented: chip.shown && discovery.pageActive
                                pressed: chip.down
                                highlighted: chip.hovered || chip.visualFocus
                                fill: Theme.withAlpha(discovery.colors.elevated, highlighted ? 0.42 : 0.18)
                            }
                            border.width: chip.visualFocus ? 1 : 0
                            border.color: discovery.colors.accentText
                        }
                        contentItem: RowLayout {
                            id: chipContent
                            spacing: 4
                            EchoTextLine {
                                id: historyLabel
                                objectName: "searchHistoryText"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: chip.text
                                color: discovery.colors.text
                                font: Theme.font(12, Theme.mediumWeight)
                                lineHeight: 20
                            }
                        }
                        EchoIconButton {
                            id: historyDelete
                            objectName: "searchHistoryDelete"
                            x: chip.width - width / 2
                            y: -height / 2
                            width: 18
                            height: 18
                            visible: chip.shown && (chip.hovered || chip.visualFocus || hovered || visualFocus)
                            colors: discovery.colors
                            glyph: "x"
                            text: qsTr("删除历史 %1").arg(chip.text)
                            padding: 4
                            Accessible.ignored: !visible
                            background: Rectangle {
                                radius: height / 2
                                color: historyDelete.hovered ? discovery.colors.card : discovery.colors.elevated
                                border.width: 1
                                border.color: historyDelete.visualFocus ? discovery.colors.accentText : discovery.colors.controlBorder
                            }
                            onClicked: {
                                discovery.service.removeHistory(chip.modelData);
                                discovery.historyEdited();
                            }
                        }
                        HoverHandler {
                            id: historyHover
                            parent: historyLabel
                        }
                        EchoToolTip {
                            parent: historyLabel
                            requestedVisible: chip.enabled && historyHover.hovered && historyLabel.isTruncated()
                            text: chip.text
                        }
                    }
                }
            }
            EchoIconButton {
                id: historyToggle
                objectName: "searchHistoryToggle"
                x: parent.width - width
                y: Math.max(0, Math.min(historyViewport.collapsedHeight, parent.height) - height)
                width: 28
                height: 28
                visible: historyViewport.canExpand
                enabled: discovery.pageActive
                colors: discovery.colors
                glyph: discovery.historyExpanded ? "chevron-up" : "chevron-down"
                text: discovery.historyExpanded ? qsTr("收起搜索历史") : qsTr("展开全部搜索历史（%1项）").arg(discovery.service.searchHistory.length)
                Accessible.description: discovery.historyExpanded ? qsTr("已展开") : qsTr("当前显示前两行")
                padding: 7
                background: Rectangle {
                    radius: height / 2
                    color: historyToggle.hovered || historyToggle.visualFocus ? discovery.colors.hover : "transparent"
                    border.width: 1
                    border.color: historyToggle.visualFocus ? discovery.colors.accentText : discovery.colors.controlBorder
                }
                onClicked: {
                    discovery.historyExpanded = !discovery.historyExpanded;
                    if (!activeFocus)
                        forceActiveFocus(Qt.MouseFocusReason);
                }
            }
        }
        Item {
            Layout.preferredHeight: 8
        }
    }
    Repeater {
        model: discovery.service.discoveryLoading ? 2 : 0
        delegate: Rectangle {
            Layout.fillWidth: true
            implicitHeight: 20 + 20 + 16 + 132 + 20
            color: discovery.colors.hotCard
            radius: Theme.cardRadius
            EchoSkeleton {
                x: 20
                y: 20
                width: 80
                height: 20
                animate: discovery.pageActive
            }
            GridLayout {
                x: 20
                y: 56
                width: parent.width - 40
                columns: 3
                rowSpacing: 4
                columnSpacing: 20
                Repeater {
                    model: 9
                    EchoSkeleton {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 40
                        animate: discovery.pageActive
                    }
                }
            }
        }
    }
    Repeater {
        model: discovery.service.discoveryLoading ? null : discovery.service.hotGroups
        delegate: Rectangle {
            id: group
            required property string groupTitle
            required property list<string> keywords
            required property list<string> reasons
            Layout.fillWidth: true
            implicitHeight: content.implicitHeight + (width <= 360 ? 32 : 40)
            radius: Theme.cardRadius
            color: discovery.colors.hotCard
            ColumnLayout {
                id: content
                x: group.width <= 360 ? 16 : 20
                y: x
                width: group.width - x * 2
                spacing: 16
                Text {
                    textFormat: Text.PlainText
                    text: group.groupTitle
                    color: discovery.colors.text
                    font: Theme.font(17, Theme.strongWeight)
                    Layout.preferredHeight: 24
                }
                GridLayout {
                    id: grid
                    Layout.fillWidth: true
                    flow: GridLayout.TopToBottom
                    columns: discovery.width > 580 ? 3 : discovery.width > 360 ? 2 : 1
                    rows: Math.max(1, Math.ceil(group.keywords.length / columns))
                    columnSpacing: discovery.width > 580 ? 20 : 12
                    rowSpacing: 4
                    Repeater {
                        model: group.keywords
                        delegate: EchoActionButton {
                            id: hot
                            objectName: "searchHotKeyword"
                            required property int index
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            Layout.preferredWidth: (content.width - (grid.columns - 1) * grid.columnSpacing) / grid.columns
                            Layout.maximumWidth: Layout.preferredWidth
                            implicitHeight: 40
                            padding: 4
                            hoverEnabled: true
                            Accessible.name: modelData
                            onClicked: discovery.keywordPicked(modelData)
                            background: Rectangle {
                                radius: Theme.controlRadius
                                color: hot.hovered || hot.visualFocus ? Theme.withAlpha(Theme.accent, 0.10) : "transparent"
                            }
                            contentItem: RowLayout {
                                spacing: 8
                                Text {
                                    textFormat: Text.PlainText
                                    text: hot.index + 1
                                    Layout.preferredWidth: 20
                                    font: Theme.font(14, Theme.semiboldWeight)
                                    color: hot.index < 3 || hot.hovered ? discovery.colors.accentText : discovery.colors.secondaryText
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    text: hot.modelData
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font: Theme.font(13, hot.index < 3 ? Theme.semiboldWeight : Theme.regularWeight)
                                    color: hot.hovered ? discovery.colors.accentText : hot.index < 3 ? discovery.colors.text : discovery.colors.secondaryText
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    readonly property string reason: group.reasons[hot.index] || ""
                                    text: reason
                                    visible: reason.length > 0 && reason.length <= 2 && reason !== hot.modelData
                                    color: discovery.colors.accentText
                                    font: Theme.font(10, Theme.regularWeight)
                                }
                            }
                        }
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    visible: !group.keywords.length
                    text: qsTr("暂无热门搜索")
                    color: discovery.colors.secondaryText
                    font: Theme.font(12, Theme.regularWeight)
                }
            }
        }
    }
    Text {
        textFormat: Text.PlainText
        visible: !discovery.service.discoveryLoading && discovery.service.hotGroups.rowCount() === 0
        text: qsTr("暂无热门搜索")
        color: discovery.colors.secondaryText
        font: Theme.font(12, Theme.regularWeight)
    }
}
