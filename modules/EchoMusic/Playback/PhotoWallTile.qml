pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: tile
    required property string songTitle
    required property string artist
    required property string cover
    required property string photo
    required property bool enlarged
    required property bool hovered
    required property bool reading
    required property real lift
    required property int quality
    required property bool motion
    required property real decodeSize
    required property real radius
    signal photoFailed(string url)
    readonly property bool raised: hovered && !enlarged
    transform: Translate {
        y: tile.raised ? -tile.lift : 0
        Behavior on y {
            enabled: tile.motion
            NumberAnimation {
                duration: 420
                easing.type: Easing.OutCubic
            }
        }
    }
    // No network round trip is needed for cards without artwork.
    Loader {
        active: !artwork.hasArtwork
        anchors.fill: parent
        sourceComponent: Rectangle {
            id: fallback
            readonly property real hue: {
                const key = tile.songTitle + tile.artist + tile.objectName;
                let hash = 0;
                for (let i = 0; i < key.length; ++i)
                    hash = (Math.imul(hash, 31) + key.charCodeAt(i)) | 0;
                return Math.abs(hash % 360) / 360;
            }
            radius: tile.radius
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: Qt.hsla(fallback.hue, .56, .53, 1)
                }
                GradientStop {
                    position: 1
                    color: Qt.hsla((fallback.hue + .133) % 1, .4, .16, 1)
                }
            }
        }
    }
    EchoCover {
        id: artwork
        anchors.fill: parent
        alignToPixels: false
        // Cards use the same square thumbnail bucket even when their crops
        // differ, so multiple occurrences can share one Qt pixmap request.
        minimumDecodeSize: tile.decodeSize
        property url loadedSource
        retainWhileLoading: loadedSource === source
        cornerRadius: tile.radius
        placeholderColor: "transparent"
        placeholderOpacity: 0
        property string failedPhoto
        source: tile.photo && tile.photo !== failedPhoto ? tile.photo : tile.cover
        onStatusChanged: {
            if (status === Image.Ready)
                loadedSource = source;
            else if (status === Image.Error && tile.photo && tile.photo !== failedPhoto) {
                failedPhoto = tile.photo;
                tile.photoFailed(failedPhoto);
            }
        }
    }
    Loader {
        anchors.fill: parent
        active: (tile.enlarged || tile.raised) && artwork.hasArtwork && tile.quality >= 2
        sourceComponent: EchoRoundedImage {
            image: artwork.transitionArtwork as Image
            cornerRadius: tile.radius
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/photo-wall.frag.qsb"
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: tile.radius
        color: tile.enlarged ? (tile.reading ? "#66101420" : "transparent") : tile.raised ? "#66040812" : "#1a060010"
        Behavior on color {
            enabled: tile.motion
            ColorAnimation {
                duration: 180
            }
        }
    }
    Loader {
        anchors.fill: parent
        active: tile.enlarged || tile.raised
        sourceComponent: Item {
            Rectangle {
                anchors.fill: parent
                visible: !tile.reading
                radius: tile.radius
                gradient: Gradient {
                    GradientStop {
                        position: 0
                        color: tile.enlarged ? "#aa101420" : "transparent"
                    }
                    GradientStop {
                        position: .165
                        color: "transparent"
                    }
                    GradientStop {
                        position: .536
                        color: "transparent"
                    }
                    GradientStop {
                        position: .82
                        color: tile.enlarged ? "#80101420" : "#55040812"
                    }
                }
            }
            ColumnLayout {
                x: tile.enlarged ? tile.width * .0601 : Math.min(36, Math.max(12, tile.width * .092))
                width: tile.enlarged ? tile.width - 2 * x : Math.max(0, tile.width - x - Math.min(132, Math.max(64, tile.width * .34)))
                y: tile.enlarged ? tile.height * .8367 : Math.max(0, tile.height - height - Math.min(38, Math.max(12, tile.width * .1)))
                spacing: tile.enlarged ? tile.width * .008 : Math.min(10, Math.max(4, tile.width * .026))
                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: tile.songTitle
                    textFormat: Text.PlainText
                    color: "white"
                    font: Theme.font(tile.enlarged ? Math.max(10, tile.width * .05) : Math.min(30, Math.max(14, tile.width * .075)), tile.enlarged ? Font.Bold : Font.DemiBold)
                    maximumLineCount: tile.enlarged ? 1 : 2
                    wrapMode: Text.Wrap
                    elide: Text.ElideRight
                }
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: tile.artist
                    color: "#9effffff"
                    font: Theme.font(tile.enlarged ? Math.max(8, tile.width * .0269) : Math.min(16, Math.max(11, tile.width * .04)), Font.Normal)
                }
            }
            Component.onCompleted: if (tile.motion)
                reveal.start()
            NumberAnimation on opacity {
                id: reveal
                running: false
                from: 0
                to: 1
                duration: tile.enlarged ? 520 : 180
                easing.type: Easing.OutCubic
            }
        }
    }
}
