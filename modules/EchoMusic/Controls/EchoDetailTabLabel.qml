pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme

EchoTextTagRow {
    id: label
    property var count: undefined
    required property string badgeName
    readonly property real titleCenter: textBox.width / 2
    spacing: 3
    wrapTags: false

    // Keep the same slot even when the count is absent or still loading.
    Item {
        id: slot
        implicitWidth: Theme.detailTabCountWidth
        implicitHeight: 18
        EchoBadge {
            objectName: label.badgeName
            count: label.count
            visible: count !== undefined && count !== null && count !== ""
            plain: true
            font: Theme.detailTabCountMetrics.font
            foreground: label.color
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: -1
            anchors.alignWhenCentered: false
            transformOrigin: Item.Left
            scale: Math.min(1, slot.width / Math.max(1, width))
        }
    }
}
