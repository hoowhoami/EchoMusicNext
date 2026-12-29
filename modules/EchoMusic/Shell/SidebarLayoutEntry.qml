pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Rectangle {
    id: entry
    containmentMask: EchoRoundedHitMask {
        target: entry
        radius: entry.radius
    }
    objectName: "sidebarEditorEntryContent"
    required property var entryData
    property bool resourceActive: true
    property bool interactive: true
    property bool lifted: false
    property bool reorderable: true
    signal visibilityRequested(bool keyboard)
    signal moveRequested(int delta)
    activeFocusOnTab: interactive
    Accessible.name: entryData.title || ""
    Keys.onShortcutOverride: event => {
        if (interactive && reorderable && (event.modifiers & Qt.AltModifier) && [Qt.Key_Up, Qt.Key_Down].includes(event.key))
            event.accepted = true;
    }
    Keys.onPressed: event => {
        if (interactive && reorderable && (event.modifiers & Qt.AltModifier) && [Qt.Key_Up, Qt.Key_Down].includes(event.key)) {
            moveRequested(event.key === Qt.Key_Up ? -1 : 1);
            event.accepted = true;
        }
    }
    height: 32
    radius: Theme.itemRadius
    color: lifted ? "transparent" : entryData.hidden ? Theme.withAlpha(Theme.floatingText, 0.03) : hover.hovered || activeFocus ? Theme.withAlpha(Theme.floatingText, 0.05) : "transparent"
    border.width: activeFocus ? 1 : 0
    border.color: Theme.floating.accent
    HoverHandler {
        id: hover
        enabled: entry.interactive
    }
    TapHandler {
        enabled: entry.interactive
        onTapped: entry.forceActiveFocus(Qt.MouseFocusReason)
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: 7
        Rectangle {
            Layout.preferredWidth: 26
            Layout.preferredHeight: 26
            radius: Theme.itemRadius
            color: Theme.withAlpha(Theme.floatingText, 0.05)
            EchoIcon {
                anchors.centerIn: parent
                width: 16
                height: 16
                visible: !entry.entryData.cover
                name: entry.entryData.glyph || ""
                color: Theme.iconMain
            }
            EchoCover {
                objectName: "sidebarEditorEntryCover"
                anchors.centerIn: parent
                width: 22
                height: 22
                visible: !!entry.entryData.cover
                source: entry.entryData.cover || ""
                resourceActive: entry.resourceActive
            }
        }
        EchoTextTagRow {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: entry.entryData.title || ""
            color: entry.entryData.hidden ? Theme.floatingSecondaryText : Theme.floatingText
            font: Theme.font(12.5, Theme.regularWeight)
            lineHeight: 18.75
            fillTextWidth: true
        }
        EchoIconButton {
            objectName: "sidebarVisibility-" + entry.entryData.key
            Layout.preferredWidth: 28
            Layout.preferredHeight: 28
            padding: 7
            glyph: entry.entryData.groupEntry || entry.entryData.visibilityOnly ? entry.entryData.hidden ? "eye-off" : "eye" : entry.entryData.hidden ? "plus" : "minus"
            text: entry.entryData.groupEntry ? entry.entryData.hidden ? qsTr("显示分组") : qsTr("隐藏分组") : entry.entryData.visibilityOnly ? (entry.entryData.hidden ? qsTr("显示%1") : qsTr("隐藏%1")).arg(entry.entryData.title) : entry.entryData.hidden ? qsTranslate("SidebarLayoutSection", "添加到侧栏") : qsTranslate("SidebarLayoutSection", "从侧栏移除")
            colors: Theme.floating
            enabled: entry.interactive && entry.entryData.removable !== false
            onClicked: entry.visibilityRequested(visualFocus)
            Keys.onPressed: event => {
                if ([Qt.Key_Return, Qt.Key_Enter].includes(event.key)) {
                    entry.visibilityRequested(true);
                    event.accepted = true;
                }
            }
        }
    }
}
