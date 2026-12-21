pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

ColumnLayout {
    id: root
    required property SongDetailContext detail
    required property ThemeColors colors
    required property bool resourceActive
    readonly property var summary: detail.musicIndex.summary || ({})
    readonly property var points: detail.musicIndex.points || []
    readonly property bool hasSummary: summary.index != null || summary.listeners != null || summary.rank != null
    readonly property bool showTrend: detail.musicIndex.points !== undefined || !!detail.musicIndex.trendLoading || !!detail.musicIndex.trendError
    visible: hasSummary || showTrend || !!detail.musicIndex.error
    objectName: "songIndexSection"
    spacing: 12
    function number(value: var): string {
        return value == null || value === "" || !Number.isFinite(Number(value)) ? "—" : Number(value).toLocaleString(Qt.locale(), "f", Number.isInteger(Number(value)) ? 0 : 2);
    }
    function change(value: var): string {
        if (value == null || value === "")
            return "";
        return (Number(value) > 0 ? "+" : "") + number(value);
    }
    function day(item: var): string {
        if (!item || !item.timestamp)
            return "";
        // Provider dates are midnight in China, independent of the desktop zone.
        return new Date((Number(item.timestamp) + 28800) * 1000).toISOString().slice(5, 10);
    }
    RowLayout {
        Layout.fillWidth: true
        EchoTextLine {
            Layout.fillWidth: true
            text: qsTr("酷狗音乐指数")
            font: Theme.font(14, Theme.boldWeight)
            color: root.colors.text
        }
        EchoTextLine {
            text: root.summary.date || ""
            color: root.colors.secondaryText
            font: Theme.font(11, Theme.regularWeight)
        }
    }
    Rectangle {
        Layout.fillWidth: true
        visible: root.hasSummary || root.showTrend
        implicitHeight: content.implicitHeight + 32
        color: root.colors.mutedSurface
        radius: Theme.cardRadius
        ColumnLayout {
            id: content
            width: Math.max(0, parent.width - 36)
            x: 18
            y: 16
            spacing: 14
            GridLayout {
                Layout.fillWidth: true
                visible: root.hasSummary
                columns: width < 350 * Theme.store.globalFontSizeScale / 100 ? 1 : 3
                uniformCellWidths: true
                columnSpacing: 10
                rowSpacing: 8
                Repeater {
                    // Keep the three wheels alive across independent index responses.
                    model: 3
                    delegate: ColumnLayout {
                        id: metric
                        required property int index
                        readonly property string delta: root.change(index === 0 ? root.summary.index_change : index === 1 ? root.summary.rank_change : root.summary.new_listeners)
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 3
                        EchoTextLine {
                            Layout.fillWidth: true
                            text: [qsTr("音乐指数"), qsTr("指数排名"), qsTr("累计听众")][metric.index]
                            color: root.colors.secondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        EchoRollingNumber {
                            objectName: "songIndexMetric-" + metric.index
                            resourceActive: root.resourceActive && root.hasSummary
                            text: {
                                if (metric.index === 1)
                                    return root.summary.rank > 0 ? qsTr("第 %1 名").arg(root.number(root.summary.rank)) : "—";
                                return root.number(metric.index === 0 ? root.summary.index : root.summary.listeners);
                            }
                            color: root.colors.text
                            font: Theme.font(17, Theme.semiboldWeight)
                        }
                        EchoTextLine {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: metric.delta
                            color: root.colors.accentText
                            font: Theme.font(11, Theme.mediumWeight)
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.showTrend
                EchoTabBar {
                    id: windows
                    objectName: "songIndexWindows"
                    Layout.fillWidth: true
                    compact: true
                    colors: root.colors
                    labels: [qsTr("30 天"), qsTr("90 天"), qsTr("近一年")]
                    currentIndex: [30, 90, 366].indexOf(root.detail.trendDays)
                    onPicked: index => root.detail.selectTrendDays([30, 90, 366][index])
                }
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    EchoTextLine {
                        text: qsTr("指数趋势")
                        color: root.colors.secondaryText
                        font: Theme.font(12, Theme.mediumWeight)
                    }
                    EchoTextLine {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        text: plot.selected >= 0 ? root.day(root.points[plot.selected]) + "   " + root.number(root.points[plot.selected]?.index) : ""
                        color: root.colors.accentText
                        font: Theme.font(12, Theme.semiboldWeight)
                    }
                }
                Item {
                    id: plot
                    objectName: "songIndexPlot"
                    Layout.fillWidth: true
                    implicitHeight: 72
                    visible: root.points.length > 0
                    activeFocusOnTab: true
                    readonly property real first: Number(root.points[0]?.timestamp || 0)
                    readonly property real last: Number(root.points[root.points.length - 1]?.timestamp || 0)
                    readonly property real step: width / Math.max(1, (last - first) / 86400 + 1)
                    function nearest(x: real): int {
                        if (!root.points.length)
                            return -1;
                        const time = first + (x / Math.max(step, 0.001) - 0.5) * 86400;
                        let low = 0;
                        let high = root.points.length - 1;
                        while (low < high) {
                            const mid = Math.floor((low + high) / 2);
                            if (time < (root.points[mid].timestamp + root.points[mid + 1].timestamp) / 2)
                                high = mid;
                            else
                                low = mid + 1;
                        }
                        return low;
                    }
                    onFirstChanged: cursor = -1
                    readonly property real peak: root.points.reduce((max, item) => Math.max(max, Number(item.index) || 0), 1)
                    property int cursor: -1
                    readonly property int selected: hover.hovered ? nearest(hover.point.position.x) : activeFocus ? Math.max(0, Math.min(root.points.length - 1, cursor)) : -1
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("%1音乐指数").arg(windows.labels[windows.currentIndex])
                    Accessible.description: selected >= 0 ? root.day(root.points[selected]) + " " + root.number(root.points[selected]?.index) : ""
                    Keys.onLeftPressed: cursor = Math.max(0, selected - 1)
                    Keys.onRightPressed: cursor = Math.min(root.points.length - 1, selected + 1)
                    HoverHandler {
                        id: hover
                    }
                    Repeater {
                        model: root.points
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            x: ((Number(modelData.timestamp) - plot.first) / 86400 + .14) * plot.step
                            width: plot.step * .72
                            anchors.bottom: parent.bottom
                            height: Math.max(0, Number(modelData.index) || 0) / plot.peak * plot.height
                            radius: Math.min(3, width / 2)
                            color: Theme.withAlpha(root.colors.accentText, plot.selected === index ? 1 : .52)
                        }
                    }
                }
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 72
                    visible: !plot.visible && !root.detail.musicIndex.trendError
                    text: root.detail.musicIndex.trendLoading ? qsTr("正在加载趋势…") : qsTr("该时段暂无指数")
                    color: root.colors.secondaryText
                    horizontalAlignment: Text.AlignHCenter
                    font: Theme.font(12, Theme.regularWeight)
                }
                Loader {
                    Layout.fillWidth: true
                    visible: active
                    active: !!root.detail.musicIndex.trendError
                    sourceComponent: EchoLoadError {
                        message: root.detail.musicIndex.trendError || ""
                        onRetryRequested: root.detail.retryTrend()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: plot.visible
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: root.day(root.points[0])
                        color: root.colors.secondaryText
                        font: Theme.font(11, Theme.regularWeight)
                    }
                    EchoTextLine {
                        text: root.day(root.points[root.points.length - 1])
                        color: root.colors.secondaryText
                        font: Theme.font(11, Theme.regularWeight)
                    }
                }
            }
        }
    }
    Loader {
        Layout.fillWidth: true
        visible: active
        active: !!root.detail.musicIndex.error
        sourceComponent: EchoLoadError {
            message: root.detail.musicIndex.error || ""
            onRetryRequested: root.detail.retryIndex()
        }
    }
}
