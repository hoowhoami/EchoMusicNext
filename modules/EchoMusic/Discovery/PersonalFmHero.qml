pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

// Shared FM presentation. Audio, candidates and preferences belong to the controller.
Item {
    id: hero
    required property PersonalFmController fm
    property real uiScale: 1
    property bool resourceActive: true
    property bool boundedPreview: false
    property bool hoverPlayback: false
    readonly property real discSpacing: 28
    readonly property var track: fm.current
    readonly property bool hasTrack: String(track.id || "").length > 0
    readonly property bool initialLoading: fm.previewLoading && !hasTrack
    readonly property bool resourcesActive: resourceActive && fm.signedIn && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    implicitHeight: 248
    ThemeColors {
        id: mediaColors
        text: "white"
        tone: "white"
        secondaryText: "#bdffffff"
        accentText: "white"
        accent: Theme.accent
        elevated: "#0b1620"
        card: "#0b1620"
        border: "#24ffffff"
    }
    objectName: "personalFmHero"
    height: implicitHeight
    readonly property real discWidth: 176
    readonly property real discStart: boundedPreview ? poster.width - 88 : 160
    readonly property int visibleSideCount: Math.max(0, Math.min(3, Math.floor((width - discStart - discWidth) / (discWidth + discSpacing))))
    // Only presentation identities are retained here; song data stays with fm.
    function entryFor(key: string): var {
        if (String(fm.current.id || "") === key)
            return fm.current;
        for (const entry of fm.sideTracks)
            if (String(entry.id || "") === key)
                return entry;
        return ({});
    }
    function syncDiscs(): void {
        const keys = [];
        const currentId = String(fm.current.id || "");
        if (currentId.length > 0) {
            keys.push(currentId);
            for (const entry of fm.sideTracks.slice(0, visibleSideCount))
                keys.push(String(entry.id));
        } else if (initialLoading) {
            for (let i = 0; i <= Math.min(2, visibleSideCount); ++i)
                keys.push("loading-" + i);
        }
        if (keys.length === activeCount && keys.every((key, index) => discs.get(index).trackKey === key)) {
            for (let i = 0; i < keys.length; ++i) {
                const artwork = String(entryFor(keys[i]).cover || "");
                if (discs.get(i).coverUrl !== artwork)
                    discs.setProperty(i, "coverUrl", artwork);
            }
            if (!settle.running)
                syncSpin();
            return;
        }
        const previous = [];
        for (let i = 0; i < discRepeater.count; ++i) {
            const item = discRepeater.itemAt(i) as Disc;
            if (item)
                previous.push({
                    key: item.trackKey,
                    layoutX: item.x,
                    presentedX: item.mapToItem(discRow, item.width / 2, 0).x - item.width / 2,
                    leaving: i >= activeCount
                });
        }
        const animate = motion.allowed && hasTrack && activeCount > 0 && previous.length > 0 && !previous[0].key.startsWith("loading-");
        const replacing = animate && previous[0].key !== keys[0];
        const destroy = replacing && keys.indexOf(previous[0].key) < 0;
        // Keep a single outgoing batch at the end of the Row. The active prefix
        // owns layout and input. A quick reversal can reclaim a leaving item.
        for (let i = discs.count - 1; i >= 0; --i) {
            if (keys.indexOf(discs.get(i).trackKey) < 0 && (!animate || i >= activeCount))
                discs.remove(i);
        }
        for (let i = 0; i < keys.length; ++i) {
            let existing = i;
            while (existing < discs.count && discs.get(existing).trackKey !== keys[i])
                ++existing;
            const artwork = String(entryFor(keys[i]).cover || "");
            if (existing === discs.count)
                discs.insert(i, {
                    trackKey: keys[i],
                    coverUrl: artwork
                });
            else {
                if (existing !== i)
                    discs.move(existing, i, 1);
                if (discs.get(i).coverUrl !== artwork)
                    discs.setProperty(i, "coverUrl", artwork);
            }
        }
        activeCount = keys.length;
        discRow.forceLayout();
        for (let i = 0; i < discRepeater.count; ++i) {
            const item = discRepeater.itemAt(i) as Disc;
            if (!item)
                continue;
            const old = previous.find(entry => entry.key === item.trackKey);
            if (item.leaving && old) {
                item.fadeOut = !destroy;
                item.exitX = destroy ? -128 : old.presentedX + 180;
                item.travel(old.presentedX - item.exitX, false);
            } else if (old && (old.leaving || old.layoutX !== item.x)) {
                item.travel(old.presentedX - item.x, false);
            } else if (!old && animate) {
                item.travel(40, true);
            }
        }
        if (animate && (replacing || discs.count > activeCount))
            settle.restart();
        else if (!settle.running)
            syncSpin();
    }
    property int activeCount: 0
    property string spinKey: ""
    function syncSpin(): void {
        spinKey = resourcesActive && fm.currentPlaying ? String(fm.current.id || "") : "";
    }
    function finishBatch(): void {
        settle.stop();
        if (discs.count > activeCount)
            discs.remove(activeCount, discs.count - activeCount);
        syncSpin();
    }
    EchoMotionScope {
        id: motion
        target: hero
        active: hero.resourcesActive
        onAllowedChanged: if (!allowed)
            hero.finishBatch()
    }
    Timer {
        id: settle
        interval: Theme.fmDiscDuration + Theme.staggerDelay
        onTriggered: hero.finishBatch()
    }
    onResourcesActiveChanged: {
        if (resourcesActive)
            syncSpin();
        else
            discMenu.close();
    }
    function showMenu(anchor: Item, point: point, key: string, disc: bool): void {
        if (!resourcesActive || !key || !entryFor(key).id || (discMenu.visible && !discMenu.closing))
            return;
        const pos = anchor.mapToItem(hero, point.x, point.y);
        discMenu.popup(hero, pos.x, pos.y, {
            trackKey: key,
            fromDisc: disc,
            wasCurrent: key === String(track.id)
        });
    }
    EchoPopupLoader {
        id: discMenu
        objectName: "personalFmMenuLoader"
        hostItem: hero
        sourceComponent: EchoMenu {
            id: fmMenu
            required property string trackKey
            required property bool fromDisc
            required property bool wasCurrent
            readonly property var actionsForTrack: validTarget ? hero.fm.discActions(trackKey) : ({})
            readonly property bool validTarget: !!hero.entryFor(trackKey).id && wasCurrent === (trackKey === String(hero.track.id || ""))
            onValidTargetChanged: if (!validTarget && visible)
                close()
            uiScale: hero.uiScale
            clampToWindow: true
            EchoMenuEntry {
                objectName: "personalFmMarkDisliked"
                uiScale: fmMenu.uiScale
                text: qsTr("标记不喜欢")
                enabled: fmMenu.validTarget && !hero.fm.busy
                onTriggered: hero.fm.dislikeDisc(fmMenu.trackKey, fmMenu.wasCurrent)
            }
            EchoMenuEntry {
                objectName: "personalFmBlacklist"
                uiScale: fmMenu.uiScale
                text: qsTr("不感兴趣")
                enabled: fmMenu.validTarget && !!fmMenu.actionsForTrack.canBlacklist && !hero.fm.blacklistBusy
                onTriggered: hero.fm.blacklistDisc(fmMenu.trackKey)
            }
            EchoMenuSeparator {
                uiScale: fmMenu.uiScale
                visible: fmMenu.fromDisc
            }
            EchoMenuEntry {
                objectName: "personalFmDetails"
                uiScale: fmMenu.uiScale
                visible: fmMenu.fromDisc
                enabled: fmMenu.validTarget && !!fmMenu.actionsForTrack.canOpen
                text: qsTr("歌曲详情")
                onTriggered: hero.fm.openDiscDetails(fmMenu.trackKey, false)
            }
            EchoMenuEntry {
                objectName: "personalFmComments"
                uiScale: fmMenu.uiScale
                visible: fmMenu.fromDisc
                enabled: fmMenu.validTarget && !!fmMenu.actionsForTrack.canOpen
                text: qsTr("评论")
                onTriggered: hero.fm.openDiscDetails(fmMenu.trackKey, true)
            }
        }
    }
    Component.onCompleted: syncDiscs()
    onVisibleSideCountChanged: syncDiscs()
    Connections {
        target: hero.fm
        function onChanged(): void {
            hero.syncDiscs();
        }
    }
    ListModel {
        id: discs
    }
    Row {
        id: discRow
        x: hero.discStart
        y: (hero.height - hero.discWidth) / 2
        z: 1
        spacing: hero.discSpacing
        Repeater {
            id: discRepeater
            model: discs
            delegate: Disc {}
        }
    }
    component Disc: PersonalFmVinyl {
        id: disc
        required property int index
        required property string trackKey
        readonly property var entry: hero.entryFor(trackKey)
        readonly property bool current: index === 0
        property EchoSlideMotion movement: EchoSlideMotion {
            target: disc
            active: hero.resourcesActive
            duration: Theme.fmDiscDuration
            curve: Theme.easeFmDisc
        }
        // Keep incoming tail media behind the discs still moving out of its slot.
        required property string coverUrl
        readonly property bool leaving: index >= hero.activeCount
        property bool arriving: false
        property bool fadeOut: false
        property real exitX: 0
        function travel(offset: real, entering: bool): void {
            arriving = entering;
            movement.fromX = offset;
            movement.play();
        }
        EchoItemTranslation {
            target: disc
            x: disc.leaving ? disc.exitX - disc.x : 0
        }
        enabled: !leaving && !loading
        scale: arriving ? .82 + .18 * movement.progress : 1
        opacity: leaving ? (fadeOut ? 1 - movement.progress : 1) : arriving ? movement.progress : 1
        z: leaving ? 0 : 4 - index
        objectName: leaving ? "personalFmLeavingDisc" : current ? "personalFmCurrentDisc" : "personalFmSideDisc-" + (index - 1)
        artwork: coverUrl
        text: (current && hero.fm.currentPlaying ? qsTr("暂停 %1") : qsTr("播放 %1")).arg(entry.title || "")
        tooltipText: [entry.title || "", entry.artist || ""].filter(part => part.length > 0).join(" - ")
        tooltipEnabled: !leaving && !entry.played
        trackId: trackKey
        spinningTrack: hero.spinKey
        retiring: leaving
        resourceActive: hero.resourcesActive
        loading: hero.initialLoading
        // Main.qml accepts otherwise unhandled right presses. Observe the tap
        // directly and keep ContextMenu for platform and keyboard requests.
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: eventPoint => hero.showMenu(disc, eventPoint.position, disc.trackKey, true)
        }
        ContextMenu.onRequested: position => hero.showMenu(disc, position, trackKey, true)
        onClicked: hero.fm.play(current ? "" : trackKey)
    }
    Rectangle {
        id: poster
        objectName: "personalFmPoster"
        width: hero.boundedPreview ? Math.min(248, Math.max(0, hero.width - 88)) : 248
        height: 248
        z: 2
        radius: Theme.cardRadius
        color: "#0b1620"
        // Colors are uniforms on retained native gradient geometry. A shared
        // theme transition must not generate/decode a new SVG on every frame.
        Shape {
            objectName: "personalFmPosterPaint"
            anchors.fill: parent
            visible: hero.resourcesActive
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: -1
                fillGradient: LinearGradient {
                    x1: poster.width / 2 + poster.height * (.280814 - .5)
                    y1: poster.height * -.102208
                    x2: poster.width / 2 + poster.height * (.719186 - .5)
                    y2: poster.height * 1.102208
                    GradientStop {
                        position: 0
                        color: Theme.mix(poster.color, Theme.accent, .30)
                    }
                    GradientStop {
                        position: .56
                        color: Theme.mix(poster.color, Theme.accent, .40)
                    }
                    GradientStop {
                        position: 1
                        color: poster.color
                    }
                }
                PathRectangle {
                    width: poster.width
                    height: poster.height
                    radius: poster.radius
                }
            }
            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: poster.width / 2 + poster.height * (.16 - .5)
                    centerY: poster.height * .18
                    centerRadius: poster.height * .352165
                    focalX: centerX
                    focalY: centerY
                    GradientStop {
                        position: 0
                        color: Theme.withAlpha(Theme.accent, .28)
                    }
                    GradientStop {
                        position: 1
                        color: Theme.withAlpha(Theme.accent, 0)
                    }
                }
                PathRectangle {
                    width: poster.width
                    height: poster.height
                    radius: poster.radius
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            radius: Theme.cardRadius
            color: "transparent"
            border.color: "#14ffffff"
        }
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 0
            EchoTabBar {
                objectName: "personalFmModeSwitch"
                Layout.fillWidth: true
                labels: [qsTr("红心"), qsTr("小众"), qsTr("速览"), qsTr("电台")]
                currentIndex: hero.fm.mode
                enabled: !hero.fm.busy
                radioGroup: true
                accessibleName: qsTr("私人 FM 模式")
                colors: mediaColors
                color: "#24ffffff"
                selectionColor: "#38ffffff"
                selectionTextColor: "white"
                hoverColor: "#1affffff"
                onPicked: index => hero.fm.setMode(index)
            }
            Item {
                Layout.fillHeight: true
            }
            Text {
                Layout.fillWidth: true
                Layout.topMargin: 12
                text: hero.fm.title
                color: "white"
                font: Theme.spacedFont(28, Theme.extraBoldWeight, -1.12)
                lineHeightMode: Text.FixedHeight
                lineHeight: 28
                elide: Text.ElideRight
            }
            Item {
                Layout.fillHeight: true
            }
            Text {
                Layout.fillWidth: true
                Layout.topMargin: 10
                text: hero.hasTrack ? hero.track.title + " · " + hero.track.artist : hero.fm.subtitle + " · " + hero.fm.poolLabel
                color: "#ccffffff"
                font: Theme.font(14, Theme.semiboldWeight)
                lineHeight: 1.5
                elide: Text.ElideRight
            }
            Item {
                Layout.fillHeight: true
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 18
                spacing: 10
                Row {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    clip: true
                    spacing: 6
                    Repeater {
                        model: [11, 17, 8, 19, 13, 18, 9, 14, 8, 15]
                        delegate: Rectangle {
                            required property int modelData
                            width: 3
                            height: modelData
                            y: 19 - height
                            radius: 1.5
                            color: "#66ffffff"
                        }
                    }
                }
                EchoIconButton {
                    id: dislike
                    objectName: "personalFmDislike"
                    Layout.leftMargin: 6
                    glyph: "heart-off"
                    text: qsTr("不喜欢")
                    implicitWidth: 34
                    implicitHeight: 34
                    padding: 5
                    hoverBackground: false
                    foreground: hovered ? "white" : "#dbffffff"
                    colors: mediaColors
                    enabled: !hero.fm.busy && hero.hasTrack
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: eventPoint => hero.showMenu(dislike, eventPoint.position, String(hero.track.id || ""), false)
                    }
                    ContextMenu.onRequested: position => hero.showMenu(dislike, position, String(hero.track.id || ""), false)
                    onClicked: hero.fm.dislike()
                    EchoToolTip {
                        parent: dislike
                        text: qsTr("不喜欢")
                        requestedVisible: dislike.hovered
                    }
                }
                EchoActionButton {
                    id: fmPlayButton
                    objectName: "personalFmPlay"
                    implicitWidth: 52
                    implicitHeight: 52
                    enabled: !hero.fm.busy
                    hoverEnabled: true
                    Accessible.name: hero.fm.currentPlaying ? qsTr("暂停私人 FM") : qsTr("播放私人 FM")
                    onClicked: hero.fm.play()
                    background: Rectangle {
                        radius: 26
                        color: hero.hoverPlayback && fmPlayButton.hovered ? Theme.mix(Theme.accent, Theme.text, .12) : Theme.accent
                        EchoDashedFrame {
                            anchors.fill: parent
                            solid: true
                            strokeColor: "white"
                            radius: 26
                            thickness: fmPlayButton.visualFocus ? 2 : 0
                            visible: fmPlayButton.visualFocus
                        }
                    }
                    contentItem: Item {
                        EchoIcon {
                            anchors.centerIn: parent
                            width: 18
                            height: 18
                            name: hero.fm.currentPlaying ? "pause" : "play"
                            color: Theme.accentForeground
                            visible: !hero.fm.busy
                        }
                        EchoSpinner {
                            anchors.centerIn: parent
                            width: 18
                            height: 18
                            color: "white"
                            visible: hero.fm.busy
                            resourceActive: hero.resourcesActive && visible
                        }
                    }
                }
            }
        }
    }
}
