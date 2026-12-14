import QtQuick

FrameAnimation {
    id: clock
    required property int fps
    signal tick(real elapsed)
    readonly property real interval: clock.fps > 0 ? 1 / clock.fps : 0
    property real accumulated: 0
    onRunningChanged: accumulated = 0
    onIntervalChanged: accumulated = 0
    onTriggered: {
        const elapsed = Math.min(frameTime, .1);
        if (interval === 0) {
            tick(elapsed);
            return;
        }
        // Allow small vsync jitter and carry the remainder, including early
        // ticks. A delayed frame advances time once without catch-up draws.
        accumulated += elapsed;
        const steps = Math.floor((accumulated + .0005) / interval);
        if (steps > 0) {
            tick(steps * interval);
            accumulated -= steps * interval;
        }
    }
}
