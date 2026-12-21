pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

Item {
    id: stage
    objectName: "ktvPlayback"
    required property PlaybackService playback
    required property real renderTime
    required property bool resourceActive
    property real controlsInset: 0
    property real toolsInset: 0
    readonly property LyricSkinStyle settings: playback.lyricAppearance.ktv
    Rectangle {
        anchors.fill: parent
        color: "#101119"
    }
    EchoCover {
        anchors.fill: parent
        source: stage.playback.cover
        fixedDecodeSize: PlaybackCoverLayout.pageCoverPixels
        cornerRadius: 0
        opacity: hasArtwork ? .42 : 0
        visible: !video.ready
        resourceActive: stage.resourceActive && !video.ready && source.toString().length > 0
    }
    // Sample only the picture, excluding the fitted output's empty margins.
    // The backdrop shares the foreground decoder and stays at a bounded resolution.
    Loader {
        anchors.fill: parent
        active: video.fit && video.ready && video.contentRect.width > 0 && video.contentRect.height > 0 && (video.contentRect.x > .5 || video.contentRect.y > .5)
        sourceComponent: Item {
            id: backdrop
            objectName: "ktvVideoBackdrop"
            readonly property real factor: Math.max(1, Math.max(width, height) / 160)
            ShaderEffectSource {
                id: frame
                visible: false
                width: backdrop.width / backdrop.factor
                height: backdrop.height / backdrop.factor
                textureSize: Qt.size(Math.max(1, Math.ceil(width)), Math.max(1, Math.ceil(height)))
                sourceItem: video.item as Item
                sourceRect: {
                    const rect = video.contentRect;
                    const ratio = Math.min(rect.width / Math.max(1, backdrop.width), rect.height / Math.max(1, backdrop.height));
                    const w = backdrop.width * ratio;
                    const h = backdrop.height * ratio;
                    return Qt.rect(rect.x + (rect.width - w) / 2, rect.y + (rect.height - h) / 2, w, h);
                }
            }
            MultiEffect {
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                width: frame.width
                height: frame.height
                scale: backdrop.factor
                source: frame
                autoPaddingEnabled: false
                blurEnabled: true
                blurMax: 24
                blur: 1
                brightness: -.15
            }
        }
    }
    AlbumVideo {
        id: video
        objectName: "ktvVideo"
        anchors.fill: parent
        playback: stage.playback
        requested: stage.resourceActive && stage.visible && stage.playback.lyricAppearance.ktvVideoEnabled
        synchronizedVideo: true
        fit: stage.playback.lyricAppearance.ktvVideoFit
    }
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop {
                position: 0
                color: "#85000000"
            }
            GradientStop {
                position: .28
                color: "#20000000"
            }
            GradientStop {
                position: .53
                color: "#38000000"
            }
            GradientStop {
                position: .81
                color: "#ad000000"
            }
            GradientStop {
                position: 1
                color: "#ed000000"
            }
        }
    }
    Item {
        id: lines
        objectName: "ktvLyricViewport"
        anchors.fill: parent
        clip: true
        readonly property LyricModel lyrics: stage.playback.lyrics
        readonly property LyricAppearance appearance: stage.playback.lyricAppearance
        readonly property color accent: Theme.store.lyricAccent(stage.playback.coverColor)
        readonly property int index: stage.resourceActive && lyrics.count > 0 ? lyrics.visibleIndexAt(stage.renderTime) : -1
        // Refresh both rows even when replacing lyrics leaves the index unchanged.
        property var current: ({})
        property var upcoming: ({})
        property int nextIndex: -1
        function refresh(): void {
            current = lyrics.lineAt(index);
            nextIndex = lyrics.nextVisible(index);
            upcoming = lyrics.lineAt(nextIndex);
        }
        onIndexChanged: refresh()
        Component.onCompleted: refresh()
        Connections {
            target: lines.lyrics
            function onChanged(): void {
                lines.refresh();
            }
        }
        readonly property real finish: (current.startMs || 0) + (current.durationMs || 0)
        readonly property bool waiting: nextIndex >= 0 && upcoming.startMs - finish >= 7000 && stage.renderTime >= finish
        readonly property bool alignRight: (waiting ? nextIndex : index) >= 0 && ((waiting ? nextIndex : index) % 2 === 1)
        readonly property real size: Math.max(20, Math.min(84, stage.width * .04, height * .068)) * stage.settings.fontScale
        LyricResize {
            id: resize
            active: stage.resourceActive
            targetSize: lines.size
            style: stage.settings
        }
        readonly property real inset: Math.max(24, Math.min(width * .06, 140), stage.toolsInset)
        readonly property color played: LyricColors.ktvPlayed(appearance, accent)
        readonly property color unplayed: LyricColors.ktvUnplayed(appearance, accent)
        readonly property string subtext: [stage.playback.lyricText.wantRomanization ? current.romanization : "", stage.playback.lyricText.wantTranslation ? current.translation : ""].filter(Boolean).join("\n")
        Column {
            id: currentStack
            objectName: "ktvCurrentStack"
            width: Math.max(1, Math.min(1400, lines.width * .74, lines.width - 2 * lines.inset))
            x: lines.alignRight ? parent.width - width - lines.inset : lines.inset
            anchors.bottom: parent.bottom
            // Scale only the gap above the preview. Its baseline and the controls stay fixed.
            readonly property real defaultInset: Math.max(nextLine.height + 12, Math.min(320, stage.height * .145))
            readonly property real previewInset: nextLine.height + nextLine.anchors.bottomMargin - stage.controlsInset
            readonly property real gap: Math.max(4, defaultInset - previewInset) * stage.settings.lineSpacingScale
            anchors.bottomMargin: stage.controlsInset + (nextLine.visible && !lines.waiting ? previewInset + Math.min(gap, Math.max(4, lines.height - stage.controlsInset - previewInset - implicitHeight)) : defaultInset)
            spacing: Math.round(lines.size * .13) * stage.settings.secondarySpacingScale
            KtvLine {
                objectName: "ktvCurrentLine"
                width: parent.width
                visible: !lines.waiting && label.length > 0
                lineData: lines.current
                rightSide: lines.alignRight
                singing: lines.lyrics.scrollable
                clockMs: stage.renderTime - lines.lyrics.offsetMs
                offset: lines.lyrics.offsetMs
                size: resize.layoutSize
                resizeScale: resize.factor
                weight: stage.settings.fontWeight
                fadeWidth: stage.settings.wordFadeWidth
                played: lines.played
                unplayed: lines.unplayed
            }
            Item {
                visible: !lines.waiting && lines.subtext.length > 0
                width: parent.width
                implicitHeight: translation.implicitHeight * translation.scale
                Text {
                    id: translation
                    scale: Math.max(12, lines.size * .43) / Math.max(12, resize.layoutSize * .43)
                    transformOrigin: Item.TopLeft
                    width: parent.width / scale
                    font: Theme.store.styledFont(Theme.store.lyricBaseFont, Math.max(12, resize.layoutSize * .43), Theme.mediumWeight, 0, false, false)
                    text: lines.subtext
                    textFormat: Text.PlainText
                    color: LyricColors.pageSecondary(lines.appearance, stage.settings, lines.accent, "#f0ffffff")
                    horizontalAlignment: lines.alignRight ? Text.AlignRight : Text.AlignLeft
                    style: Text.Outline
                    styleColor: "#88000000"
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }
            Row {
                visible: lines.waiting || (!lines.lyrics.count && stage.playback.lyricState === "loading")
                x: lines.alignRight ? parent.width - width : 0
                spacing: lines.size * .26
                Repeater {
                    model: 3
                    delegate: Rectangle {
                        required property int index
                        width: lines.size * .34
                        height: width
                        radius: width / 2
                        color: lines.waiting && stage.renderTime >= lines.finish + (lines.upcoming.startMs - lines.finish) * index / 3 ? lines.played : lines.unplayed
                        border.color: "white"
                    }
                }
            }
        }
        KtvLine {
            id: nextLine
            objectName: "ktvNextLine"
            visible: lines.nextIndex >= 0
            width: Math.max(1, Math.min(1200, lines.width * .68, lines.width - 2 * lines.inset))
            x: rightSide ? parent.width - width - lines.inset : lines.inset
            anchors.bottom: parent.bottom
            anchors.bottomMargin: stage.controlsInset + Math.min(22, stage.height * .022)
            lineData: lines.upcoming
            rightSide: lines.nextIndex % 2 === 1
            singing: false
            clockMs: -1
            size: resize.layoutSize * .8
            resizeScale: resize.factor
            weight: stage.settings.fontWeight
            fadeWidth: stage.settings.wordFadeWidth
            played: lines.played
            unplayed: lines.unplayed
        }
    }
}
