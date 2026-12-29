pragma ComponentBehavior: Bound
import QtQuick

// Qt Quick's containmentMask receives points in the target's local coordinates.
// Test against the same clamped corner radius as Rectangle, without a visual mask.
QtObject {
    required property Item target
    required property real radius
    function contains(position: point): bool {
        const w = target.width;
        const h = target.height;
        if (position.x < 0 || position.y < 0 || position.x >= w || position.y >= h)
            return false;
        const r = Math.max(0, Math.min(radius, w / 2, h / 2));
        const dx = Math.max(0, r - Math.min(position.x, w - position.x));
        const dy = Math.max(0, r - Math.min(position.y, h - position.y));
        return dx * dx + dy * dy <= r * r;
    }
}
