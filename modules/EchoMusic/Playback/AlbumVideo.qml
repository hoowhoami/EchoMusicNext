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
    readonly property bool wanted: requested && playback.playing && Theme.store.motionEnabled
    readonly property Decoder decoder: item as Decoder
    readonly property bool ready: decoder !== null && decoder.hasFrame && decoder.sourceRect.width > 0 && !decoder.retiring
    property bool registered: false
    function updateDecoder(): void {
        const url = registered && wanted ? playback.dynamicCover.source : "";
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
        playback.dynamicCover.setSurfaceActive(video, active);
        if (active)
            updateDecoder();
    }
    onWantedChanged: subscribe(wanted)
    Component.onCompleted: subscribe(wanted)
    Component.onDestruction: {
        decoder?.release();
        if (registered && playback) {
            registered = false;
            playback.dynamicCover.setSurfaceActive(video, false);
        }
    }
    Connections {
        target: video.playback.dynamicCover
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
        property bool hasFrame: false
        fillMode: VideoOutput.PreserveAspectCrop
        endOfStreamPolicy: VideoOutput.ClearOutput
        visible: hasFrame && !retiring
        Component.onCompleted: {
            artworkSource = video.playback.dynamicCover.source;
            player.source = artworkSource;
            player.play();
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
            loops: MediaPlayer.Infinite
            // Artwork has no audioOutput. A late error must not skip a new URL.
            onErrorOccurred: if (!output.retiring)
                video.playback.dynamicCover.nextSource(output.artworkSource)
        }
    }
}
