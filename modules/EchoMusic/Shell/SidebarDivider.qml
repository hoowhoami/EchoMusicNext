pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

Item {
    id: divider
    required property ShellSettings settings
    objectName: "sidebarBoundary"
    EchoDivider {
        objectName: "sidebarSeparatorLine"
        anchors.horizontalCenter: parent.horizontalCenter
        height: parent.height
        orientation: Qt.Vertical
        lineColor: Theme.subtleBorder
    }
    EchoActionButton {
        id: toggle
        objectName: "sidebarCollapseTrigger"
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: 64
        padding: 0
        hoverEnabled: true
        text: divider.settings.sidebarCollapsed ? qsTr("展开侧栏") : qsTr("折叠侧栏")
        Accessible.name: text
        onClicked: divider.settings.toggleSidebar()
        contentItem: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 3
                height: 32
                radius: 1.5
                color: Theme.secondaryText
                opacity: .25
                visible: !toggle.hovered && !toggle.visualFocus
            }
            EchoIcon {
                anchors.centerIn: parent
                width: 12
                height: 12
                name: divider.settings.sidebarCollapsed ? "chevron-right" : "chevron-left"
                color: Theme.secondaryText
                visible: toggle.hovered || toggle.visualFocus
            }
        }
        background: Rectangle {
            radius: Theme.detailRadius
            color: toggle.hovered || toggle.visualFocus ? Theme.hover : "transparent"
        }
        EchoToolTip {
            parent: toggle
            text: toggle.text
            requestedVisible: toggle.hovered
        }
    }
}
