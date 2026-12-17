pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme

// All posters share this camera. Precise scrolling already includes the
// platform's momentum, only wheel notches and mouse releases need easing.
Item {
    id: canvas
    required property bool interactive
    required property bool singlePage
    required property real topInset
    required property real controlsInset
    required property Item lyricViewport
    property real panX: 0
    property real panY: 0
    readonly property bool shifted: panX !== 0 || panY !== 0
    readonly property bool navigating: drag.active || glide.running || scrolling.inGesture || returning
    // Sample in the unmoving viewport, including while DragHandler owns the grab.
    readonly property bool held: cursor.held || drag.active
    readonly property point pointer: drag.active ? drag.centroid.position : cursor.location
    readonly property bool hasPointer: pointer.x >= 0 && pointer.x < width && accepts(pointer.y) && !returning
    PhotoWallPointer {
        id: cursor
        anchors.fill: parent
        enabled: canvas.interactive
    }
    readonly property bool moving: navigating || recoiling
    readonly property bool recoiling: pull.x !== 0 || pull.y !== 0
    // Ask for the leading strip before the first frame of a focus glide.
    readonly property real directionX: Math.sign(panX || (glide.running ? horizontal.to : 0))
    readonly property real directionY: Math.sign(panY || (glide.running ? vertical.to : 0))
    property point anchor
    property point pull: Qt.point(0, 0)
    // One finite spring response for the visible wall, not an animation per
    // poster. The grabbed area follows the hand and distant posters trail it.
    function offsetAt(x: real, y: real): point {
        const distance = Math.hypot((x - anchor.x) / Math.max(1, width), (y - anchor.y) / Math.max(1, height));
        const weight = Math.min(1, Math.max(0, (distance - .12) * 1.45));
        return Qt.point(pull.x * weight, pull.y * weight);
    }
    function tug(x: real, y: real, dx: real, dy: real): void {
        if (!gate.allowed || (!dx && !dy))
            return;
        if (recoil.running)
            recoil.stop();
        anchor = Qt.point(x, y);
        const horizontalPull = pull.x * dx < 0 ? 0 : pull.x;
        const verticalPull = pull.y * dy < 0 ? 0 : pull.y;
        const nextX = horizontalPull + dx * .22;
        const nextY = verticalPull + dy * .22;
        const limit = Math.min(1, 32 / Math.max(1, Math.hypot(nextX, nextY)));
        pull = Qt.point(nextX * limit, nextY * limit);
        release.restart();
    }
    // During a gesture consume only the new delta. Start one return curve
    // when input settles instead of restarting it for every pointer sample.
    Timer {
        id: release
        interval: 36
        onTriggered: {
            if (gate.allowed)
                recoil.start();
            else
                canvas.pull = Qt.point(0, 0);
        }
    }
    PropertyAnimation {
        id: recoil
        target: canvas
        property: "pull"
        to: Qt.point(0, 0)
        duration: Theme.coverReleaseDuration
        easing.type: Easing.OutBack
        easing.overshoot: 1.2
    }
    signal navigationStarted
    // A distant home is one slide over the current viewport. Keep the
    // camera still until the end so no intermediate pages are requested.
    property bool returning: false
    property real remaining: 0
    readonly property bool across: Math.abs(panX) * height >= Math.abs(panY) * width
    // For a single screen the frame is already at both edges. Use the
    // existing spring for bounded feedback without tiling a second copy.
    readonly property real homeX: singlePage ? -pull.x * .5 : returning ? (across ? -Math.sign(panX) * width * remaining : 0) : -panX
    readonly property real homeY: singlePage ? -pull.y * .5 : returning ? (across ? 0 : -Math.sign(panY) * height * remaining) : -panY
    NumberAnimation {
        id: slide
        target: canvas
        property: "remaining"
        from: 1
        to: 0
        duration: Theme.panelDuration
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.easeStandard
        onStopped: {
            canvas.panX = 0;
            canvas.panY = 0;
            canvas.returning = false;
        }
    }
    function moveTo(x: real, y: real, smooth: bool): void {
        slide.complete();
        glide.stop();
        if (smooth) {
            release.stop();
            recoil.stop();
            pull = Qt.point(0, 0);
        }
        if (!smooth || !gate.allowed) {
            panX = x;
            panY = y;
        } else if (x === 0 && y === 0 && (Math.abs(panX) >= width || Math.abs(panY) >= height)) {
            remaining = 1;
            returning = true;
            slide.start();
        } else if (x !== panX || y !== panY) {
            horizontal.to = x;
            vertical.to = y;
            glide.start();
        }
    }
    function accepts(y: real): bool {
        return y >= topInset && y < height - controlsInset;
    }
    onInteractiveChanged: if (!interactive)
        moveTo(0, 0, false)
    onSinglePageChanged: if (singlePage)
        moveTo(0, 0, false)
    EchoMotionScope {
        id: gate
        target: canvas
        animations: [glide, recoil, slide]
        onAllowedChanged: if (!allowed) {
            release.stop();
            canvas.pull = Qt.point(0, 0);
        }
    }
    ParallelAnimation {
        id: glide
        NumberAnimation {
            id: horizontal
            target: canvas
            property: "panX"
            duration: Theme.panelDuration
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            id: vertical
            target: canvas
            property: "panY"
            duration: Theme.panelDuration
            easing.type: Easing.OutCubic
        }
    }
    // WheelHandler filters by orientation. Take both axes from the same
    // event so a diagonal gesture moves exactly once.
    Timer {
        id: scrolling
        // Timer.restart can briefly clear running between consecutive events.
        property bool inGesture: false
        interval: Theme.fastDuration
        onTriggered: inGesture = false
    }
    MouseArea {
        // The lyric sheet is a sibling above the canvas. Once a scroll
        // started on a photo, keep it even if lyrics slide under the cursor.
        parent: canvas.parent
        anchors.fill: parent
        z: 5
        enabled: canvas.interactive
        acceptedButtons: Qt.NoButton
        onWheel: event => {
            const pixel = event.pixelDelta;
            const precise = pixel.x !== 0 || pixel.y !== 0;
            const continuing = scrolling.inGesture && event.phase !== Qt.ScrollBegin;
            // Direct two-axis gestures pan through the lyrics. A vertical
            // wheel notch over text (or Alt+scroll) browses individual lines.
            const browse = (event.modifiers & Qt.AltModifier) || (!precise && !event.angleDelta.x && !(event.modifiers & Qt.ShiftModifier) && !continuing);
            if (!canvas.accepts(event.y) || (browse && canvas.lyricViewport.visible && canvas.lyricViewport.contains(canvas.lyricViewport.mapFromItem(canvas, event.x, event.y)))) {
                event.accepted = false;
                return;
            }
            const delta = precise ? pixel : event.angleDelta;
            if (!delta.x && !delta.y)
                return;
            slide.complete();
            scrolling.inGesture = true;
            scrolling.restart();
            canvas.navigationStarted();
            const sideways = !delta.x && (event.modifiers & Qt.ShiftModifier);
            const x = sideways ? delta.y : delta.x;
            const y = sideways ? 0 : delta.y;
            canvas.tug(event.x, event.y, -x, -y);
            if (canvas.singlePage)
                return;
            const accumulate = !precise && glide.running;
            canvas.moveTo((accumulate ? horizontal.to : canvas.panX) - x, (accumulate ? vertical.to : canvas.panY) - y, !precise);
        }
    }
    DragHandler {
        id: drag
        parent: canvas.parent
        target: null
        enabled: canvas.interactive && (canvas.Window.window?.active ?? false)
        cursorShape: Qt.ClosedHandCursor
        property point start
        property vector2d speed
        property double lastMove: 0
        property bool started: false
        function follow(): void {
            const x = start.x + centroid.pressPosition.x - centroid.position.x;
            const y = start.y + centroid.pressPosition.y - centroid.position.y;
            if (canvas.panX === x && canvas.panY === y)
                return;
            canvas.tug(centroid.position.x, centroid.position.y, x - canvas.panX, y - canvas.panY);
            if (canvas.singlePage) {
                start = Qt.point(start.x - x, start.y - y);
                return;
            }
            canvas.panX = x;
            canvas.panY = y;
            lastMove = Date.now();
            speed = centroid.velocity;
        }
        onCentroidChanged: if (active && started)
            follow()
        onActiveChanged: {
            if (active) {
                started = canvas.accepts(centroid.pressPosition.y);
                if (started) {
                    slide.complete();
                    glide.stop();
                    canvas.navigationStarted();
                    start = Qt.point(canvas.panX, canvas.panY);
                    follow();
                }
            } else if (started) {
                started = false;
                if (!canvas.singlePage && enabled && gate.allowed && Date.now() - lastMove < 90 && speed.length() > 100) {
                    const duration = Math.min(.11, Math.min(canvas.width, canvas.height) * .7 / speed.length());
                    canvas.moveTo(canvas.panX - speed.x * duration, canvas.panY - speed.y * duration, true);
                }
            }
        }
        onCanceled: started = false
    }
}
