pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

GridLayout {
    id: field
    required property string title
    required property real value
    property real minimum: 0
    property real maximum: 100
    property real step: 1
    signal moved(real nextValue)
    property bool stacked: false
    columns: stacked ? 2 : 3
    columnSpacing: 12
    rowSpacing: 4
    Label {
        text: field.title
        color: Theme.floatingText
        font: Theme.font(14, Theme.semiboldWeight)
        Layout.row: 0
        Layout.column: 0
        Layout.fillWidth: field.stacked
        Layout.preferredWidth: Math.max(104, implicitWidth)
    }
    EchoSlider {
        objectName: "themeRangeSlider"
        Layout.row: field.stacked ? 1 : 0
        Layout.column: field.stacked ? 0 : 1
        Layout.columnSpan: field.stacked ? 2 : 1
        Layout.fillWidth: true
        colors: Theme.floating
        from: field.minimum
        to: field.maximum
        stepSize: field.step
        value: field.value
        Accessible.name: field.title
        onMoved: field.moved(value)
    }
    Label {
        text: Math.round(field.value) + "%"
        color: Theme.floatingSecondaryText
        font: Theme.font(12, Theme.regularWeight)
        Layout.row: 0
        Layout.column: field.stacked ? 1 : 2
        Layout.preferredWidth: 44
        horizontalAlignment: Text.AlignRight
    }
}
