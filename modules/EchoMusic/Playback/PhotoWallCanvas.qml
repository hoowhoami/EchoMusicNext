pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme

// All posters share this camera. Precise scrolling already includes the
// platform's momentum, only wheel notches and mouse releases need easing.
Item {
    id: canvas
    required property LyricAppearance appearance
    function modifier(key: string): int {
        if (key === "ctrl")
            return Qt.platform.os === "osx" ? Qt.MetaModifier : Qt.ControlModifier;
        return key === "alt" ? Qt.AltModifier : Qt.ShiftModifier;
    }
    readonly property int horizontalKey: modifier(appearance.wallHorizontalKey)
    readonly property int verticalKey: modifier(appearance.wallVerticalKey)
    required property bool interactive
    required property bool singlePage
    required property real topInset
    required property real controlsInset
    required property Item lyricViewport
    property real panX: 0
    property real panY: 0
    // Keep the camera in the original layout coordinates. Interpolating
    // inverse scale alongside pan keeps the anchor fixed throughout a glide.
    property real inverseZoom: 1
    readonly property real zoom: 1 / inverseZoom
    readonly property real targetZoom: glide.running ? 1 / magnification.to : zoom
    readonly property real minimumZoom: .6
    readonly property real maximumZoom: 1.6
    readonly property bool shifted: panX !== 0 || panY !== 0 || inverseZoom !== 1
    readonly property point scenePointer: logical(pointer.x, pointer.y)
    function logical(x: real, y: real): point {
        return Qt.point(width / 2 + (x - width / 2) * inverseZoom, height / 2 + (y - height / 2) * inverseZoom);
    }
    readonly property bool navigating: drag.active || pinch.active || glide.running || scrolling.inGesture || returning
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
    property double lastTug: 0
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
        anchor = logical(x, y);
        // Decay the previous vector as a whole. Clearing one axis at a
        // direction change snaps the trailing posters four times per circle.
        const now = Date.now();
        const elapsed = Math.max(0, Math.min(32, now - lastTug));
        lastTug = now;
        const carry = Math.exp(-elapsed / 120);
        const nextX = pull.x * carry + dx * .22;
        const nextY = pull.y * carry + dy * .22;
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
    // A distant home is one slide over the current viewport. Keep the
    // camera still until the end so no intermediate pages are requested.
    property bool returning: false
    property real remaining: 0
    readonly property bool across: Math.abs(panX) * height >= Math.abs(panY) * width
    // For a single screen the frame is already at both edges. Use the
    // existing spring for bounded feedback without tiling a second copy.
    readonly property real homeX: singlePage ? -panX - pull.x * .5 : returning ? (across ? -Math.sign(panX) * width * remaining : 0) : -panX
    readonly property real homeY: singlePage ? -panY - pull.y * .5 : returning ? (across ? 0 : -Math.sign(panY) * height * remaining) : -panY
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
    function bound(value: real, extent: real, inverse: real): real {
        const limit = Math.max(0, extent * (1 - inverse) / 2);
        return singlePage ? Math.max(-limit, Math.min(limit, value)) : value;
    }
    function resetPull(): void {
        release.stop();
        recoil.stop();
        pull = Qt.point(0, 0);
    }
    function zoomAt(value: real, x: real, y: real, smooth: bool): void {
        if (recoiling)
            resetPull();
        const next = 1 / Math.min(maximumZoom, Math.max(minimumZoom, value));
        const change = inverseZoom - next;
        moveTo(panX + (x - width / 2) * change, panY + (y - height / 2) * change, smooth, next);
    }
    function zoomCenter(value: real): void {
        zoomAt(value, width / 2, height / 2, true);
    }
    function moveTo(x: real, y: real, smooth: bool, inverse: real): void {
        slide.complete();
        glide.stop();
        x = bound(x, width, inverse);
        y = bound(y, height, inverse);
        // Coasting after release shares the drag's existing return curve.
        if (!smooth || !gate.allowed) {
            inverseZoom = inverse;
            panX = x;
            panY = y;
        } else if (inverse === 1 && x === 0 && y === 0 && (Math.abs(panX) >= width || Math.abs(panY) >= height)) {
            inverseZoom = 1;
            remaining = 1;
            returning = true;
            slide.start();
        } else if (x !== panX || y !== panY || inverse !== inverseZoom) {
            magnification.to = inverse;
            horizontal.to = x;
            vertical.to = y;
            glide.start();
        }
    }
    function accepts(y: real): bool {
        return y >= topInset && y < height - controlsInset;
    }
    onInteractiveChanged: if (!interactive)
        moveTo(0, 0, false, 1)
    onWidthChanged: if (singlePage)
        panX = bound(panX, width, inverseZoom)
    onHeightChanged: if (singlePage)
        panY = bound(panY, height, inverseZoom)
    onSinglePageChanged: if (singlePage)
        moveTo(0, 0, false, 1)
    EchoMotionScope {
        id: gate
        target: canvas
        animations: [glide, recoil, slide]
        onAllowedChanged: if (!allowed)
            canvas.resetPull()
    }
    ParallelAnimation {
        id: glide
        NumberAnimation {
            id: magnification
            target: canvas
            property: "inverseZoom"
            duration: Theme.panelDuration
            easing.type: Easing.OutCubic
        }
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
    PinchHandler {
        id: pinch
        parent: canvas.parent
        target: null
        enabled: canvas.interactive
        onScaleChanged: delta => {
            const at = centroid.position;
            if (active && delta > 0 && canvas.accepts(at.y))
                canvas.zoomAt(canvas.zoom * delta, at.x, at.y, false);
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
            // A mouse notch may also carry pixels. Conversely, some pads
            // provide only angles. Prefer the device and scroll phase.
            const hasPixels = pixel.x !== 0 || pixel.y !== 0;
            const precise = event.device?.type === PointerDevice.TouchPad || event.phase !== Qt.NoScrollPhase || (!event.angleDelta.x && !event.angleDelta.y);
            const key = event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.ShiftModifier | Qt.AltModifier);
            const sideways = key === canvas.horizontalKey;
            const upright = key === canvas.verticalKey;
            const continuing = scrolling.inGesture && event.phase !== Qt.ScrollBegin;
            // Direct two-axis gestures pan through the lyrics. A vertical
            // wheel notch over text (or Alt+scroll) browses individual lines.
            const browse = !upright && !sideways && (key === Qt.AltModifier || (!key && !precise && !event.angleDelta.x && !continuing));
            if (!canvas.accepts(event.y) || (browse && canvas.lyricViewport.visible && canvas.lyricViewport.contains(canvas.lyricViewport.mapFromItem(canvas, event.x, event.y)))) {
                event.accepted = false;
                return;
            }
            if (key && !sideways && !upright) {
                event.accepted = false;
                return;
            }
            const delta = precise && hasPixels ? pixel : event.angleDelta;
            if (!delta.x && !delta.y)
                return;
            slide.complete();
            scrolling.inGesture = true;
            scrolling.restart();
            if (!precise && !delta.x && !key) {
                const step = (event.inverted ? -delta.y : delta.y) / 1200;
                canvas.zoomAt(canvas.targetZoom + step, event.x, event.y, true);
                return;
            }
            // Some backends already transpose Shift+wheel onto the x axis.
            const step = delta.y || delta.x;
            const x = (sideways ? step : upright ? 0 : delta.x) * canvas.inverseZoom;
            const y = (upright ? step : sideways ? 0 : delta.y) * canvas.inverseZoom;
            canvas.tug(event.x, event.y, -x, -y);
            const accumulate = !precise && glide.running && magnification.to === canvas.inverseZoom;
            canvas.moveTo((accumulate ? horizontal.to : canvas.panX) - x, (accumulate ? vertical.to : canvas.panY) - y, !precise, canvas.inverseZoom);
        }
    }
    DragHandler {
        id: drag
        parent: canvas.parent
        target: null
        enabled: canvas.interactive && (canvas.Window.window?.active ?? false)
        cursorShape: Qt.ClosedHandCursor
        property point start
        property point lastPosition
        property vector2d speed
        property double lastMove: 0
        property bool started: false
        function follow(): void {
            const x = start.x + (centroid.pressPosition.x - centroid.position.x) * canvas.inverseZoom;
            const y = start.y + (centroid.pressPosition.y - centroid.position.y) * canvas.inverseZoom;
            const point = centroid.position;
            if (point === lastPosition)
                return;
            // Use the actual pointer step even at a clamped single-page edge.
            canvas.tug(point.x, point.y, (lastPosition.x - point.x) * canvas.inverseZoom, (lastPosition.y - point.y) * canvas.inverseZoom);
            lastPosition = point;
            canvas.panX = canvas.bound(x, canvas.width, canvas.inverseZoom);
            canvas.panY = canvas.bound(y, canvas.height, canvas.inverseZoom);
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
                    start = Qt.point(canvas.panX, canvas.panY);
                    lastPosition = centroid.pressPosition;
                    follow();
                }
            } else if (started) {
                started = false;
                if ((!canvas.singlePage || canvas.zoom > 1) && enabled && gate.allowed && Date.now() - lastMove < 90 && speed.length() > 100) {
                    const duration = Math.min(.11, Math.min(canvas.width, canvas.height) * .7 / speed.length()) * canvas.inverseZoom;
                    canvas.moveTo(canvas.panX - speed.x * duration, canvas.panY - speed.y * duration, true, canvas.inverseZoom);
                }
            }
        }
        onCanceled: started = false
    }
}
