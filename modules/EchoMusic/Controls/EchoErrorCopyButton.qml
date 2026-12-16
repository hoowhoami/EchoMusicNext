pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls

EchoSoftButton {
    required property string details
    property bool compact: false
    text: qsTr("复制详情")
    glyph: "copy"
    glyphSize: 14
    display: compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
    enabled: details.length > 0
    onClicked: EchoErrorReport.copy(details)
}
