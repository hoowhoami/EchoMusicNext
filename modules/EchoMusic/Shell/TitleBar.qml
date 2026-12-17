pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell

EchoUiPartHost {
    id: bar
    property EchoGlassSurface glassBackdrop: null
    partRole: "shell.titlebar"
    partKey: "shell.titlebar"
    required property RouteController router
    required property WindowController windowService
    required property Window window
    required property real uiScale
    required property ShellController controller
    required property ShellSettings settings
    signal focusSearchRequested
    readonly property real captionHeight: Math.max(Theme.titlebarHeight, 35 / uiScale)
    readonly property bool stacked: width < 332 + windowActions.implicitWidth
    implicitHeight: captionHeight + (stacked ? 40 : 0)
    // Feature-owned search UI is composed by App, not imported into Shell.
    required property Component searchControl
    readonly property Item searchItem: searchLoader.item as Item
    function focusSearch() {
        focusSearchRequested();
    }
    function updateCapacity() {
        // Use the fixed nav/window budget, never the current toolbar count.
        // Measuring the growing toolbar would make capacity oscillate.
        const fixed = 350 + windowActions.implicitWidth + 34 + 12 + 4 + 64;
        controller.titlebarActions.setCapacity(ShellActionModel.Toolbar, stacked ? 0 : Math.max(0, Math.floor((width - 28 - fixed) / 38)));
    }
    onWidthChanged: updateCapacity()
    Component.onCompleted: updateCapacity()
    // Controls, disabled entries, inter-button gaps and the vertical padding
    // are client input. Only the explicit empty caption below starts a move.
    MouseArea {
        objectName: "titlebarInputGuard"
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }
    EchoUiRow {
        partRole: "layout.titlebar"
        partKey: "row1"
        anchors.left: parent.left
        anchors.right: parent.right
        height: bar.captionHeight
        anchors.leftMargin: 16
        anchors.rightMargin: 12
        spacing: 4
        Item {
            Layout.preferredWidth: bar.stacked ? 0 : 350
            Layout.maximumWidth: Layout.preferredWidth
            Layout.minimumWidth: bar.stacked ? 0 : 210
            Layout.preferredHeight: bar.captionHeight
            Layout.fillWidth: true
            EchoGlassButton {
                id: navigationGroup
                objectName: "titleNavigationGlassGroup"
                x: navigation.x + back.x
                y: navigation.y + back.y
                width: reload.x + reload.width - back.x
                height: back.height
                buttonGroup: true
                backdrop: bar.glassBackdrop
            }
            // Keep the focused editor and its popup anchor alive when wrapping.
            EchoUiRow {
                id: navigation
                partRole: "layout.titlebar"
                partKey: "navigation"
                y: bar.stacked ? bar.captionHeight : 0
                width: bar.stacked ? bar.width - 28 : parent.width
                height: bar.stacked ? 40 : bar.captionHeight
                spacing: 4
                EchoIconButton {
                    id: back
                    glassBackdrop: bar.glassBackdrop
                    hoverWhenDisabled: true
                    sharedGlass: navigationGroup.active
                    objectName: "titlebarBackAction"
                    glyph: "chevron-left"
                    text: qsTr("后退")
                    enabled: bar.router.canGoBack
                    onClicked: bar.router.back()
                    padding: 6
                }
                EchoIconButton {
                    glassBackdrop: bar.glassBackdrop
                    hoverWhenDisabled: true
                    sharedGlass: navigationGroup.active
                    objectName: "titlebarForwardAction"
                    glyph: "chevron-right"
                    text: qsTr("前进")
                    enabled: bar.router.canGoForward
                    onClicked: bar.router.forward()
                    padding: 6
                }
                EchoIconButton {
                    id: reload
                    glassBackdrop: bar.glassBackdrop
                    hoverWhenDisabled: true
                    sharedGlass: navigationGroup.active
                    glyph: "refresh"
                    text: qsTr("刷新")
                    onClicked: bar.router.refresh()
                }
                Loader {
                    id: searchLoader
                    Layout.fillWidth: true
                    Layout.minimumWidth: 80
                    Layout.maximumWidth: bar.stacked ? Infinity : 220
                    Layout.preferredHeight: implicitHeight
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    sourceComponent: bar.searchControl
                }
            }
        }
        ListView {
            id: toolbar
            EchoGlassButton {
                id: toolbarGroup
                objectName: "titleToolbarGlassGroup"
                z: -1
                width: toolbar.count * 38 - toolbar.spacing
                height: toolbar.height
                presented: toolbar.count > 1
                buttonGroup: true
                backdrop: bar.glassBackdrop
            }
            objectName: "titlebarToolbar"
            visible: !bar.stacked && count > 0
            Layout.preferredWidth: count * 38
            Layout.preferredHeight: 34
            orientation: ListView.Horizontal
            interactive: false
            reuseItems: true
            EchoViewPoolGuard {
                targetView: toolbar
            }
            cacheBuffer: 0
            spacing: 4
            model: ShellActionProjection {
                id: toolbarProjection
                actions: bar.controller.titlebarActions
                zone: ShellActionModel.Toolbar
            }
            property int reorderEpoch: 0
            readonly property var reorderLifetime: ({
                    active: true
                })
            Component.onDestruction: reorderLifetime.active = false
            readonly property bool motionActive: visible && bar.window.visible && bar.window.visibility !== Window.Minimized && Theme.store.motionEnabled
            onMotionActiveChanged: if (!motionActive) {
                moveAnimation.complete();
                displacedAnimation.complete();
            }
            move: Transition {
                enabled: toolbar.motionActive
                NumberAnimation {
                    id: moveAnimation
                    properties: "x,y"
                    duration: Theme.normalDuration
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: Theme.easeStandard
                }
            }
            moveDisplaced: Transition {
                enabled: toolbar.motionActive
                NumberAnimation {
                    id: displacedAnimation
                    properties: "x,y"
                    duration: Theme.normalDuration
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: Theme.easeStandard
                }
            }
            delegate: ShellActionButton {
                id: actionButton
                sharedGlass: toolbarGroup.active
                glassBackdrop: bar.glassBackdrop
                cursorShape: Qt.ArrowCursor
                actions: bar.controller.titlebarActions
                projection: ShellActionModel.Toolbar
                property bool pooled: false
                ListView.onPooled: pooled = true
                ListView.onReused: pooled = false
                visualContentActive: !pooled
                ShellActionDragHandle {
                    anchors.fill: parent
                    button: actionButton
                    actionKey: actionButton.actionKey
                    glyph: actionButton.glyph
                    foreground: actionButton.foreground
                    iconOpacity: actionButton.enabled ? 1 : actionButton.disabledOpacity
                    dragLayer: bar
                    resourceActive: !actionButton.pooled && toolbar.visible && bar.window.visible && bar.window.visibility !== Window.Minimized
                    onReorderStarted: key => {
                        toolbar.reorderEpoch++;
                        toolbarProjection.beginReorder(key);
                    }
                    onReorderMoved: position => {
                        const point = toolbar.mapFromItem(null, position.x, position.y);
                        toolbarProjection.previewReorder(Math.floor(point.x / 38));
                    }
                    onReorderReleased: position => {
                        const point = toolbar.mapFromItem(null, position.x, position.y);
                        const inside = point.x >= 0 && point.x <= toolbar.width && point.y >= 0 && point.y <= toolbar.height;
                        const epoch = toolbar.reorderEpoch;
                        const lifetime = toolbar.reorderLifetime;
                        Qt.callLater(() => {
                            if (lifetime.active && epoch === toolbar.reorderEpoch)
                                toolbarProjection.finishReorder(inside);
                        });
                    }
                    onReorderCanceled: {
                        const epoch = ++toolbar.reorderEpoch;
                        const lifetime = toolbar.reorderLifetime;
                        // Pool/removal notifications can arrive inside a model
                        // transaction; restore after that notification completes.
                        Qt.callLater(() => {
                            if (lifetime.active && epoch === toolbar.reorderEpoch) {
                                toolbarProjection.finishReorder(false);
                                // A hidden view does not get a render/polish turn.
                                // Apply its restored order before it is shown again.
                                toolbar.forceLayout();
                            }
                        });
                    }
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            EchoWindowDragArea {
                objectName: "titlebarWindowDragArea"
                anchors.fill: parent
                onMoveRequested: bar.windowService.startSystemMove()
                onDoubleClickRequested: bar.windowService.toggleMaximized()
            }
        }
        EchoIconButton {
            id: more
            glassBackdrop: bar.glassBackdrop
            hoverWhenDisabled: true
            objectName: "titlebarMoreAction"
            Layout.leftMargin: 12
            glyph: "dots"
            text: qsTr("更多")
            onClicked: moreMenuOwner.toggle()
        }
        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: 20
            Layout.leftMargin: 1.5
            Layout.rightMargin: 1.5
            color: Theme.border
        }
        WindowActions {
            id: windowActions
            glassBackdrop: bar.glassBackdrop
            objectName: "titlebarWindowActions"
            service: bar.windowService
            settings: bar.settings
            onImplicitWidthChanged: bar.updateCapacity()
        }
    }
    EchoPopupLoader {
        id: moreMenuOwner
        objectName: "titlebarMorePopupOwner"
        hostItem: bar
        sourceComponent: Component {
            TitleBarMorePopup {
                id: moreMenu
                anchorItem: more
                actions: bar.controller.titlebarActions
                uiScale: bar.uiScale
            }
        }
    }
    Connections {
        target: bar.router
        function onDismissOverlays() {
            moreMenuOwner.close();
        }
    }
}
