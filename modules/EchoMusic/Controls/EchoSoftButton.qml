pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme

EchoActionButton {
    id: button
    readonly property EchoUiPart publicPart: EchoUiPart {
        target: button
        role: "control.button"
        key: button.objectName
        properties: ["foreground", "background", "borderColor", "borderWidth", "radius", "font", "fontSize", "fontWeight", "letterSpacing"]
        actions: ["activate"]
        replaceable: true
        baseValues: ({
                foreground: button.foreground,
                font: button.font
            })
        onActionRequested: (action, arguments) => {
            if (action === "activate")
                button.clicked();
        }
    }

    property int size: EchoControlSize.Standard
    property string glyph: ""
    property real glyphSize: 16
    property bool glyphAfterText: false
    property bool accent: false
    property bool danger: false
    property bool plain: false
    property bool hoverBackground: false
    property bool playbackAction: ["play", "pause", "player-play", "player-pause"].indexOf(glyph) >= 0
    /// Same contract as EchoButton: a busy action shows the shared spinner in
    /// place of its glyph and is not pressable.
    property bool loading: false
    property ThemeColors colors: Theme.colors
    property color foreground: plain && hovered && !danger ? colors.accentText : danger ? colors.dangerText : accent ? colors.accentText : colors.text
    implicitHeight: EchoControlSize.heightFor(size)
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    leftPadding: EchoControlSize.buttonPaddingFor(size)
    rightPadding: leftPadding
    topPadding: 0
    bottomPadding: 0
    font: Theme.font(size === EchoControlSize.Large ? 15 : 12, size === EchoControlSize.Large ? Theme.blackWeight : Theme.semiboldWeight)
    opacity: enabled ? 1 : 0.6
    hoverEnabled: true
    enabled: !loading
    readonly property bool liquid: Theme.store.liquidGlass && !plain
    // Never resize the hit target in response to its own hover or press.
    property real visualScale: {
        if (!enabled || !feedback.allowed)
            return 1;
        if (!liquid)
            return down ? 0.98 : 1;
        return down ? 1 - Theme.glassElasticity * .08 : 1;
    }
    EchoMotionScope {
        id: feedback
        target: button
        animations: [response]
    }
    Behavior on visualScale {
        enabled: feedback.allowed
        NumberAnimation {
            id: response
            duration: button.liquid && !button.down ? Theme.panelDuration : Theme.fastDuration
            easing.type: button.liquid ? Easing.OutBack : Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
    Accessible.name: text
    Loader {
        active: !button.playbackAction && button.display === AbstractButton.IconOnly && button.text.length > 0
        sourceComponent: EchoToolTip {
            objectName: "softButtonToolTip"
            parent: button
            requestedVisible: button.hovered && button.enabled
            text: button.text
        }
    }
    contentItem: EchoButtonContent {
        scale: button.visualScale
        visible: !button.publicPart.replaced
        spacing: button.size === EchoControlSize.Small ? 6 : 8
        glyph: button.glyph
        glyphAfterText: button.glyphAfterText
        glyphSize: button.glyphSize
        loading: button.loading
        text: button.display === AbstractButton.IconOnly ? "" : button.text
        color: button.publicPart.value("foreground", button.foreground)
        font: button.publicPart.styledFont(button.font)
    }
    background: EchoActionBackground {
        scale: button.visualScale
        publicPart: button.publicPart
        colors: button.colors
        accent: button.accent
        danger: button.danger
        visible: !button.publicPart.replaced && (!button.plain || button.visualFocus || button.hoverBackground && button.hovered)
        pressed: button.down
        highlighted: button.enabled && (button.hovered || button.visualFocus)
        border.width: button.publicPart.value("borderWidth", button.visualFocus ? 2 : 0)
        border.color: button.publicPart.value("borderColor", Theme.accent)
    }
}
