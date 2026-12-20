pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoSlider {
    id: slider
    // Volume fills up to the reference and then shows extra gain. A balance
    // slider starts at the reference and fills towards either endpoint.
    required property real referenceValue
    property bool bipolar: false
    property color gainColor: colors.accent
    readonly property real referencePosition: (referenceValue - from) / (to - from)
    readonly property real visualReference: mirrored ? 1 - referencePosition : referencePosition
    readonly property real referenceX: leftPadding + handle.width / 2 + visualReference * Math.max(0, availableWidth - handle.width)
    Layout.fillWidth: true
    Layout.topMargin: 14
    Layout.preferredHeight: 24
    padding: 0
    background: Item {
        id: track
        x: slider.leftPadding + slider.handle.width / 2
        y: slider.topPadding + (slider.availableHeight - height) / 2
        width: Math.max(0, slider.availableWidth - slider.handle.width)
        height: 4
        readonly property real start: slider.bipolar ? slider.visualReference : slider.mirrored ? 1 : 0
        readonly property real end: slider.bipolar || slider.value <= slider.referenceValue ? slider.visualPosition : slider.visualReference
        Rectangle {
            anchors.fill: parent
            radius: 2
            color: Theme.withAlpha(slider.colors.text, .12)
        }
        Rectangle {
            x: Math.min(track.start, track.end) * track.width
            width: Math.abs(track.end - track.start) * track.width
            height: parent.height
            radius: 2
            color: slider.colors.accent
        }
        Rectangle {
            visible: !slider.bipolar && slider.referenceValue < slider.to
            x: slider.mirrored ? 0 : slider.visualReference * track.width
            width: track.width * (1 - slider.referencePosition)
            height: parent.height
            radius: 2
            color: Theme.withAlpha(slider.gainColor, .14)
            Rectangle {
                objectName: "playbackVolumeGainTrack"
                visible: slider.value > slider.referenceValue
                width: Math.max(0, slider.position - slider.referencePosition) * track.width
                x: slider.mirrored ? parent.width - width : 0
                height: parent.height
                radius: 2
                color: slider.gainColor
            }
        }
        EchoDivider {
            visible: slider.referenceValue < slider.to
            x: slider.visualReference * track.width
            y: -2
            height: 8
            orientation: Qt.Vertical
            lineColor: slider.colors.secondaryText
        }
    }
}
