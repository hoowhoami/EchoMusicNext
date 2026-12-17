pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.PluginSdk

Item {
    id: view
    required property EchoPluginGraphics graphics
    property alias radius: lens.radius
    property alias buttonGroup: lens.buttonGroup
    property alias thickness: lens.thickness
    property alias refraction: lens.refraction
    property alias dispersion: lens.dispersion
    property alias blur: lens.blur
    property alias highlight: lens.highlight
    property alias interactive: lens.interactive
    property alias tint: lens.tint
    property alias fallbackColor: lens.fallbackColor
    readonly property bool ready: lens.ready

    BackdropTexture {
        id: backdrop
        anchors.fill: parent
        graphics: view.graphics
    }
    EchoLiquidGlass {
        id: lens
        z: -1
        anchors.fill: parent
        source: backdrop.texture
    }
}
