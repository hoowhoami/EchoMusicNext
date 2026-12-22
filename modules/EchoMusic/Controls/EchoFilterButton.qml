pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme

// A select-shaped trigger for grouped pickers and richer selection dialogs.
// Ordinary single-choice lists use EchoSelect; both share field metrics/tokens.
EchoSoftButton {
    id: control
    property bool expanded: false
    glyph: expanded ? "chevron-up" : "chevron-down"
    glyphAfterText: true
    glyphSize: size === EchoControlSize.Small ? 18 : 20
    leftPadding: EchoControlSize.fieldPaddingFor(size)
    rightPadding: 12
    font: Theme.font(size === EchoControlSize.Large ? 15 : size === EchoControlSize.Standard ? 13 : 12, Theme.mediumWeight)
    foreground: expanded ? colors.accentText : colors.text
    opacity: enabled ? 1 : 0.5
    contentItem: RowLayout {
        scale: control.visualScale
        visible: !control.publicPart.replaced
        spacing: 8
        EchoTextLine {
            objectName: "filterLabel"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: control.text
            font: control.publicPart.styledFont(control.font)
            color: control.publicPart.value("foreground", control.foreground)
            fillTextWidth: true
        }
        EchoIcon {
            objectName: "filterIndicator"
            Layout.preferredWidth: control.glyphSize
            Layout.preferredHeight: control.glyphSize
            name: "chevron-down"
            rotation: control.expanded ? 180 : 0
            color: control.publicPart.value("secondaryForeground", control.colors.secondaryText)
            Behavior on rotation {
                NumberAnimation {
                    duration: Theme.fastDuration
                }
            }
        }
    }
    background: EchoActionBackground {
        scale: control.visualScale
        publicPart: control.publicPart
        visible: !control.publicPart.replaced && (!control.plain || control.visualFocus || control.hoverBackground && control.hovered)
        colors: control.colors
        accent: control.expanded
        highlighted: !control.expanded && control.enabled && (control.hovered || control.visualFocus)
        color: control.publicPart.value("background", control.expanded ? Theme.withAlpha(control.colors.accent, 0.12) : neutralFill)
    }
}
