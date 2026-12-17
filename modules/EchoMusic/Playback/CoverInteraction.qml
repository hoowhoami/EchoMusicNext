pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

// Keep the layout and hit area stationary even when the artwork recedes.
Item {
    id: slot
    required property bool interactive
    // A poster can rise past its neighbours. The album cover's flight
    // and landing geometry still use the original receding surface.
    property bool liftOnHover: false
    property bool suspended: false
    property bool externalPointer: false
    readonly property bool live: interactive && !suspended && visible && width > 0 && height > 0 && Theme.store.motionEnabled && Window.window !== null && Window.window.active && Window.window.visibility !== Window.Minimized
    readonly property bool highlighted: live && strength > 0 && GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null
    readonly property Component highlightEffect: Component {
        ShaderEffect {
            property variant source
            property vector2d cropScale: Qt.vector2d(1, 1)
            property real strength: slot.strength
            property real angle: slot.angle * Math.PI / 180
            property vector2d tilt: Qt.vector2d(slot.pose.x / 12, slot.pose.y / 12)
            fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-highlight.frag.qsb"
        }
    }
    property bool tracking: false
    property bool pressed: false
    property double followAt: 0
    property real fraction: 1
    property vector4d previous: Qt.vector4d(0, 0, 0, 1)
    property vector4d goal: Qt.vector4d(0, 0, 0, 1)
    property point previousLight: Qt.point(0, 0)
    property point goalLight: Qt.point(0, 0)
    readonly property vector4d pose: previous.times(1 - fraction).plus(goal.times(fraction))
    readonly property real angle: previousLight.x + (goalLight.x - previousLight.x) * fraction
    readonly property real strength: previousLight.y + (goalLight.y - previousLight.y) * fraction
    readonly property real pressure: pose.z / 12
    readonly property matrix4x4 surfaceMatrix: {
        const result = Qt.matrix4x4();
        if (pose.z === 0)
            return result;
        result.translate(Qt.vector3d(width / 2, height / 2, 0));
        const perspective = Qt.matrix4x4();
        perspective.m43 = -1 / (liftOnHover ? Math.max(460, Math.max(width, height) * 1.6) : 900);
        const projected = result.times(perspective);
        projected.translate(Qt.vector3d(0, 0, -pose.z));
        projected.rotate(-pose.y, Qt.vector3d(1, 0, 0));
        projected.rotate(pose.x, Qt.vector3d(0, 1, 0));
        projected.scale(Qt.vector3d(pose.w, pose.w, 1));
        projected.translate(Qt.vector3d(-width / 2, -height / 2, 0));
        // Perspective is already encoded in w. Keep the projected quad on
        // Qt Quick's stacking plane so Metal does not clip the raised edge.
        projected.m31 = 0;
        projected.m32 = 0;
        projected.m33 = 1;
        projected.m34 = 0;
        return projected;
    }
    function retarget(next: vector4d, direction: real, brightness: real, duration: int, slow: bool, orient: bool): void {
        transition.stop();
        const current = pose;
        const light = Qt.point(orient ? direction : angle, strength);
        previous = current;
        previousLight = light;
        goal = next;
        goalLight = Qt.point(direction, brightness);
        fraction = duration > 0 ? 0 : 1;
        if (duration > 0) {
            transition.duration = duration;
            transition.easing.bezierCurve = slow ? Theme.easeCoverPressure : Theme.easeEmphasized;
            transition.start();
        }
    }
    function reset(immediate: bool): void {
        if (!tracking && !immediate)
            return;
        tracking = false;
        pressed = false;
        followAt = 0;
        // Fade at the displayed direction even if an earlier turn was interrupted.
        retarget(Qt.vector4d(0, 0, 0, 1), angle, 0, immediate ? 0 : Theme.coverReleaseDuration, false, true);
    }
    function updatePointer(position: point, down: bool): void {
        if (!live || position.x < 0 || position.x > width || position.y < 0 || position.y > height) {
            reset(!live);
            return;
        }
        const entered = !tracking;
        const sameGesture = tracking && down === pressed;
        const now = Date.now();
        if (entered || down !== pressed)
            followAt = now + (down ? Theme.coverPressDuration : entered ? Theme.panelDuration : 0);
        tracking = true;
        pressed = down;
        const tilt = liftOnHover ? (down ? 15 : 11) : (down ? 12 : 7);
        const x = (position.x / width * 2 - 1) * tilt;
        const y = (position.y / height * 2 - 1) * tilt;
        // Qt may replay hover when the child transform changes under a
        // stationary pointer. Never restart the animation for that same pose.
        if (!entered && Math.abs(goal.x - x) < 0.0001 && Math.abs(goal.y - y) < 0.0001 && goal.z === (down ? 16 : 12))
            return;
        const power = Math.min(1, Math.hypot(x, y) / 12);
        let direction = angle;
        if (power > 0.02) {
            const delta = Math.atan2(y, x) * 180 / Math.PI - angle;
            direction += ((delta % 360 + 540) % 360) - 180;
        }
        if (externalPointer) {
            // A continuous sweep must not keep restarting the entrance.
            // Let depth finish on its own clock while the light and tilt
            // track each new pointer sample, including direction reversals.
            const scale = liftOnHover ? (down ? 1 : 1.15) : (down ? .965 : .97);
            const next = Qt.vector4d(x, y, down ? 16 : 12, scale);
            const light = liftOnHover ? .26 + .74 * power : power;
            if (sameGesture) {
                goal = next;
                goalLight = Qt.point(direction, light);
            } else {
                retarget(next, direction, light, down ? Theme.fastDuration : Theme.normalDuration, false, entered);
            }
            return;
        }
        const slow = now < followAt;
        retarget(Qt.vector4d(x, y, down ? 16 : 12, down ? 0.965 : 0.97), direction, power, slow ? down ? Theme.coverPressDuration : Theme.panelDuration : Theme.fastDuration, slow, entered);
    }
    onLiveChanged: {
        if (!live) {
            if (tracking || transition.running || pose.z !== 0)
                reset(true);
        } else if (hover.hovered && !mousePress.active) {
            updatePointer(hover.point.position, false);
        }
    }
    NumberAnimation {
        id: transition
        target: slot
        property: "fraction"
        to: 1
        easing.type: Easing.BezierSpline
    }
    HoverHandler {
        id: hover
        // The wall supplies coordinates from its stationary viewport.
        // A standalone cover uses its own fixed hit area.
        enabled: !slot.externalPointer && slot.interactive && slot.visible
        acceptedDevices: PointerDevice.Mouse
        onHoveredChanged: {
            if (hovered && slot.live)
                slot.updatePointer(point.position, (point.pressedButtons & Qt.LeftButton) !== 0);
            else if (slot.tracking)
                slot.reset(!slot.live);
        }
        onPointChanged: if (slot.live && hovered && !mousePress.active)
            slot.updatePointer(point.position, (point.pressedButtons & Qt.LeftButton) !== 0)
    }
    PointHandler {
        id: mousePress
        enabled: !slot.externalPointer && slot.live
        acceptedDevices: PointerDevice.Mouse
        acceptedButtons: Qt.LeftButton
        onActiveChanged: {
            if (active)
                slot.updatePointer(point.position, true);
            else if (hover.hovered && slot.live)
                slot.updatePointer(hover.point.position, false);
            else
                slot.reset(!slot.live);
        }
        onPointChanged: if (active)
            slot.updatePointer(point.position, true)
        onCanceled: slot.reset(!slot.live)
    }
}
