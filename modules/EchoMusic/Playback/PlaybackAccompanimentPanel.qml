pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Playback
import EchoMusic.Theme
import EchoMusic.Controls

ColumnLayout {
    id: panel
    objectName: "accompanimentPanel"
    required property PlaybackService playback
    spacing: 0
    readonly property KtvMixer mixer: playback.ktvMixer
    readonly property bool ready: mixer.active && !mixer.pending
    readonly property bool canSelect: playback.hasTrack && !playback.loading && !mixer.pending && (ready || playback.sourceKind !== "local" && !playback.live)
    readonly property string applied: playback.appliedSongEffect
    readonly property bool single: !ready && (applied === "vocal" || applied === "accompaniment")
    readonly property real position: ready || mixer.pending ? mixer.balance : applied === "vocal" ? -1 : applied === "accompaniment" ? 1 : 0
    // Only round the readout. Keep the complementary gains at a displayed
    // total of 100 without quantizing the engine's continuous balance.
    readonly property int sidePercent: Math.round(Math.abs(position) * 100)
    readonly property bool vocal: position < 0
    readonly property string channel: !sidePercent ? qsTr("原声") : vocal ? qsTr("人声") : qsTr("伴奏")
    readonly property string levels: {
        if (!sidePercent || sidePercent === 100)
            return qsTr("%1 100%").arg(channel);
        return vocal ? qsTr("人声 %1% · 原声 %2%").arg(sidePercent).arg(100 - sidePercent) : qsTr("原声 %1% · 伴奏 %2%").arg(100 - sidePercent).arg(sidePercent);
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.minimumHeight: 34
        spacing: 6
        EchoTextLine {
            text: qsTr("伴唱")
            font: Theme.font(13, Theme.semiboldWeight)
            color: Theme.floating.text
        }
        EchoSwitch {
            objectName: "ktvMixSwitch"
            Accessible.name: qsTr("伴唱")
            compact: true
            colors: Theme.floating
            enabled: panel.mixer.pending || panel.mixer.active || (panel.playback.hasTrack && !panel.playback.loading)
            checked: panel.mixer.active || panel.mixer.pending
            onToggled: {
                panel.mixer.setEnabled(checked);
                checked = Qt.binding(() => panel.mixer.active || panel.mixer.pending);
            }
        }
        Item {
            Layout.fillWidth: true
        }
        EchoTextLine {
            objectName: "accompanimentChannel"
            visible: panel.ready || panel.single
            text: panel.channel
            color: Theme.floating.secondaryText
            font: Theme.font(11, Theme.regularWeight)
        }
        PlaybackLevelValue {
            valueName: "accompanimentValue"
            visible: panel.ready || panel.single
            percent: panel.sidePercent || 100
            colors: Theme.floating
        }
    }
    PlaybackLevelSlider {
        id: slider
        objectName: "ktvBalance"
        Accessible.name: qsTr("人声、原声与伴奏平衡")
        Accessible.description: panel.ready ? panel.levels : ""
        enabled: panel.ready || panel.mixer.pending
        opacity: enabled ? 1 : .5
        colors: Theme.floating
        from: -1
        to: 1
        referenceValue: 0
        bipolar: true
        stepSize: 0
        value: panel.position
        onMoved: panel.mixer.balance = value
    }
    Item {
        Layout.fillWidth: true
        implicitHeight: 24
        enabled: panel.canSelect
        opacity: enabled ? 1 : .5
        Preset {
            x: slider.mirrored ? parent.width - width : 0
            balance: -1
            text: qsTr("人声")
        }
        Preset {
            x: slider.referenceX - width / 2
            balance: 0
            text: qsTr("原声")
        }
        Preset {
            x: slider.mirrored ? 0 : parent.width - width
            balance: 1
            text: qsTr("伴奏")
        }
    }
    EchoDivider {
        Layout.fillWidth: true
        Layout.topMargin: 4
        lineColor: Theme.floating.surfaceOutline
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.minimumHeight: 38
        spacing: 6
        Rectangle {
            Layout.preferredWidth: 4
            Layout.preferredHeight: 4
            radius: 2
            color: Theme.floating.secondaryText
        }
        EchoTextLine {
            objectName: "ktvMixStatus"
            Layout.fillWidth: true
            fillTextWidth: true
            text: {
                if (panel.mixer.pending)
                    return qsTr("正在准备伴唱…");
                if (panel.ready)
                    return panel.levels;
                if (!panel.playback.hasTrack)
                    return qsTr("请先选择歌曲");
                if (panel.playback.loading)
                    return qsTr("正在加载音轨…");
                if (panel.mixer.error)
                    return panel.mixer.error;
                if (panel.single)
                    return qsTr("正在单独播放%1").arg(panel.channel);
                if (!panel.canSelect)
                    return qsTr("请使用曲库歌曲");
                return qsTr("点击刻度切换音轨，开启伴唱可连续调节");
            }
            wrap: true
            font: Theme.font(11, Theme.regularWeight)
            color: Theme.floating.secondaryText
        }
    }
    component Preset: EchoActionButton {
        id: preset
        required property int balance
        objectName: "ktvMixPreset-" + (balance + 1)
        readonly property bool selected: (panel.ready || panel.single || panel.applied === "none") && Math.abs(panel.position - balance) < .005
        implicitWidth: 38
        implicitHeight: 22
        padding: 0
        onClicked: panel.mixer.selectPreset(balance)
        contentItem: EchoTextLine {
            fillTextWidth: true
            text: preset.text
            font: Theme.font(11, Theme.regularWeight)
            color: preset.enabled && (preset.hovered || preset.visualFocus || preset.selected) ? Theme.floating.accentText : Theme.floating.secondaryText
            horizontalAlignment: Text.AlignHCenter
        }
        background: Item {
            EchoDashedFrame {
                anchors.fill: parent
                visible: preset.visualFocus
                solid: true
                strokeColor: Theme.floating.accent
                radius: Theme.detailRadius
            }
        }
    }
}
