pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playback

// Keep the layout and hit area stationary even when the artwork recedes.
Item {
    id: slot
    required property bool interactive
    readonly property bool live: interactive && enabled && visible && width > 0 && height > 0 && Theme.store.motionEnabled && Window.window !== null && Window.window.active && Window.window.visibility !== Window.Minimized
    // A centred hover has no tilt, but still catches the light.
    property real glare: 0
    NumberAnimation on glare {
        id: fade
        running: false
        duration: Theme.coverPressDuration
    }
    onTrackingChanged: {
        if (live) {
            fade.to = tracking ? 1 : 0;
            fade.restart();
        }
    }
    readonly property bool glassSupported: GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null
    property bool tracking: false
    property bool pressed: false
    property real fraction: 1
    property vector4d previous: Qt.vector4d(0, 0, 0, 1)
    property vector4d goal: Qt.vector4d(0, 0, 0, 1)
    readonly property vector4d pose: previous.times(1 - fraction).plus(goal.times(fraction))
    readonly property real pressure: pose.z / 12
    readonly property matrix4x4 surfaceMatrix: {
        const result = Qt.matrix4x4();
        if (pose.z === 0)
            return result;
        result.translate(Qt.vector3d(width / 2, height / 2, 0));
        const perspective = Qt.matrix4x4();
        perspective.m43 = -1 / 900;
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
    function retarget(next: vector4d, duration: int, slow: bool): void {
        transition.stop();
        const current = pose;
        previous = current;
        goal = next;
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
        // Fade at the displayed direction even if an earlier turn was interrupted.
        retarget(Qt.vector4d(0, 0, 0, 1), immediate ? 0 : Theme.coverReleaseDuration, false);
    }
    function updatePointer(position: point, down: bool): void {
        if (!live || position.x < 0 || position.x > width || position.y < 0 || position.y > height) {
            reset(!live);
            return;
        }
        const entered = !tracking;
        const phaseChanged = entered || down !== pressed;
        tracking = true;
        pressed = down;
        const tilt = down ? 12 : 7;
        const x = (position.x / width * 2 - 1) * tilt;
        const y = (position.y / height * 2 - 1) * tilt;
        const next = Qt.vector4d(x, y, down ? 16 : 12, down ? 0.965 : 0.97);
        // A mouse can deliver several samples per rendered frame. Restarting
        // the animation for each sample can keep its progress at zero.
        if (!phaseChanged) {
            goal = next;
            return;
        }
        retarget(next, down ? Theme.coverPressDuration : entered ? Theme.panelDuration : Theme.fastDuration, down || entered);
    }
    onLiveChanged: {
        if (!live) {
            // A material disabled mid-fade must not carry its light into the next mount.
            fade.stop();
            glare = 0;
            if (tracking || transition.running || pose.z !== 0)
                reset(true);
        } else {
            updatePointer(cursor.location, cursor.held);
        }
    }
    NumberAnimation {
        id: transition
        target: slot
        property: "fraction"
        to: 1
        easing.type: Easing.BezierSpline
    }
    // The release can go to another window or a closing popup. Observe
    // current button state without taking a grab that needs that release.
    PhotoWallPointer {
        id: cursor
        anchors.fill: parent
        enabled: slot.live
        onSampleChanged: if (slot.live)
            slot.updatePointer(location, held)
    }
}
