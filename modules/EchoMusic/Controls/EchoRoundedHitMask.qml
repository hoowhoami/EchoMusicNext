pragma ComponentBehavior: Bound
import QtQuick

// Bounds are in the target's resting coordinates, independent of any lift.
// A poster also owns its caption. Inline artwork only cuts out its corners.
QtObject {
    required property Item target
    required property real radius
    property rect bounds: Qt.rect(0, 0, target.width, target.height)
    property Item caption
    property bool includeSurroundings: false
    function contains(position: point): bool {
        if (position.x < 0 || position.y < 0 || position.x >= target.width || position.y >= target.height)
            return false;
        const x = position.x - bounds.x;
        const y = position.y - bounds.y;
        const w = bounds.width;
        const h = bounds.height;
        if (x < 0 || y < 0 || x >= w || y >= h)
            return includeSurroundings || (caption !== null && caption.contains(caption.mapFromItem(target, position)));
        const r = Math.max(0, Math.min(radius, w / 2, h / 2));
        const dx = Math.max(0, r - Math.min(x, w - x));
        const dy = Math.max(0, r - Math.min(y, h - y));
        return dx * dx + dy * dy <= r * r;
    }
}
