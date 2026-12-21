pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback

FocusScope {
    id: canvas
    required property PhotoWallLayout scene
    required property real topInset
    required property real controlsInset
    required property bool interactive
    property bool playButtonDown: false
    onPlayButtonDownChanged: if (playButtonDown && pending.hit.key === undefined)
        pending.stop()
    property var resolveTrackKey
    property real panX: 0
    property real panY: 0
    property real zoom: 1
    readonly property bool motion: gate.allowed && scene.quality > 0
    readonly property point pointer: interactive && accepts(cursor.location.y) && !drag.active && !pinch.active && !pad.active && !glide.running && !scrolling.running ? cursor.location : Qt.point(-1, -1)
    signal playRequested(int song)
    focus: interactive
    function accepts(y: real): bool {
        return y >= topInset && y < height - controlsInset;
    }
    function moveTo(x: real, y: real, scale: real, duration: int): void {
        glide.stop();
        const level = Math.max(.55, Math.min(1.8, scale));
        if (!motion || duration <= 0) {
            panX = x;
            panY = y;
            zoom = level;
            return;
        }
        horizontal.to = x;
        vertical.to = y;
        magnification.to = level;
        horizontal.duration = vertical.duration = magnification.duration = duration;
        glide.start();
    }
    function home(): void {
        pending.stop();
        scene.home();
        moveTo(0, 0, 1, 360);
    }
    function trackKey(song: int): string {
        return resolveTrackKey ? resolveTrackKey(song) : "";
    }
    function queuePlay(address: point, song: int, key: string): void {
        pending.hit = {
            address,
            song,
            key
        };
        pending.timestamp = 0;
        pending.restart();
    }
    function selectCard(hit: var): void {
        if (hit.song === undefined)
            return;
        scene.focusCard(hit.address);
        moveTo(0, 0, zoom, 360);
    }
    function toggle(): void {
        pending.stop();
        glide.stop();
        scene.toggleMode();
    }
    function zoomBy(amount: real): void {
        moveTo(panX, panY, (glide.running ? magnification.to : zoom) + amount, 220);
    }
    Keys.onPressed: event => {
        if (!interactive || event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))
            return;
        switch (event.key) {
        case Qt.Key_Escape:
            if (!scene.compact)
                return;
            toggle();
            break;
        case Qt.Key_Home:
            home();
            break;
        case Qt.Key_Plus:
        case Qt.Key_Equal:
            zoomBy(.15);
            break;
        case Qt.Key_Minus:
        case Qt.Key_Underscore:
            zoomBy(-.15);
            break;
        case Qt.Key_Left:
        case Qt.Key_Right:
        case Qt.Key_Up:
        case Qt.Key_Down:
            const dx = event.key === Qt.Key_Left ? -180 : event.key === Qt.Key_Right ? 180 : 0;
            const dy = event.key === Qt.Key_Up ? -200 : event.key === Qt.Key_Down ? 200 : 0;
            moveTo(panX + dx / zoom, panY + dy / zoom, zoom, 280);
            break;
        default:
            return;
        }
        event.accepted = true;
    }
    PhotoWallPointer {
        id: cursor
        anchors.fill: parent
        enabled: canvas.interactive
    }
    PhotoWallTouchpad {
        id: pad
        objectName: "photoWallTouchpad"
        enabled: canvas.interactive && canvas.Window.active && !drag.active && !cursor.held && cursor.location.x >= 0 && cursor.location.x < canvas.width && canvas.accepts(cursor.location.y)
        onActiveChanged: {
            if (active) {
                pending.stop();
                glide.stop();
            }
        }
        onTransformed: (delta, scale) => {
            canvas.panBy(cursor.location, delta);
            if (scale !== 1)
                canvas.pinchBy(cursor.location, scale);
        }
    }
    function panBy(origin: point, delta: point): void {
        glide.stop();
        scrolling.restart();
        const from = scene.unproject(origin);
        const to = scene.unproject(Qt.point(origin.x + delta.x, origin.y + delta.y));
        panX += from.x - to.x;
        panY += from.y - to.y;
    }
    function pinchBy(origin: point, delta: real): void {
        glide.stop();
        pending.stop();
        const z = Math.max(.55, Math.min(1.8, zoom * delta));
        const p = scene.unproject(origin);
        panX += (p.x - width / 2) * (1 - zoom / z);
        panY += (p.y - height / 2) * (1 - zoom / z);
        zoom = z;
    }
    EchoMotionScope {
        id: gate
        target: canvas
        animations: [glide]
    }
    ParallelAnimation {
        id: glide
        NumberAnimation {
            id: horizontal
            target: canvas
            property: "panX"
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            id: vertical
            target: canvas
            property: "panY"
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            id: magnification
            target: canvas
            property: "zoom"
            easing.type: Easing.OutCubic
        }
    }
    Timer {
        id: pending
        property var hit: ({})
        property double timestamp: 0
        interval: 100
        onTriggered: {
            const pick = hit;
            if (pick.key === undefined) {
                canvas.selectCard(pick);
                return;
            }
            // The queue or the displayed source can change during the click delay.
            hit = ({});
            if (!canvas.interactive || canvas.trackKey(pick.song) !== pick.key)
                return;
            canvas.selectCard(pick);
            canvas.scene.advance(0);
            if (canvas.scene.selection === pick.song)
                canvas.playRequested(pick.song);
        }
    }
    Timer {
        id: scrolling
        interval: 90
    }
    MouseArea {
        anchors.fill: parent
        enabled: canvas.interactive
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: canvas.scene.selection >= 0 ? Qt.PointingHandCursor : Qt.OpenHandCursor
        onPressed: mouse => {
            mouse.accepted = canvas.accepts(mouse.y);
            if (mouse.accepted) {
                canvas.forceActiveFocus();
                glide.stop();
            }
        }
        onClicked: mouse => {
            if (mouse.button === Qt.RightButton) {
                canvas.toggle();
                return;
            }
            pending.timestamp = Date.now();
            pending.hit = canvas.scene.hit(Qt.point(mouse.x, mouse.y));
            pending.restart();
        }
        onDoubleClicked: mouse => {
            pending.stop();
            if (mouse.button !== Qt.LeftButton)
                return;
            const hit = Date.now() - pending.timestamp < 500 && pending.hit.song !== undefined ? pending.hit : canvas.scene.hit(Qt.point(mouse.x, mouse.y));
            if (hit.song === undefined)
                canvas.home();
            else {
                canvas.selectCard(hit);
                canvas.playRequested(hit.song);
            }
            pending.hit = ({});
        }
        onWheel: event => {
            if (!canvas.accepts(event.y))
                return;
            pending.stop();
            const pixel = event.pixelDelta;
            const angle = event.angleDelta;
            const ctrl = event.modifiers & (Qt.platform.os === "osx" ? Qt.MetaModifier : Qt.ControlModifier);
            const precise = event.device?.type === PointerDevice.TouchPad || event.phase !== Qt.NoScrollPhase || (!angle.x && !angle.y) || (Math.abs(angle.y) < 120 && (!!pixel.y || !!pixel.x));
            // Windows can deliver a second wheel stream for the same two fingers.
            if (pad.active) {
                event.accepted = true;
                return;
            }
            if (ctrl || !precise) {
                const step = Math.max(-180, Math.min(180, ctrl && pixel.y ? pixel.y : angle.y));
                const level = glide.running ? magnification.to : canvas.zoom;
                if (step)
                    canvas.moveTo(canvas.panX, canvas.panY, level * Math.exp(step * (ctrl ? .01 : .0015)), ctrl ? 0 : 180);
                return;
            }
            // Native pixel streams already include the platform's momentum.
            canvas.panBy(Qt.point(event.x, event.y), pixel.x || pixel.y ? pixel : angle);
        }
    }
    PinchHandler {
        id: pinch
        target: null
        enabled: canvas.interactive && !pad.active
        onScaleChanged: delta => {
            if (active && delta > 0 && canvas.accepts(centroid.position.y))
                canvas.pinchBy(centroid.position, delta);
        }
    }
    DragHandler {
        id: drag
        target: null
        enabled: canvas.interactive && !canvas.playButtonDown && !pinch.active && (canvas.Window.window?.active ?? false)
        cursorShape: Qt.ClosedHandCursor
        property point start
        property point anchor
        property bool started: false
        property double lastMove: 0
        property vector2d speed
        function follow(): void {
            const point = canvas.scene.unproject(centroid.position);
            canvas.panX = start.x + anchor.x - point.x;
            canvas.panY = start.y + anchor.y - point.y;
            speed = centroid.velocity;
            lastMove = Date.now();
        }
        onCentroidChanged: if (active && started)
            follow()
        onActiveChanged: {
            if (active) {
                pending.stop();
                glide.stop();
                start = Qt.point(canvas.panX, canvas.panY);
                anchor = canvas.scene.unproject(centroid.pressPosition);
                started = canvas.accepts(centroid.pressPosition.y);
                if (started)
                    follow();
            } else if (started) {
                started = false;
                if (enabled && canvas.motion && Date.now() - lastMove < 90 && speed.length() > 100) {
                    const factor = Math.min(.28, 560 / speed.length()) / canvas.zoom;
                    canvas.moveTo(canvas.panX - speed.x * factor, canvas.panY - speed.y * factor, canvas.zoom, 840);
                }
            }
        }
        onCanceled: started = false
    }
}
