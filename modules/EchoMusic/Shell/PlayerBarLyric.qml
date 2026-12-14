pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Playback
import EchoMusic.Theme

Item {
    id: strip
    required property PlaybackService playback
    required property ThemeColors colors
    readonly property font lyricFont: Theme.font(14, Theme.mediumWeight)
    readonly property bool software: GraphicsInfo.api === GraphicsInfo.Software
    readonly property real speed: playback.speed
    onSpeedChanged: clock.setPlaybackState(playback.playing, speed)
    property real renderTime: 0
    property int row: -1
    property var line: ({})
    readonly property real endMs: (line.startMs ?? 0) + (line.durationMs ?? 0)
    readonly property bool hasLine: !!line.lineText && !line.filtered && (line.durationMs <= 0 || renderTime < endMs || nextMs >= 0 && nextMs - endMs < 1500)
    property real nextMs: -1
    function refresh(force: bool): void {
        const index = playback.lyrics.indexAt(renderTime);
        if (!force && index === row)
            return;
        row = index;
        const current = playback.lyrics.lineAt(row);
        line = current.lineText?.trim() ? current : ({});
        nextMs = playback.lyrics.startAt(row + 1);
    }
    onRenderTimeChanged: refresh(false)
    function observe(reset: bool): void {
        clock.observe(playback.positionMs, playback.playing, speed, reset);
        renderTime = clock.sample();
    }
    Component.onCompleted: {
        observe(true);
        refresh(true);
    }
    Connections {
        target: strip.playback.lyrics
        function onChanged(): void {
            strip.observe(true);
            strip.refresh(true);
        }
    }
    Connections {
        target: strip.playback
        function onPositionChanged(): void {
            strip.observe(false);
        }
        function onTimelineReset(): void {
            strip.observe(true);
        }
    }
    LyricClock {
        id: clock
    }
    PlaybackFrameClock {
        fps: 60
        running: strip.visible && strip.hasLine && Theme.store.motionEnabled && (!strip.software && strip.line.wordTimed || ink.textWidth > strip.width)
        onTick: strip.renderTime = clock.sample()
    }
    LyricLine {
        id: ink
        objectName: "playerBarLyricInk"
        visible: strip.hasLine && !strip.software
        readonly property real overflow: Math.max(0, textWidth - strip.width)
        readonly property real scrollOffset: overflow && Theme.store.motionEnabled ? Math.min(overflow, Math.max(0, readingPosition(timeMs) - paintPadding - strip.width * .6)) : 0
        x: -paintPadding - scrollOffset
        anchors.verticalCenter: parent.verticalCenter
        width: strip.width + 2 * strip.lyricFont.pixelSize
        height: implicitHeight
        font: strip.lyricFont
        alignment: Qt.AlignLeft
        wrap: false
        text: strip.line.lineText ?? ""
        words: strip.line.words ?? []
        startMs: (strip.line.startMs ?? 0) - strip.playback.lyrics.offsetMs
        durationMs: strip.line.durationMs ?? 0
        timeMs: strip.renderTime - strip.playback.lyrics.offsetMs
        current: true
        animateWords: false
        playedColor: strip.line.wordTimed && Theme.store.motionEnabled ? strip.colors.accentText : strip.colors.text
        unplayedColor: strip.line.wordTimed && Theme.store.motionEnabled ? strip.colors.secondaryText : strip.colors.text
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }
    // The software scene graph cannot draw LyricMaterial. Keep the same
    // shaped reading position while showing the current line as plain text.
    Loader {
        active: strip.software && strip.hasLine
        x: -ink.scrollOffset
        anchors.verticalCenter: parent.verticalCenter
        sourceComponent: Text {
            objectName: "playerBarLyricPlain"
            textFormat: Text.PlainText
            text: ink.text
            font: strip.lyricFont
            color: strip.colors.text
        }
    }
}
