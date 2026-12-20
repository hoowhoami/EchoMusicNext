pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Playback
import EchoMusic.Controls

EchoAnchoredPopup {
    id: panel
    objectName: "playbackAccompanimentPopup"
    required property PlaybackService playback
    alignEnd: false
    preferredWidth: 320
    preferAbove: true
    padding: 20
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    contentItem: Flickable {
        id: scroll
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: panel
            view: scroll
            resourceActive: panel.visible
        }
        PlaybackAccompanimentPanel {
            id: content
            width: scroll.width
            playback: panel.playback
        }
    }
}
