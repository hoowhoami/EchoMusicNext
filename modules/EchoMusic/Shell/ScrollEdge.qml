pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls

// Only the active route publishes a view. The small optical strip has no
// input handlers and never captures a title, player, scrollbar or popup.
Loader {
    id: edge
    required property Flickable view
    required property Item background
    required property bool leading
    required property real outside
    // Continue the same gradient underneath a floating bar. The visible
    // strip stops at its edge, the bar samples the rest of the same result.
    property real extension: 0
    readonly property Item softened: (item as Strip)?.softened ?? null
    readonly property real feather: 24
    clip: extension > 0
    height: outside + feather
    readonly property real remaining: !view ? 0 : leading ? view.contentY - view.originY : view.originY + view.contentHeight - view.contentY - view.height
    active: visible && width > 0 && view !== null && remaining > 0 && !(leading ? view.atYBeginning : view.atYEnd)
    opacity: Math.min(1, Math.max(0, remaining / feather))
    sourceComponent: Strip {}
    component Strip: Item {
        id: strip
        readonly property Item softened: adjacent ? blend : null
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
        ShaderEffectSource {
            id: rows
            visible: false
            sourceItem: strip.adjacent ? edge.view?.contentItem ?? null : null
            sourceRect: Qt.rect(bounds.rect.x + (edge.view?.contentX ?? 0), bounds.rect.y + (edge.view?.contentY ?? 0), bounds.rect.width, bounds.rect.height + edge.extension)
            textureSize: Qt.size(Math.max(1, Math.ceil(strip.width / 2)), Math.max(1, Math.ceil(blend.height / 2)))
            mipmap: true
            smooth: true
        }
        // Replace the sharp image inside the viewport with the same local
        // backdrop used outside it, including the current cover atmosphere.
        EchoPopupAnchor {
            id: behind
            item: strip
            coordinateItem: edge.background
        }
        ShaderEffectSource {
            id: backdrop
            visible: false
            sourceItem: strip.adjacent && behind.available ? edge.background : null
            sourceRect: Qt.rect(behind.rect.x, behind.rect.y, behind.rect.width, behind.rect.height + edge.extension)
            textureSize: rows.textureSize
            smooth: true
        }
        ShaderEffect {
            id: blend
            width: strip.width
            height: strip.height + edge.extension
            visible: strip.adjacent
            property var source: rows
            property size extent: Qt.size(width, height)
            property real direction: edge.leading ? 1 : -1
            property real feather: edge.leading ? edge.feather : Math.max(1, strip.seam)
            property var base: backdrop
            fragmentShader: "qrc:/qt/qml/EchoMusic/Shell/shaders/scroll-edge.frag.qsb"
        }
    }
}
