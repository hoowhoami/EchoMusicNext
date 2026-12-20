pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playback
import EchoMusic.Shell

Window {
    id: wall
    objectName: "lyricWallpaper"
    readonly property bool lyricWallpaperSurface: true
    required property WallpaperController controller
    required property PlaybackService playback
    required property int fps
    required property string surfaceKey
    readonly property var prefs: controller.options
    readonly property bool follow: !!prefs.follow
    readonly property color ink: ["#ffffff", "#ffe2bc", "#c2eaff", "#d4ffd9"][prefs.palette]
    readonly property color backdrop: Theme.store.lyricBackground(playback.coverColor)
    readonly property bool running: visible && playback.playing && exposed
    property bool exposed: false
    flags: Qt.FramelessWindowHint | Qt.Tool | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus | Qt.NoDropShadowWindowHint
    color: follow || prefs.opaque ? backdrop : "transparent"
    title: qsTr("动态歌词壁纸")
    Component.onCompleted: {
        controller.mount(wall);
        sync(true);
    }
    property real elapsed: 0
    property real renderTime: 0
    function sync(reset: bool): void {
        clock.observe(playback.positionMs, playback.playing, playback.speed, reset);
        if (reset)
            renderTime = playback.positionMs;
    }
    LyricClock {
        id: clock
    }
    Connections {
        target: wall.playback
        function onPositionChanged() {
            if (wall.running)
                wall.sync(false);
        }
        function onTimelineReset() {
            wall.sync(true);
        }
    }
    onRunningChanged: {
        if (running)
            sync(true);
    }
    PlaybackFrameClock {
        id: wallClock
        running: wall.running
        fps: wall.fps
        onTick: delta => {
            wall.renderTime = clock.sample();
            if (!wall.follow && wall.prefs.dust && Theme.store.motionEnabled)
                wall.elapsed += delta;
        }
    }
    ThemeColors {
        id: wallColors
        tone: "white"
        text: wall.ink
        secondaryText: Theme.withAlpha(wall.ink, .65)
        elevated: wall.backdrop
        card: wall.backdrop
        border: Theme.withAlpha(wall.ink, .2)
        accent: Theme.accent
        accentText: wall.ink
    }
    Item {
        anchors.fill: parent
        enabled: false
        Loader {
            id: wallBackground
            objectName: "wallpaperBackgroundOwner"
            anchors.fill: parent
            active: wall.follow && Theme.store.extensions.selectedSkin !== "ktv" && (!skin.loaded || skin.entry.keepsHostBackground)
            sourceComponent: PlaybackBackground {
                externalClock: wallClock
                pauseWithPlayer: true
                playback: wall.playback
                baseColor: wall.backdrop
                resourceActive: wall.exposed
            }
        }
        Rectangle {
            anchors.fill: parent
            color: "black"
            objectName: "wallpaperDim"
            opacity: wall.follow ? 0 : wall.prefs.dim / 100
        }
        Repeater {
            model: !wall.follow && Theme.store.motionEnabled ? wall.prefs.dust : 0
            delegate: Rectangle {
                required property int index
                width: 2 + index % 4
                height: width
                radius: width / 2
                color: wall.ink
                opacity: .1 + (index % 7) * .035
                x: (index * .618034 % 1) * wall.width
                y: wall.height - ((index * .381966 * wall.height + wall.elapsed * (5 + index % 15)) % Math.max(1, wall.height))
            }
        }
        AppearanceHost {
            id: skin
            anchors.fill: parent
            entry: wall.follow ? Theme.store.extensions.skin : null
            placement: "playback"
            resourceActive: wall.follow && wall.exposed
        }
        Loader {
            anchors.fill: parent
            active: !skin.loaded && wall.visible
            sourceComponent: !wall.follow ? lyrics : Theme.store.extensions.selectedSkin === "ktv" ? ktv : Theme.store.extensions.selectedSkin === "photoWall" ? mosaic : Theme.store.extensions.selectedSkin === "portrait" ? portrait : Theme.store.extensions.selectedSkin === "lyric" ? simple : cover
        }
    }
    Component {
        id: lyrics
        Item {
            PlaybackLyricViewport {
                anchors.centerIn: parent
                width: Math.min(parent.width, Math.max(640, parent.width * .62))
                height: parent.height * .9
                playback: wall.playback
                renderTime: wall.renderTime
                colors: wallColors
                textColor: wall.ink
                secondaryColor: Theme.withAlpha(wall.ink, .65)
                unplayedColor: Theme.withAlpha(wall.ink, .45)
                horizontalAlignment: Qt.AlignHCenter
                focusPosition: .5
                rowBackgroundEnabled: false
            }
        }
    }
    Component {
        id: ktv
        KtvPlayback {
            playback: wall.playback
            renderTime: wall.renderTime
            resourceActive: wall.exposed
            controlsInset: 24
        }
    }
    Component {
        id: simple
        SimplePlayback {
            playback: wall.playback
            colors: wallColors
            renderTime: wall.renderTime
            pageWidth: wall.width
            pageHeight: wall.height
            resourceActive: wall.exposed
        }
    }
    Component {
        id: mosaic
        Loader {
            active: wall.exposed
            sourceComponent: PhotoWallPlayback {
                playback: wall.playback
                colors: wallColors
                renderTime: wall.renderTime
                wallpaper: true
                surfaceKey: "photoWall/" + wall.surfaceKey
            }
        }
    }
    Component {
        id: portrait
        PortraitPlayback {
            playback: wall.playback
            colors: wallColors
            renderTime: wall.renderTime
            baseColor: wall.backdrop
            resourceActive: wall.exposed
            wallpaper: true
            property string registeredKey: ""
            function registerPortrait(): void {
                if (registeredKey && registeredKey !== wall.surfaceKey)
                    wall.playback.portraits.setSurfaceActive(registeredKey, false);
                registeredKey = wall.surfaceKey;
                wall.playback.portraits.setSurfaceActive(registeredKey, galleryActive);
            }
            onGalleryActiveChanged: if (registeredKey)
                registerPortrait()
            Component.onCompleted: registerPortrait()
            Component.onDestruction: if (registeredKey && wall.playback)
                wall.playback.portraits.setSurfaceActive(registeredKey, false)
            controlsHeight: 0
            controlsReserve: 24
        }
    }
    Component {
        id: cover
        Item {
            PlaybackPageMotion {
                id: still
                targetCover: null
                hostOpacity: 1
                contentOpacity: 1
                contentOffset: 0
                entering: false
            }
            CoverPlayback {
                fullCover: !!wallBackground.item && (wallBackground.item as PlaybackBackground).fullCover && !(wallBackground.item as PlaybackBackground).failed
                anchors.fill: parent
                anchors.topMargin: 48
                anchors.bottomMargin: 48
                anchors.leftMargin: classic ? 0 : 48
                anchors.rightMargin: anchors.leftMargin
                playback: wall.playback
                colors: wallColors
                renderTime: wall.renderTime
                resourceActive: wall.exposed
                pageWidth: wall.width
                pageHeight: wall.height
                pageMotion: still
            }
        }
    }
}
