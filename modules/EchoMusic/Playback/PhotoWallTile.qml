pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoActionButton {
    id: tile
    required property string songTitle
    required property string artist
    required property url cover
    required property url photo
    required property ThemeColors colors
    required property rect destination
    property rect cell: destination
    required property bool interactive
    required property bool enlarged
    required property point blockPosition
    required property Item homeButton
    required property PhotoWallCanvas canvas
    readonly property bool floating: pressure.liftOnHover && pressure.pose.z > 0
    readonly property real elevation: floating ? Math.min(1, Math.max(0, (pressure.pose.w - 1) / .15)) : 0
    required property real contentHeight
    required property real controlsInset
    readonly property real footerHeight: destination.y + destination.height >= contentHeight ? controlsInset : 0
    property real titleInset: 0
    readonly property bool settled: !artwork.source.toString() || artwork.status === Image.Ready || artwork.status === Image.Error
    property bool current: false
    property bool clickPlay: false
    readonly property bool showPlay: !current && !enlarged && width > 62 && height - footerHeight > 44 && (pressure.inside || visualFocus) && !canvas.navigating
    property bool reading: false
    property bool dimmed: false
    property bool animateLayout: false
    // Displace the painted face, never its hit rectangle or decoded size.
    readonly property point sway: canvas.recoiling && !enlarged ? canvas.offsetAt(blockPosition.x + x + width / 2, blockPosition.y + y + height / 2) : Qt.point(0, 0)
    readonly property bool emphasized: interactive && (visualFocus || pressure.tracking || (!canvas.navigating && hovered))
    readonly property real inset: enlarged ? Math.min(38, Math.max(16, width * .077), height * .09) : Math.min(15, width * .08)
    readonly property real headingHeight: heading.y + heading.height
    readonly property bool moving: resizeAnimation.running
    signal playRequested
    signal photoFailed(url source)
    padding: 0
    horizontalPadding: 0
    enabled: interactive
    opacity: 1
    x: cell.x + 1.5
    y: cell.y > 0 ? cell.y + titleInset + 1.5 : 0
    width: Math.max(0, cell.width - 3)
    height: Math.max(0, cell.height - 3 + (footerHeight > 0 ? footerHeight + 1.5 : 0) + (cell.y > 0 ? 0 : titleInset + 1.5))
    z: enlarged ? 3 : emphasized ? 2 : 0
    Behavior on cell {
        enabled: tile.animateLayout && motion.allowed
        PropertyAnimation {
            id: resizeAnimation
            duration: Theme.panelDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeStandard
        }
    }
    Accessible.name: songTitle + " · " + artist + (current ? qsTr("，正在播放") : clickPlay ? qsTr("，单击播放") : enlarged ? qsTr("，收起预览") : qsTr("，放大预览"))
    Accessible.checked: enlarged
    // A connected handler lets AbstractButton consume the second press
    // without treating it as a second click on the newly arranged grid.
    onDoubleClicked: {}
    Keys.onReturnPressed: current ? clicked() : playRequested()
    Keys.onEnterPressed: current ? clicked() : playRequested()
    background: null
    contentItem: Item {
        EchoMotionScope {
            id: motion
            target: tile
            animations: [darken, resizeAnimation]
        }
        CoverInteraction {
            id: pressure
            objectName: "photoWallCoverInteraction"
            anchors.fill: parent
            interactive: tile.interactive
            externalPointer: true
            suspended: tile.moving
            // The hit box stays flat. Map the same viewport sample when
            // either the cursor or the wall moves, even without a new enter.
            readonly property real localX: tile.canvas.scenePointer.x - tile.blockPosition.x - tile.x
            readonly property real localY: tile.canvas.scenePointer.y - tile.blockPosition.y - tile.y
            readonly property bool inside: tile.canvas.hasPointer && localX >= 0 && localX < width && localY >= 0 && localY < height
            readonly property vector3d sample: live && inside ? Qt.vector3d(localX, localY, tile.pressed || tile.canvas.held ? 1 : 0) : Qt.vector3d(-1, -1, 0)
            onSampleChanged: {
                if (sample.x >= 0)
                    updatePointer(Qt.point(sample.x, sample.y), sample.z > 0);
                else if (tracking)
                    reset(!live);
            }
            liftOnHover: !tile.enlarged
        }
        Item {
            id: face
            objectName: "photoWallFace"
            anchors.fill: parent
            // The enlarged image tilts under a stationary lyric gradient.
            // Keep its unshaded corners inside that same rectangle.
            clip: tile.enlarged && pressure.pose.z > 0
            transform: [
                Matrix4x4 {
                    matrix: tile.enlarged ? Qt.matrix4x4() : pressure.surfaceMatrix
                },
                Translate {
                    x: tile.sway.x
                    y: tile.sway.y
                }
            ]
            Loader {
                anchors.fill: parent
                active: tile.elevation > 0
                sourceComponent: EchoSurfaceShadow {
                    surface: face
                    blur: 24
                    offset: Qt.vector2d(0, 9)
                    color: Qt.rgba(0, 0, 0, .66 * tile.elevation)
                }
            }
            EchoCover {
                id: artwork
                anchors.fill: parent
                colors: tile.colors
                readonly property url requested: tile.photo.toString() ? tile.photo : tile.cover
                property url failedPhoto
                source: requested === failedPhoto ? tile.cover : requested
                coverAlt: tile.songTitle
                cornerRadius: 0
                alignToPixels: false
                placeholderColor: "#191a1d"
                placeholderGlyphSize: Math.min(width * .35, height * .35, 64)
                retainWhileLoading: true
                minimumDecodeSize: Math.max(tile.destination.width, tile.destination.height)
                transform: Matrix4x4 {
                    matrix: tile.enlarged ? pressure.surfaceMatrix : Qt.matrix4x4()
                }
                // Rectangular posters can shade the decoded texture directly.
                // Keep the cover and its crop alive across pointer crossings.
                artworkOpacity: light.active ? 0 : 1
                Loader {
                    id: light
                    anchors.fill: parent
                    // Leave all moving posters on the same unlit texture.
                    active: pressure.highlighted && artwork.hasArtwork && !tile.canvas.held && !tile.canvas.moving
                    sourceComponent: EchoRoundedImage {
                        image: artwork.transitionArtwork as Image
                        property real strength: pressure.strength
                        property real angle: pressure.angle * Math.PI / 180
                        property vector2d tilt: Qt.vector2d(pressure.pose.x / 12, pressure.pose.y / 12)
                        fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-highlight.frag.qsb"
                    }
                }
                onStatusChanged: {
                    if (status === Image.Error && tile.photo.toString() && source === tile.photo) {
                        const failed = source;
                        failedPhoto = failed;
                        tile.photoFailed(failed);
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                color: "black"
                opacity: tile.dimmed && !tile.emphasized ? .35 : 0
                Behavior on opacity {
                    enabled: motion.allowed
                    NumberAnimation {
                        id: darken
                        duration: Theme.normalDuration
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: tile.reading ? Gradient.Horizontal : Gradient.Vertical
                    GradientStop {
                        position: 0
                        color: Theme.withAlpha("black", tile.reading ? .72 : 0)
                    }
                    GradientStop {
                        position: .57
                        color: Theme.withAlpha("black", tile.reading ? .49 : .06)
                    }
                    GradientStop {
                        position: 1
                        color: Theme.withAlpha("black", tile.reading ? .18 : tile.footerHeight > 0 ? .48 : .76)
                    }
                }
            }
            ColumnLayout {
                id: heading
                objectName: tile.current ? "photoWallHeading" : ""
                x: tile.inset
                width: Math.max(0, tile.width - 2 * x - (tile.enlarged || tile.showPlay ? 38 : 0))
                y: tile.reading ? Math.max(0, tile.titleInset - tile.y) + Math.min(tile.cell.height * .06, 28) : Math.max(0, tile.height - tile.footerHeight - height - Math.min(tile.inset, tile.cell.height * .13))
                // Let the photo continue behind the controls without stacking
                // a second set of song labels over the player bar.
                readonly property real screenY: tile.canvas.height / 2 + (tile.blockPosition.y + tile.y + y - tile.canvas.height / 2) * tile.canvas.zoom
                readonly property real screenX: tile.canvas.width / 2 + (tile.blockPosition.x + tile.x + x - tile.canvas.width / 2) * tile.canvas.zoom
                readonly property real safeTop: tile.homeButton?.visible && screenX < tile.homeButton.x + tile.homeButton.width && screenX + width * tile.canvas.zoom > tile.homeButton.x ? tile.homeButton.y + tile.homeButton.height : tile.titleInset
                opacity: Math.max(0, Math.min(1, (screenY - safeTop) / 8, (tile.contentHeight + tile.titleInset - screenY - height * tile.canvas.zoom) / 8))
                visible: width > 42 && tile.cell.height > height + 4
                spacing: 0
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    color: "white"
                    text: tile.songTitle
                    font: Theme.font(tile.enlarged ? (tile.height > 350 ? 22 : 17) : Math.max(12, Math.min(18, tile.width * .085)), Theme.boldWeight)
                }
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    visible: tile.artist.length > 0 && tile.cell.height > 84 && tile.width > 96
                    color: Theme.withAlpha("white", .79)
                    text: tile.artist
                    font: Theme.font(tile.enlarged ? 13 : 11, Theme.mediumWeight)
                }
            }
        }
        Loader {
            anchors.fill: parent
            active: tile.visualFocus
            sourceComponent: EchoDashedFrame {
                solid: true
                radius: 0
                strokeColor: tile.colors.accent
                thickness: 2
            }
        }
    }
}
