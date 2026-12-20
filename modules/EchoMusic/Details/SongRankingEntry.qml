pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

ColumnLayout {
    id: entry
    required property var modelData
    required property ThemeColors colors
    readonly property var history: modelData.history || []
    spacing: 6
    GridLayout {
        id: heading
        Layout.fillWidth: true
        columns: width < 300 * Theme.store.globalFontSizeScale / 100 ? 2 : 3
        columnSpacing: 12
        rowSpacing: 3
        EchoTextLine {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.columnSpan: heading.columns === 2 ? 2 : 1
            wrap: true
            text: entry.modelData.name || qsTr("未知榜单")
            color: entry.colors.text
            font: Theme.font(13, Theme.semiboldWeight)
        }
        EchoTextLine {
            Layout.fillWidth: heading.columns === 2
            visible: entry.modelData.count != null
            text: qsTr("累计上榜 %1 次").arg(entry.modelData.count ?? "")
            color: entry.colors.secondaryText
            font: Theme.font(11, Theme.regularWeight)
        }
        EchoTextLine {
            text: entry.modelData.top_ranking > 0 ? qsTr("最高第 %1 名").arg(entry.modelData.top_ranking) : entry.modelData.top_ranking === 0 ? qsTr("暂无排名") : "—"
            color: entry.colors.accentText
            font: Theme.font(12, Theme.semiboldWeight)
        }
    }
    GridLayout {
        id: days
        objectName: "songDailyRankings"
        Layout.fillWidth: true
        visible: entry.history.length > 0
        columns: Math.max(1, Math.min(4, Math.floor((width + columnSpacing) / (166 * Theme.store.globalFontSizeScale / 100 + columnSpacing))))
        columnSpacing: 12
        rowSpacing: 6
        uniformCellWidths: true
        Repeater {
            model: entry.history
            delegate: Rectangle {
                id: day
                required property var modelData
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: row.implicitHeight + 12
                color: Theme.withAlpha(entry.colors.tone, .045)
                radius: Theme.controlRadius
                RowLayout {
                    id: row
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 6
                    EchoTextLine {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: String(day.modelData.date || "").slice(0, 10) || "—"
                        color: entry.colors.secondaryText
                        font: Theme.font(11, Theme.regularWeight)
                    }
                    EchoTextLine {
                        objectName: "songDailyPosition"
                        text: day.modelData.position > 0 ? qsTr("第 %1 名").arg(day.modelData.position) : "—"
                        font: Theme.font(12, Theme.mediumWeight)
                        color: entry.colors.text
                    }
                }
            }
        }
    }
}
