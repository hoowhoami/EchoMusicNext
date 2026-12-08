pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.impl as ControlsImpl
import EchoMusic.Theme

Item {
    id: control
    property string name: "music"
    // Callers supply their actual surface/state foreground, like currentColor.
    property color color: Theme.text
    property bool resourceActive: true
    // A short glyph scale transition can rasterize at its stable endpoint
    // density instead of reloading the SVG on every animation frame.
    property Item rasterizationItem: control
    // Scale the existing raster without changing its logical geometry or
    // requesting another SVG texture at every frame of hover feedback.
    property real visualScale: 1
    property alias asynchronous: image.asynchronous
    property alias retainWhileLoading: image.retainWhileLoading
    readonly property alias status: image.status
    // Rasterize glyphs 1:1 at device pixels: the artwork bucket floor (32px)
    // would make a small icon render at ~2x its display size, and the bilinear
    // downscale then aliases line-art strokes (circles and hearts read as
    // staircases on a fractional-DPI screen).
    readonly property int rasterSize: Math.max(1, metrics.deviceSize.width, metrics.deviceSize.height)
    function visualCenter(): point {
        return EchoIconSource.visualCenter(control.name, Qt.size(control.width, control.height));
    }
    implicitWidth: 20
    implicitHeight: 20
    EchoImageMetrics {
        id: metrics
        item: control.rasterizationItem
        active: control.resourceActive && control.visible
        source: image.source
    }
    // SVG glyph geometry stays native. Decode density and hover feedback are
    // independent of pixel-phase compensation on bitmap artwork and dividers.
    Item {
        id: alignedSurface
        objectName: "iconAlignedSurface"
        scale: control.visualScale
        width: control.width
        height: control.height
        // ColorImage owns its tinted bitmap, not the original cached silhouette.
        // Keep that source referenced while active so cache eviction cannot turn
        // a color update back into an asynchronous request. This hidden Image
        // creates no scene-graph node; retiring the glyph clears both sources.
        Image {
            id: silhouette
            objectName: "iconSilhouette"
            anchors.fill: parent
            visible: false
            source: control.resourceActive && control.visible ? EchoIconSource.urlFor(control.name, "white") : ""
            sourceSize: Qt.size(control.rasterSize, control.rasterSize)
            fillMode: Image.PreserveAspectFit
            asynchronous: image.asynchronous
        }
        ControlsImpl.ColorImage {
            id: image
            objectName: "iconImage"
            anchors.fill: parent
            // Keep one cached silhouette while the foreground changes. Color
            // must not create a new asynchronous SVG request on every frame.
            source: silhouette.source
            defaultColor: "white"
            // Qt ColorImage treats transparent tint as "keep original". Apply
            // alpha separately so zero and partial foregrounds remain exact.
            color: Qt.rgba(control.color.r, control.color.g, control.color.b, 1)
            opacity: control.color.a
            sourceSize: silhouette.sourceSize
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }
    }
}
