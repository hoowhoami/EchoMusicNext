pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Effects
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

// Shared virtual lyric presentation for built-in playback skins and Mini.
EchoUiPartHost {
    id: viewport
    Connections {
        target: EchoLyricEffectRegistry
        function onChanged() {
            viewport.scheduleUpdate(false, false, true);
        }
    }
    partRole: "lyrics.viewport"
    partKey: "page-lyrics"
    partSurface: "playback"
    partActions: ["scrollTo", "resumeFollow"]
    publicPart.active: viewport.resourceActive
    partState: publicPart.observed ? ({
            scope: "page",
            timelineMs: viewport.renderTime,
            positionMs: viewport.playback.positionMs,
            durationMs: viewport.playback.durationMs,
            playbackRate: viewport.playback.speed,
            playing: viewport.playback.playing,
            appearance: {
                font: viewport.baseFont,
                playedColor: viewport.textColor,
                secondaryColor: viewport.secondaryColor,
                unplayedColor: viewport.unplayedColor
            },
            currentIndex: viewport.focusLine,
            scrollIndex: lines.currentIndex,
            lyricsMode: viewport.playback.lyricText.wantTranslation ? viewport.playback.lyricText.wantRomanization ? "both" : "translation" : viewport.playback.lyricText.wantRomanization ? "romanization" : "none",
            lineCount: viewport.playback.lyrics.count,
            following: lines.following,
            browsing: !lines.following,
            reducedMotion: !Theme.store.motionEnabled,
            offsetMs: viewport.playback.lyrics.offsetMs
        }) : ({})
    onPartActionRequested: (action, args) => {
        if (action === "resumeFollow") {
            lines.following = true;
            viewport.scheduleUpdate(false, false, true);
        } else if (action === "scrollTo" && lines.following && Number.isFinite(args.position)) {
            lines.cancelFlick();
            lines.contentY = Math.max(lines.originY, Math.min(lines.originY + Math.max(0, lines.contentHeight - lines.height), args.position));
        }
    }
    required property PlaybackService playback
    required property ThemeColors colors
    required property real renderTime
    property bool resourceActive: visible
    property bool dragToBrowse: true
    property real pageWidth: width
    property real pageHeight: height
    // Right overlay (lyric tools) reserve so a row's hover/press box clears it.
    property real overlayRightReserve: 0
    property font baseFont: Theme.store.lyricBaseFont
    property int textWeight: effectiveStyle.fontWeight
    readonly property LyricAppearance appearance: playback.lyricAppearance
    property real fontSize: defaultFontSize
    readonly property real defaultFontSize: (pageWidth <= 768 ? Math.max(12, pageWidth * .08) : Math.max(12, pageHeight * .05, pageWidth * .025)) * effectiveStyle.fontScale
    // Keep the existing glyph atlases during small continuous size changes.
    // ListView still measures wrapping against the live width in local units.
    property bool scaleDuringResize: false
    readonly property real layoutFontSize: resizeSettle.layoutSize
    LyricResize {
        id: resizeSettle
        active: viewport.scaleDuringResize && viewport.resourceActive
        targetSize: viewport.fontSize
        style: viewport.effectiveStyle
    }
    readonly property color coverAccent: Theme.store.lyricAccent(playback.coverColor)
    property color textColor: LyricColors.skinPlayed(appearance, effectiveStyle, coverAccent)
    property color secondaryColor: LyricColors.pageSecondary(appearance, effectiveStyle, coverAccent, Theme.withAlpha(textColor, .3))
    property color unplayedColor: LyricColors.skinUnplayed(appearance, effectiveStyle, coverAccent)
    property int horizontalAlignment: Qt.AlignLeft
    property real secondaryFontSize: Math.max(10, layoutFontSize * .5)
    // Mini and the standalone wallpaper keep their own spacing defaults.
    property LyricSkinStyle skinStyle: null
    readonly property LyricSkinStyle effectiveStyle: skinStyle ?? appearance
    readonly property real linePadding: layoutFontSize * .4 * (skinStyle ? skinStyle.lineSpacingScale : 1)
    property real baseSecondaryGap: layoutFontSize * .3
    property real secondaryGap: baseSecondaryGap * (skinStyle ? skinStyle.secondarySpacingScale : 1)
    property bool softFocus: true
    property bool blurEnabled: effectiveStyle.enableBlur
    property bool filterLyrics: true
    property bool springEnabled: effectiveStyle.enableSpring
    property bool scaleEnabled: effectiveStyle.enableScale
    property bool hidePassed: effectiveStyle.hidePassedLines
    property real focusPosition: effectiveStyle.alignPosition
    property real wordFade: effectiveStyle.wordFadeWidth
    // Alternate built-in layouts share shaping, timeline and native virtual rows.
    property bool compact: false
    readonly property bool browsing: !lines.following
    readonly property real focusBlockHeight: lines.focusBlockHeight * lines.scale
    property bool staggerEnabled: true
    property real edgeFade: 0
    property bool rowBackgroundEnabled: true
    property real rowBackgroundInset: 0
    property bool pauseMotionWithPlayback: false
    readonly property bool presentationMotionEnabled: Theme.store.motionEnabled && (!pauseMotionWithPlayback || playback.playing)
    signal settleMotion
    onPresentationMotionEnabledChanged: if (!presentationMotionEnabled)
        settleMotion()
    signal browseStarted
    function resumeFollow(): void {
        lines.following = true;
        resume.stop();
        scheduleUpdate(false, false, true);
    }
    onCompactChanged: resumeFollow()
    function nextLineIndex(index: int): int {
        return timeline.nextRow(index);
    }
    LyricTimeline {
        id: timeline
        objectName: "playbackLyricTimeline"
        model: viewport.resourceActive ? viewport.playback.lyrics : null
        filter: viewport.filterLyrics
        timeMs: viewport.renderTime
        onChanged: viewport.scheduleUpdate(true, false, false)
    }
    readonly property int focusLine: timeline.focusIndex
    readonly property real gapStart: timeline.gapStart
    readonly property real nextStart: timeline.gapEnd
    readonly property bool waiting: timeline.gapStart >= 0
    readonly property bool interlude: waiting && interludeAnimation.available
    readonly property real interludeRowHeight: Math.max(layoutFontSize * .5, Math.min(pageHeight * .01 / lines.scale, layoutFontSize * 3)) + layoutFontSize * 1.6
    LyricInterlude {
        id: interludeAnimation
        timeMs: viewport.waiting && viewport.resourceActive ? viewport.renderTime : 0
    }
    function syncInterlude(restart: bool): void {
        interludeAnimation.configure(waiting ? gapStart : -1, waiting ? nextStart : -1, renderTime, timeline.gapAnchor < 0, restart);
    }
    property bool pendingInterludeSync: false
    property bool pendingInterludeReset: false
    property bool pendingImmediateFollow: false
    property bool seekingLayout: false
    function scheduleUpdate(sync: bool, reset: bool, immediate: bool): void {
        pendingInterludeSync = pendingInterludeSync || sync;
        pendingInterludeReset = pendingInterludeReset || reset;
        pendingImmediateFollow = pendingImmediateFollow || immediate;
        if (deferredUpdate)
            deferredUpdate.restart();
    }
    // Unlike engine-wide callLater closures, this one-shot belongs to the
    // viewport and is cancelled when a fast/reduced-motion close destroys it.
    Timer {
        id: deferredUpdate
        interval: 0
        onTriggered: {
            const sync = viewport.pendingInterludeSync;
            const reset = viewport.pendingInterludeReset;
            const immediate = viewport.pendingImmediateFollow;
            viewport.pendingInterludeSync = false;
            viewport.pendingInterludeReset = false;
            viewport.pendingImmediateFollow = false;
            if (reset)
                timeline.reset(viewport.renderTime);
            if (sync)
                viewport.syncInterlude(reset);
            viewport.seekingLayout = reset;
            viewport.follow(immediate);
            viewport.seekingLayout = false;
        }
    }
    Component.onCompleted: scheduleUpdate(true, true, true)
    onGapStartChanged: scheduleUpdate(true, false, false)
    onNextStartChanged: scheduleUpdate(true, false, false)
    onInterludeChanged: scheduleUpdate(false, false, false)
    Connections {
        target: viewport.playback
        function onTimelineReset() {
            lines.following = true;
            resume.stop();
            viewport.scheduleUpdate(true, true, false);
        }
    }
    signal scrollRequested(real from, real destination, bool animate)
    // Coalesce presentation-state bindings before measuring the new anchor.
    onWaitingChanged: {
        scheduleUpdate(true, false, false);
    }
    function delayFor(index: int): real {
        // Only materialized delegates participate. Count rows, never divide a
        // screen coordinate by one delegate's variable wrapped height.
        const rows = lines.contentItem.children.filter(item => item.index !== undefined && item.pooled === false && item.y + item.height >= lines.contentY).sort((a, b) => timeline.ordinal(a.index) - timeline.ordinal(b.index));
        let delay = 0;
        let step = 50;
        for (const row of rows) {
            if (timeline.ordinal(row.index) >= timeline.ordinal(index))
                return delay;
            delay += step;
            if (timeline.ordinal(row.index) >= timeline.ordinal(focusLine))
                step /= 1.05;
        }
        return 0;
    }
    function follow(immediate: bool): void {
        if (!resourceActive || !lines.following || playback.lyrics.count === 0 || lines.height <= 0)
            return;
        const target = Math.max(0, waiting ? nextLineIndex(timeline.gapAnchor) : focusLine);
        const animate = !immediate && lines.initialized && Math.abs(timeline.ordinal(target) - lines.lastFollowIndex) <= 2 && presentationMotionEnabled;
        const previous = lines.contentY;
        const previousOrigin = lines.originY;
        // Qt measures/places the current delegate. Keep no live range binding
        // to currentItem.height: virtualized replacement can feed that back into
        // item selection. Large seeks/opening snap directly to the live slice.
        lines.currentIndex = timeline.ordinal(target);
        lines.forceLayout();
        let measured = lines.itemAtIndex(timeline.ordinal(target)) as LyricRow;
        if (!measured) {
            lines.positionViewAtIndex(timeline.ordinal(target), ListView.Center);
            lines.forceLayout();
            measured = lines.itemAtIndex(timeline.ordinal(target)) as LyricRow;
        }
        if (!measured)
            return;
        // Center the measured delegate. positionViewAtIndex can use an
        // estimated prefix while newly materialized wrapped rows settle.
        // When a short window cannot fit the complete main/translation block,
        // keep the singing text centered rather than centering the subtitles
        // too and clipping the whole bright line above the visible area.
        lines.focusBlockHeight = measured.textRowHeight;
        const textAnchor = lines.height < measured.textRowHeight ? viewport.linePadding + measured.mainHeight / 2 : measured.textRowHeight / 2;
        const anchor = viewport.interlude ? measured.headerHeight / 2 : measured.headerHeight + textAnchor;
        const desired = measured.y + anchor - lines.focusCenter;
        if (EchoLyricEffectRegistry.hasHandlers("page") && EchoLyricEffectRegistry.requestScroll(viewport.publicPart.identity, {
            scope: "page",
            index: target,
            position: desired,
            previous: previous,
            smooth: animate,
            browsing: !lines.following,
            reducedMotion: !Theme.store.motionEnabled
        })) {
            lines.initialized = true;
            lines.lastFollowIndex = timeline.ordinal(target);
            return;
        }
        lines.contentY = desired;
        lines.animateScroll = animate;
        // ListView owns virtualization and target geometry. Each materialized
        // line follows that target independently, retaining its current spring
        // position when another lyric arrives during a transition.
        scrollRequested(previous + lines.originY - previousOrigin, desired, animate);
        lines.initialized = true;
        lines.lastFollowIndex = timeline.ordinal(target);
    }
    onResourceActiveChanged: {
        resume.stop();
        lines.initialized = false;
        if (resourceActive) {
            lines.following = true;
            viewport.scheduleUpdate(true, true, true);
        }
    }
    onHeightChanged: scheduleUpdate(false, false, true)
    onWidthChanged: scheduleUpdate(false, false, true)
    onFontSizeChanged: scheduleUpdate(false, false, true)
    onLayoutFontSizeChanged: scheduleUpdate(false, false, true)
    onBaseFontChanged: scheduleUpdate(false, false, true)
    onTextWeightChanged: scheduleUpdate(false, false, true)
    onSecondaryFontSizeChanged: scheduleUpdate(false, false, true)
    onLinePaddingChanged: scheduleUpdate(false, false, true)
    onSecondaryGapChanged: scheduleUpdate(false, false, true)
    Connections {
        target: viewport.playback.lyrics
        function onChanged() {
            resume.stop();
            viewport.scheduleUpdate(true, true, true);
        }
    }
    onFocusPositionChanged: scheduleUpdate(false, false, true)
    ListView {
        id: lines
        acceptedButtons: viewport.dragToBrowse ? Qt.LeftButton : Qt.NoButton
        EchoWheelScroll.enabled: viewport.resourceActive
        EchoWheelScroll.motionEnabled: Theme.store.motionEnabled
        EchoWheelScroll.onDiscreteWheelHandled: {
            if (viewport.resourceActive)
                browseWithWheel();
        }
        objectName: "playbackLyricList"
        transformOrigin: Item.TopLeft
        scale: resizeSettle.factor
        width: viewport.width / scale
        height: viewport.height / scale
        clip: true
        reuseItems: true
        EchoViewPoolGuard {
            targetView: lines
        }
        cacheBuffer: 200
        topMargin: Math.min(focusCenter, maxFocusMargin)
        bottomMargin: Math.min(height - focusCenter, maxFocusMargin)
        model: viewport.resourceActive ? timeline.rows : null
        boundsBehavior: Flickable.StopAtBounds
        currentIndex: -1
        keyNavigationEnabled: false
        highlightRangeMode: ListView.NoHighlightRange
        readonly property real focusCenter: height * viewport.focusPosition
        readonly property real maxFocusMargin: height - Math.min(height / 2, viewport.layoutFontSize + viewport.linePadding)
        property bool initialized: false
        property real focusBlockHeight: 0
        property int lastFollowIndex: -1
        onCountChanged: viewport.scheduleUpdate(false, false, true)
        property bool following: true
        property bool animateScroll: false
        function browseWithWheel(): void {
            viewport.browseStarted();
            following = false;
            if (viewport.playback.lyrics.scrollable)
                resume.restart();
        }
        onMovementStarted: {
            viewport.browseStarted();
            following = false;
            resume.stop();
        }
        onMovementEnded: if (viewport.playback.lyrics.scrollable)
            resume.restart()
        WheelHandler {
            blocking: false
            onWheel: event => {
                // Discrete ticks are reported by the view after it accepts the scroll.
                if (event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0 || event.phase !== Qt.NoScrollPhase)
                    lines.browseWithWheel();
                event.accepted = false;
            }
        }
        delegate: LyricRow {}
    }
    Connections {
        target: lines.currentItem
        function onYChanged() {
            reconcile.restart();
        }
    }
    Timer {
        id: reconcile
        interval: 0
        onTriggered: viewport.follow(!lines.animateScroll)
    }
    Timer {
        id: reflow
        interval: 0
        // Newly shaped ruby rows can resize the virtual prefix during a line
        // transition. Retarget its springs instead of cancelling their motion;
        // opening, seeking and explicit layout changes still settle directly.
        onTriggered: viewport.follow(!lines.animateScroll)
    }
    Timer {
        id: resume
        objectName: "lyricFollowResume"
        interval: 3000
        onTriggered: {
            if (!viewport.playback.lyrics.scrollable)
                return;
            lines.following = true;
            viewport.follow(false);
        }
    }
    Label {
        objectName: "playbackLyricEmptyState"
        anchors.centerIn: parent
        visible: viewport.playback.lyrics.count === 0
        text: viewport.playback.lyricState === "loading" ? qsTr("正在加载歌词…") : viewport.playback.lyricState === "error" ? qsTr("歌词加载失败，点击右侧重新选择") : qsTr("暂无歌词")
        color: viewport.colors.secondaryText
        font: Theme.font(16, Theme.mediumWeight)
    }
    component LyricRow: Item {
        id: line
        required property int sourceRow
        readonly property int index: sourceRow
        required property string lineText
        required property real startMs
        required property real durationMs
        required property bool wordTimed
        required property var words
        required property string translation
        required property string romanization
        required property bool filtered
        property bool pooled: false
        readonly property bool active: {
            const revision = timeline.revision;
            return !viewport.playback.lyrics.scrollable || timeline.active(index);
        }
        readonly property bool inViewport: !pooled && y + height >= Math.min(lines.contentY, scrollY) - 64 && y <= Math.max(lines.contentY, scrollY) + lines.height + 64
        readonly property real scrollY: scrollMotion.value
        property bool animatePosition: false
        property bool freshPosition: true
        readonly property real headerHeight: viewport.interlude && index === viewport.nextLineIndex(timeline.gapAnchor) ? viewport.interludeRowHeight : 0
        readonly property var rubyUnits: wordTimed && romanization.length > 0 ? viewport.playback.lyrics.rubyAt(line.index) : []
        readonly property bool ruby: viewport.playback.lyricText.wantRomanization && viewport.playback.lyricText.romanizationAsRuby && rubyUnits.length > 0
        readonly property real mainHeight: ruby && rubyLine.item ? (rubyLine.item as LyricRubyLine).implicitHeight : lyric.textHeight
        readonly property real textRowHeight: viewport.filterLyrics && filtered ? 0 : mainHeight + (secondary.visible ? secondary.implicitHeight + viewport.secondaryGap : 0) + 2 * viewport.linePadding
        // Ruby shaping and subtitle wrapping can settle after the first
        // follow, including in rows before the anchor. Reconcile the whole
        // measured block so every spring uses the same settled geometry.
        onTextRowHeightChanged: if (positioned && !pooled && viewport.resourceActive && lines.following)
            reflow.restart()
        property bool positioned: false
        property real previousY: 0
        property real previousHeader: 0
        property bool dotsPositioned: false
        onYChanged: {
            if (positioned && lines.initialized && !pooled) {
                scrollMotion.shift(y - previousY);
                dotMotion.shift(y - previousY);
            }
            previousY = y;
        }
        onHeaderHeightChanged: {
            if (positioned && lines.initialized && !pooled)
                scrollMotion.shift(headerHeight - previousHeader);
            previousHeader = headerHeight;
            dotsPositioned = false;
        }
        LyricSpring {
            id: dotMotion
        }
        LyricSpring {
            id: scrollMotion
        }
        Component.onCompleted: {
            scrollMotion.snap(lines.contentY);
            dotMotion.snap(lines.contentY);
            previousY = y;
            previousHeader = headerHeight;
            positioned = true;
        }
        FrameAnimation {
            running: (scrollMotion.running || dotMotion.running) && viewport.presentationMotionEnabled && viewport.resourceActive && !line.pooled
            onTriggered: {
                scrollMotion.advance();
                dotMotion.advance();
            }
        }
        Connections {
            target: lines
            function onFollowingChanged(): void {
                // Browsing moves contentY without advancing the row springs.
                // Rebase before their transforms become visible on resume.
                line.animatePosition = false;
                scrollMotion.snap(lines.contentY);
                dotMotion.snap(lines.contentY);
            }
        }
        Connections {
            target: viewport
            function onSettleMotion(): void {
                scrollMotion.snap(lines.contentY);
                dotMotion.snap(lines.contentY);
                lineMotion.settle();
            }
            function onScrollRequested(from: real, destination: real, animate: bool): void {
                if (line.headerHeight > 0) {
                    if (!animate || !line.dotsPositioned)
                        dotMotion.snap(destination);
                    else
                        dotMotion.retarget(destination, 0, 0, viewport.springEnabled);
                    line.dotsPositioned = true;
                } else {
                    dotMotion.snap(destination);
                }
                if (!animate || line.pooled || !line.inViewport || line.freshPosition) {
                    line.animatePosition = false;
                    scrollMotion.snap(destination);
                } else {
                    line.animatePosition = true;
                    const previous = timeline.previousRow(viewport.focusLine);
                    const interval = previous >= 0 ? timeline.startAt(viewport.focusLine) - timeline.startAt(previous) : 0;
                    scrollMotion.retarget(destination, viewport.waiting || viewport.seekingLayout ? 0 : interval, viewport.seekingLayout || !viewport.staggerEnabled ? 0 : Math.round(viewport.delayFor(line.index)), viewport.springEnabled);
                }
                line.freshPosition = false;
            }
        }
        readonly property real distance: {
            const revision = timeline.revision;
            const row = timeline.ordinal(index), focus = timeline.ordinal(viewport.focusLine);
            return row < focus ? focus - row + 1 : Math.abs(row - timeline.ordinal(timeline.latestIndex));
        }
        readonly property real lineOpacity: {
            const revision = timeline.revision;
            const passed = viewport.waiting ? timeline.nextRow(timeline.gapAnchor) : viewport.focusLine;
            // Resting ink already carries its opacity, including plain LRC.
            // A second row fade would reduce the 20% default to 4%.
            if (viewport.compact && viewport.playback.lyrics.scrollable && index !== viewport.focusLine)
                return 0;
            return viewport.hidePassed && viewport.playback.playing && timeline.ordinal(index) < timeline.ordinal(passed) && lines.following ? 0 : timeline.highlighted(index) ? .85 : 1;
        }
        readonly property string secondaryText: [viewport.playback.lyricText.wantRomanization && !ruby ? romanization : "", viewport.playback.lyricText.wantTranslation ? translation : ""].filter(value => value.length > 0).join("\n")
        readonly property real edgeOpacity: {
            if (viewport.edgeFade <= 0 || viewport.compact)
                return 1;
            const top = y + headerHeight + viewport.linePadding - (lines.following ? scrollY : lines.contentY);
            const bottom = top + textRowHeight - 2 * viewport.linePadding;
            if (!lines.following) {
                // While browsing, a translation can extend past the clip while
                // the main lyric is still readable. Fade only the visible part
                // as it leaves the viewport, even for rows taller than the list.
                const visibleHeight = Math.min(bottom, lines.height) - Math.max(top, 0);
                const fadeHeight = Math.min(viewport.edgeFade / lines.scale, bottom - top);
                return fadeHeight > 0 ? Math.max(0, Math.min(1, visibleHeight / fadeHeight)) : 0;
            }
            return Math.max(0, Math.min(1, top * lines.scale / viewport.edgeFade, (lines.height - bottom) * lines.scale / viewport.edgeFade));
        }
        width: lines.width
        height: viewport.filterLyrics && filtered ? 0 : textRowHeight + headerHeight
        visible: !viewport.filterLyrics || !filtered
        ListView.onPooled: {
            pooled = true;
            freshPosition = true;
            animatePosition = false;
            scrollMotion.snap(lines.contentY);
            dotMotion.snap(lines.contentY);
            dotsPositioned = false;
            lineMotion.settle();
        }
        ListView.onReused: {
            freshPosition = true;
            animatePosition = false;
            scrollMotion.snap(lines.contentY);
            dotMotion.snap(lines.contentY);
            dotsPositioned = false;
            pooled = false;
            lineMotion.settle();
        }
        Loader {
            active: line.headerHeight > 0 && viewport.resourceActive
            width: line.width
            height: line.headerHeight
            transform: Translate {
                y: lines.following ? lines.contentY - dotMotion.value : 0
            }
            sourceComponent: Component {
                Item {
                    objectName: "lyricInterludeRow"
                    InterludeDots {
                        objectName: "lyricInterludeDots"
                        x: viewport.horizontalAlignment === Qt.AlignHCenter ? (parent.width - width) / 2 : viewport.horizontalAlignment === Qt.AlignRight ? parent.width - width : 0
                        y: viewport.layoutFontSize * .4
                        width: implicitWidth
                        height: implicitHeight
                        fontSize: viewport.layoutFontSize
                        pageHeight: viewport.pageHeight / lines.scale
                        animation: interludeAnimation
                        color: viewport.textColor
                        motionEnabled: Theme.store.motionEnabled
                    }
                }
            }
        }
        Item {
            objectName: "lyricTextRow" + line.index
            opacity: line.edgeOpacity
            y: line.headerHeight
            width: line.width
            height: line.textRowHeight
            transform: Translate {
                y: lines.following ? lines.contentY - line.scrollY : 0
            }
            Rectangle {
                objectName: "lyricRowBackground"
                visible: viewport.rowBackgroundEnabled && (!viewport.compact || line.index === viewport.focusLine)
                anchors.fill: parent
                anchors.leftMargin: viewport.rowBackgroundInset / lines.scale
                anchors.rightMargin: (viewport.overlayRightReserve + viewport.rowBackgroundInset) / lines.scale
                radius: viewport.layoutFontSize * .25
                color: Theme.withAlpha(viewport.textColor, tap.pressed ? .03 : hover.hovered ? .07 : 0)
            }
            Item {
                id: visual
                x: viewport.layoutFontSize + lyricPart.value("translateX", 0)
                y: viewport.linePadding + lyricPart.value("translateY", 0)
                width: parent.width - viewport.layoutFontSize * 2
                height: parent.height - 2 * viewport.linePadding
                opacity: lineMotion.opacity
                scale: lyricPart.value("scale", lineMotion.scale)
                transformOrigin: Item.Left
                readonly property real blurAmount: lineMotion.blur
                LyricLineMotion {
                    id: lineMotion
                    objectName: "appleMusicLineMotion"
                    activeLine: line.active
                    resourceActive: viewport.resourceActive && !line.pooled
                    animationEnabled: line.inViewport && viewport.presentationMotionEnabled
                    springEnabled: viewport.springEnabled && !line.freshPosition
                    shrinkInactive: viewport.scaleEnabled && viewport.playback.playing
                    blurInactive: viewport.softFocus && viewport.blurEnabled && lines.following
                    inactiveBlur: Math.min(5, (1 + line.distance) * (viewport.width <= 1024 ? .8 : 1))
                    targetOpacity: lyricPart.value("opacity", line.lineOpacity)
                }
                layer.enabled: viewport.resourceActive && line.inViewport && blurAmount > .01
                layer.effect: MultiEffect {
                    blurEnabled: true
                    blurMax: 12
                    blur: visual.blurAmount / 12
                    autoPaddingEnabled: true
                }
                LyricLine {
                    id: lyric
                    EchoUiPart {
                        id: lyricPart
                        target: visual
                        role: "lyrics.line"
                        key: viewport.playback.trackId + ":" + String(line.startMs) + ":" + String(line.index)
                        surface: "playback"
                        active: viewport.resourceActive && !line.pooled
                        properties: ["foreground", "secondaryForeground", "font", "fontSize", "fontWeight", "letterSpacing", "opacity", "scale", "translateX", "translateY"]
                        baseValues: observed ? ({
                                foreground: viewport.textColor,
                                secondaryForeground: viewport.unplayedColor,
                                font: Theme.store.styledFont(viewport.baseFont, viewport.layoutFontSize, viewport.textWeight, 0, false, false),
                                opacity: line.lineOpacity,
                                scale: lineMotion.scale,
                                translateX: 0,
                                translateY: 0
                            }) : ({})
                        state: observed ? ({
                                scope: "page",
                                index: line.index,
                                text: line.lineText,
                                words: line.words,
                                glyphs: lyric.visible ? lyric.glyphs : [],
                                rubyUnits: line.rubyUnits,
                                timelineMs: viewport.renderTime,
                                startMs: line.startMs,
                                durationMs: line.durationMs,
                                current: line.active,
                                distance: line.distance,
                                browsing: !lines.following,
                                reducedMotion: !Theme.store.motionEnabled
                            }) : ({})
                        actions: ["seek"]
                        onActionRequested: (action, arguments) => {
                            if (action === "seek")
                                viewport.playback.seek(Math.max(0, Math.round(line.startMs)));
                        }
                    }
                    x: -paintPadding
                    y: -paintPadding
                    width: parent.width + 2 * viewport.layoutFontSize
                    height: implicitHeight
                    visible: !line.ruby
                    alignment: viewport.horizontalAlignment
                    text: line.lineText
                    words: line.words
                    startMs: line.startMs - viewport.playback.lyrics.offsetMs
                    durationMs: line.durationMs
                    // Activation follows the shared early schedule; the GPU
                    // word sweep continues to use immutable source timing.
                    highlightAmount: lineMotion.highlight
                    current: line.active || highlightAmount > .001
                    timeMs: (line.active || highlightAmount > .001) && line.inViewport && viewport.resourceActive ? viewport.renderTime - viewport.playback.lyrics.offsetMs : -1
                    font: lyricPart.styledFont(Theme.store.styledFont(viewport.baseFont, viewport.layoutFontSize, viewport.textWeight, 0, false, false))
                    playedColor: lyricPart.value("foreground", viewport.textColor)
                    unplayedColor: lyricPart.value("secondaryForeground", viewport.unplayedColor)
                    fadeWidth: viewport.wordFade
                    animateWords: viewport.scaleEnabled && viewport.presentationMotionEnabled
                }
                Loader {
                    id: rubyLine
                    active: line.ruby && !line.pooled && viewport.resourceActive
                    width: parent.width
                    sourceComponent: LyricRubyLine {
                        effectSurface: "playback"
                        alignment: viewport.horizontalAlignment
                        units: line.rubyUnits
                        font: lyricPart.styledFont(Theme.store.styledFont(viewport.baseFont, viewport.layoutFontSize, viewport.textWeight, 0, false, false))
                        timeMs: line.inViewport ? viewport.renderTime - viewport.playback.lyrics.offsetMs : -1
                        current: line.active || lineMotion.highlight > .001
                        highlightAmount: lineMotion.highlight
                        playedColor: lyricPart.value("foreground", viewport.textColor)
                        unplayedColor: lyricPart.value("secondaryForeground", viewport.unplayedColor)
                        animateWords: viewport.presentationMotionEnabled
                    }
                }
                Label {
                    id: secondary
                    objectName: "lyricSecondaryText" + line.index
                    y: line.mainHeight + viewport.secondaryGap
                    width: parent.width
                    visible: text.length > 0
                    text: line.secondaryText
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    lineHeightMode: Text.FixedHeight
                    lineHeight: viewport.secondaryFontSize * 1.5
                    font: Theme.store.styledFont(viewport.baseFont, viewport.secondaryFontSize, Math.min(650, viewport.textWeight), 0, false, false)
                    horizontalAlignment: viewport.horizontalAlignment
                    color: viewport.secondaryColor
                }
            }
            HoverHandler {
                id: hover
                enabled: viewport.enabled
            }
            TapHandler {
                id: tap
                enabled: viewport.enabled && viewport.playback.lyrics.scrollable && line.lineOpacity > 0
                acceptedButtons: Qt.LeftButton
                gesturePolicy: TapHandler.DragThreshold
                onDoubleTapped: line.jumpToLine()
            }
        }
        // Model row starts include display offsets; the presentation schedule
        // also advances activation. Seek the immutable singing timestamp.
        function jumpToLine(): void {
            if (!viewport.resourceActive || line.pooled || !tap.enabled)
                return;
            const sourceTime = viewport.playback.lyrics.singingStartAt(line.index);
            if (sourceTime < 0)
                return;
            lines.cancelFlick();
            // The audio engine confirms seeks asynchronously. Keep the browsed
            // slice until timelineReset supplies the new time, rather than
            // following the still-current singing line before that confirmation.
            lines.following = false;
            resume.stop();
            viewport.playback.seek(Math.max(0, Math.round(sourceTime)));
            if (!viewport.playback.playing)
                viewport.playback.play();
        }
        Accessible.role: viewport.playback.lyrics.scrollable ? Accessible.Button : Accessible.StaticText
        Accessible.name: line.lineText
        Accessible.onPressAction: line.jumpToLine()
    }
}
