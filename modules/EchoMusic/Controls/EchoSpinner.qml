pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

EchoIcon {
    id: spinner
    implicitWidth: 28
    implicitHeight: 28
    name: "verification-spinner"
    color: Theme.accent
    property bool spinning: true
    property int rotationDuration: 800
    // Observe window attachment separately so the running animator does
    // not resolve attached window properties while a popup is being removed.
    readonly property bool windowShown: Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    readonly property bool motionAllowed: Theme.store.motionEnabled
    readonly property bool shown: visible && resourceActive
    RotationAnimator on rotation {
        objectName: "spinnerRotation"
        from: 0
        to: 360
        duration: spinner.rotationDuration
        loops: Animation.Infinite
        running: spinner.spinning && spinner.shown && spinner.motionAllowed && spinner.windowShown
    }
}
