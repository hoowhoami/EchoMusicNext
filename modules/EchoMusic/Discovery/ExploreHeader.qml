pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: header
    required property ExploreService service
    property string expandedFilter: ""
    signal pickRequested(string kind)
    implicitHeight: 136
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.pageHorizontalInset
        anchors.rightMargin: Theme.pageHorizontalInset
        spacing: 16
        Label {
            Layout.fillWidth: true
            text: qsTr("歌手推荐")
            font: Theme.spacedFont(24, Theme.semiboldWeight, -.6)
            color: Theme.text
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            EchoFilterButton {
                text: qsTr("性别: %1").arg(header.service.sexFilters.find(option => option.id === header.service.sex)?.label || qsTr("全部"))
                expanded: header.expandedFilter === "sex"
                onClicked: header.pickRequested("sex")
            }
            EchoFilterButton {
                text: qsTr("类型: %1").arg(header.service.typeFilters.find(option => option.id === header.service.artistType)?.label || qsTr("全部"))
                expanded: header.expandedFilter === "artistType"
                onClicked: header.pickRequested("artistType")
            }
            Item {
                Layout.fillWidth: true
            }
        }
    }
}
