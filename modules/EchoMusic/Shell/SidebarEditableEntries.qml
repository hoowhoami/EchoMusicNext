pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

EchoBoundedListView {
    id: entries
    required property SidebarLayoutModel layout
    property string sectionKey: ""
    property bool groupOrder: false
    property bool reorderable: true
    property bool resourceActive: true
    readonly property real rowRightInset: groupOrder ? 0 : scrollBar.width
    property Popup surface: null
    readonly property var lifetime: ({
            active: true
        })
    Component.onDestruction: lifetime.active = false
    maximumViewportHeight: 240
    clip: true
    reuseItems: true
    cacheBuffer: 40
    spacing: 3
    interactive: !controller.busy
    function moveEntry(key: string, target: string, after: bool): void {
        if (groupOrder)
            layout.moveGroupBefore(key, target, after);
        else if (sectionKey === "shortcuts")
            layout.moveShortcutBefore(key, target, after);
        else
            layout.moveBefore(key, target, after);
    }
    function toggleEntry(key: string, index: int, keyboard: bool): void {
        if (groupOrder)
            layout.toggleGroup(key);
        else if (sectionKey === "shortcuts")
            layout.toggleShortcut(key);
        else
            layout.toggleHidden(key);
        if (keyboard)
            focusEntry(index, "");
    }
    function focusEntry(index: int, key: string): void {
        const guard = lifetime;
        Qt.callLater(() => {
            if (!guard.active || !resourceActive || (surface && !surface.opened))
                return;
            forceLayout();
            const next = Math.min(index, count - 1);
            if (next < 0)
                return;
            currentIndex = next;
            positionViewAtIndex(next, ListView.Contain);
            const row = itemAtIndex(next) as EchoReorderRow;
            if (row && (!key.length || controller.snapshotForRow(row).key === key) && row.presentation.children.length)
                row.presentation.children[0].forceActiveFocus(Qt.TabFocusReason);
        });
    }
    ScrollBar.vertical: EchoPopupScrollBar {
        id: scrollBar
        surface: entries.surface
        view: entries
        surfaceEdge: entries.groupOrder
        resourceActive: entries.resourceActive
    }
    property EchoListReorder reorderController: EchoListReorder {
        id: controller
        objectName: entries.groupOrder ? "sidebarGroupReorder" : "sidebarMenuReorder-" + entries.sectionKey
        parent: entries
        view: entries
        sourceModel: entries.model
        rowHeight: 40
        // Keep the scrollbar slot, row inset and action outside the drag region.
        handleRight: entries.rowRightInset + 10 + 28
        blocked: !entries.reorderable
        resourceActive: entries.resourceActive
        snapshotForRow: row => row.modelData
        onStarted: index => entries.currentIndex = index
        onMoveRequested: (from, to) => {
            const target = entries.itemAtIndex(to);
            if (target)
                entries.moveEntry(snapshot.key, snapshotForRow(target).key, from < to);
        }
        dragContent: Component {
            SidebarLayoutEntry {
                objectName: "sidebarMenuDragCard"
                width: parent.width
                height: parent.height
                entryData: controller.snapshot || ({})
                interactive: false
                lifted: true
                resourceActive: entries.resourceActive
            }
        }
    }
    delegate: EchoReorderRow {
        id: row
        width: Math.max(0, entries.width - entries.rowRightInset)
        required property var rowData
        readonly property var modelData: entries.groupOrder ? Object.assign({}, rowData, {
            groupEntry: true
        }) : rowData
        objectName: entries.groupOrder ? "sidebarEditorGroup-" + modelData.key : "sidebarEditorItem-" + modelData.key
        reorder: entries.reorderController
        SidebarLayoutEntry {
            width: row.width
            height: row.height
            entryData: row.modelData
            resourceActive: entries.resourceActive && row.contentActive
            interactive: !controller.busy
            reorderable: entries.reorderable
            onVisibilityRequested: keyboard => entries.toggleEntry(row.modelData.key, row.index, keyboard)
            onMoveRequested: delta => {
                entries.currentIndex = row.index;
                const destination = row.index + delta;
                const target = entries.itemAtIndex(destination);
                if (target) {
                    const key = row.modelData.key;
                    entries.moveEntry(key, controller.snapshotForRow(target).key, delta > 0);
                    // Qt may focus the row taking the old current index while
                    // it polishes a move. Keep keyboard input on the moved row.
                    entries.focusEntry(destination, key);
                }
            }
        }
    }
}
