pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import QtMultimedia
import EchoMusic.Controls
import EchoMusic.PluginSdk
import EchoMusic.Theme

Item {
    id: root
    required property EchoPluginViewContext view
    property real radius: Theme.mediaRadius
    readonly property bool ready: stream.ready
    readonly property bool live: visible && width > 0 && height > 0 && view && view.active && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    implicitWidth: 48
    implicitHeight: 48
    EchoCover {
        anchors.fill: parent
        resourceActive: root.live
        source: root.live ? root.view.player.coverUrl : ""
        coverScope: "lyrics"
        cornerRadius: root.radius
    }
    EchoPluginCoverStream {
        id: stream
        view: root.live ? root.view : null
        sink: output.item ? (output.item as VideoOutput).videoSink : null
    }
    Loader {
        id: output
        anchors.fill: parent
        active: stream.available
        visible: root.ready
        sourceComponent: VideoOutput {
            fillMode: VideoOutput.PreserveAspectCrop
            endOfStreamPolicy: VideoOutput.ClearOutput
            Rectangle {
                id: mask
                visible: false
                anchors.fill: parent
                radius: root.radius
                layer.enabled: root.ready && radius > 0
            }
            layer.enabled: root.ready && root.radius > 0
            layer.effect: MultiEffect {
                maskEnabled: true
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
                autoPaddingEnabled: false
                maskSource: mask
            }
        }
    }
}
