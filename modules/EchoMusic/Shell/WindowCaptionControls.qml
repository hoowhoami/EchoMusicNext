pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as C
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell

WindowActionGroup {
    id: controls
    required property WindowController service
    property ThemeColors colors: Theme.colors
    property bool snapLayouts: EchoWindowCaption.snapLayouts
    visible: !service.fullscreen
    EchoIconButton {
        cursorShape: Qt.ArrowCursor
        hoverWhenDisabled: true
        feedbackRadius: Theme.buttonRadius(width, height)
        objectName: "windowMinimizeAction"
        colors: controls.colors
        padding: 9.5
        glyph: "minus"
        text: qsTr("最小化")
        Accessible.name: qsTr("最小化窗口")
        onClicked: controls.service.minimize()
    }
    EchoIconButton {
        id: maximizeAction
        cursorShape: Qt.ArrowCursor
        hoverWhenDisabled: true
        feedbackRadius: Theme.buttonRadius(width, height)
        objectName: "windowMaximizeAction"
        readonly property bool captionBlocked: controls.snapLayouts && EchoPopupCoordinator.interactionSuspended(maximizeAction.Window.window)
        readonly property Item captionOverlay: controls.snapLayouts ? C.Overlay.overlay : null
        tooltipText: controls.snapLayouts ? "" : text
        onCaptionOverlayChanged: {
            if (captionOverlay)
                EchoWindowCaption.registerMaximize(maximizeAction);
        }
        Component.onCompleted: {
            if (captionOverlay)
                EchoWindowCaption.registerMaximize(maximizeAction);
        }
        colors: controls.colors
        padding: 10
        glyph: controls.service.maximized ? "copy" : "square"
        text: controls.service.maximized ? qsTr("还原") : qsTr("最大化")
        Accessible.name: controls.service.maximized ? qsTr("还原窗口") : qsTr("最大化窗口")
        onClicked: controls.service.toggleMaximized()
    }
    EchoIconButton {
        id: closeAction
        cursorShape: Qt.ArrowCursor
        hoverWhenDisabled: true
        feedbackRadius: Theme.buttonRadius(width, height)
        objectName: "windowCloseAction"
        colors: controls.colors
        padding: 9
        glyph: "x"
        text: qsTr("关闭")
        Accessible.name: qsTr("关闭窗口")
        onClicked: controls.service.close()
        foreground: hoverHighlighted ? "#ffffff" : visualFocus ? colors.text : colors.iconMain
        background: Rectangle {
            radius: closeAction.feedbackRadius
            color: closeAction.hoverHighlighted ? "#c42b1c" : "transparent"
            EchoDashedFrame {
                anchors.fill: parent
                solid: true
                strokeColor: Theme.accent
                radius: closeAction.feedbackRadius
                thickness: closeAction.visualFocus ? 2 : 0
                visible: closeAction.visualFocus
            }
        }
    }
}
