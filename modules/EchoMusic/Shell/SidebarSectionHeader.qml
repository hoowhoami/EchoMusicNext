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
    property Component actions: null
    signal editRequested(Item trigger)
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
            glyph: header.collapsible ? header.groupCollapsed ? "chevron-right" : "chevron-down" : ""
            glyphSize: 10
            glyphAfterText: true
            spacing: 6
            horizontalAlignment: Qt.AlignLeft
            color: header.visualFocus ? Theme.accentText : header.rowHovered ? Theme.text : Theme.secondaryText
            font: Theme.font(11, Theme.semiboldWeight)
        }
        Loader {
            Layout.preferredWidth: implicitWidth
            Layout.preferredHeight: 24
            visible: active
            active: header.actions !== null
            sourceComponent: header.actions
        }
        EchoIconButton {
            id: editAction
            objectName: "sidebarGroupEdit-" + header.groupKey
            visible: header.editable && header.groupKey.length > 0
            opacity: header.groupKey === "shortcuts" || header.rowHovered || header.visualFocus || editAction.visualFocus ? 1 : 0
            implicitWidth: 24
            implicitHeight: 24
            padding: header.groupKey === "shortcuts" ? 6 : 5
            glyph: header.groupKey === "shortcuts" ? "plus" : "edit"
            text: header.groupKey === "shortcuts" ? qsTr("添加常用功能") : qsTr("编辑%1分组").arg(header.text)
            onClicked: header.editRequested(editAction)
        }
    }
    background: null
}
