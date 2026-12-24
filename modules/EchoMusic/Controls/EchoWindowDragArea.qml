pragma ComponentBehavior: Bound
import QtQuick

MouseArea {
    id: area
    signal menuRequested(point position)
    signal moveRequested
    signal doubleClickRequested
    // Disabled controls and the gaps inside a control group remain client input.
    property list<Item> excludedItems: []
    property point pressPosition
    property bool moveStarted: false
    // Fullscreen is a fixed presentation. Do not generate system move or
    // double-click restore requests from any host caption surface.
    enabled: area.Window.window !== null && area.Window.window.visibility !== Window.FullScreen
    acceptedButtons: Qt.platform.os === "windows" || Qt.platform.os === "linux" ? Qt.LeftButton | Qt.RightButton : Qt.LeftButton
    onMenuRequested: position => EchoWindowCaption.showMenu(area, position)
    onPressed: mouse => {
        for (const item of excludedItems) {
            if (!item || !item.visible)
                continue;
            const point = mapToItem(item, mouse.x, mouse.y);
            if (point.x >= 0 && point.y >= 0 && point.x < item.width && point.y < item.height) {
                mouse.accepted = false;
                return;
            }
        }
        if (mouse.button === Qt.RightButton) {
            if (EchoWindowCaption.menuOnPress)
                menuRequested(Qt.point(mouse.x, mouse.y));
            return;
        }
        pressPosition = mapToItem(null, mouse.x, mouse.y);
        moveStarted = false;
    // Starting a modal move on press turns small click jitter into window
    // motion. All platforms wait for a deliberate drag, preserving clicks.
    }
    onPositionChanged: mouse => {
        if (!(pressedButtons & Qt.LeftButton) || moveStarted)
            return;
        const position = mapToItem(null, mouse.x, mouse.y);
        const distance = Math.hypot(position.x - pressPosition.x, position.y - pressPosition.y);
        if (distance >= EchoPageScrollMetrics.startDragDistance) {
            moveStarted = true;
            moveRequested();
        }
    }
    onClicked: mouse => {
        if (mouse.button === Qt.RightButton && !EchoWindowCaption.menuOnPress)
            menuRequested(Qt.point(mouse.x, mouse.y));
    }
    onDoubleClicked: mouse => {
        if (mouse.button === Qt.LeftButton)
            doubleClickRequested();
    }
}
