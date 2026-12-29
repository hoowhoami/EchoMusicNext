pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// The background and pointer boundary share a radius. Keep visual feedback
// on the background and content so it cannot move the button under the cursor.
EchoActionButton {
    id: control
    property real cornerRadius: Theme.cardRadius
    containmentMask: EchoRoundedHitMask {
        target: control
        radius: control.cornerRadius
    }
}
