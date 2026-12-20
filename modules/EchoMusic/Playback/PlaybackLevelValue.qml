pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

RowLayout {
    id: readout
    required property int percent
    required property ThemeColors colors
    property alias valueName: numberLabel.objectName
    spacing: 3
    EchoTextTagRow {
        id: numberLabel
        Layout.alignment: Qt.AlignBaseline
        text: readout.percent.toString()
        font: Theme.font(26, Theme.regularWeight)
        color: readout.colors.text
        alignFontBaseline: true
        lineHeight: 34
    }
    EchoTextTagRow {
        Layout.alignment: Qt.AlignBaseline
        text: "%"
        font: Theme.font(11, Theme.regularWeight)
        color: readout.colors.secondaryText
        alignFontBaseline: true
        lineHeight: 17
    }
}
