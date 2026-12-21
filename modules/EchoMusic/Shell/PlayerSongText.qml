pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme
import EchoMusic.Shell

// The player bar uses a bounded two-cycle marquee.
// The playback page elides text; only the title copies song information.
Item {
    id: song
    required property PlaybackService playback
    property ThemeColors colors: Theme.colors
    property bool lyricStyle: false
    property bool resourceActive: true
    readonly property bool presented: visible && resourceActive && Window.visibility !== Window.Hidden && Window.visibility !== Window.Minimized
    onPresentedChanged: restartTimer.restart()
    readonly property bool showingLyric: (lyricLoader.item as PlayerBarLyric)?.hasLine ?? false
    onShowingLyricChanged: restartTimer.restart()
    signal artistRequested(string id)
    signal albumRequested(string id)
    signal copyRequested
    clip: true
    readonly property real travel: Math.min(180, Math.max(0, textRow.implicitWidth - width))
    readonly property real offset: travel * marquee.progress
    property bool marqueeRestartPending: false
    readonly property bool hasTrack: playback !== null && playback.hasTrack
    readonly property string songTitle: playback ? playback.title : qsTr("未在播放")
    readonly property string artist: playback ? playback.artist : ""
    readonly property string identity: songTitle + "\n" + artist
    readonly property real remainingArtistWidth: width - title.width - separator.width - 8
    readonly property bool motionEnabled: Theme.store.motionEnabled
    // EchoTextTagRow's default children are badges. Keep input handlers in
    // explicit properties so its tag layout cannot adopt their hit region.
    property HoverHandler albumHover: HoverHandler {
        id: titleHover
        parent: title
        cursorShape: titleTap.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    property TapHandler albumTap: TapHandler {
        id: titleTap
        parent: title
        enabled: song.hasTrack && (song.lyricStyle || song.playback.albumId.length > 0 && song.playback.album.trim().length > 0)
        onTapped: {
            if (song.lyricStyle)
                song.copyRequested();
            else
                song.albumRequested(song.playback.albumId);
        }
    }
    function restartMarquee(): void {
        if (artistLine.overflowVisible) {
            marqueeRestartPending = true;
            synchronizeMarqueePause();
            return;
        }
        marqueeRestartPending = false;
        marquee.stop();
        if (presented && !lyricStyle && !showingLyric && motionEnabled && travel > 0)
            marquee.start();
    }
    function synchronizeMarqueePause(): void {
        if (!marquee || !artistLine)
            return;
        if (artistLine.overflowVisible) {
            if (marquee.running && !marquee.paused)
                marquee.pause();
        } else if (marqueeRestartPending || !presented || lyricStyle || !motionEnabled || travel <= 0) {
            restartTimer.restart();
        } else if (marquee.paused) {
            marquee.resume();
        }
    }
    onWidthChanged: restartTimer.restart()
    onLyricStyleChanged: restartTimer.restart()
    onIdentityChanged: restartTimer.restart()
    onTravelChanged: if (restartTimer)
        restartTimer.restart()
    onMotionEnabledChanged: restartTimer.restart()
    HoverHandler {
        id: hover
        onHoveredChanged: if (hovered && !marquee.running)
            song.restartMarquee()
    }
    EchoToolTip {
        parent: song
        requestedVisible: hover.hovered && song.hasTrack && (song.lyricStyle ? title.truncated || artistLine.truncated : textRow.implicitWidth > song.width)
        text: song.identity
    }
    Loader {
        id: lyricLoader
        anchors.fill: parent
        active: {
            if (song.lyricStyle || !song.presented || !song.hasTrack || !song.playback.lyricText.playerBarLyrics)
                return false;
            if (hover.hovered || artistLine.overflowVisible || details.activeFocus)
                return false;
            const player = song.playback;
            return player.playing && !player.loading && !player.live && player.lyrics.scrollable && player.lyrics.count > 0;
        }
        sourceComponent: PlayerBarLyric {
            playback: song.playback
            colors: song.colors
        }
    }
    // Keep artist links in the tab chain. Focus and pointer entry both reveal
    // the original controls before they can receive an action.
    FocusScope {
        id: details
        anchors.fill: parent
        opacity: song.showingLyric ? 0 : 1
        Row {
            id: textRow
            x: -song.offset
            height: song.height
            spacing: 4
            EchoTextTagRow {
                id: title
                objectName: "playerbarSongTitle"
                width: song.lyricStyle ? Math.max(0, Math.min(implicitWidth, song.width - (song.hasTrack ? 16 : 0))) : implicitWidth
                lineHeight: song.height
                text: song.songTitle
                font: Theme.font(14, Theme.boldWeight)
                color: titleHover.hovered && titleTap.enabled ? song.colors.accentText : song.colors.text
            }
            EchoTextTagRow {
                id: separator
                visible: song.hasTrack
                lineHeight: song.height
                text: "-"
                font: Theme.font(14, Theme.regularWeight)
                color: song.colors.secondaryText
            }
            EchoArtistLinks {
                id: artistLine
                objectName: "playerbarArtistLinks"
                visible: song.hasTrack
                // Fit names independently of the title in the scrolling bar, so
                // hidden credits contribute to its overflow instead of vanishing.
                availableWidth: Math.max(0, song.lyricStyle ? Math.min(song.width * 0.52, song.remainingArtistWidth) : song.width * 0.52)
                width: Math.ceil(contentWidth)
                lineHeight: song.height
                artists: song.playback ? song.playback.artistLinks : []
                separatorSpacing: 2
                onOverflowVisibleChanged: song.synchronizeMarqueePause()
                onArtistRequested: id => song.artistRequested(id)
                font: Theme.font(13, Theme.regularWeight)
                color: song.colors.secondaryText
            }
        }
    }
    Timer {
        id: restartTimer
        interval: 0
        onTriggered: song.restartMarquee()
    }
    // The two 10 s cycles keep their original wall time even after a late
    // frame. Do not run Qt's display-rate animation driver for this one row.
    PlayerBarTimer {
        id: marquee
        property real startedAt: 0
        property real elapsed: -1
        property bool paused: false
        readonly property bool running: elapsed >= 0
        readonly property real phase: elapsed % 10000
        readonly property real progress: Math.max(0, Math.min(1, (phase - 1200) / 7600))
        readonly property bool moving: running && !paused && phase >= 1200 && phase < 8800
        delayMs: !running || paused ? -1 : phase < 1200 ? 1200 - phase : moving ? 0 : 10000 - phase
        function start(): void {
            startedAt = nowMs();
            elapsed = 0;
        }
        function stop(): void {
            elapsed = -1;
            paused = false;
        }
        function pause(): void {
            paused = true;
            elapsed = nowMs() - startedAt;
        }
        function resume(): void {
            startedAt = nowMs() - elapsed;
            paused = false;
        }
        onTick: {
            const time = nowMs() - startedAt;
            elapsed = time < 20000 ? time : -1;
        }
    }
    Component.onCompleted: restartTimer.restart()
}
