pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Playback
import EchoMusic.Shell

ColumnLayout {
    id: deck
    required property PlaybackService playback
    required property RouteController router
    required property real availableHeight
    readonly property var options: playback.preferences.resumeOptions
    readonly property var records: playback.resume
    readonly property var route: router.current
    readonly property bool hint: records.hints.length > 0 && options.hint
    property bool expanded: false
    readonly property var entries: {
        if (hint)
            return records.hints;
        if (!route || records.revision < 0)
            return [];
        if (route.name === "search" && options.search)
            return records.cards("", route.query.q || "");
        if (!options.detail || !["artist-detail", "album-detail", "playlist-detail"].includes(route.name))
            return [];
        const kind = route.name === "album-detail" && route.query.category === "2" ? "audiobook" : route.name.split("-")[0];
        return records.cards("queue:" + kind + ":" + route.resourceId, "");
    }
    spacing: 6
    visible: entries.length > 0
    onEntriesChanged: if (entries.length < 2)
        expanded = false
    HoverHandler {
        id: hover
    }
    property double remaining: 0
    property double since: 0
    function restart(): void {
        remaining = options.seconds * 1000;
        since = Date.now();
    }
    Component.onCompleted: restart()
    onOptionsChanged: restart()
    Connections {
        target: deck.records
        function onHintsChanged() {
            deck.restart();
        }
    }
    Timer {
        interval: 200
        repeat: true
        running: deck.hint
        onTriggered: {
            const now = Date.now();
            if (!hover.hovered && !deck.expanded)
                deck.remaining -= now - deck.since;
            deck.since = now;
            if (deck.remaining <= 0)
                deck.records.dismiss();
        }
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
