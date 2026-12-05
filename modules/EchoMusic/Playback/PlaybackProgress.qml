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
    property bool liveAlignLeft: false
    property bool screenBoundedPreview: false
    readonly property bool live: playback !== null && playback.live
    implicitHeight: compact ? 16 : 24
    spacing: 12
    function time(value) {
        const s = Math.max(0, Math.floor(value / 1000));
        return String(Math.floor(s / 60)).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0");
    }
    Label {
        objectName: "playbackPositionText"
        visible: !root.edgeToEdge && !root.live
        text: root.time(slider.previewing ? slider.value : root.playback ? root.playback.positionMs : 0)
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
        enabled: root.playback && root.playback.hasTrack && root.playback.seekable && !root.playback.loading
        property bool held: false
        property bool submitted: false
        property bool previewHeld: false
        property real releasedPreviewMs: 0
        property real releasedPreviewAnchor: 0.5
        readonly property real handlePosition: handle ? (handle.x + handle.width / 2) / Math.max(1, width) : 0.5
        property string heldTrackSequence: ""
        readonly property bool previewing: pressed || held || submitted && root.playback !== null && root.playback.clock.displayState === "seeking"
        function commitSeek(): void {
            submitted = true;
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
                    commitSeek();
                held = false;
            }
            // The native Control hover is current before HoverHandler resumes.
            // Retain this candidate until hover catches up or the pointer leaves.
            if (!pressed)
                Qt.callLater(slider.releasePreview);
        }
        onMoved: if (!pressed && root.playback)
            commitSeek()
        Accessible.name: !root.playback || root.playback.progressBusyReason === PlaybackService.ProgressReady ? qsTr("播放进度") : root.playback.progressBusyReason === PlaybackService.ProgressSeeking ? qsTr("播放进度，定位中") : qsTr("播放进度，缓冲中")
        HoverHandler {
            id: seekHover
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onHoveredChanged: slider.releasePreview()
        }
        EchoToolTip {
            id: seekTip
            objectName: "playbackSeekPreview"
            parent: slider
            delay: 0
            screenBounded: root.screenBoundedPreview
            dismissOnPress: false
            preferredWidth: 280
            lockPlacement: true
            // Reserve direction for two lines per enabled lyric role before
            // the disposable content is measured. The body itself stays compact.
            placementHeightHint: 12 + 18 * (1 + (root.playback && root.playback.lyrics.scrollable && root.playback.lyrics.count > 0 ? 2 : 0) + (root.playback && root.playback.lyricText.wantRomanization && root.playback.lyrics.hasRomanization ? 2 : 0) + (root.playback && root.playback.lyricText.wantTranslation && root.playback.lyrics.hasTranslation ? 2 : 0)) + 6
            requestedVisible: (slider.hovered || slider.pressed || slider.previewHeld) && slider.enabled && slider.visible && root.playback !== null && root.playback.durationMs > 0
            readonly property real pointerPosition: Math.max(0, Math.min(1, (seekHover.point.position.x - slider.leftPadding) / Math.max(1, slider.availableWidth)))
            // The Slider owns the pointer grab and clamps its drag target even
            // outside the track. Hover coordinates are only valid before/after
            // that gesture; never move the playback clock just to preview it.
            readonly property real previewMs: slider.pressed ? slider.value : slider.previewHeld ? slider.releasedPreviewMs : slider.from + (slider.to - slider.from) * (slider.mirrored ? 1 - pointerPosition : pointerPosition)
            property var previewLine: ({})
            readonly property string timeText: qsTr("%1 / %2").arg(root.time(previewMs)).arg(root.time(root.playback ? root.playback.durationMs : 0))
            readonly property string lyricPreview: [previewLine.text || "", previewLine.romanization ? qsTr("音译：%1").arg(previewLine.romanization) : "", previewLine.translation ? qsTr("翻译：%1").arg(previewLine.translation) : ""].filter(value => value.length > 0).join("\n")
            function updateLyrics(): void {
                const line = requestedVisible && root.playback ? root.playback.lyrics.previewAt(Math.round(previewMs), root.playback.lyricText.wantTranslation, root.playback.lyricText.wantRomanization) : ({});
                if (line.text !== previewLine.text || line.romanization !== previewLine.romanization || line.translation !== previewLine.translation)
                    previewLine = line;
            }
            onPreviewMsChanged: updateLyrics()
            onRequestedVisibleChanged: updateLyrics()
            text: timeText + (lyricPreview.length ? "\n" + lyricPreview : "")
            contentComponent: Component {
                PlaybackProgressPreview {
                    timeText: seekTip.timeText
                    line: seekTip.previewLine
                    placedAbove: seekTip.placedAbove
                    maximumHeight: seekTip.contentHeightLimit
                }
            }
            anchorPosition: slider.pressed ? slider.handlePosition : slider.previewHeld ? slider.releasedPreviewAnchor : pointerPosition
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
