pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Shell

// Attach to an existing visual root without changing its layout, input
// hierarchy or ownership. A live Qt layer still repaints on content changes.
EchoFrameActivity {
    id: boundary
    required property Item target
    required property real uiScale
    property Flickable view: null
    property bool enabled: true
    property int maxPixels: 3 * 1024 * 1024
    readonly property real density: uiScale * target.Screen.devicePixelRatio
    readonly property real pixelWidth: target.width * density
    readonly property real pixelHeight: target.height * density
    readonly property size textureSize: Qt.size(Math.round(pixelWidth), Math.round(pixelHeight))
    onTextureSizeChanged: reset()
    sourceWindow: {
        if (!enabled || !target.visible || target.opacity !== 1 || !target.Window.window || !target.Window.window.visible || target.Window.visibility === Window.Minimized)
            return null;
        if (target.GraphicsInfo.shaderType !== GraphicsInfo.RhiShader || target.GraphicsInfo.api === GraphicsInfo.Null)
            return null;
        if (view && (!view.visible || view.moving || view.EchoWheelScroll.running))
            return null;
        // Fractional rasters would resample native text. Bound the color
        // attachment in physical pixels, including application zoom.
        if (pixelWidth <= 0 || pixelHeight <= 0 || pixelWidth * pixelHeight > maxPixels)
            return null;
        if (Math.abs(pixelWidth - textureSize.width) >= 0.001 || Math.abs(pixelHeight - textureSize.height) >= 0.001)
            return null;
        return target.Window.window;
    }
    // A scrollbar, keyboard or programmatic jump need not set moving.
    readonly property Connections scroll: Connections {
        target: boundary.sourceWindow ? boundary.view : null
        function onContentXChanged(): void {
            boundary.reset();
        }
        function onContentYChanged(): void {
            boundary.reset();
        }
    }
}
