pragma ComponentBehavior: Bound
import QtQuick

// A view-sized partition, independent of queue length. The centre reserves
// its own reading area. Splitting only the remaining space keeps every poster
// visible, even on the last page or when the queue contains just a few songs.
QtObject {
    id: layout
    required property real width
    required property real height
    required property int count
    required property bool expanded
    readonly property int capacity: Math.min(36, Math.max(4, 2 * Math.round(width * height / 72000)))
    property int focusIndex: -1
    readonly property var baseCells: partition(width, height, count, expanded)
    readonly property var cells: focusIndex < 0 ? baseCells : focus(baseCells, focusIndex)
    // Pin outer edges. Moving the two cut lines on each axis expands the
    // chosen poster and gives its neighbours exactly the remaining space.
    function focus(boxes: var, index: int): var {
        const selected = boxes[index];
        if (!selected || !width || !height)
            return boxes;
        const w = Math.max(selected.width, Math.round(width * .56));
        const h = Math.max(selected.height, Math.round(height * .70));
        const right = selected.x + selected.width;
        const bottom = selected.y + selected.height;
        const left = !selected.x ? 0 : right === width ? width - w : Math.round((width - w) / 2);
        const top = !selected.y ? 0 : bottom === height ? height - h : Math.round((height - h) / 2);
        return reshape(boxes, width, height, selected, Qt.rect(left, top, w, h));
    }
    function reshape(boxes: var, w: real, h: real, from: rect, to: rect): var {
        const result = [];
        for (const b of boxes) {
            const x1 = remap(b.x, w, from.x, from.x + from.width, to.x, to.x + to.width);
            const x2 = remap(b.x + b.width, w, from.x, from.x + from.width, to.x, to.x + to.width);
            const y1 = remap(b.y, h, from.y, from.y + from.height, to.y, to.y + to.height);
            const y2 = remap(b.y + b.height, h, from.y, from.y + from.height, to.y, to.y + to.height);
            result.push(Qt.rect(x1, y1, x2 - x1, y2 - y1));
        }
        return result;
    }
    function partition(w: real, h: real, n: int, reading: bool): var {
        const boxes = [];
        if (n < 1 || w <= 0 || h <= 0)
            return [Qt.rect(0, 0, Math.max(0, w), Math.max(0, h))];
        // The short window uses all the available height for lyrics.
        const framed = n >= 4 && h >= 460;
        const rw = n === 1 ? .66 : Math.max(.38, Math.min(.62, h / w * .85));
        const rh = framed ? .72 : 1;
        const x = n === 1 ? 0 : Math.round(w * (1 - rw) / 2);
        const y = Math.round(h * (1 - rh) / 2);
        const right = n === 1 ? Math.round(w * rw) : w - x;
        boxes.push(Qt.rect(x, y, right - x, h - 2 * y));
        if (x > 0)
            boxes.push(Qt.rect(0, 0, x, h));
        boxes.push(Qt.rect(right, 0, w - right, h));
        if (y > 0) {
            boxes.push(Qt.rect(x, 0, right - x, y));
            boxes.push(Qt.rect(x, h - y, right - x, y));
        }
        while (boxes.length <= n) {
            let best = 1;
            let score = 0;
            for (let j = 1; j < boxes.length; ++j) {
                const b = boxes[j];
                const size = b.width * b.height + .22 * Math.max(b.width, b.height) ** 2;
                if (size > score) {
                    best = j;
                    score = size;
                }
            }
            const b = boxes[best];
            const split = [.42, .55, .62, .5, .38][boxes.length % 5];
            if (b.width > b.height) {
                const cut = Math.round(b.width * split);
                boxes[best] = Qt.rect(b.x, b.y, cut, b.height);
                boxes.push(Qt.rect(b.x + cut, b.y, b.width - cut, b.height));
            } else {
                const cut = Math.round(b.height * split);
                boxes[best] = Qt.rect(b.x, b.y, b.width, cut);
                boxes.push(Qt.rect(b.x, b.y + cut, b.width, b.height - cut));
            }
        }
        if (!reading) {
            // Keep shared edges coincident throughout the interpolation.
            const left = n === 1 ? 0 : Math.round(w * .355);
            const end = n === 1 ? Math.round(w * .5) : w - left;
            const top = framed ? Math.round(h * .29) : 0;
            return reshape(boxes, w, h, boxes[0], Qt.rect(left, top, end - left, h - 2 * top));
        }
        return boxes;
    }
    function remap(pos: real, extent: real, start: real, end: real, a: real, b: real): real {
        if (pos < start)
            return Math.round(a * pos / start);
        if (pos > end)
            return Math.round(b + (extent - b) * (pos - end) / (extent - end));
        return Math.round(a + (b - a) * (pos - start) / Math.max(1, end - start));
    }
}
