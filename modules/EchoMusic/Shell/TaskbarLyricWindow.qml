pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Shell

// 任务栏歌词条：结构、配色与交互对应参考实现
// D:\Code\EchoMusic\src\renderer\taskbarPlayer\TaskbarPlayerView.vue
// （封面 + 两行歌词 / 悬停展开控制与进度 / 内容宽度自适应 / 点击封面打开主窗口）。
Window {
    id: window
    objectName: "taskbarLyricWindow"
    required property TaskbarLyricController controller
    required property PlaybackService playback

    // ---- 主题（参考实现的 neutralThemePalette + 应用强调色） ----
    readonly property bool dark: controller.dark
    readonly property bool anchorRight: controller.anchorRight
    readonly property color fg: dark ? "#ffffff" : "#000000"
    readonly property color muted: dark ? "#bcbcbc" : "#666666"
    readonly property color accentText: Theme.store.lyricAccent(Theme.accent)
    // 歌词墨色：已播/未播可分别指定，或跟随封面取色（「任务栏歌词 › 文字颜色」）。
    // 未设置时沿用任务栏条自身的推导值：已播 = 主题强调色，未播 = 前景色。
    readonly property color coverAccent: Theme.store.lyricAccent(playback.coverColor)
    readonly property color lyricPlayed: LyricColors.playedText(controller.settings, coverAccent, accentText)
    readonly property color lyricUnplayed: LyricColors.unplayedText(controller.settings, coverAccent, fg)
    readonly property int maxWidth: controller.maxWidth
    readonly property int infoOffset: controller.infoOffset
    readonly property int fontSize: controller.fontSize
    // 字号上限由几何层按行数计算：歌词区放不下副行时整条单行，上限用整块
    // 高度而不是仍按两行分摊——否则用户字号会被钳在 11px 地板，字号设置
    // 在小任务栏上失效。两行装得下时保持两行；装不下就改为只显示单行，
    // 而不是把用户字号压回两行的上限。
    readonly property bool lyricTwoLineRoom: controller.lyricTwoLineRoom
    readonly property bool singleLine: controller.settings.singleLineEffective && showLyrics
    readonly property bool lyricSecondaryFits: !singleLine && lyricTwoLineRoom && fontSize <= controller.lyricTwoLineFontSizeCap
    readonly property real lyricFontSize: lyricSecondaryFits ? fontSize : Math.min(fontSize, controller.lyricSingleLineFontSizeCap)
    readonly property bool showTranslation: controller.showTranslation
    readonly property bool wordByWord: controller.wordByWord
    // A narrow strip keeps the cover and the control buttons; the song info
    // and the progress bar are dropped together. The target width decides, not
    // the width the native side applied a frame later - otherwise the right
    // side shows up before it disappears.
    readonly property bool roomForDetails: (expanded ? maxWidth : contentWidth) >= 240
    // The hover state is tracked natively by the controller: the control
    // buttons grab the mouse, which makes a QML hover oscillate. Like the
    // reference, the strip only opens while something is playing; its keyboard
    // focus term has no equivalent here because the window is created with
    // Qt.WindowDoesNotAcceptFocus and can never hold focus.
    readonly property bool expanded: playback.hasTrack && (controller.hovered || seekArea.dragging)

    // ---- 歌词数据（同进程直读，无需 IPC 快照） ----
    readonly property int lineIndex: playback.lyrics.count > 0 ? playback.lyrics.visibleIndexAt(playback.positionMs) : -1
    // Lyrics can arrive or be replaced at the same position while paused.
    readonly property var lineMap: lineIndex >= 0 && lineIndex < playback.lyrics.count ? playback.lyrics.lineAt(lineIndex) : null
    readonly property int nextIndex: !singleLine && playback.lyrics.count > 0 ? playback.lyrics.nextVisible(lineIndex) : -1
    readonly property var nextMap: nextIndex >= 0 ? playback.lyrics.lineAt(nextIndex) : null
    // LyricModel::lineAt returns an empty map for an out-of-range index, and an
    // empty map is a truthy object in QML. A map check therefore never reports
    // "no line"; the index and the text decide whether a line really exists.
    readonly property bool hasLine: lineIndex >= 0 && !!(lineMap && lineMap.lineText)
    readonly property bool hasNextLine: !!(nextMap && nextMap.lineText)
    readonly property var units: wordByWord && lineIndex >= 0 && lineIndex < playback.lyrics.count ? playback.lyrics.verticalAt(lineIndex) : []
    readonly property real lyricOffset: playback.lyrics.offsetMs
    readonly property real lineStartMs: hasLine ? (lineMap.startMs || 0) + lyricOffset : 0
    readonly property real lineEndTimeMs: {
        if (!hasLine)
            return 0;
        // The preview skips filtered credits. Scrolling still ends at the
        // adjacent raw timestamp, including the model's lyric offset.
        if (lineIndex + 1 < playback.lyrics.count)
            return playback.lyrics.startAt(lineIndex + 1);
        // Last line: the reference closes the window at the track's end, also
        // shifted by the user's lyric offset (TaskbarPlayerView.vue:77).
        const total = playback.durationMs > 0 ? playback.durationMs : 0;
        return total > 0 ? total + lyricOffset : lineStartMs;
    }
    // The playback position signal is too coarse for a smooth word-by-word
    // highlight; sample the clock locally and interpolate (the reference does
    // the same with requestAnimationFrame). The 16 ms cadence only buys
    // smoothness while something is playing: paused or idle the clock is a
    // constant and the timer only has to notice seeks, so it slows to 150 ms
    // and keeps 60 idle wake-ups per second off the UI thread.
    property real renderTime: 0
    property real lastPosition: 0
    property real lastStamp: 0
    Timer {
        interval: window.playback.playing ? 16 : 150
        running: window.visible && window.visibility !== Window.Minimized
        repeat: true
        onTriggered: {
            const now = Date.now();
            const position = window.playback.positionMs;
            if (position !== window.lastPosition) {
                window.lastPosition = position;
                window.lastStamp = now;
            }
            window.renderTime = window.playback.playing ? window.lastPosition + (now - window.lastStamp) : window.lastPosition;
        }
    }
    // The service reports a tr() placeholder for both title/artist when no
    // track is loaded. The strip only wants real content: fall back to the
    // brand name instead of surfaces echoing "未在播放" while a restore is
    // still in flight (the track shows up the moment the queue restored).
    readonly property string songTitle: (playback.hasTrack ? playback.title : "") || "EchoMusicNext"
    // 歌手行仅在实际存在曲目时跟随服务取值；无曲目（首次安装/数据清除）
    // 恒为「未在播放」，与占位封面（软件图标）、品牌名标题配套。
    readonly property string artist: playback.hasTrack ? (playback.artist || "") : qsTr("未在播放")
    readonly property string primaryText: hasLine ? lineMap.lineText : songTitle
    readonly property bool secondaryIsLyric: !singleLine && showLyrics && hasLine && ((showTranslation && !!lineMap.translation) || (playback.lyricText.wantRomanization && !!lineMap.romanization) || hasNextLine)
    readonly property color secondaryInk: LyricColors.secondary(controller.settings, Theme.store.lyricAccent(playback.coverColor), muted)
    readonly property string secondaryText: {
        if (singleLine)
            return "";
        if (!hasLine)
            return artist;
        if (showTranslation && lineMap.translation)
            return lineMap.translation;
        if (playback.lyricText.wantRomanization && lineMap.romanization)
            return lineMap.romanization;
        return hasNextLine ? nextMap.lineText : artist;
    }

    Connections {
        target: window.playback
        function onTimelineReset(): void {
            copy.resetTimeline();
        }
    }

    // ---- 内容宽度（对应 lyricWidth.ts：自然宽度受 maxWidth 约束） ----
    readonly property int displayMode: playback.playing ? controller.settings.playingDisplay : controller.settings.pausedDisplay
    readonly property bool showCover: expanded || !playback.hasTrack || displayMode !== TaskbarLyricPreferences.TextOnly
    readonly property bool showCopy: playback.hasTrack && displayMode !== TaskbarLyricPreferences.CoverOnly
    readonly property bool showLyrics: playback.playing || displayMode === TaskbarLyricPreferences.CoverAndLyrics
    readonly property bool centered: controller.settings.position === TaskbarLyricPreferences.Center
    readonly property real naturalWidth: showCopy ? copy.naturalWidth : 0
    readonly property real chromeWidth: (showCover ? coverWidth + 4 : 0) + (showCopy ? 16 : 4)
    readonly property real controlSize: Math.max(22, Math.min(window.stripHeight - 16, (Math.max(112, controller.currentWidth) - 112) / 5))
    readonly property real contentWidth: Math.min(maxWidth, Math.max(showCopy ? 100 : 0, naturalWidth + chromeWidth))
    readonly property real coverWidth: Math.max(24, window.stripHeight - 16)
    readonly property bool secondaryIsPreview: !singleLine && showLyrics && hasLine && hasNextLine && !(showTranslation && lineMap.translation) && !(playback.lyricText.wantRomanization && lineMap.romanization)
    // lyricWidth.resolveContentWidth：换行滚动期间窗口宽度只增不减——变宽立即
    // 放行（新行升入途中不被裁），收窄等旧行滑出结束；否则当前行长于下一行
    // 时，换行处会先被截掉一截旧行的尾巴。
    property real appliedWidth: 0
    function syncWidth(): void {
        const target = expanded ? maxWidth : contentWidth;
        const resolved = copy.rolling ? Math.max(window.appliedWidth, target) : target;
        window.appliedWidth = resolved;
        controller.setContentWidth(Math.round(resolved));
    }
    onContentWidthChanged: syncWidth()
    onExpandedChanged: syncWidth()
    onMaxWidthChanged: syncWidth()

    // The native side owns the window geometry: binding width/height from QML
    // recreates the platform window and unmounts the strip. The layout reads
    // the real strip size from the controller instead of the stale window one.
    readonly property real stripHeight: controller.stripHeight
    color: "transparent"
    title: qsTr("EchoMusicNext 任务栏歌词")
    // No visible binding on purpose: a constant binding fights the C++ side
    // (which shows the window after mounting) and makes the toolkit recreate
    // the platform window, which silently unmounts the strip.
    // The strip starts fully transparent: the controller reveals it only after
    // the mount, so it never shows up inside the app window first.
    opacity: 0
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus
    Component.onCompleted: {
        controller.attach(this);
        syncWidth();
    }
    Component.onDestruction: controller.detach()

    // A right click on the strip opens the shell's context menu. It is NOT
    // handled here: the taskbar area gives the right button to the shell's
    // XAML island, so the platform interposes on the strip's window procedure
    // and reports the click back through the controller.

    Rectangle {
        id: content
        // The window keeps the full region size; the content only takes the
        // width it needs, and the native window region clips the rest. The
        // collapsed width reads the resolved (roll-protected) value: the raw
        // contentWidth would shrink the moment the next line measures short,
        // clipping the still-visible long line half way through the roll
        // (lyricWidth.ts feeds the *resolved* width into the DOM box too).
        width: window.expanded ? window.controller.currentWidth : window.appliedWidth
        // The reference keeps the strip 8px shorter than the taskbar row; the
        // window's own height is stale for an externally sized window.
        height: Math.max(0, window.stripHeight - 8)
        y: 4
        x: window.centered ? (window.controller.currentWidth - width) / 2 : window.anchorRight ? parent.width - width : 0
        radius: Theme.controlRadius
        color: window.expanded ? Qt.rgba(window.fg.r, window.fg.g, window.fg.b, 0.05) : "transparent"
        Behavior on color {
            ColorAnimation {
                duration: Theme.store.motionEnabled ? 180 : 0
            }
        }

        RowLayout {
            id: strip
            anchors.fill: parent
            anchors.leftMargin: 4
            anchors.rightMargin: 4
            spacing: 4
            layoutDirection: window.anchorRight ? Qt.RightToLeft : Qt.LeftToRight

            // 封面（点击唤起主窗口）
            EchoCover {
                id: cover
                objectName: "taskbarCover"
                visible: window.showCover
                // The cover keeps its size when expanded: growing it would
                // shift the control buttons on every hover.
                Layout.preferredWidth: window.coverWidth
                Layout.preferredHeight: window.coverWidth
                cornerRadius: 8
                // 首次安装/数据清除（队列里没有任何曲目）时与有曲目但封面未就绪
                // 一样，回退到兜底封面（EchoCover 的 music 字形占位）。
                source: window.playback.cover
                placeholderGlyph: "music"
                placeholderColor: Qt.rgba(window.fg.r, window.fg.g, window.fg.b, 0.08)
                placeholderOpacity: 1
                Behavior on Layout.preferredWidth {
                    NumberAnimation {
                        duration: Theme.store.motionEnabled ? 180 : 0
                        easing.type: Easing.OutCubic
                    }
                }
                MouseArea {
                    id: coverMouse
                    anchors.fill: parent
                    // The cover is the only entry point into the app.
                    cursorShape: Qt.PointingHandCursor
                    // The manual drag mode reports the press / movement /
                    // release to the controller, which moves the platform
                    // window: the strip is a child of the taskbar, so QML
                    // cannot move it. A press that does not move is a click
                    // and opens the main window.
                    onPressed: function (mouse) {
                        coverMouse.pressX = mouse.x;
                        coverMouse.dragging = false;
                        if (window.controller.dragEnabled)
                            window.controller.dragBegin();
                    }
                    onPositionChanged: function (mouse) {
                        if (!pressed || !window.controller.dragEnabled)
                            return;
                        coverMouse.dragging = true;
                        window.controller.dragUpdate();
                    }
                    onReleased: function (mouse) {
                        if (!window.controller.dragEnabled) {
                            window.controller.openMainRequested();
                            return;
                        }
                        window.controller.dragEnd();
                        if (!coverMouse.dragging)
                            window.controller.openMainRequested();
                    }
                    property real pressX: 0
                    property bool dragging: false
                }
            }

            // 控制条与详情横向排列（参考实现：controls 在左，details 填充）
            RowLayout {
                id: body
                visible: window.expanded || window.showCopy
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                // The reference reverses the row for the right anchor
                // (.taskbar.right .body { flex-direction: row-reverse }):
                // song text at the far side, controls next to the cover.
                layoutDirection: window.anchorRight ? Qt.RightToLeft : Qt.LeftToRight

                TaskbarLyricControls {
                    id: controls
                    active: window.expanded
                    playback: window.playback
                    fg: window.fg
                    accent: window.accentText
                    controlSize: window.controlSize
                }

                Item {
                    id: details
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.leftMargin: 4
                    Layout.rightMargin: 4

                    TaskbarLyricViewport {
                        id: copy
                        objectName: "taskbarLyricViewport"
                        anchors.fill: parent
                        opacity: window.expanded ? 0 : 1
                        visible: opacity > 0.01
                        animate: window.playback.playing && !window.expanded && window.visible && window.visibility !== Window.Minimized
                        timeMs: window.playback.playing ? window.renderTime : window.playback.positionMs
                        fontSize: window.lyricFontSize
                        // 字号大到两行装不下时由主行独占整块，副行让位。
                        secondaryAllowed: window.lyricSecondaryFits
                        onSecondaryAllowedChanged: resetTimeline()
                        anchorRight: window.anchorRight
                        foreground: window.showLyrics ? window.lyricUnplayed : window.fg
                        secondaryColor: window.secondaryIsLyric ? window.secondaryInk : window.muted
                        accent: window.lyricPlayed
                        source: ({
                                trackId: window.playback.trackId,
                                index: window.lineIndex,
                                nextIndex: window.nextIndex,
                                nextStartMs: window.hasNextLine ? window.nextMap.startMs + window.lyricOffset : 0,
                                hasLine: window.showLyrics ? window.hasLine : window.playback.hasTrack,
                                primary: window.showLyrics ? window.primaryText : window.songTitle,
                                secondary: window.showLyrics ? window.secondaryText : window.artist,
                                preview: window.showLyrics ? window.secondaryIsPreview : false,
                                wordByWord: window.showLyrics && window.wordByWord,
                                units: window.showLyrics ? window.units : [],
                                startMs: window.showLyrics ? window.lineStartMs : 0,
                                endTimeMs: window.showLyrics ? window.lineEndTimeMs : 0,
                                offsetMs: window.lyricOffset
                            })
                        onRollingChanged: window.syncWidth()
                        Behavior on opacity {
                            NumberAnimation {
                                duration: Theme.store.motionEnabled ? 180 : 0
                            }
                        }
                    }

                    // 歌曲信息（展开时，与歌词同区域叠放）
                    Column {
                        id: songInfo
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        // Lifts the song info above the seek area; 0 keeps it
                        // vertically centered. The stored preference is clamped
                        // to TaskbarLyricPreferences::InfoOffsetMax and the
                        // Math.min re-applies the live seek area ceiling.
                        anchors.verticalCenterOffset: (seekArea.active ? -Math.round(Math.min(window.infoOffset, seekArea.height / 2)) : 0)
                        spacing: 0
                        opacity: window.expanded ? 1 : 0
                        visible: opacity > 0.01
                        enabled: window.expanded
                        Behavior on opacity {
                            NumberAnimation {
                                duration: Theme.store.motionEnabled ? 180 : 0
                            }
                        }
                        Text {
                            width: songInfo.width
                            visible: window.roomForDetails
                            text: window.songTitle
                            color: window.fg
                            font.family: Theme.store.taskbarLyricBaseFont.family
                            font.pixelSize: Math.min(window.fontSize, Math.max(11, (window.stripHeight - 21) / 1.9))
                            elide: Text.ElideRight
                            horizontalAlignment: window.anchorRight ? Text.AlignRight : Text.AlignLeft
                        }
                        Text {
                            width: songInfo.width
                            visible: window.stripHeight > 44 && window.roomForDetails
                            text: window.artist
                            color: window.muted
                            font.family: Theme.store.taskbarLyricBaseFont.family
                            font.pixelSize: Math.min(window.fontSize, Math.max(11, (window.stripHeight - 21) / 1.9)) * 0.82
                            elide: Text.ElideRight
                            horizontalAlignment: window.anchorRight ? Text.AlignRight : Text.AlignLeft
                        }
                    }

                    // 进度条（展开时，贴在底部）
                    TaskbarLyricSeekBar {
                        id: seekArea
                        objectName: "taskbarProgress"
                        active: window.expanded && window.roomForDetails
                        playback: window.playback
                        fg: window.fg
                        accent: window.accentText
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 12
                    }
                }
            }
        }
    }
}
