pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.Account
import EchoMusic.Library

EchoUiPartHost {
    id: sidebar
    property EchoGlassSurface glassBackdrop: null
    readonly property Flickable scrollView: sidebarScroll
    AppearanceHost {
        anchors.fill: parent
        entry: Theme.store.extensions.theme
        placement: "sidebar"
        z: 0
    }
    partRole: "shell.sidebar"
    partKey: "shell.sidebar"
    required property RouteController router
    required property ShellSettings settings
    required property real uiScale
    required property AccountController accountController
    required property LibraryController libraryController
    Binding {
        target: sidebar.settings.sidebarLayout
        property: "libraryController"
        value: sidebar.libraryController
    }
    Binding {
        target: sidebar.settings.sidebarLayout
        property: "railMode"
        value: sidebar.collapseProgress > 0
    }
    readonly property bool collapsed: settings.sidebarCollapsed
    // One reversible clock drives both the shell width and every internal slot.
    // Boolean mode changes are reserved for commands and endpoint visibility.
    property real resizeProgress: collapsed ? 1 : 0
    // Layouts polish width changes after the animation tick. Derive internal
    // presentation from the allocated width so it never runs a frame ahead.
    readonly property real collapseProgress: resizeScope.allowed ? Math.max(0, Math.min(1, (230 - width) / 150)) : resizeProgress
    readonly property bool resizing: resizeAnimation.running
    readonly property real expandedOpacity: Math.max(0, 1 - collapseProgress * 2)
    implicitWidth: 230 - 150 * Theme.sidebarPhase(resizeProgress, 0.35, 1)
    clip: true
    EchoMotionScope {
        id: resizeScope
        target: sidebar
        animations: [resizeAnimation]
    }
    Behavior on resizeProgress {
        enabled: resizeScope.allowed
        NumberAnimation {
            id: resizeAnimation
            duration: Theme.sidebarResizeDuration
            easing.type: Easing.Linear
        }
    }
    // Resizing reuses this content tree; replaying its entry fade would blank
    // every row on each toggle, including rapid reversals of the width motion.
    EchoEnter {
        id: contentEntry
        target: content
        duration: Theme.sidebarDuration
        curve: Theme.easeEmphasized
    }
    EchoPopupLoader {
        id: createDialogOwner
        objectName: "playlistCreateDialogOwner"
        hostItem: sidebar
        sourceComponent: Component {
            PlaylistCreateDialog {
                id: createDialog
                service: sidebar.libraryController
                uiScale: sidebar.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: importDialogOwner
        objectName: "playlistImportDialogOwner"
        hostItem: sidebar.Window.window ? sidebar.Window.window.contentItem : sidebar
        sourceComponent: Component {
            PlaylistImportDialog {
                id: importDialog
                service: sidebar.libraryController
                uiScale: sidebar.uiScale
            }
        }
    }
    Connections {
        target: sidebar.libraryController.importer
        function onShowRequested(): void {
            importDialogOwner.open({
                duplicateDraft: sidebar.libraryController.importer.duplicateName
            });
        }
        function onDuplicateConfirmationRequested(): void {
            importDialogOwner.open({
                duplicateDraft: sidebar.libraryController.importer.duplicateName
            });
        }
        function onAccountInvalidated(): void {
            importDialogOwner.close();
        }
    }
    Connections {
        target: sidebar.Window.window
        function onVisibilityChanged(): void {
            const window = sidebar.Window.window;
            const importer = sidebar.libraryController.importer;
            // The provider's pending question belongs to the service, even if
            // its UI was disposed while the window was hidden/minimized.
            if (window && window.visible && window.visibility !== Window.Minimized && importer.phase === PlaylistImportService.Preparing && importer.duplicateName.length)
                importDialogOwner.open({
                    duplicateDraft: importer.duplicateName
                });
        }
    }
    EchoPopupLoader {
        id: orderDialogOwner
        objectName: "playlistOrderDialogOwner"
        hostItem: sidebar
        sourceComponent: Component {
            PlaylistOrderDialog {
                id: orderDialog
                editor: sidebar.libraryController.order
                playlistTab: sidebar.libraryController.tab
                uiScale: sidebar.uiScale
            }
        }
    }
    EchoUiColumn {
        id: content
        partRole: "layout.sidebar"
        partKey: "content"
        objectName: "sidebarContent"
        anchors.fill: parent
        spacing: 0
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(46, 35 / sidebar.uiScale)
        }
        SidebarAccount {
            Layout.fillWidth: true
            Layout.preferredHeight: 56 - 14 * sidebar.collapseProgress
            Layout.leftMargin: 18 - 10 * sidebar.collapseProgress
            Layout.rightMargin: 18 - 10 * sidebar.collapseProgress
            Layout.bottomMargin: 22 - 14 * sidebar.collapseProgress
            service: sidebar.accountController
            collapsed: sidebar.collapsed
            collapseProgress: sidebar.collapseProgress
            uiScale: sidebar.uiScale
            onProfileRequested: sidebar.router.navigate("profile")
        }
        SidebarList {
            id: sidebarScroll
            glassBackdrop: sidebar.glassBackdrop
            Layout.fillWidth: true
            Layout.fillHeight: true
            layout: sidebar.settings.sidebarLayout
            router: sidebar.router
            library: sidebar.libraryController
            uiScale: sidebar.uiScale
            collapsed: sidebar.collapsed
            collapseProgress: sidebar.collapseProgress
            resourceActive: sidebar.visible && sidebar.Window.window !== null && sidebar.Window.window.visible && sidebar.Window.window.visibility !== Window.Minimized
            onEditRequested: (section, trigger) => layoutPopupOwner.toggle({
                    initialSection: section,
                    anchorItem: trigger
                })
            onOrderRequested: tab => orderDialogOwner.open({
                    playlistTab: tab
                })
            onCreateRequested: createDialogOwner.open()
            onImportRequested: {
                if (!sidebar.libraryController.importer.busy)
                    sidebar.libraryController.importer.dismiss();
                importDialogOwner.open();
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            Layout.topMargin: 6
            Layout.bottomMargin: 10
            EchoUiRow {
                partRole: "layout.sidebar"
                partKey: "row2"
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                width: 152 - 120 * sidebar.collapseProgress
                height: 32
                spacing: 0
                EchoIconButton {
                    glassBackdrop: sidebar.glassBackdrop
                    objectName: "sidebarCollapseTrigger"
                    glyph: sidebar.collapsed ? "circle-chevron-right" : "circle-chevron-left"
                    text: sidebar.collapsed ? qsTr("展开侧栏") : qsTr("折叠侧栏")
                    implicitWidth: 32
                    implicitHeight: 32
                    onClicked: sidebar.settings.toggleSidebar()
                }
                Item {
                    Layout.preferredWidth: 120 * (1 - sidebar.collapseProgress)
                    Layout.preferredHeight: 32
                    visible: sidebar.collapseProgress < 1
                    opacity: sidebar.expandedOpacity
                    enabled: !sidebar.collapsed
                    RowLayout {
                        x: 8
                        width: 112
                        height: 32
                        spacing: 8
                        EchoIconButton {
                            id: layoutTrigger
                            glassBackdrop: sidebar.glassBackdrop
                            objectName: "sidebarLayoutTrigger"
                            glyph: "layout-sidebar"
                            text: qsTr("编辑侧栏布局")
                            onClicked: layoutPopupOwner.toggle({
                                initialSection: "",
                                anchorItem: layoutTrigger
                            })
                            implicitWidth: 32
                            implicitHeight: 32
                        }
                        EchoIconButton {
                            glassBackdrop: sidebar.glassBackdrop
                            objectName: "sidebarSettingsTrigger"
                            glyph: "settings"
                            text: qsTr("设置")
                            implicitWidth: 32
                            implicitHeight: 32
                            onClicked: sidebar.router.navigate("settings")
                        }
                        EchoIconButton {
                            glassBackdrop: sidebar.glassBackdrop
                            objectName: "sidebarThemeTrigger"
                            glyph: "shirt"
                            text: qsTr("主题中心")
                            implicitWidth: 32
                            implicitHeight: 32
                            onClicked: sidebar.router.navigate("themes")
                        }
                    }
                }
            }
        }
    }
    EchoPopupLoader {
        id: layoutPopupOwner
        objectName: "sidebarLayoutPopupOwner"
        hostItem: sidebar
        sourceComponent: Component {
            SidebarLayoutPopup {
                id: layoutPopup
                layout: sidebar.settings.sidebarLayout
                sidebarItem: sidebar
                anchorItem: layoutTrigger
                router: sidebar.router
                uiScale: sidebar.uiScale
            }
        }
    }
}
