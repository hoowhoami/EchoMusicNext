pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: wall
    objectName: "photoWallPlayback"
    required property PlaybackService playback
    required property ThemeColors colors
    required property real renderTime
    property Item tools
    property real controlsInset: 0
    property real topInset: 0
    property bool wallpaper: false
    property bool pointerAllowed: true
    property string surfaceKey: "photoWall"
    property string registeredKey: ""
    readonly property LyricAppearance appearance: playback.lyricAppearance
    readonly property bool usePortrait: appearance.wallImages !== "covers"
    readonly property bool reading: layout.selection === 0 && playback.lyrics.count > 0
    function refresh(): void {
        if (grid.visible)
            layout.advance(0);
    }
    function updatePages(): void {
        pictures.setNeighborhood(layout.pages);
    }
    function block(song: int): PhotoWallModel {
        const page = Math.floor((song - 1) / pictures.capacity);
        return page === pictures.page ? pictures : pictures.neighbors[page] ?? null;
    }
    property int trackRevision: 0
    // Slot zero follows playback immediately. The queue publishes its other
    // rows on the next turn, excluding the new current track. Keep both sets
    // of posters until the layout has remapped those rows to their addresses.
    property bool remappingQueue: false
    property string currentCover
    // Playback's cover binding may run before PhotoWallModel sees the same
    // change. Let the model identify a track switch before publishing it.
    Binding on currentCover {
        delayed: true
        value: wall.playback.cover
    }
    function finishRemap(revision: int): void {
        if (revision !== trackRevision)
            return;
        if (grid.visible) {
            layout.advance(0);
            pictures.setNeighborhood(layout.pages);
        }
        remappingQueue = false;
    }
    function trackKey(song: int): string {
        if (!song)
            return playback.hasTrack ? "current:" + trackRevision : "";
        const key = block(song)?.tiles[(song - 1) % pictures.capacity]?.key;
        return key ? appearance.wallSource + ":" + key : "";
    }
    function play(song: int): void {
        if (!song) {
            if (!playback.playing)
                playback.play();
        } else {
            block(song)?.play((song - 1) % pictures.capacity);
        }
    }
    function registerSurface(): void {
        if (registeredKey && registeredKey !== surfaceKey)
            playback.portraits.setSurfaceActive(registeredKey, false);
        registeredKey = surfaceKey;
        playback.portraits.setSurfaceActive(registeredKey, usePortrait);
    }
    Component.onCompleted: registerSurface()
    onUsePortraitChanged: if (registeredKey)
        registerSurface()
    onSurfaceKeyChanged: if (registeredKey)
        registerSurface()
    Component.onDestruction: if (registeredKey && playback)
        playback.portraits.setSurfaceActive(registeredKey, false)

    PhotoWallModel {
        id: pictures
        objectName: "photoWallModel"
        playback: wall.playback
        capacity: grid.visible ? 48 : 0
        onTrackChanged: {
            ++wall.trackRevision;
            wall.remappingQueue = wall.appearance.wallSource === "queue";
            if (layout.compact)
                camera.moveTo(0, 0, 1, 360);
        }
        onChanged: {
            if (wall.remappingQueue)
                Qt.callLater(wall.finishRemap, wall.trackRevision);
            else
                Qt.callLater(wall.updatePages);
        }
    }
    PhotoWallLayout {
        id: layout
        objectName: "photoWallLayout"
        viewport: Qt.size(grid.width, grid.height)
        pan: Qt.point(camera.panX, camera.panY)
        zoom: camera.zoom
        pointer: camera.pointer
        speed: wall.appearance.wallSpeed
        cardScale: wall.appearance.wallCardScale
        quality: wall.appearance.wallQuality === "auto" ? autoQuality : ["minimal", "low", "medium", "high", "ultra"].indexOf(wall.appearance.wallQuality)
        songs: pictures.total + (wall.playback.hasTrack ? 1 : 0)
        current: wall.playback.hasTrack ? pictures.currentIndex : -1
        pageSize: pictures.capacity
        animate: camera.motion
        onInputChanged: Qt.callLater(wall.refresh)
        onQualityChanged: Qt.callLater(wall.refresh)
        onPagesChanged: Qt.callLater(wall.updatePages)
    }
    FrameAnimation {
        running: grid.visible && layout.songs > 0 && (layout.busy || (camera.motion && layout.speed > 0))
        onTriggered: layout.advance(frameTime)
    }
    Rectangle {
        id: grid
        objectName: "photoWallGrid"
        anchors.fill: parent
        color: "#14151a"
        visible: width > 0 && height > 0
        clip: true
        PhotoWallCanvas {
            id: camera
            objectName: "photoWallCanvas"
            anchors.fill: parent
            scene: layout
            resolveTrackKey: wall.trackKey
            readonly property bool navigable: !wall.wallpaper && (wall.playback.hasTrack || pictures.total > 0)
            interactive: navigable && wall.pointerAllowed
            topInset: wall.topInset
            controlsInset: wall.controlsInset
            onPlayRequested: song => wall.play(song)
            // Measure a logical poster outside the moving perspective and
            // card transforms. Only settled camera zoom changes its density.
            Item {
                id: posterReference
                Timer {
                    id: settleZoom
                    interval: 120
                    onTriggered: posterReference.scale = camera.zoom
                }
            }
            onZoomChanged: settleZoom.restart()
            Item {
                anchors.fill: parent
                transform: Matrix4x4 {
                    matrix: layout.projection
                }
                Item {
                    transform: Matrix4x4 {
                        matrix: layout.cardTransform
                    }
                    Repeater {
                        model: layout
                        delegate: Loader {
                            id: slot
                            required property rect bounds
                            required property point address
                            required property int song
                            required property bool selectedCard
                            required property bool pointerInside
                            required property real posterEdge
                            active: song >= 0
                            width: bounds.width
                            height: bounds.height
                            transform: Translate {
                                x: slot.bounds.x
                                y: slot.bounds.y
                            }
                            z: selectedCard ? 2 : pointerInside ? 1 : 0
                            sourceComponent: PhotoWallTile {
                                readonly property PhotoWallModel block: slot.song > 0 ? wall.block(slot.song) : null
                                readonly property var entry: block?.tiles[(slot.song - 1) % pictures.capacity]
                                objectName: enlarged && !slot.song ? "photoWallCurrent" : "photoWallTile-" + slot.address.x + "-" + slot.address.y
                                canvas: camera
                                song: slot.song
                                address: slot.address
                                enlarged: slot.selectedCard
                                hovered: slot.pointerInside
                                reading: enlarged && wall.reading
                                songTitle: !slot.song ? wall.playback.title : entry?.title ?? ""
                                artist: !slot.song ? wall.playback.artist : entry?.artist ?? ""
                                cover: !slot.song ? wall.currentCover : entry?.cover ?? ""
                                photo: !slot.song && (wall.appearance.wallImages === "portraits" || (enlarged && wall.usePortrait)) ? wall.playback.portraits.source : entry?.photo ?? ""
                                onPhotoFailed: url => {
                                    if (!slot.song)
                                        wall.playback.portraits.imageFailed(url);
                                }
                                decodeReference: posterReference
                                decodeSize: slot.posterEdge
                                remapping: wall.remappingQueue
                                motion: camera.motion
                                quality: layout.quality
                                lift: wall.appearance.wallLift * Math.max(0, layout.quality - 1) / 3
                                radius: 14 * layout.cardUnit
                            }
                        }
                    }
                }
                PlaybackLyricViewport {
                    id: lyrics
                    objectName: "photoWallLyrics"
                    readonly property rect face: layout.focusRect
                    z: 3
                    enabled: false
                    dragToBrowse: false
                    visible: wall.reading && face.width > 0 && face.height > 0 && face.x < grid.width * 1.5 && face.y < grid.height * 1.5 && face.right > -grid.width * .5 && face.bottom > -grid.height * .5
                    resourceActive: visible
                    x: face.x + face.width * .0617 - fontSize
                    y: face.y + face.height * .2675
                    width: face.width * .667 + fontSize * 2
                    height: face.height * .523
                    playback: wall.playback
                    colors: wall.colors
                    pageWidth: face.width
                    pageHeight: face.height
                    renderTime: 0
                    Binding on renderTime {
                        when: lyrics.visible
                        value: wall.renderTime
                        restoreMode: Binding.RestoreNone
                    }
                    skinStyle: appearance.wallStyle
                    scaleDuringResize: true
                    fontSize: Math.max(12, face.width * .0538) * appearance.wallStyle.fontScale
                    horizontalAlignment: Qt.AlignLeft
                    edgeFade: Math.min(34, height * .12)
                    pauseMotionWithPlayback: true
                }
            }
        }
        Rectangle {
            width: parent.width
            height: wall.topInset
            z: 6
            visible: height > 0
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: Theme.withAlpha("black", .42)
                }
                GradientStop {
                    position: 1
                    color: "transparent"
                }
            }
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: grid.width
            height: wall.controlsInset * 1.35
            visible: height > 0
            z: 6
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "transparent"
                }
                GradientStop {
                    position: .32
                    color: Theme.withAlpha("black", .40)
                }
                GradientStop {
                    position: 1
                    color: Theme.withAlpha("black", .56)
                }
            }
            MouseArea {
                anchors.bottom: parent.bottom
                width: parent.width
                height: wall.controlsInset
                hoverEnabled: true
                onWheel: event => event.accepted = true
            }
        }
        EchoIconButton {
            id: locate
            objectName: "photoWallHome"
            z: 7
            visible: camera.navigable
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Math.max(96, wall.controlsInset + 8)
            width: 42
            height: 42
            colors: wall.colors
            foreground: "white"
            glyph: "focus-centered"
            text: qsTr("回到正在播放")
            background: Rectangle {
                color: locate.hovered ? "#bd1e1e28" : "#8c121218"
                radius: width / 2
                border.width: 1
                border.color: "#29ffffff"
            }
            onClicked: camera.home()
        }
        Rectangle {
            z: 4
            anchors.fill: status
            anchors.margins: -4
            visible: status.visible
            radius: Theme.controlRadius
            color: Theme.withAlpha("black", .6)
        }
        RowLayout {
            id: status
            z: 5
            visible: !wall.wallpaper && pictures.message.length > 0
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottomMargin: wall.controlsInset + 8
            width: Math.min(implicitWidth, grid.width * .85)
            EchoTextLine {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: pictures.message
                color: "white"
                font: Theme.font(13, Theme.mediumWeight)
            }
            EchoSoftButton {
                visible: pictures.failed
                text: qsTr("重试")
                colors: wall.colors
                onClicked: pictures.retry()
            }
        }
    }
}
