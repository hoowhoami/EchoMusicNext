pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls

// Opt in only on detail artwork. Rows and playback covers own other actions.
EchoActionButton {
    id: button
    objectName: "coverPreviewButton"
    required property string previewTitle
    required property real uiScale
    readonly property EchoCover cover: parent as EchoCover
    anchors.fill: parent
    z: 1
    padding: 0
    visible: cover !== null && cover.resourceActive && cover.status === Image.Ready
    Accessible.name: qsTr("预览%1").arg(previewTitle)
    containmentMask: EchoRoundedHitMask {
        target: button
        radius: button.cover?.cornerRadius ?? 0
    }
    background: Rectangle {
        visible: button.enabled && (button.hovered || button.visualFocus)
        color: button.down ? "#66000000" : "#44000000"
        radius: button.cover?.cornerRadius ?? 0
        EchoIcon {
            anchors.centerIn: parent
            width: Math.min(32, parent.width * 0.5)
            height: width
            name: "arrows-maximize"
            color: "white"
        }
    }
    contentItem: Item {}
    onClicked: viewer.open({
        artwork: cover.artworkSource,
        fallbackSource: cover.displayedSource
    })
    Connections {
        target: button.cover
        function onArtworkSourceChanged(): void {
            viewer.close();
        }
    }
    EchoPopupLoader {
        id: viewer
        hostItem: button
        sourceComponent: Component {
            EchoImagePreview {
                id: preview
                required property url artwork
                heading: button.previewTitle
                uiScale: button.uiScale
                images: [
                    {
                        url: fullSize.resolvedSource.toString()
                    }
                ]
                // Request the largest supported bucket only while previewing.
                // Signed, local and non-resizable sources keep their original URL.
                EchoImageMetrics {
                    id: fullSize
                    item: button
                    source: preview.artwork
                    fixedDecodeSize: 1600
                }
            }
        }
    }
}
