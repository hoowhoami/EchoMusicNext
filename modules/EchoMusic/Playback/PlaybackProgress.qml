pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

RowLayout {
    id: root
    Layout.fillHeight: false
    property PlaybackService playback: null
    onPlaybackChanged: if (slider)
        slider.submitted = false
    property bool compact: true
    property ThemeColors colors: Theme.colors
    property bool edgeToEdge: false
    property bool previewAbLoop: false
    readonly property real displayedMs: slider.pressed ? seekTip.previewMs : slider.previewing ? slider.value : playback ? playback.positionMs : 0
    property bool liveAlignLeft: false
    property bool screenBoundedPreview: false
    property Item seekTipAnchor: null
    readonly property bool live: playback !== null && playback.live
    implicitHeight: compact ? 16 : 24
    spacing: 12
    function time(value) {
        const s = Math.max(0, Math.floor(value / 1000));
        return Theme.duration(s, true);
    }
    Label {
        objectName: "playbackPositionText"
        visible: !root.edgeToEdge && !root.live
        text: root.time(root.displayedMs)
        color: root.colors.secondaryText
        font: Theme.font(root.compact ? 10 : 12, Theme.mediumWeight)
        Layout.preferredWidth: root.compact ? 36 : 46
        horizontalAlignment: Text.AlignRight
    }
    Item {
        objectName: "playbackLiveGroup"
        visible: root.live
        Layout.fillWidth: true
        implicitHeight: liveIndicator.implicitHeight
        Loader {
            id: liveIndicator
            anchors.verticalCenter: parent.verticalCenter
            x: root.liveAlignLeft ? 0 : (parent.width - width) / 2
            active: root.live
            sourceComponent: PlaybackLiveStatus {
                playback: root.playback
                elapsedText: root.time(root.playback ? root.playback.positionMs : 0)
                compact: root.compact
                colors: root.colors
            }
        }
    }
    EchoSlider {
        id: slider
        visible: !root.live
        colors: root.colors
        objectName: "playbackSeekSlider"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        padding: 0
        progress: true
        markers: root.playback ? root.playback.climax : null
        markerOpacity: root.edgeToEdge ? 0.78 : Theme.dark ? 0.65 : 0.8
        busy: root.playback !== null && root.playback.progressBusyReason !== PlaybackService.ProgressReady
        opacity: enabled ? 1 : 0.5
        from: 0
        to: Math.max(1, root.playback ? root.playback.durationMs : 0)
        horizontalPosition: {
            if (!pressed || keyboardSeek || !root.playback?.lyricText.snapToLyric)
                return visualPosition;
            const target = seekTip.previewMs / to;
            return mirrored ? 1 - target : target;
        }
        enabled: root.playback && root.playback.hasTrack && root.playback.seekable && !root.playback.loading
        property bool held: false
        property bool submitted: false
        property bool previewHeld: false
        property real releasedPreviewMs: 0
        property real releasedPreviewAnchor: 0.5
        readonly property real handlePosition: handle ? (handle.x + handle.width / 2) / Math.max(1, width) : 0.5
        property string heldTrackSequence: ""
        readonly property bool previewing: pressed || held || submitted && root.playback !== null && root.playback.clock.displayState === "seeking"
        property bool keyboardSeek: false
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Left || event.key === Qt.Key_Right || event.key === Qt.Key_Up || event.key === Qt.Key_Down)
                keyboardSeek = true;
            event.accepted = false;
        }
        Keys.onReleased: event => {
            // The horizontal slider may ignore a vertical arrow entirely.
            if (!pressed)
                keyboardSeek = false;
            event.accepted = false;
        }
        function snapRow(ms: real): int {
            return !keyboardSeek && root.playback?.lyricText.snapToLyric ? root.playback.lyrics.snapIndexAt(Math.round(ms), root.playback.durationMs) : -1;
        }
        function commitSeek(snap: bool): void {
            const row = snap ? snapRow(value) : -1;
            submitted = true;
            if (row >= 0)
                value = root.playback.lyrics.singingStartAt(row);
            root.playback.seek(Math.round(value));
        }
        function releasePreview(): void {
            if (!pressed && (!hovered || seekHover && seekHover.hovered))
                previewHeld = false;
        }
        onHoveredChanged: releasePreview()
        Connections {
            target: root.playback
            function onClockChanged(): void {
                if (!root.playback || root.playback.clock.displayState !== "seeking")
                    slider.submitted = false;
            }
        }
        Binding on value {
            when: !slider.previewing
            value: root.playback ? root.playback.positionMs : 0
            restoreMode: Binding.RestoreNone
        }
        implicitHeight: root.compact ? 16 : 24
        onPressedChanged: {
            if (pressed) {
                previewHeld = true;
                heldTrackSequence = root.playback ? root.playback.clock.trackSeq : "";
                held = true;
            } else if (held) {
                // Keep the last drag candidate until hover coordinates resume;
                // the real playback clock may advance immediately after seek.
                releasedPreviewMs = value;
                releasedPreviewAnchor = handlePosition;
                // Keep the drag value until seek() has synchronously published
                // its pending state. Native confirmation resumes the binding.
                if (enabled && visible && root.playback && heldTrackSequence === root.playback.clock.trackSeq)
                    commitSeek(true);
                keyboardSeek = false;
                held = false;
            }
            // The native Control hover is current before HoverHandler resumes.
            // Retain this candidate until hover catches up or the pointer leaves.
            if (!pressed)
                Qt.callLater(slider.releasePreview);
        }
        onMoved: if (!pressed && root.playback)
            commitSeek(false)
        Accessible.name: !root.playback || root.playback.progressBusyReason === PlaybackService.ProgressReady ? qsTr("播放进度") : root.playback.progressBusyReason === PlaybackService.ProgressSeeking ? qsTr("播放进度，定位中") : qsTr("播放进度，缓冲中")
        // The top four pixels of the existing seek area stay clear of the
        // climax ticks and played fill. All pointer input stays with the slider.
        Loader {
            id: loopOverlay
            readonly property PlaybackAbLoop loop: root.playback?.abLoop ?? null
            active: slider.visible && width >= 6 && loop !== null && loop.available && (loop.enabled || root.previewAbLoop && (loop.startMs >= 0 || loop.endMs >= 0))
            x: slider.leftPadding
            width: slider.availableWidth
            height: 4
            anchors.bottom: parent.verticalCenter
            anchors.bottomMargin: 4
            sourceComponent: Item {
                id: range
                objectName: "progressAbLoop"
                readonly property real start: loopOverlay.loop?.startMs ?? -1
                readonly property real end: loopOverlay.loop?.endMs ?? -1
                readonly property real leftPoint: Math.round(width * start / slider.to)
                readonly property real rightPoint: Math.round(width * end / slider.to)
                readonly property bool valid: start >= 0 && end > start
                readonly property bool condensed: valid && rightPoint - leftPoint < 6
                opacity: loopOverlay.loop?.enabled ? 1 : 0.55
                Rectangle {
                    objectName: "progressAbSpan"
                    visible: range.valid
                    x: range.condensed ? Math.max(0, Math.min(range.width - width, (range.leftPoint + range.rightPoint - width) / 2)) : range.leftPoint
                    width: range.condensed ? 6 : Math.max(0, range.rightPoint - range.leftPoint)
                    height: range.condensed ? 3 : 2
                    radius: 1
                    color: slider.colors.accent
                }
                Rectangle {
                    objectName: "progressAbStart"
                    visible: range.start >= 0 && !range.condensed
                    x: Math.max(0, Math.min(range.width - width, range.leftPoint - width / 2))
                    width: 2
                    height: parent.height
                    radius: 1
                    color: slider.colors.accent
                }
                Rectangle {
                    objectName: "progressAbEnd"
                    visible: range.end >= 0 && !range.condensed
                    x: Math.max(0, Math.min(range.width - width, range.rightPoint - width / 2))
                    width: 2
                    height: parent.height
                    radius: 1
                    color: slider.colors.accent
                }
            }
        }
        HoverHandler {
            id: seekHover
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onHoveredChanged: slider.releasePreview()
        }
        EchoToolTip {
            id: seekTip
            objectName: "playbackSeekPreview"
            parent: root.seekTipAnchor ?? slider
            delay: 0
            screenBounded: root.screenBoundedPreview
            dismissOnPress: false
            horizontalAlignment: Text.AlignHCenter
            requestedVisible: (slider.hovered || slider.pressed || slider.previewHeld) && slider.enabled && slider.visible && root.playback !== null && root.playback.durationMs > 0
            readonly property real pointerPosition: Math.max(0, Math.min(1, (seekHover.point.position.x - slider.leftPadding) / Math.max(1, slider.availableWidth)))
            // The Slider owns the pointer grab and clamps its drag target even
            // outside the track. Hover coordinates are only valid before/after
            // that gesture; never move the playback clock just to preview it.
            readonly property real hoverFraction: {
                // Match the native Slider's handle travel when previewing a snap.
                if (!root.playback?.lyricText.snapToLyric)
                    return pointerPosition;
                const handleWidth = slider.handle?.width ?? 0;
                return Math.max(0, Math.min(1, (seekHover.point.position.x - slider.leftPadding - handleWidth / 2) / Math.max(1, slider.availableWidth - handleWidth)));
            }
            readonly property real rawMs: slider.pressed ? slider.value : slider.previewHeld ? slider.releasedPreviewMs : slider.from + (slider.to - slider.from) * (slider.mirrored ? 1 - hoverFraction : hoverFraction)
            property real previewMs: 0
            property string lyricPreview: ""
            function updateLyrics(): void {
                const player = root.playback;
                const row = requestedVisible && player ? slider.snapRow(rawMs) : -1;
                previewMs = row >= 0 ? player.lyrics.singingStartAt(row) : rawMs;
                lyricPreview = requestedVisible && player ? player.lyrics.previewTextAt(Math.round(previewMs), player.lyricText.wantTranslation, player.lyricText.wantRomanization, row) : "";
            }
            onRawMsChanged: updateLyrics()
            onRequestedVisibleChanged: updateLyrics()
            text: qsTr("%1 / %2").arg(root.time(previewMs)).arg(root.time(root.playback ? root.playback.durationMs : 0)) + (lyricPreview.length ? "\n" + lyricPreview : "")
            // A surrounding popup can supply the vertical bounds. Still follow
            // the exact pointer or handle location along the narrower track.
            readonly property real trackPosition: slider.pressed ? slider.handlePosition : slider.previewHeld ? slider.releasedPreviewAnchor : pointerPosition
            anchorPosition: parent === slider || !parent ? trackPosition : slider.mapToItem(parent, trackPosition * slider.width, 0).x / Math.max(1, parent.width)
        }
        Connections {
            target: seekTip.requestedVisible && root.playback ? root.playback.lyrics : null
            function onChanged(): void {
                seekTip.updateLyrics();
            }
        }
        Connections {
            target: seekTip.requestedVisible && root.playback ? root.playback.lyricText : null
            function onChanged(): void {
                seekTip.updateLyrics();
            }
        }
    }
    Label {
        visible: !root.edgeToEdge && !root.live
        text: root.time(root.playback ? root.playback.durationMs : 0)
        color: root.colors.secondaryText
        font: Theme.font(root.compact ? 10 : 12, Theme.mediumWeight)
        Layout.preferredWidth: root.compact ? 36 : 46
    }
}
