pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: pane
    required property PlaybackAudioControls audio
    property Item editorHost: pane
    property real uiScale: 1
    readonly property bool editing: (panelLoader.item as DspProviderPanel)?.editing ?? false

    Column {
        anchors.centerIn: parent
        width: parent.width - 32
        spacing: 5
        visible: pane.audio.providers.count === 0
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: pane.audio.providers.busy ? qsTr("正在查找音效引擎") : qsTr("尚未导入音效引擎")
            font: Theme.font(12, Theme.boldWeight)
            color: Theme.floating.text
        }
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: pane.audio.providers.busy ? qsTr("正在读取已安装的第三方音效引擎") : qsTr("请前往“设置 → 音效管理”导入第三方音效引擎")
            font: Theme.font(10, Theme.semiboldWeight)
            color: Theme.floating.secondaryText
        }
    }
    Label {
        anchors.centerIn: parent
        visible: pane.audio.providers.count > 0 && !pane.audio.selectedProviderId.length
        text: qsTr("请从上方下拉框选择音效引擎")
        font: Theme.font(12, Theme.semiboldWeight)
        color: Theme.floating.secondaryText
    }
    Loader {
        id: panelLoader
        anchors.fill: parent
        anchors.topMargin: 4
        active: pane.audio.providerId.length > 0
        sourceComponent: DspProviderPanel {
            audio: pane.audio
            editorHost: pane.editorHost
            uiScale: pane.uiScale
        }
    }
}
