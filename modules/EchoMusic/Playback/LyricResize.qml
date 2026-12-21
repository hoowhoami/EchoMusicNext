pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Playback

// Measure at a stable font size while the viewport scales the same glyphs.
// Large jumps and explicit font preferences must take effect immediately.
Timer {
    id: resize
    required property bool active
    required property real targetSize
    required property LyricSkinStyle style
    property real sampledSize: 0
    property real sampledStyleScale: 1
    readonly property real layoutSize: active && sampledSize > 0 ? sampledSize : targetSize
    readonly property real factor: layoutSize > 0 && targetSize > 0 ? targetSize / layoutSize : 1
    interval: 120

    function settle(): void {
        stop();
        sampledSize = targetSize;
        sampledStyleScale = style?.fontScale ?? 1;
    }
    Component.onCompleted: settle()
    onActiveChanged: settle()
    onTargetSizeChanged: {
        if (!active || !style || style.fontScale !== sampledStyleScale || Math.abs(targetSize - sampledSize) > sampledSize * .125)
            settle();
        else if (targetSize === sampledSize)
            stop();
        else
            restart();
    }
    onTriggered: settle()
}
