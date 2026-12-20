pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: overview
    required property ArtistSection section
    required property ArtistDetailContext detail
    required property bool resourceActive
    readonly property var stats: section.facts
    readonly property real percent: {
        const raw = String(stats.percent ?? "").trim();
        if (!/^\d+(\.\d+)?%?$/.test(raw))
            return -1;
        const value = Number(raw.replace("%", ""));
        return value <= 100 ? value : -1;
    }
    readonly property real scaleFactor: Theme.store.globalFontSizeScale / 100
    readonly property var metrics: [
        {
            label: qsTr("听过的歌曲"),
            value: stats.plays != null ? qsTr("%1 首").arg(stats.plays) : "",
            suffix: stats.total != null ? qsTr("共 %1 首").arg(stats.total) : ""
        },
        {
            label: qsTr("听歌时长"),
            value: stats.duration != null ? qsTr("%1 分钟").arg(stats.duration > 0 ? Math.max(1, Math.floor(stats.duration / 60)) : 0) : ""
        },
        {
            label: qsTr("关注时长"),
            value: stats.follow_days != null ? qsTr("%1 天").arg(stats.follow_days) : ""
        }
    ].filter(item => item.value || item.suffix)
    objectName: "artistMemoryOverview"
    implicitHeight: section.signedIn && (percent >= 0 || metrics.length > 0) ? body.implicitHeight + 38 : 0
    visible: implicitHeight > 0
    Rectangle {
        anchors.fill: parent
        anchors.bottomMargin: 8
        radius: Theme.cardRadius
        color: Theme.floating.mutedSurface
        ColumnLayout {
            id: body
            anchors.centerIn: parent
            width: Math.max(0, parent.width - 36)
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                EchoCover {
                    Layout.preferredWidth: 42
                    Layout.preferredHeight: 42
                    source: overview.detail.listenerAvatar || overview.detail.detail.avatar_url || ""
                    placeholderGlyph: "user"
                    circular: true
                    resourceActive: overview.resourceActive
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: qsTr("%1 与 %2").arg(overview.detail.listenerName || qsTr("我")).arg(overview.detail.detail.name || qsTr("歌手"))
                        font: Theme.font(15, Theme.semiboldWeight)
                        color: Theme.floating.text
                    }
                    EchoTextLine {
                        text: qsTr("歌曲收听占比")
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.floating.secondaryText
                    }
                }
                EchoRollingNumber {
                    objectName: "artistListenPercent"
                    text: overview.percent >= 0 ? qsTr("%1%").arg(overview.percent) : "—"
                    color: Theme.floating.accentText
                    resourceActive: overview.resourceActive
                    font: Theme.font(23, Theme.boldWeight)
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 6
                radius: height / 2
                color: Theme.withAlpha(Theme.floating.text, .09)
                visible: overview.percent >= 0
                Rectangle {
                    objectName: "artistListenFill"
                    height: parent.height
                    radius: parent.radius
                    width: parent.width * Math.max(0, overview.percent) / 100
                    color: Theme.floating.accent
                }
            }
            GridLayout {
                objectName: "artistMemoryStats"
                Layout.fillWidth: true
                visible: overview.metrics.length > 0
                columns: Math.max(1, Math.min(overview.metrics.length, Math.floor(width / (116 * overview.scaleFactor))))
                uniformCellWidths: true
                rowSpacing: 10
                columnSpacing: 12
                Repeater {
                    model: overview.metrics
                    delegate: ColumnLayout {
                        id: metric
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 3
                        EchoTextLine {
                            Layout.fillWidth: true
                            text: [metric.modelData.label, metric.modelData.suffix].filter(Boolean).join(" · ")
                            color: Theme.floating.secondaryText
                            font: Theme.font(12, Theme.regularWeight)
                            wrap: true
                        }
                        EchoRollingNumber {
                            text: metric.modelData.value || "—"
                            color: Theme.floating.text
                            font: Theme.font(17, Theme.semiboldWeight)
                            resourceActive: overview.resourceActive
                        }
                    }
                }
            }
        }
    }
}
