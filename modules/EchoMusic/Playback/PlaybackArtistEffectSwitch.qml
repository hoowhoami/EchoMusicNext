pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

RowLayout {
    id: row
    required property PlaybackAudioControls audio
    spacing: 8
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Label {
            id: title
            text: qsTr("歌手音效自动切换")
            color: Theme.floating.text
            font: Theme.font(11, Theme.semiboldWeight)
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("独唱时使用已下载的歌手音效，切换歌手或停止后恢复")
            wrapMode: Text.Wrap
            font: Theme.font(10, Theme.regularWeight)
            color: Theme.floating.secondaryText
        }
    }
    EchoSwitch {
        objectName: "artistEffectAutoSwitch"
        Accessible.name: title.text
        compact: true
        colors: Theme.floating
        checked: row.audio.artistAutoSwitch
        onToggled: row.audio.artistAutoSwitch = checked
    }
}
