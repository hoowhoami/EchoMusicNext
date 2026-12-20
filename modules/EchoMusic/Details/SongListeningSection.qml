pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.Theme

ColumnLayout {
    id: section
    required property SongDetailContext detail
    required property ThemeColors colors
    required property RouteController router
    required property bool resourceActive
    signal navigated
    objectName: "songListeningSection"
    readonly property var facts: detail.listening
    readonly property bool artistStats: facts.artist_songs > 0 || facts.artist_seconds > 0
    readonly property real scaleFactor: Theme.store.globalFontSizeScale / 100
    readonly property var metrics: [
        {
            label: qsTr("首次收听"),
            icon: "headphones",
            value: facts.first_listen,
            note: facts.listen_note
        },
        {
            label: qsTr("相遇天数"),
            icon: "calendar",
            value: facts.meet_days != null ? qsTr("%1 天").arg(number(facts.meet_days)) : "",
            note: facts.meet_note
        },
        {
            label: qsTr("累计播放"),
            icon: "player-play",
            value: [facts.plays != null ? qsTr("%1 次").arg(number(facts.plays)) : "", facts.minutes != null ? qsTr("%1 分钟").arg(number(facts.minutes)) : ""].filter(Boolean).join(" · "),
            note: facts.play_note
        },
        {
            label: qsTr("首次红心"),
            icon: "heart",
            value: facts.first_like,
            note: facts.like_note
        }
    ].filter(item => item.value || item.note)
    function number(value: real): string {
        return value.toLocaleString(Qt.locale("zh_CN"), "f", 0);
    }
    function openArtist(): void {
        if (facts.artist_id && router.navigate("artist-detail", {
            dialog: "memory"
        }, facts.artist_id))
            navigated();
    }
    visible: !!facts.loaded || !!facts.error
    spacing: 12
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        EchoTextLine {
            Layout.fillWidth: true
            text: qsTr("听歌足迹")
            font: Theme.font(14, Theme.boldWeight)
            color: section.colors.text
        }
        EchoIcon {
            visible: section.facts.listeners != null
            Layout.preferredWidth: 14
            Layout.preferredHeight: 14
            name: "headphones"
            color: section.colors.secondaryText
        }
        EchoTextLine {
            visible: section.facts.listeners != null
            text: visible ? qsTr("%1 人在听").arg(section.number(section.facts.listeners)) : ""
            font: Theme.font(12, Theme.mediumWeight)
            color: section.colors.secondaryText
        }
        EchoSoftButton {
            objectName: "songArtistMemory"
            visible: !!section.facts.artist_id
            text: qsTr("歌手足迹")
            plain: true
            leftPadding: 10
            rightPadding: 0
            implicitHeight: 20
            foreground: section.colors.accentText
            font: Theme.font(12, Theme.mediumWeight)
            onClicked: section.openArtist()
        }
    }
    Rectangle {
        Layout.fillWidth: true
        visible: section.metrics.length > 0
        implicitHeight: grid.implicitHeight + 32
        color: section.colors.mutedSurface
        radius: Theme.cardRadius
        GridLayout {
            id: grid
            x: 18
            y: 16
            width: Math.max(0, parent.width - 36)
            uniformCellWidths: true
            columns: Math.max(1, Math.min(section.metrics.length, Math.floor((width + 12) / (199 * section.scaleFactor))))
            rowSpacing: 16
            columnSpacing: 12
            Repeater {
                model: section.metrics
                delegate: RowLayout {
                    id: metric
                    required property var modelData
                    readonly property bool inlineNote: section.metrics.length === 1 && grid.width > 420 * section.scaleFactor
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.alignment: Qt.AlignTop
                    spacing: 10
                    Rectangle {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        radius: Theme.controlRadius
                        color: Theme.withAlpha(section.colors.accentText, .1)
                        EchoIcon {
                            anchors.centerIn: parent
                            width: 16
                            height: 16
                            name: metric.modelData.icon
                            color: section.colors.accentText
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: !metric.inlineNote
                        spacing: 4
                        EchoTextLine {
                            Layout.fillWidth: !metric.inlineNote
                            text: metric.modelData.label
                            font: Theme.font(12, Theme.regularWeight)
                            color: section.colors.secondaryText
                        }
                        EchoTextLine {
                            visible: !!metric.modelData.value
                            Layout.fillWidth: !metric.inlineNote
                            text: metric.modelData.value || ""
                            font: Theme.font(15, Theme.semiboldWeight)
                            color: section.colors.text
                            wrap: true
                        }
                        EchoTextLine {
                            visible: !metric.inlineNote && !!metric.modelData.note
                            Layout.fillWidth: true
                            text: metric.modelData.note || ""
                            font: Theme.font(12, Theme.regularWeight)
                            color: section.colors.secondaryText
                            wrap: true
                        }
                    }
                    EchoTextLine {
                        visible: metric.inlineNote && !!metric.modelData.note
                        Layout.fillWidth: true
                        Layout.leftMargin: 14
                        text: metric.modelData.note || ""
                        font: Theme.font(12, Theme.regularWeight)
                        color: section.colors.secondaryText
                        wrap: true
                    }
                }
            }
        }
    }
    Rectangle {
        Layout.fillWidth: true
        visible: section.artistStats
        color: section.colors.mutedSurface
        radius: Theme.cardRadius
        implicitHeight: artistRow.implicitHeight + 32
        GridLayout {
            id: artistRow
            x: 18
            y: 16
            width: Math.max(0, parent.width - 36)
            columns: width < 540 * section.scaleFactor ? 1 : 2
            columnSpacing: 16
            rowSpacing: 12
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                EchoCover {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 40
                    circular: true
                    placeholderGlyph: "user"
                    colors: section.colors
                    source: section.facts.avatar || ""
                    resourceActive: section.resourceActive && section.artistStats
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    EchoTextLine {
                        Layout.fillWidth: true
                        text: qsTr("我与%1的听歌回忆").arg(section.facts.artist || qsTr("歌手"))
                        color: section.colors.text
                        font: Theme.font(14, Theme.semiboldWeight)
                        wrap: true
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                Repeater {
                    model: 2
                    delegate: ColumnLayout {
                        id: stat
                        required property int index
                        readonly property real amount: index === 0 ? section.facts.artist_songs || 0 : section.facts.artist_seconds > 0 ? Math.max(1, Math.round(section.facts.artist_seconds / 60)) : 0
                        Layout.fillWidth: true
                        visible: amount > 0
                        spacing: 4
                        EchoTextLine {
                            text: stat.index === 0 ? qsTr("听歌总数") : qsTr("听歌时长")
                            color: section.colors.secondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        EchoRollingNumber {
                            resourceActive: section.resourceActive && stat.visible
                            text: (stat.index === 0 ? qsTr("%1 首") : qsTr("%1 分钟")).arg(section.number(stat.amount))
                            font: Theme.font(17, Theme.semiboldWeight)
                            color: section.colors.text
                        }
                    }
                }
            }
        }
    }
    EchoTextLine {
        Layout.fillWidth: true
        visible: !!section.facts.loaded && !section.artistStats && section.metrics.length === 0
        text: qsTr("还没有这首歌的听歌记录")
        color: section.colors.secondaryText
        font: Theme.font(12, Theme.regularWeight)
    }
    Loader {
        Layout.fillWidth: true
        active: !!section.facts.error
        visible: active
        sourceComponent: EchoLoadError {
            message: section.facts.error || ""
            onRetryRequested: section.detail.retryListening()
        }
    }
}
