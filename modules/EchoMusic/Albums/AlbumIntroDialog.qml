pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoTextDialog {
    id: dialog
    required property AlbumDetailContext detail
    required property bool audiobook
    readonly property var info: detail.detail
    readonly property string summary: String(info.summary || "").trim()
    readonly property string full: String(info.description || "")
    readonly property int count: detail.songs.totalCount
    readonly property string rating: info.rating > 0 ? (info.rating_count > 0 ? qsTr("%1 分（%2 人评分）").arg(Number(info.rating).toFixed(1)).arg(info.rating_count) : qsTr("%1 分").arg(Number(info.rating).toFixed(1))) : ""
    readonly property var facts: [
        {
            label: qsTr("语言"),
            value: info.language
        },
        {
            label: qsTr("发行时间"),
            value: String(info.published_at || "").split(/[ T]/)[0]
        },
        {
            label: qsTr("专辑类型"),
            value: info.category
        },
        {
            label: qsTr("唱片公司"),
            value: info.publisher
        },
        {
            label: qsTr("歌曲数量"),
            value: count ? qsTr("%1 首").arg(count) : ""
        },
        {
            label: qsTr("专辑时长"),
            value: info.duration_text
        },
        {
            label: qsTr("评分"),
            value: rating
        },
        {
            label: qsTr("风格"),
            value: info.style
        }
    ].filter(row => !!row.value)
    heading: audiobook ? qsTr("有声介绍") : qsTr("专辑介绍")
    text: !audiobook && summary && summary === full.trim() ? "" : full
    preferredWidth: audiobook ? 520 : 700
    windowHeightMargin: audiobook ? 240 : 80
    maximumHeight: 820
    leadingContent: audiobook ? null : metadata
    Component {
        id: metadata
        ColumnLayout {
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                EchoCover {
                    Layout.preferredWidth: 64
                    Layout.preferredHeight: 64
                    source: dialog.info.cover_url || ""
                    resourceActive: dialog.visible
                    placeholderGlyph: "vinyl"
                    cornerRadius: Theme.mediaRadius
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: dialog.info.title || ""
                        font: Theme.font(18, Theme.boldWeight)
                        color: Theme.floating.text
                        wrap: true
                    }
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: (dialog.info.artists || []).map(a => a.name).filter(Boolean).join(" / ")
                        visible: text.length > 0
                        font: Theme.font(13, Theme.mediumWeight)
                        color: Theme.floating.secondaryText
                        wrap: true
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                visible: dialog.facts.length > 0
                radius: Theme.cardRadius
                color: Theme.floating.mutedSurface
                implicitHeight: grid.implicitHeight + 32
                GridLayout {
                    id: grid
                    anchors.centerIn: parent
                    width: Math.max(0, parent.width - 36)
                    columns: width >= 510 * Theme.store.globalFontSizeScale / 100 ? 2 : 1
                    uniformCellWidths: true
                    columnSpacing: 16
                    rowSpacing: 12
                    Repeater {
                        model: dialog.facts
                        delegate: RowLayout {
                            id: fact
                            required property var modelData
                            spacing: 10
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            EchoTextLine {
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 60 * Theme.store.globalFontSizeScale / 100
                                text: fact.modelData.label
                                color: Theme.floating.secondaryText
                                font: Theme.font(13, Theme.regularWeight)
                            }
                            EchoTextLine {
                                Layout.fillWidth: true
                                text: String(fact.modelData.value)
                                color: Theme.floating.text
                                font: Theme.font(13, Theme.mediumWeight)
                                wrap: true
                            }
                        }
                    }
                }
            }
            EchoTextLine {
                Layout.fillWidth: true
                visible: text.length > 0
                text: (dialog.info.tags || []).filter(Boolean).join("　·　")
                color: Theme.floating.accentText
                font: Theme.font(12, Theme.mediumWeight)
                wrap: true
            }
            EchoTextLine {
                Layout.fillWidth: true
                visible: dialog.summary.length > 0
                text: qsTr("简短介绍")
                font: Theme.font(15, Theme.boldWeight)
                color: Theme.floating.text
            }
            EchoTextLine {
                Layout.fillWidth: true
                visible: text.length > 0
                text: dialog.summary
                font: Theme.font(14, Theme.regularWeight)
                color: Theme.floating.secondaryText
                wrap: true
            }
            EchoTextLine {
                Layout.fillWidth: true
                visible: dialog.text.length > 0 && dialog.summary.length > 0
                text: qsTr("完整介绍")
                font: Theme.font(15, Theme.boldWeight)
                color: Theme.floating.text
            }
        }
    }
}
