pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls

// Only the active route publishes a view. The small optical strip has no
// input handlers and never captures a title, player, scrollbar or popup.
Loader {
    id: edge
    required property Flickable view
    required property bool leading
    required property real outside
    property Item titleTexture: null
    // Only publish the view's content. Each lens owner captures its own
    // region of that item, without drawing a blurred copy over the page.
    readonly property Item backdrop: (item as Strip)?.adjacent ? view?.contentItem ?? null : null
    readonly property real feather: 24
    height: outside + feather
    readonly property real remaining: !view ? 0 : leading ? view.contentY - view.originY : view.originY + view.contentHeight - view.contentY - view.height
    active: visible && width > 0 && view !== null && remaining > 0 && !(leading ? view.atYBeginning : view.atYEnd)
    opacity: Math.min(1, Math.max(0, remaining / feather))
    sourceComponent: Strip {}
    component Strip: Item {
        id: strip
        EchoPopupAnchor {
            id: bounds
            item: strip
            coordinateItem: edge.view
        }
        // A fixed page header or footer separates some viewports from the
        // window chrome. Never project unrelated rows across that boundary.
        readonly property real seam: edge.leading ? -bounds.rect.y : (edge.view?.height ?? 0) - bounds.rect.y
        // Some pages reserve a small bottom inset inside the feather.
        readonly property bool adjacent: bounds.available && (edge.leading ? Math.abs(seam - edge.outside) < 1 : seam > 0 && seam <= edge.feather + 1)
        // Complete the gap up to the player, including a page's bottom
        // inset. The player capture starts where this one ends.
        ShaderEffectSource {
            id: gap
            visible: false
            sourceItem: edge.leading ? null : edge.backdrop
            sourceRect: Qt.rect(bounds.rect.x + (edge.view?.contentX ?? 0), (edge.view?.contentY ?? 0) + (edge.view?.height ?? 0), strip.width, continuation.height)
            smooth: true
        }
        ShaderEffect {
            id: continuation
            visible: strip.adjacent && source !== null
            y: edge.leading ? 0 : strip.seam
            width: strip.width
            height: Math.max(0, edge.leading ? strip.seam : strip.height - strip.seam)
            property var source: edge.leading ? edge.titleTexture : gap
            property real leading: edge.leading ? 1 : 0
            fragmentShader: "qrc:/qt/qml/EchoMusic/Shell/shaders/scroll-edge.frag.qsb"
        }
    }
}
