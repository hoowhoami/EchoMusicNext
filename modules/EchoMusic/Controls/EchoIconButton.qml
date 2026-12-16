pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme

ToolButton {
    id: control
    // Native window controls and reorder handles can retain an arrow.
    property int cursorShape: Qt.PointingHandCursor
    EchoActionCursor {
        cursorShape: control.cursorShape
    }
    readonly property EchoUiPart publicPart: EchoUiPart {
        target: control
        role: "control.iconButton"
        key: control.objectName
        active: control.visualContentActive
        properties: ["foreground", "background", "radius", "borderColor", "borderWidth"]
        actions: ["activate"]
        replaceable: true
        baseValues: ({
                foreground: control.foreground
            })
        onActionRequested: (action, arguments) => {
            if (action === "activate")
                control.clicked();
        }
    }
    readonly property color visualForeground: publicPart.value("foreground", foreground)

    required property string glyph
    // Pure icon actions expose their label on hover as well as to accessibility.
    property string tooltipText: text
    // Playback controls remain labelled for accessibility without hover hints.
    property bool playbackAction: animatePlayPause || ["play", "pause", "player-play", "player-pause"].indexOf(glyph) >= 0
    property bool playbackTooltipEnabled: false
    property bool animatePlayPause: false
    // Cover presentation without replacing the semantic glyph/state.
    property bool iconCovered: false
    // Semantic buttons keep their focus/actions while optional row visuals sleep.
    property bool visualContentActive: true
    property real playIconOffset: 0
    property bool scaleFeedback: false
    property bool floatingAction: Theme.store.liquidGlass
    property EchoGlassSurface glassBackdrop: null
    // Native window chrome can leave less room for the lens than the hit area.
    property real glassDiameterLimit: Infinity
    property real pressedScale: 0.9
    readonly property bool scaleAnimationAllowed: visualContentActive && visible && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized && Theme.store.motionEnabled
    property real visualScale: {
        if (!enabled || !visualContentActive || !visible)
            return 1;
        if (floatingAction)
            return down ? 1 - Theme.glassElasticity * .08 : 1;
        return scaleFeedback ? down ? pressedScale : hovered ? 1.1 : 1 : 1;
    }
    onScaleAnimationAllowedChanged: if (!scaleAnimationAllowed)
        scaleAnimation.complete()
    Behavior on visualScale {
        enabled: control.scaleAnimationAllowed
        NumberAnimation {
            id: scaleAnimation
            duration: control.floatingAction && !control.down ? Theme.panelDuration : Theme.normalDuration
            easing.type: control.floatingAction ? Easing.OutBack : Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
    property ThemeColors colors: Theme.colors
    property bool hoverBackground: true
    property bool hoverWhenDisabled: false
    // Qt 6 delivers hover to disabled controls. A locally unavailable titlebar
    // action can highlight, while an entire disabled overlay subtree cannot.
    readonly property bool hoverHighlighted: hovered && (enabled || hoverWhenDisabled && parent !== null && parent.enabled)
    property color foreground: hoverHighlighted || visualFocus ? colors.text : colors.iconMain
    property real disabledOpacity: 0.6
    implicitWidth: 34
    implicitHeight: 34
    hoverEnabled: true
    Accessible.name: text
    Loader {
        // This is only a trigger recipe. Native hints are still created after
        // the hover delay and destroyed when the interaction ends.
        active: control.visualContentActive && (!control.playbackAction || control.playbackTooltipEnabled) && control.tooltipText.length > 0
        sourceComponent: EchoToolTip {
            objectName: "iconButtonToolTip"
            parent: control
            requestedVisible: control.hovered && control.enabled && control.tooltipText.length > 0
            text: control.tooltipText
        }
    }
    contentItem: EchoContentLoader {
        active: control.visualContentActive
        visible: !control.iconCovered && !control.publicPart.replaced
        opacity: control.enabled ? 1 : control.disabledOpacity
        sourceComponent: control.animatePlayPause ? EchoControlContent.playPauseIcon : EchoControlContent.icon
    }
    padding: 7
    EchoGlassButton {
        z: -2
        anchors.centerIn: parent
        width: Math.min(control.width, control.height)
        height: width
        presented: control.floatingAction && control.visualContentActive && !control.publicPart.replaced
        backdrop: control.glassBackdrop
        standaloneAction: true
        scale: width > 0 ? Math.min(control.visualScale, control.glassDiameterLimit / width) : 1
        pressed: control.down
        highlighted: control.hoverHighlighted || control.visualFocus
        radius: control.publicPart.value("radius", Theme.buttonRadius(width, height))
        fill: !control.enabled && !control.hoverWhenDisabled ? Theme.withAlpha(control.colors.elevated, .05) : grouped && !control.animatePlayPause ? "transparent" : Theme.glassButtonFill
    }
    background: EchoContentLoader {
        active: control.visualContentActive && control.visible && control.Window.window !== null && control.Window.window.visible && control.Window.window.visibility !== Window.Minimized && !control.publicPart.replaced && (control.publicPart.value("background", Qt.rgba(0, 0, 0, 0)).a > 0 || control.publicPart.value("borderWidth", 0) > 0 || control.visualFocus || !control.floatingAction && control.hoverBackground && control.hoverHighlighted)
        sourceComponent: EchoControlContent.iconButtonBackground
    }
}
