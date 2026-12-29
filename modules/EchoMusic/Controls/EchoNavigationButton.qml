pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Navigation rows share one visual and input contract across app surfaces.
EchoActionButton {
    id: entry
    containmentMask: EchoRoundedHitMask {
        target: entry
        radius: surface.radius
        bounds: Qt.rect(surface.x, surface.y, surface.width, surface.height)
    }
    property ThemeColors colors: Theme.colors
    property bool selected: false
    property bool dimWhenDisabled: true
    property color foreground: selected ? colors.accentText : colors.text
    property bool presentationHovered: hovered
    property real collapseProgress: 0
    property string glyph: ""
    property string glyphObjectName: "navigationGlyph"
    property string labelObjectName: "navigationLabel"
    property Component leadingContent: null
    property real glyphSize: 18
    readonly property bool truncated: row.truncated
    implicitHeight: 37 + collapseProgress
    leftPadding: Theme.sidebarRowPadding + (9.5 - Theme.sidebarRowPadding) * collapseProgress
    rightPadding: leftPadding
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    font: Theme.font(14, selected ? Theme.semiboldWeight : Theme.regularWeight)
    contentItem: EchoButtonContent {
        id: row
        text: entry.text
        labelObjectName: entry.labelObjectName
        glyph: entry.glyph
        glyphObjectName: entry.glyphObjectName
        glyphContent: entry.leadingContent
        glyphSize: entry.glyphSize
        glyphSlotWidth: Theme.sidebarLeadingWidth + (entry.glyphSize - Theme.sidebarLeadingWidth) * entry.collapseProgress
        textOpacity: Math.max(0, 1 - 2 * entry.collapseProgress)
        textExtent: Math.max(0, 1 - entry.collapseProgress)
        retainGlyphWhileLoading: true
        spacing: Theme.sidebarLeadingGap * (1 - entry.collapseProgress)
        horizontalAlignment: Qt.AlignLeft
        color: entry.foreground
        iconColor: entry.selected ? entry.colors.accentText : entry.colors.iconMain
        font: entry.font
        opacity: entry.enabled || !entry.dimWhenDisabled ? 1 : .35
    }
    background: Rectangle {
        id: surface
        objectName: "navigationEntrySurface"
        height: entry.height - Math.max(0, entry.height - entry.width) * entry.collapseProgress
        y: (entry.height - height) / 2
        radius: Theme.itemRadius
        color: entry.selected ? entry.colors.selected : entry.presentationHovered && entry.enabled ? Theme.withAlpha(entry.colors.tone, .05) : "transparent"
        border.width: entry.visualFocus ? 2 : 0
        border.color: entry.colors.accent
    }
}
