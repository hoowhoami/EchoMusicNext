pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// The directory intentionally differs from the metadata-rich search artist card.
ItemDelegate {
    id: entry
    containmentMask: EchoRoundedHitMask {
        target: entry
        radius: artwork.cornerRadius
        bounds: Qt.rect(entry.leftPadding + artwork.x, entry.topPadding + artwork.y, artwork.width, artwork.height)
        caption: captionLabel
    }
    EchoActionCursor {
        enabled: entry.navigationAvailable && entry.resourceId.length > 0
    }
    required property string title
    required property string coverUrl
    required property string resourceId
    property bool resourceActive: true
    property bool presentationReady: true
    property bool navigationAvailable: false
    signal openRequested(string id)
    padding: 0
    topPadding: 4
    implicitHeight: width + 44
    hoverEnabled: true
    Accessible.name: title
    background: null
    onClicked: if (navigationAvailable)
        openRequested(resourceId)
    contentItem: ColumnLayout {
        visible: entry.presentationReady
        spacing: 12
        EchoCover {
            id: artwork
            transform: Translate {
                y: entry.resourceActive && entry.hovered ? -4 : 0
                Behavior on y {
                    enabled: motion.allowed
                    NumberAnimation {
                        id: lift
                        objectName: "contentArtworkLift"
                        duration: Theme.normalDuration
                        easing.type: Easing.BezierSpline
                        easing.bezierCurve: Theme.easeStandard
                    }
                }
            }
            EchoMotionScope {
                id: motion
                target: entry
                active: entry.resourceActive
                animations: [lift]
            }
            coverScope: "artist"
            objectName: "artistDirectoryAvatar"
            Layout.fillWidth: true
            Layout.preferredHeight: width
            source: entry.coverUrl
            circular: true
            resourceActive: entry.resourceActive
            EchoDashedFrame {
                anchors.fill: parent
                solid: true
                strokeColor: Theme.accent
                radius: width / 2
                thickness: 2
                visible: entry.visualFocus
            }
        }
        EchoTextTagRow {
            id: captionLabel
            objectName: "artistDirectoryCaption"
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            text: entry.title
            font: Theme.font(16, Theme.regularWeight)
            color: Theme.text
            fillTextWidth: true
            horizontalAlignment: Text.AlignHCenter
        }
    }
    Loader {
        anchors.fill: parent
        active: !entry.presentationReady && entry.resourceActive
        sourceComponent: ColumnLayout {
            spacing: 12
            EchoSkeleton {
                variant: EchoSkeleton.Circle
                Layout.fillWidth: true
                Layout.preferredHeight: width
                animate: entry.resourceActive
            }
            EchoSkeleton {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: entry.width * .65
                Layout.preferredHeight: 14
                animate: entry.resourceActive
            }
        }
    }
    EchoToolTip {
        parent: entry
        requestedVisible: entry.resourceActive && entry.hovered && captionLabel.truncated
        text: entry.title
    }
}
