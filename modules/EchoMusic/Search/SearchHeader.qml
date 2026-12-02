pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Theme
import EchoMusic.Search

Item {
    id: header
    required property string keyword
    implicitHeight: heading.y + heading.height + 12
    Text {
        id: heading
        x: Theme.pageHorizontalInset
        y: 16
        width: parent.width - Theme.pageHorizontalInset * 2
        text: header.keyword.length ? qsTr("搜索「%1」").arg(header.keyword) : qsTr("搜索")

        textFormat: Text.PlainText
        color: Theme.text
        font: Theme.font(22, Theme.semiboldWeight)
        Accessible.role: Accessible.Heading
        Accessible.name: text
        wrapMode: Text.Wrap
    }
}
