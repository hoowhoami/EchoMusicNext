pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell
import EchoMusic.Settings
import EchoMusic.Search
import EchoMusic.Account
import EchoMusic.Library
import EchoMusic.Plugins
import EchoMusic.Playback
import EchoMusic.Details

ApplicationWindow {
    id: mainWindow
    property StartupController startup: null
    Component.onCompleted: {
        shellSettings.updateWindowSize(width, height);
        // Freeze the creation-time mode. Later user opens keep their ordinary
        // entry transition; window reconstruction and minimize recovery restore.
        restoringPlaybackPresentation = restoringPlaybackPresentation;
        initialStartupPresentation = startup !== null && !startup.entered;
        syncVerificationCover();
    }
    Component.onDestruction: EchoPopupCoordinator.setInteractionSuspended(mainWindow, false)
    readonly property bool verificationBlocking: EchoPopupCoordinator.interactionSuspended(mainWindow)
    function syncVerificationCover(): void {
        // Publish the reason before disabling the shell: popup owners must see
        // a temporary cover rather than interpreting disabled as destruction.
        EchoPopupCoordinator.setInteractionSuspended(mainWindow, accountController.verification.open);
    }
    Connections {
        target: mainWindow.accountController.verification
        function onChanged(): void {
            mainWindow.syncVerificationCover();
        }
    }
    function notifyMainContentReady(): void {
        if (mainActionsReady)
            windowService.mainContentReady();
    }
    readonly property bool startupPending: startup !== null && !startup.entered
    property bool initialStartupPresentation: false
    readonly property bool startupCoverNeeded: startup !== null && (startupPending || initialStartupPresentation && (!mainShell || !mainShell.initialPageReady))
    readonly property MainShell mainShell: shellLoader.item as MainShell
    // Settings and lyric selection belong to the shell. A slow or replaced
    // route must not prevent these recovery actions after startup has finished.
    readonly property bool mainActionsReady: mainShell !== null && !startupCoverNeeded
    onMainActionsReadyChanged: notifyMainContentReady()
    property PluginManager pluginManager: null
    required property RouteController router
    required property ShellSettings shellSettings
    required property WindowController windowService
    property bool restoringPlaybackPresentation: windowService.playbackPageOpen
    required property SearchModel searchService
    required property ShellController shellController
    required property AccountController accountController
    required property LibraryController libraryController
    property PlaybackDiscussion playbackDiscussion: null
    property DetailsService songDetails: null
    property PlaybackService playbackService: null
    readonly property real uiScale: shellSettings.uiScale
    property NetworkPreferences networkPreferences: null
    property ShortcutService shortcutService: null
    property AboutService aboutService: null
    property ExperimentalSettingsService experimentalSettingsService: null
    property SettingsDataService settingsDataService: null
    property RelaunchService relaunchService: null
    property LogService logService: null
    readonly property bool diagnosticNoticeReady: logService !== null && logService.diagnostics !== null && visible && visibility !== Window.Minimized && !startupPending && mainShell !== null && mainShell.initialPageReady
    onDiagnosticNoticeReadyChanged: if (diagnosticNoticeReady)
        logService.diagnostics.checkStartupNotice()

    // Application-owned recovery remains reachable even if a plugin hides the
    // shell or replaces its controls. No contribution can target this surface.
    PluginInstallConfirmation {
        hostItem: mainWindow.contentItem
        manager: mainWindow.pluginManager
        uiScale: mainWindow.uiScale
    }
    Shortcut {
        sequences: ["Ctrl+Shift+F12", "Meta+Shift+F12"]
        context: Qt.ApplicationShortcut
        onActivated: {
            EchoUiPartRegistry.enabled = false;
            uiRecoveryOwner.open();
        }
    }
    EchoPopupLoader {
        id: uiRecoveryOwner
        hostItem: mainWindow.contentItem
        sourceComponent: Component {
            PluginUiInspectorDialog {
                uiScale: mainWindow.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: backupConfirmationOwner
        hostItem: mainWindow.contentItem
        requestedVisible: mainWindow.settingsDataService !== null && !!mainWindow.settingsDataService.confirmation.summary
        sourceComponent: Component {
            SettingsBackupConfirmation {
                service: mainWindow.settingsDataService
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
    }
    // The cover's click is forwarded to WindowController in C++ (it owns the
    // window operations); a second QML handler here called showWindow twice.
    Connections {
        target: mainWindow.windowService
        function onSettingsRequested(section: string): void {
            if (mainWindow.mainShell)
                mainWindow.mainShell.openSettingsSection(section);
        }
        function onNativeMenuOpening(): void {
            EchoPopupCoordinator.nativeMenuOpening();
        }
        function onPresentationReadyChanged(): void {
            if (mainWindow.windowService.presentationReady)
                mainWindow.notifyMainContentReady();
        }
    }
    Connections {
        target: mainWindow.windowService
        function onLyricSelectionRequested(): void {
            if (mainWindow.playbackService)
                floatingLyricSource.open();
        }
    }
    EchoPopupLoader {
        id: floatingLyricSource
        objectName: "lyricSourceDialogOwner"
        hostItem: mainWindow.contentItem
        sourceComponent: LyricSourceDialog {
            playback: mainWindow.playbackService
            uiScale: mainWindow.shellSettings.uiScale
        }
    }
    // A translucent lyric page replaces the shell, rather than revealing it.
    // Frost hides it from the first entering frame; ordinary transparency waits
    // for the cover flight. Restore both content and artwork before exit.
    readonly property bool playbackCoversShell: mainShell !== null && mainShell.playbackCoversShell
    onWidthChanged: if (shellSettings)
        shellSettings.updateWindowSize(width, height)
    onHeightChanged: if (shellSettings)
        shellSettings.updateWindowSize(width, height)
    width: 1150
    height: 750
    // On Windows native surface policy must precede the first DComp swapchain.
    // A one-shot readiness signal shows the window; ordinary hide/restore stays
    // with WindowController rather than a permanently bound visible=true.
    visible: Qt.platform.os !== "windows"
    title: "EchoMusicNext"
    flags: windowService.mainWindowFlags
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    color: "transparent"
    font: Theme.bodyFont

    Shortcut {
        sequence: "F11"
        autoRepeat: false
        // Window context stops matching while a modal popup such as the playback
        // page owns focus. Keep it application-scoped but gate on the main
        // window so Mini and desktop lyrics do not toggle the shell.
        context: Qt.ApplicationShortcut
        enabled: mainWindow.active && !mainWindow.windowService.macOS
        onActivated: mainWindow.windowService.toggleFullscreen()
    }
    Shortcut {
        sequences: [StandardKey.Find]
        enabled: !startupLoader.active
        onActivated: if (mainWindow.mainShell)
            mainWindow.mainShell.focusSearch()
    }
    Shortcut {
        sequence: "Alt+Left"
        enabled: !startupLoader.active
        onActivated: mainWindow.router.back()
    }
    Shortcut {
        sequence: "Alt+Right"
        enabled: !startupLoader.active
        onActivated: mainWindow.router.forward()
    }
    Shortcut {
        sequences: [StandardKey.Refresh]
        enabled: !startupLoader.active
        onActivated: mainWindow.router.refresh()
    }
    Shortcut {
        sequences: [StandardKey.ZoomIn, "Ctrl+="]
        // Application context reaches modal playback/settings popups; the
        // active-window gate keeps Mini and desktop lyrics out of main UI zoom.
        context: Qt.ApplicationShortcut
        enabled: mainWindow.active
        onActivated: mainWindow.shellSettings.zoomIn()
    }
    Shortcut {
        sequences: [StandardKey.ZoomOut]
        context: Qt.ApplicationShortcut
        enabled: mainWindow.active
        onActivated: mainWindow.shellSettings.zoomOut()
    }
    Shortcut {
        // Qt maps Ctrl to Command on macOS; Meta would mean its Control key.
        sequence: "Ctrl+0"
        context: Qt.ApplicationShortcut
        enabled: mainWindow.active
        onActivated: mainWindow.shellSettings.resetZoom()
    }
    Loader {
        id: startupLoader
        objectName: "startupPageLoader"
        width: mainWindow.width / mainWindow.uiScale
        height: mainWindow.height / mainWindow.uiScale
        scale: mainWindow.uiScale
        transformOrigin: Item.TopLeft
        z: 1000
        active: mainWindow.startupCoverNeeded || opacity > 0
        enabled: mainWindow.startupPending
        opacity: mainWindow.startupCoverNeeded ? 1 : 0
        sourceComponent: StartupPage {
            startup: mainWindow.startup
            settings: mainWindow.shellSettings
            windowService: mainWindow.windowService
            window: mainWindow
        }
    }
    component MainShell: EchoBackdropRoot {
        id: frame
        objectName: "shellFrame"
        pluginUnderlay: !mainWindow.accountController.loginOpen && !mainWindow.verificationBlocking && !playbackPagePresent && !startupLoader.active ? windowArtwork : null
        readonly property bool playbackCoversShell: mainWindow.restoringPlaybackPresentation && mainWindow.windowService.playbackPageOpen || playbackPageLoader.item !== null && (playbackPageLoader.item as PlaybackPage).visible && ((playbackPageLoader.item as PlaybackPage).opened || Theme.store.windowFrosted && (playbackPageLoader.item as PlaybackPage).enteringPage)
        // Qt blocks input for the modal playback page only once the popup has
        // finished entering, and a press during that window would otherwise be
        // claimed by the shell surface under the pointer - the cover, or the
        // title strip whose press starts a native move loop. Hand the shell no
        // interactive surface at all while the page is up; it is fully covered
        // anyway, and the page restores this the moment it hides.
        readonly property bool playbackPagePresent: playbackPageLoader.item !== null && (playbackPageLoader.item as PlaybackPage).visible
        readonly property bool initialPageReady: initialRouteHost.initialPageReady
        enabled: !playbackPagePresent && !startupLoader.active
        function focusSearch() {
            titleBar.focusSearch();
        }
        function openLyricSettings() {
            preferencesOwner.open({
                initialSection: "lyric"
            });
        }
        function openSettingsSection(section: string) {
            preferencesOwner.open({
                initialSection: section
            });
        }
        width: mainWindow.width / mainWindow.shellSettings.uiScale
        height: mainWindow.height / mainWindow.shellSettings.uiScale
        scale: mainWindow.shellSettings.uiScale
        transformOrigin: Item.TopLeft
        onWidthChanged: mainWindow.shellSettings.updateViewport(width)
        Component.onCompleted: mainWindow.shellSettings.updateViewport(width)
        ThemeBackground {
            id: windowArtwork
            EchoUiPart {
                id: backgroundPart
                target: windowArtwork
                role: "background.window"
                key: "main"
                surface: "main"
                properties: ["background"]
                baseValues: ({
                        background: Theme.shell
                    })
            }
            baseColor: backgroundPart.value("background", Theme.shell)
            objectName: "themeWindowBackground"
            anchors.fill: parent
            visible: !mainWindow.playbackCoversShell
            // Artwork and atmosphere fade together once across the shared canvas.
            // Business content retains its own opacity.
            opacity: 1 - Theme.store.transparency / 100
            surfaceEffects: Component {
                // The background Loader owns the full-window root size. Keep
                // the player material inside it so its own bounds stay local.
                Item {
                    EchoGlassSurface {
                        objectName: "searchGlass"
                        shellLens: true
                        target: titleBar.searchItem
                        artwork: windowArtwork.artworkLayer
                        visible: windowArtwork.opacity > 0
                        radius: target ? Theme.buttonRadius(target.width, target.height) : 0
                        thickness: 12
                        lifted: titleBar.searchItem?.activeFocus ?? false
                        tint: Theme.withAlpha(Theme.shell, 0.5)
                    }
                    EchoGlassSurface {
                        objectName: "sidebarGlass"
                        flowView: sidebar.scrollView
                        clarity: .5
                        target: sidebar
                        artwork: windowArtwork.artworkLayer
                        visible: windowArtwork.opacity > 0 && !shellContent.navigationOpen
                        // Leave the edge to the same divider used by the default theme.
                        radius: 0
                        highlight: 0
                        thickness: 22
                        elevation: 0
                        tint: Theme.withAlpha(Theme.shell, 0.25)
                    }
                    EchoGlassSurface {
                        id: playerGlass
                        objectName: "playerGlass"
                        shellLens: true
                        target: playerPanel
                        artwork: windowArtwork.artworkLayer
                        visible: windowArtwork.opacity > 0
                        radius: Theme.shellRadius
                        thickness: 28
                        elevation: 5
                        tint: Theme.panelColor
                    }
                    Rectangle {
                        objectName: "themePlayerPanelMaterial"
                        visible: !playerGlass.ready
                        x: workspace.x + playerPanel.x
                        y: workspace.y + playerPanel.y
                        width: playerPanel.width
                        height: playerPanel.height
                        color: Theme.panelColor
                        radius: Theme.shellRadius
                    }
                }
            }
        }
        EchoUiPartHost {
            partRole: "shell.content"
            partKey: "main"
            anchors.fill: parent
            visible: !mainWindow.playbackCoversShell
            EchoUiRow {
                id: shellContent
                partRole: "layout.shell"
                partKey: "content"
                objectName: "shellContent"
                visible: !mainWindow.playbackCoversShell
                // Keep route/service state alive while its covered scenegraph is culled.
                // A painted login cover blocks clicks but not hover delivery.
                // Disable the covered shell, including already-open tooltips.
                enabled: !mainWindow.accountController.loginOpen && !mainWindow.verificationBlocking
                anchors.fill: parent
                spacing: 0
                // Keep the rail in the layout. When the workspace is narrow
                // the very same navigation tree expands over the page.
                readonly property bool overlayNavigation: width < 600
                readonly property bool navigationOpen: overlayNavigation && !sidebar.collapsed
                Item {
                    Layout.preferredWidth: shellContent.overlayNavigation ? 80 : sidebar.implicitWidth
                    Layout.fillHeight: true
                    z: 1
                    MouseArea {
                        objectName: "sidebarDismissArea"
                        visible: shellContent.navigationOpen
                        x: sidebar.width
                        width: Math.max(0, shellContent.width - x)
                        height: parent.height
                        acceptedButtons: Qt.AllButtons
                        onClicked: mainWindow.shellSettings.toggleSidebar()
                        onWheel: wheel => wheel.accepted = true
                        Rectangle {
                            anchors.fill: parent
                            color: Theme.withAlpha(Theme.text, .12)
                        }
                    }
                    Connections {
                        target: mainWindow.router
                        function onRouteChanged() {
                            if (shellContent.navigationOpen)
                                mainWindow.shellSettings.toggleSidebar();
                        }
                    }
                    Rectangle {
                        width: shellContent.overlayNavigation ? sidebar.implicitWidth : parent.width
                        height: parent.height
                        color: shellContent.overlayNavigation && width > 80 ? Theme.main : "transparent"
                        EchoWindowDragArea {
                            width: parent.width
                            height: Math.max(46, 35 / mainWindow.shellSettings.uiScale)
                            onMoveRequested: mainWindow.windowService.startSystemMove()
                            onDoubleClickRequested: mainWindow.windowService.toggleMaximized()
                        }
                        Sidebar {
                            id: sidebar
                            anchors.fill: parent
                            router: mainWindow.router
                            settings: mainWindow.shellSettings
                            uiScale: mainWindow.shellSettings.uiScale
                            accountController: mainWindow.accountController
                            libraryController: mainWindow.libraryController
                        }
                        EchoDivider {
                            objectName: "sidebarBoundary"
                            x: parent.width - width / 2
                            height: parent.height
                            orientation: Qt.Vertical
                            lineColor: Theme.subtleBorder
                        }
                    }
                }
                EchoUiColumn {
                    id: workspace
                    enabled: !shellContent.navigationOpen
                    Layout.minimumWidth: 0
                    partRole: "layout.shell"
                    partKey: "workspace"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: Theme.playerGap
                    Item {
                        id: mainPanel
                        objectName: "mainPanelSurface"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        EchoUiColumn {
                            partRole: "layout.shell"
                            partKey: "mainPanel"
                            anchors.fill: parent
                            spacing: 0
                            TitleBar {
                                id: titleBar
                                objectName: "shellTitleBar"
                                z: Theme.store.liquidGlass ? 1 : 0
                                glassBackdrop: titleScrollCapture
                                ScrollEdge {
                                    id: titleEdge
                                    objectName: "titleScrollEdge"
                                    titleTexture: titleScrollCapture.texture
                                    z: -1
                                    view: initialRouteHost.playerView
                                    leading: true
                                    outside: titleBar.height
                                    width: titleBar.width
                                }
                                EchoGlassSurface {
                                    id: titleScrollCapture
                                    objectName: "titleScrollCapture"
                                    target: titleBar
                                    visible: windowArtwork.visible && windowArtwork.opacity > 0
                                    artwork: titleEdge.backdrop ?? windowArtwork.artworkLayer
                                    flowView: titleEdge.view
                                    captureOnly: true
                                    radius: 0
                                    tint: "transparent"
                                }
                                EchoGlassButton {
                                    objectName: "searchScrollGlass"
                                    z: -0.5
                                    buttonGroup: true
                                    shadowed: false
                                    presented: titleEdge.backdrop !== null
                                    backdrop: titleScrollCapture
                                    opacity: titleEdge.opacity
                                    EchoPopupAnchor {
                                        id: searchRegion
                                        item: titleBar.searchItem
                                        coordinateItem: titleBar
                                    }
                                    x: searchRegion.rect.x
                                    y: searchRegion.rect.y
                                    width: searchRegion.rect.width
                                    height: searchRegion.rect.height
                                }
                                Layout.fillWidth: true
                                Layout.preferredHeight: implicitHeight
                                router: mainWindow.router
                                windowService: mainWindow.windowService
                                window: mainWindow
                                uiScale: mainWindow.shellSettings.uiScale
                                controller: mainWindow.shellController
                                settings: mainWindow.shellSettings
                                searchControl: Component {
                                    SearchBox {
                                        id: titlebarSearch
                                        service: mainWindow.searchService
                                        router: mainWindow.router
                                        titlebarSurface: titleBar
                                        window: mainWindow
                                        uiScale: mainWindow.shellSettings.uiScale
                                        Connections {
                                            target: titleBar
                                            function onFocusSearchRequested() {
                                                titlebarSearch.focusSearch();
                                            }
                                        }
                                    }
                                }
                            }
                            RouteHost {
                                id: initialRouteHost
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                router: mainWindow.router
                                settings: mainWindow.shellSettings
                            }
                        }
                        ScrollEdge {
                            id: playerEdge
                            objectName: "playerScrollEdge"
                            view: initialRouteHost.playerView
                            leading: false
                            outside: Theme.playerGap
                            width: mainPanel.width
                            y: mainPanel.height - feather
                        }
                    }
                    // The player keeps its own material in the right content column.
                    Rectangle {
                        id: playerPanel
                        objectName: "playerPanelSurface"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.playerHeight
                        Layout.leftMargin: Theme.playerInset
                        Layout.rightMargin: Theme.playerInset
                        Layout.bottomMargin: Theme.playerInset
                        color: "transparent"
                        radius: Theme.shellRadius
                        // Keep page pixels out of the artwork exposed to plugins.
                        EchoGlassSurface {
                            id: playerScrollGlass
                            objectName: "playerScrollGlass"
                            visible: windowArtwork.visible && windowArtwork.opacity === 1
                            target: playerPanel
                            artwork: playerEdge.backdrop
                            shellLens: true
                            flowView: initialRouteHost.playerView
                            radius: Theme.shellRadius
                            thickness: 28
                            tint: Theme.panelColor
                            elevation: 0
                            opacity: playerEdge.opacity
                        }
                        PlayerBar {
                            id: playerBar
                            coverItem.opacity: playbackPageLoader.item && (playbackPageLoader.item as PlaybackPage).coverMoving ? 0 : 1
                            // Frost hides the shell before the cover flight takes its
                            // snapshot. Keep only this small static source until the
                            // transition ends, then release it with the hidden bar.
                            coverItem.transitionSourceActive: playbackPageLoader.item !== null && (playbackPageLoader.item as PlaybackPage).visible && !(playbackPageLoader.item as PlaybackPage).opened
                            coverItem.resourceActive: playerBar.visible || playerBar.coverItem.transitionSourceActive
                            manageCapacity: !playbackPageLoader.item || !(playbackPageLoader.item as PlaybackPage).visible
                            onPlaybackPageRequested: {
                                playbackPageLoader.open();
                            }
                            anchors.fill: parent
                            controller: mainWindow.shellController
                            router: mainWindow.router
                            uiScale: mainWindow.shellSettings.uiScale
                        }
                    }
                }
            }
        }
        Connections {
            target: mainWindow.logService ? mainWindow.logService.diagnostics : null
            function onRecordsRequested(): void {
                startupCrashRecordsOwner.open();
            }
        }
        EchoPopupLoader {
            id: startupCrashRecordsOwner
            objectName: "startupCrashRecordsOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: DiagnosticExportDialog {
                service: mainWindow.logService.diagnostics
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        EchoPopupLoader {
            id: preferencesOwner
            objectName: "settingsDialogOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: Component {
                SettingsDialog {
                    id: preferences
                    pluginManager: mainWindow.pluginManager
                    router: mainWindow.router
                    playback: mainWindow.playbackService
                    network: mainWindow.networkPreferences
                    shortcuts: mainWindow.shortcutService
                    about: mainWindow.aboutService
                    experimental: mainWindow.experimentalSettingsService
                    dataService: mainWindow.settingsDataService
                    logging: mainWindow.logService
                    relaunch: mainWindow.relaunchService
                    settings: mainWindow.shellSettings
                    windowService: mainWindow.windowService
                }
            }
        }
        EchoPopupLoader {
            hostItem: mainWindow.contentItem
            requestedVisible: mainWindow.aboutService !== null && mainWindow.aboutService.resultOpen
            sourceComponent: SettingsUpdateDialog {
                about: mainWindow.aboutService
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        EchoPopupLoader {
            id: taskCenterOwner
            objectName: "taskCenterDialogOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: Component {
                TaskCenterDialog {
                    id: taskCenter
                    service: mainWindow.shellController.tasks
                    uiScale: mainWindow.shellSettings.uiScale
                }
            }
        }
        EchoPopupLoader {
            objectName: "authExpiredDialogOwner"
            hostItem: mainWindow.contentItem
            requestedVisible: mainWindow.accountController.sessionExpiredOpen
            sourceComponent: AuthExpiredDialog {
                service: mainWindow.accountController
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        Loader {
            anchors.fill: parent
            z: 100
            active: mainWindow.accountController.loginOpen
            enabled: !mainWindow.verificationBlocking
            sourceComponent: LoginOverlay {
                service: mainWindow.accountController
            }
        }
        Loader {
            anchors.fill: parent
            z: 200
            active: mainWindow.verificationBlocking
            sourceComponent: VerificationOverlay {
                service: mainWindow.accountController.verification
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        WindowCaptionControls {
            anchors.right: parent.right
            anchors.rightMargin: 16
            anchors.top: parent.top
            anchors.topMargin: 7
            z: 102
            visible: mainWindow.accountController.loginOpen && !mainWindow.windowService.macOS && !mainWindow.windowService.fullscreen
            service: mainWindow.windowService
        }
        EchoWindowDragArea {
            z: 101
            visible: mainWindow.accountController.loginOpen
            width: parent.width
            height: 46
            onMoveRequested: mainWindow.windowService.startSystemMove()
            onDoubleClickRequested: mainWindow.windowService.toggleMaximized()
        }
        Connections {
            target: mainWindow
            function onVisibilityChanged(): void {
                const page = playbackPageLoader.item as PlaybackPage;
                if (mainWindow.visibility === Window.Minimized && mainWindow.windowService.playbackPageOpen) {
                    // A native minimize can retire the popup's parent while
                    // keeping this main window. Cover popup replacement too.
                    mainWindow.restoringPlaybackPresentation = true;
                    if (page)
                        page.restoringPresentation = true;
                } else if (mainWindow.visible && mainWindow.visibility !== Window.Minimized && page?.opened) {
                    // A retained popup has no new opened signal to consume
                    // recovery. Subsequent user opens must still animate.
                    mainWindow.restoringPlaybackPresentation = false;
                    page.restoringPresentation = false;
                }
            }
        }
        EchoPopupLoader {
            id: playbackPageLoader
            objectName: "playbackPageOwner"
            hostItem: mainWindow.contentItem
            keepOnMinimize: true
            requestedVisible: mainWindow.windowService.playbackPageOpen
            sourceComponent: PlaybackPage {
                id: nativePlaybackPage
                Component.onCompleted: restoringPresentation = mainWindow.restoringPlaybackPresentation
                onOpened: if (mainWindow.visible && mainWindow.visibility !== Window.Minimized)
                    mainWindow.restoringPlaybackPresentation = false
                controlsTopReserve: (nativePlaybackPage.controlsItem as PlayerBar)?.aboveControlsHeight ?? 0
                onGlobalSettingsRequested: {
                    preferencesOwner.open({
                        initialSection: "lyric"
                    });
                }
                onTitleDragRequested: mainWindow.windowService.startSystemMove()
                onTitleDoubleClickRequested: mainWindow.windowService.toggleMaximized()
                // The page accepts pointer input once its entry transition is
                // done. The pointer usually stopped moving before that, and Qt
                // only updates hover while it moves: re-deliver the position so
                // the control under the pointer gets its hover right away
                // instead of after the next twitch of the mouse.
                onAcceptingInputChanged: if (acceptingInput)
                    mainWindow.windowService.refreshPointerHover()
                nativeWindowControlsBounds: mainWindow.windowService.nativeCaptionBounds
                windowActions: Component {
                    WindowActions {
                        objectName: "playbackWindowActions"
                        showMiniPlayer: false
                        service: mainWindow.windowService
                        settings: mainWindow.shellSettings
                        colors: playbackPageLoader.item ? (playbackPageLoader.item as PlaybackPage).colors : Theme.colors
                    }
                }
                discussionComponent: mainWindow.playbackDiscussion ? discussionRecipe : null
                EchoPopupLoader {
                    id: songDetailsOwner
                    objectName: "playbackSongDetailDrawerOwner"
                    hostItem: nativePlaybackPage.contentItem
                    sourceComponent: PlaybackSongDetailDrawer {
                        router: mainWindow.router
                        uiScale: mainWindow.uiScale
                        onPageRequested: playbackPageLoader.close()
                        onCommentsRequested: if (nativePlaybackPage.discussionActive && mainWindow.songDetails)
                            mainWindow.songDetails.openPlaybackDetailComments(detailContext)
                        Component.onDestruction: if (mainWindow.songDetails)
                            mainWindow.songDetails.closePlaybackDetails(detailContext)
                    }
                }
                Connections {
                    target: mainWindow.shellController
                    function onPlaybackPopupRequested(kind): void {
                        if (kind !== "song-details" || !nativePlaybackPage.discussionActive || !mainWindow.songDetails || !songDetailsOwner.available)
                            return;
                        if (songDetailsOwner.item) {
                            songDetailsOwner.open();
                            return;
                        }
                        const detail = mainWindow.songDetails.openPlaybackDetails();
                        if (detail) {
                            songDetailsOwner.open({
                                detailContext: detail
                            });
                            if (!songDetailsOwner.item)
                                mainWindow.songDetails.closePlaybackDetails(detail);
                        }
                    }
                }
                Component {
                    id: discussionRecipe
                    PlaybackDiscussionHost {
                        service: mainWindow.playbackDiscussion
                        settings: mainWindow.shellSettings
                        playback: mainWindow.playbackService
                        resourceActive: playbackPageLoader.item !== null && (playbackPageLoader.item as PlaybackPage).discussionActive
                        uiScale: mainWindow.uiScale
                        actionAnchor: playerBar.lastActionAnchor
                    }
                }
                controlsComponent: Component {
                    PlayerBar {
                        controller: mainWindow.shellController
                        router: mainWindow.router
                        uiScale: mainWindow.shellSettings.uiScale
                        lyricStyle: true
                        colors: playbackPageLoader.item ? (playbackPageLoader.item as PlaybackPage).colors : Theme.colors
                        onMetadataPageOpened: playbackPageLoader.close()
                        onLastActionAnchorChanged: playerBar.lastActionAnchor = lastActionAnchor
                    }
                }
                sourceCover: playerBar.coverItem
                playback: mainWindow.playbackService
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        Connections {
            target: playbackPageLoader.item
            function onAboutToShow(): void {
                mainWindow.windowService.playbackPageOpen = true;
            }
            function onAboutToHide(): void {
                // Hiding/unloading the host releases the popup, while its pure
                // mode intent survives. A foreground user close clears intent.
                if (mainWindow.visible && mainWindow.visibility !== Window.Minimized && mainWindow.windowService.presentationReady && !mainWindow.windowService.background)
                    mainWindow.windowService.playbackPageOpen = false;
            }
        }
        EchoPopupLoader {
            id: playbackQueueLoader
            objectName: "playbackQueueDrawerOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackQueueDrawer {
                playback: mainWindow.playbackService
                uiScale: mainWindow.shellSettings.uiScale
                onAddToPlaylistRequested: if (playback.libraryActions)
                    playback.libraryActions.prepareViewedQueue()
            }
        }
        EchoPopupLoader {
            id: addToPlaylistLoader
            objectName: "addToPlaylistDialogOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: AddToPlaylistDialog {
                actions: mainWindow.playbackService.libraryActions
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        Connections {
            target: mainWindow.router
            function onDismissOverlays(): void {
                addToPlaylistLoader.close();
                accompanimentOwner.close();
                abLoopOwner.close();
            }
        }
        Connections {
            target: mainWindow.playbackService ? mainWindow.playbackService.libraryActions : null
            function onDialogRequested() {
                addToPlaylistLoader.open();
            }
            function onCompleted() {
                addToPlaylistLoader.close();
            }
            function onLoginRequested() {
                mainWindow.windowService.showWindow();
                mainWindow.accountController.openLogin();
            }
        }
        EchoPopupLoader {
            id: playbackOptionsLoader
            objectName: "playbackOptionsPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackOptionsPopup {
                playback: mainWindow.playbackService
                anchorItem: playerBar.lastActionAnchor
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        EchoPopupLoader {
            id: effectLoader
            objectName: "playbackEffectPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackEffectPopup {
                closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
                playback: mainWindow.playbackService
                anchorItem: playerBar.lastActionAnchor
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        EchoPopupLoader {
            id: abLoopOwner
            objectName: "playbackAbLoopPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackAbLoopPopup {
                playback: mainWindow.playbackService
                uiScale: mainWindow.shellSettings.uiScale
                anchorItem: playerBar.lastActionAnchor
                closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
            }
        }
        EchoPopupLoader {
            id: accompanimentOwner
            objectName: "playbackAccompanimentPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackAccompanimentPopup {
                playback: mainWindow.playbackService
                anchorItem: playerBar.lastActionAnchor
                // More is only the anchor. Pressing it again opens the menu.
                closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        EchoPopupLoader {
            id: castLoader
            objectName: "playbackCastPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: PlaybackCastPopup {
                playback: mainWindow.playbackService
                anchorItem: playerBar.lastActionAnchor
                uiScale: mainWindow.shellSettings.uiScale
                onSettingsRequested: preferencesOwner.open({
                    initialSection: "cast"
                })
            }
        }
        EchoPopupLoader {
            id: sleepTimerLoader
            objectName: "sleepTimerPopupOwner"
            hostItem: mainWindow.contentItem
            sourceComponent: SleepTimerPopup {
                playback: mainWindow.playbackService
                anchorItem: playerBar.lastActionAnchor
                uiScale: mainWindow.shellSettings.uiScale
            }
        }
        Loader {
            id: resumeOwner
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 105
            z: 12
            active: !!mainWindow.playbackService && mainWindow.playbackService.preferences.rememberProgress && mainWindow.playbackService.preferences.resumeOptions.enabled
            visible: !frame.playbackPagePresent && !startupLoader.active
            sourceComponent: ResumeDeck {
                playback: mainWindow.playbackService
                router: mainWindow.router
                availableHeight: frame.height - 200
            }
        }
        ToastViewport {
            parent: Overlay.overlay
            service: mainWindow.shellController.toasts
            uiScale: mainWindow.shellSettings.uiScale
            anchorItem: playbackPageLoader.item && (playbackPageLoader.item as PlaybackPage).visible ? (playbackPageLoader.item as PlaybackPage).toastAnchor : playerBar
        }
        Connections {
            target: Theme.store.extensions
            function onRequestRaised(action) {
                if (action === "themes") {
                    mainWindow.windowService.floating.showMain();
                    mainWindow.router.navigate("themes");
                    return;
                }
                if (action === "closePlayback") {
                    playbackPageLoader.close();
                    return;
                }
                if (action === "settings") {
                    mainWindow.router.navigate("settings");
                    return;
                }
                if (action === "playback") {
                    playbackPageLoader.open();
                    return;
                }
                if (action === "skins" || action === "source" || action === "comments" || action === "barrage") {
                    playbackPageLoader.open();
                    Qt.callLater(function () {
                        const page = playbackPageLoader.item as PlaybackPage;
                        if (!page)
                            return;
                        if (action === "skins")
                            page.openSkins();
                        else if (action === "source")
                            page.openSources();
                        else
                            mainWindow.shellController.playbackPopupRequested(action);
                    });
                }
            }
        }
        Connections {
            target: mainWindow.shellController
            function onSongPageOpened() {
                playbackPageLoader.close();
            }
            function onMvPageOpened() {
                playbackPageLoader.close();
            }
            function onPlaybackPopupRequested(kind) {
                // This surface belongs to the open playback page, not the
                // generic transport-options popup below.
                if (kind === "song-details")
                    return;
                if (kind === "lyric-skins" && playbackPageLoader.item) {
                    (playbackPageLoader.item as PlaybackPage).openSkins();
                } else if ((kind === "comments" || kind === "barrage") && playbackPageLoader.item) {
                    const host = (playbackPageLoader.item as PlaybackPage).discussionHost as PlaybackDiscussionHost;
                    if (host) {
                        if (kind === "comments")
                            host.openComments();
                        else
                            host.openBarrage();
                    }
                } else if (kind === "queue") {
                    playbackQueueLoader.open();
                } else if (kind === "effect") {
                    effectLoader.toggle();
                } else if (kind === "ab-loop") {
                    abLoopOwner.toggle();
                } else if (kind === "accompaniment") {
                    accompanimentOwner.toggle();
                } else if (kind === "cast") {
                    castLoader.toggle();
                } else if (kind === "sleep-timer") {
                    sleepTimerLoader.toggle();
                } else {
                    playbackOptionsLoader.toggle({
                        kind: kind
                    });
                }
            }
            function onTaskCenterRequested() {
                if (taskCenterOwner.opened)
                    taskCenterOwner.close();
                else
                    taskCenterOwner.open();
            }
        }
        Connections {
            target: mainWindow.router
            function onSettingsRequested(section: string): void {
                preferencesOwner.open({
                    initialSection: section
                });
            }
            function onDismissOverlays() {
                preferencesOwner.close();
                taskCenterOwner.close();
                mainWindow.accountController.closeLogin();
            }
        }
    }
    // Right clicks that no one above accepts would otherwise travel out of the
    // QML scene: Qt hands the unconsumed WM_CONTEXTMENU back to the shell, which
    // pops the window system menu over the app. This layer sits behind the shell
    // and swallows them; areas that do use the right button (the song lists'
    // context menus, text fields) still win because they are above it.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onPressed: mouse => mouse.accepted = true
    }
    Loader {
        id: shellLoader
        objectName: "mainShellLoader"
        width: mainWindow.width / mainWindow.uiScale
        height: mainWindow.height / mainWindow.uiScale
        active: !mainWindow.startupPending
        sourceComponent: MainShell {}
        onLoaded: mainWindow.notifyMainContentReady()
    }
    // Native frame resize keeps OS snap/Wayland semantics. This fixed set of
    // eight handles is decoration, never a list of business records.
    Repeater {
        model: Qt.platform.os === "osx" ? [] : [Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge | Qt.TopEdge, Qt.RightEdge | Qt.TopEdge, Qt.LeftEdge | Qt.BottomEdge, Qt.RightEdge | Qt.BottomEdge]
        delegate: MouseArea {
            required property int modelData
            objectName: "mainWindowResizeHandle-" + modelData
            readonly property bool horizontalEdge: (modelData & (Qt.LeftEdge | Qt.RightEdge)) !== 0
            readonly property bool verticalEdge: (modelData & (Qt.TopEdge | Qt.BottomEdge)) !== 0
            width: horizontalEdge ? 6 : mainWindow.width - 12
            height: verticalEdge ? 6 : mainWindow.height - 12
            x: modelData & Qt.RightEdge ? mainWindow.width - width : horizontalEdge ? 0 : 6
            y: modelData & Qt.BottomEdge ? mainWindow.height - height : verticalEdge ? 0 : 6
            visible: !mainWindow.windowService.maximized && !mainWindow.windowService.fullscreen
            cursorShape: horizontalEdge && verticalEdge ? ((modelData === (Qt.LeftEdge | Qt.TopEdge) || modelData === (Qt.RightEdge | Qt.BottomEdge)) ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor) : horizontalEdge ? Qt.SizeHorCursor : Qt.SizeVerCursor
            onPressed: mainWindow.startSystemResize(modelData)
        }
    }
}
