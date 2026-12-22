pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: header
    required property string keyword
    property string objectNamePrefix: ""
    property bool showPlay: false
    property bool pinned: false
    property bool playable: false
    signal playRequested
    implicitHeight: Math.max(heading.implicitHeight, showPlay ? play.implicitHeight : 0) + 28
    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.pageHorizontalInset
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12
        Text {
            id: heading
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: header.keyword.length ? qsTr("搜索「%1」").arg(header.keyword) : qsTr("搜索")
            textFormat: Text.PlainText
            color: Theme.text
            font: Theme.font(22, Theme.semiboldWeight)
            Accessible.role: Accessible.Heading
            Accessible.name: text
            wrapMode: header.showPlay ? Text.NoWrap : Text.Wrap
            elide: header.showPlay ? Text.ElideRight : Text.ElideNone
            EchoToolTip {
                parent: heading
                requestedVisible: heading.truncated && hover.hovered
                text: heading.text
            }
            HoverHandler {
                id: hover
            }
        }
        EchoSoftButton {
            id: play
            objectName: header.objectNamePrefix + "searchPlayAll"
            plain: header.pinned
            hoverBackground: true
            visible: header.showPlay
            display: header.width < 460 ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
            text: qsTr("播放")
            glyph: "play"
            accent: true
            enabled: header.playable
            onClicked: header.playRequested()
        }
    }
}
