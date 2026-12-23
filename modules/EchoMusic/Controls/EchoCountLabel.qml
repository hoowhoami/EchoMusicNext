pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

EchoTextTagRow {
    id: label
    // Only surfaces without a count field opt out. Unknown values keep their space.
    property bool countEnabled: true
    // A fixed-width button can limit the slot at large font sizes. Depend on
    // the unelided title, never the current number or the allocated text box.
    property real availableWidth: Infinity
    property var count: undefined
    required property string badgeName
    readonly property real titleCenter: textBox.width / 2
    textTagSpacing: countEnabled ? 3 : spacing
    wrapTags: false

    // In a centered button, center the title and one digit when space allows.
    // Keep room for all four digits without moving the title as the value changes.
    function centerOffset(freeWidth: real): real {
        return countEnabled ? Math.max(0, Math.min(freeWidth, slot.width * 0.75)) / 2 : 0;
    }

    // Keep the same slot even when the count is absent or still loading.
    Item {
        id: slot
        visible: label.countEnabled
        implicitWidth: {
            const room = Math.floor(label.availableWidth - label.naturalTextWidth - label.textTagSpacing);
            return Math.min(Theme.inlineCountWidth, Math.max(Math.ceil(Theme.inlineCountWidth / 4), room));
        }
        implicitHeight: 18
        EchoBadge {
            objectName: label.badgeName
            count: label.count
            visible: count !== undefined && count !== null && count !== ""
            plain: true
            font: Theme.inlineCountMetrics.font
            foreground: label.color
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: -1
            anchors.alignWhenCentered: false
            transformOrigin: Item.Left
            scale: Math.min(1, slot.width / Math.max(1, width))
        }
    }
}
