pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoActionButton {
    id: header
    property bool groupCollapsed: false
    property bool collapsible: true
    property bool editable: true
    property real collapseProgress: 0
    property string groupKey: ""
    readonly property bool rowHovered: hovered || editAction.hovered
    signal editRequested
    objectName: "sidebarGroupHeader"
    implicitHeight: Theme.sidebarSectionHeight * (1 - collapseProgress)
    padding: 0
    leftPadding: Theme.sidebarRowPadding
    rightPadding: Theme.sidebarRowPadding
    hoverEnabled: true
    opacity: Math.max(0, 1 - 2 * collapseProgress)
    visible: collapseProgress < 1
    Accessible.name: collapsible ? (groupCollapsed ? qsTr("展开%1") : qsTr("收起%1")).arg(text) : text
    contentItem: RowLayout {
        spacing: 6
        EchoButtonContent {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: header.text
            labelObjectName: "sidebarGroupLabel"
            glyphSize: 10
            glyphSlotWidth: Theme.sidebarLeadingWidth
            glyphContent: Component {
                Item {
                    EchoIcon {
                        anchors.centerIn: parent
                        width: 10
                        height: 10
                        visible: header.collapsible
                        name: header.groupCollapsed ? "chevron-right" : "chevron-down"
                        color: header.rowHovered ? Theme.text : Theme.secondaryText
                    }
                }
            }
            spacing: Theme.sidebarLeadingGap
            horizontalAlignment: Qt.AlignLeft
            color: header.rowHovered ? Theme.text : Theme.secondaryText
            font: Theme.font(11, Theme.semiboldWeight)
        }
        EchoIconButton {
            id: editAction
            objectName: "sidebarGroupEdit-" + header.groupKey
            visible: header.editable && header.groupKey.length > 0
            opacity: header.rowHovered || header.visualFocus || editAction.visualFocus ? 1 : 0
            implicitWidth: 24
            implicitHeight: 24
            padding: 5
            glyph: "edit"
            hoverBackground: false
            foreground: header.rowHovered ? Theme.text : Theme.secondaryText
            text: qsTr("编辑%1分组").arg(header.text)
            onClicked: header.editRequested()
        }
    }
    background: Rectangle {
        objectName: "sidebarGroupHoverSurface"
        radius: Theme.itemRadius
        color: header.rowHovered || header.visualFocus || editAction.visualFocus ? Theme.rowHover : "transparent"
    }
}
