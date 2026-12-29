pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Playback
import EchoMusic.Shell
import EchoMusic.Theme

ColumnLayout {
    id: deck
    // Only the collapsed deck expires. Keep the expand action reachable
    // without pausing the countdown over the card's transparent corners.
    containmentMask: EchoRoundedHitMask {
        target: deck
        radius: Theme.mediaRadius
        bounds: Qt.rect(cards.x, cards.y, cards.width, cards.height)
        includeSurroundings: true
    }
    required property PlaybackService playback
    required property RouteController router
    required property real availableHeight
    readonly property var options: playback.preferences.resumeOptions
    readonly property var records: playback.resume
    readonly property var route: router.current
    readonly property string playingTrack: playback.playing ? playback.trackId : ""
    readonly property string pageKey: {
        if (!route)
            return "";
        const name = route.name;
        if (name === "search" && options.search && route.query.q)
            return "search:" + route.query.q;
        if (options.detail && ["artist-detail", "album-detail", "playlist-detail"].includes(name)) {
            const kind = name === "album-detail" && route.query.category === "2" ? "audiobook" : name.split("-")[0];
            return "queue:" + kind + ":" + route.resourceId;
        }
        if (options.hint && ["recommend-songs", "free-listen", "ranking", "history", "favorites", "cloud", "purchased"].includes(name))
            return "list:" + name;
        return "";
    }
    property var entries: []
    property bool expanded: false
    readonly property bool held: hover.hovered || expanded
    property int remaining: 0
    property double since: 0
    spacing: 6
    visible: entries.length > 0
    function clearCards(): void {
        expiry.stop();
        remaining = 0;
        expanded = false;
        entries = [];
    }
    function resumeTimer(): void {
        if (!held && remaining > 0) {
            since = Date.now();
            expiry.interval = remaining;
            expiry.start();
        }
    }
    function enterPage(): void {
        clearCards();
        if (pageKey.startsWith("queue:")) {
            entries = records.cards(pageKey, "");
            if (entries.length && entries[0].track === playingTrack)
                remaining = 1500;
        } else if (pageKey.startsWith("search:")) {
            entries = records.cards("", pageKey.slice(7));
        } else if (pageKey.startsWith("list:") && playingTrack) {
            entries = records.playbackCards(playback.albumId, playback.artistLinks, playback.sourceKey);
            if (entries.length)
                remaining = options.seconds * 1000;
        }
        resumeTimer();
    }
    Component.onCompleted: enterPage()
    onPageKeyChanged: enterPage()
    onPlayingTrackChanged: {
        if (pageKey.startsWith("list:"))
            enterPage();
        else if (playingTrack && pageKey.startsWith("queue:"))
            clearCards();
    }
    onHeldChanged: {
        if (held && expiry.running) {
            expiry.stop();
            remaining = Math.max(1, remaining - (Date.now() - since));
        } else if (!held) {
            resumeTimer();
        }
    }
    HoverHandler {
        id: hover
    }
    Connections {
        target: deck.records
        function onDismissed() {
            deck.clearCards();
        }
        function onRecordsLoaded() {
            deck.enterPage();
        }
        function onChanged() {
            // A checkpoint may update or remove a visible card, never open one.
            if (!deck.entries.length)
                return;
            const current = [];
            let updated = false;
            for (const entry of deck.entries) {
                const rows = deck.records.cards(entry.key, "");
                if (rows.length) {
                    current.push(rows[0]);
                    updated = updated || rows[0].updated !== entry.updated;
                }
            }
            if (!current.length) {
                deck.clearCards();
                return;
            }
            if (updated || current.length !== deck.entries.length)
                deck.entries = current;
            if (current.length < 2)
                deck.expanded = false;
        }
    }
    Timer {
        id: expiry
        onTriggered: deck.clearCards()
    }
    EchoButton {
        Layout.alignment: Qt.AlignRight
        visible: deck.entries.length > 1
        text: deck.expanded ? qsTr("收起") : qsTr("全部续播记录（%1）").arg(deck.entries.length)
        onClicked: deck.expanded = !deck.expanded
    }
    ListView {
        id: cards
        Layout.preferredWidth: 348
        Layout.preferredHeight: deck.expanded ? Math.max(82, Math.min(deck.availableHeight, deck.entries.length * 88 - 6)) : 82
        clip: true
        spacing: 6
        model: deck.expanded ? deck.entries : deck.entries.slice(0, 1)
        delegate: ResumeCard {
            required property var modelData
            width: cards.width
            record: modelData
            router: deck.router
            resume: deck.records
        }
    }
}
