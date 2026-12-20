pragma ComponentBehavior: Bound
import QtQuick
import QtMultimedia
import EchoMusic.Theme
import EchoMusic.Playback

// Each view owns its local video output. The controller shares the URL and
// pending lookup until the last visible, playing view releases its input.
Loader {
    id: video
    required property PlaybackService playback
    required property bool requested
    property DynamicCoverController albumController: null
    property bool synchronizedVideo: false
    property bool fit: false
    readonly property rect contentRect: decoder?.contentRect ?? Qt.rect(0, 0, 0, 0)
    readonly property DynamicCoverController controller: albumController || (synchronizedVideo ? playback.ktvVideo : playback.dynamicCover)
    readonly property bool wanted: requested && (albumController !== null || playback.playing) && Theme.store.motionEnabled
    readonly property Decoder decoder: item as Decoder
    readonly property bool ready: decoder !== null && decoder.inSegment && decoder.hasFrame && decoder.sourceRect.width > 0 && !decoder.retiring
    property bool registered: false
    function updateDecoder(): void {
        const url = registered && wanted ? controller.source : "";
        if (decoder && decoder.artworkSource.toString() === url.toString())
            return;
        decoder?.release();
        sourceComponent = null;
        if (url.toString().length)
            sourceComponent = recipe;
    }
    function subscribe(active: bool): void {
        if (registered === active)
            return;
        registered = active;
        if (!active)
            updateDecoder();
        controller.setSurfaceActive(video, active);
        if (active)
            updateDecoder();
    }
    property bool mounted: false
    onWantedChanged: if (mounted)
        subscribe(wanted)
    Component.onCompleted: {
        mounted = true;
        subscribe(wanted);
    }
    Component.onDestruction: {
        decoder?.release();
        if (registered && controller) {
            registered = false;
            controller.setSurfaceActive(video, false);
        }
    }
    Connections {
        target: video.controller
        enabled: video.registered
        function onChanged(): void {
            video.updateDecoder();
        }
    }
    Component {
        id: recipe
        Decoder {}
    }
    component Decoder: VideoOutput {
        id: output
        objectName: "playbackArtworkVideoOutput"
        property url artworkSource
        property bool retiring: false
        property bool inSegment: !video.synchronizedVideo
        property bool hasFrame: false
        fillMode: video.fit ? VideoOutput.PreserveAspectFit : VideoOutput.PreserveAspectCrop
        endOfStreamPolicy: VideoOutput.ClearOutput
        visible: inSegment && hasFrame && !retiring
        Component.onCompleted: {
            artworkSource = video.controller.source;
            player.source = artworkSource;
            if (!video.synchronizedVideo)
                player.play();
        }
        // Use the audio clock, never the lyric clock (which includes user
        // offsets). Do not constantly seek through a pending network buffer.
        function synchronize(force: bool): void {
            if (retiring || !video.synchronizedVideo || !video.wanted || !player || player.duration <= 0)
                return;
            const target = video.controller.videoPosition(video.playback.positionMs, player.duration);
            if (target < 0) {
                inSegment = false;
                if (player.playing)
                    player.pause();
                return;
            }
            if (!inSegment || force || (player.mediaStatus === MediaPlayer.BufferedMedia && Math.abs(player.position - target) > 450))
                player.position = target;
            inSegment = true;
            if (!player.playing)
                player.play();
        }
        Connections {
            target: video.synchronizedVideo ? video.playback : null
            function onPositionChanged(): void {
                output.synchronize(false);
            }
            function onSeekCompleted(): void {
                output.synchronize(true);
            }
        }
        function release(): void {
            if (retiring || !player)
                return;
            retiring = true;
            player.stop();
            player.source = "";
        }
        Connections {
            target: output.videoSink
            enabled: !output.hasFrame && !output.retiring
            function onVideoFrameChanged(): void {
                output.hasFrame = true;
            }
        }
        MediaPlayer {
            id: player
            objectName: "playbackArtworkVideoPlayer"
            videoOutput: output
            loops: video.synchronizedVideo ? 1 : MediaPlayer.Infinite
            playbackRate: video.synchronizedVideo ? video.playback.speed : 1
            onMediaStatusChanged: if (mediaStatus === MediaPlayer.LoadedMedia)
                output.synchronize(true)
            // Artwork has no audioOutput. A late error must not skip a new URL.
            onErrorOccurred: if (!output.retiring)
                video.controller.nextSource(output.artworkSource)
        }
    }
}
