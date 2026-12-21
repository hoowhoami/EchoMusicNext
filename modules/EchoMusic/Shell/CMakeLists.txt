add_library(echo_window_resize STATIC WindowResizeSync.h WindowResizeSync.cpp)
target_include_directories(echo_window_resize PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo_window_resize
    PUBLIC Qt6::Quick
    PRIVATE echo_build_options
)
if(WIN32)
    target_link_libraries(echo_window_resize PRIVATE dwmapi comctl32 user32)
endif()

qt_add_qml_module(
    echo_shell
    STATIC
    URI
    EchoMusic.Shell
    DEPENDENCIES
    EchoMusic.Playback
    EchoMusic.Controls
    EchoMusic.Library
    SOURCES
    RouteController.h
    RouteController.cpp
    SidebarRouteCoordinator.h
    SidebarRouteCoordinator.cpp
    ShellSettings.h
    ShellSettings.cpp
    ShortcutService.h
    ShortcutService.cpp
    ShortcutActions.h
    ShortcutActions.cpp
    SidebarLayoutModel.h
    SidebarLayoutModel.cpp
    SidebarProjectionModel_p.h
    SidebarViewModel_p.h
    SidebarViewModel.cpp
    SidebarShortcutResources.cpp
    SidebarPluginEntries.cpp
    FloatingPlayerController.h
    FloatingPlayerController.cpp
    FloatingLyricPreferences.h
    FloatingLyricPreferences.cpp
    WallpaperController.h
    WallpaperController.cpp
    TaskbarLyricPreferences.h
    TaskbarLyricPreferences.cpp
    MenuBarLyricPreferences.h
    MenuBarLyricPreferences.cpp
    MenuBarLyricController.h
    MenuBarLyricController.cpp
    TaskbarLyricController.h
    TaskbarLyricController.cpp
    TaskbarButtonController.h
    TaskbarButtonController.cpp
    TaskbarLyricGeometry.h
    TaskbarLyricGeometry.cpp
    AppIconService.h
    AppIconService.cpp
    AppIconShortcuts_p.h
    AppIconShortcuts.cpp
    WindowController.h
    WindowController.cpp
    MainWindowHost.h
    MainWindowHost.cpp
    TrayIconTheme.h
    TrayIconTheme.cpp
    WindowPresentationDiagnostics.h
    WindowPresentationDiagnostics.cpp
    ShellActionModel.h
    ShellActionModel.cpp
    PluginSurfaceModel.h
    PluginSurfaceModel.cpp
    ShellController.h
    ShellController.cpp
    EchoFrameActivity.h
    PlayerBarTimer.h
    PlayerVolumeWheelArea.h
    PlayerVolumeWheelArea.cpp
    ToastService.h
    ToastService.cpp
    TaskCenterModel.h
    TaskCenterModel.cpp
    PlaylistImportTaskCoordinator.h
    PlaylistImportTaskCoordinator.cpp
    QML_FILES
    WindowCaptionControls.qml
    WindowActionGroup.qml
    WindowActions.qml
    DesktopLyricButton.qml
    DesktopLyricTextToggles.qml
    DesktopLyricToolbar.qml
    DesktopLyricMorePopup.qml
    LyricWallpaper.qml
    DesktopLyricWindow.qml
    TaskbarLyricWindow.qml
    TaskbarLyricViewport.qml
    TaskbarLyricLine.qml
    TaskbarLyricControls.qml
    TaskbarLyricSeekBar.qml
    DesktopLyricUnlockWindow.qml
    MiniLyricBackdrop.qml
    MiniVolumePopup.qml
    MiniPlayerWindow.qml
    EchoRenderBoundary.qml
    RouteHost.qml
    RoutePage.qml
    ScrollEdge.qml
    TitleBar.qml
    Sidebar.qml
    SidebarList.qml
    SidebarSectionHeader.qml
    SidebarShortcutEntry.qml
    SidebarPlaylistHeader.qml
    SidebarLayoutPopup.qml
    SidebarEditableEntries.qml
    SidebarGroupPanel.qml
    SidebarPlaylistVisibility.qml
    SidebarLayoutEntry.qml
    SidebarShortcutPicker.qml
    PluginSurfaceHost.qml
    PlayerBar.qml
    PlayerSongText.qml
    PlayerBarLyric.qml
    ShellActionButton.qml
    ShellActionDragHandle.qml
    TitleBarMorePopup.qml
    TaskCenterDialog.qml
    UserAgreementDialog.qml
    ToastViewport.qml
    PlayerActionStrip.qml
    PlayerLayoutZone.qml
    PlayerLayoutReorder.qml
    PlayerLayoutBoard.qml
    PlayerBarMorePopup.qml
    ShellMoreHeading.qml
)
target_include_directories(echo_shell PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo_shell
    PUBLIC Qt6::Quick echo_platform echo_playback_service echo_controls
    PRIVATE echo_playback
            echo_window_resize
            echo_playbackplugin
            echo_build_options
            echo_theme
            echo_themeplugin
            echo_controlsplugin
            echo_accountui
            echo_accountuiplugin
            echo_libraryui
            echo_libraryuiplugin
            Qt6::QuickControls2
            Qt6::Svg
            Qt6::Widgets
            Qt6::Concurrent
)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(
        echo_shell PRIVATE MacWallpaper.mm MacWindowCaption.mm MacFloatingWindow.mm
                           MacApplicationMenu.mm MacDockMenu.mm
    )
    target_link_libraries(echo_shell PRIVATE "-framework Cocoa")
endif()
qt_add_resources(
    echo_shell
    echo_tray_assets
    PREFIX
    /echo/shell
    FILES
    assets/mac-tray.png
    assets/mac-template.png
    assets/mac-template@2x.png
)
target_compile_definitions(echo_shell PRIVATE ECHO_APPLICATION_ID="${ECHO_APPLICATION_ID}")
if(WIN32)
    target_link_libraries(echo_shell PRIVATE user32 ole32 shell32 uuid)
endif()

qt_add_shaders(
    echo_shell
    echo_mini_shaders
    BATCHABLE
    PREFIX
    /qt/qml/EchoMusic/Shell
    FILES
    shaders/mini-lyric-backdrop.frag
    shaders/scroll-edge.frag
)

target_link_libraries(echo_shell PRIVATE echo_settings_keys)

target_link_libraries(echo_window_resize PUBLIC echo_settings_keys)
if(UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WALL_XCB IMPORTED_TARGET xcb)
    if(TARGET PkgConfig::WALL_XCB)
        target_compile_definitions(echo_shell PRIVATE ECHO_WALL_XCB)
        target_link_libraries(echo_shell PRIVATE PkgConfig::WALL_XCB)
    endif()
    # Per-window shell selection, leaving regular app windows on xdg-shell.
    if(ECHO_DISTRIBUTION_BUILD)
        if(NOT TARGET PkgConfig::WALL_XCB)
            message(FATAL_ERROR "Linux distribution builds require XCB wallpaper support")
        endif()
        set(layer_prefix "${PROJECT_SOURCE_DIR}/build/layer-shell-qt/prefix")
        set(LayerShellQt_DIR "${layer_prefix}/lib/cmake/LayerShellQt")
        find_package(LayerShellQt 6.8.4 EXACT REQUIRED CONFIG NO_DEFAULT_PATH)
        install(
            FILES "$<TARGET_FILE:LayerShellQt::Interface>"
            DESTINATION lib
            RENAME libLayerShellQtInterface.so.6
        )
        install(DIRECTORY "${layer_prefix}/licenses/"
                DESTINATION share/echomusicnext/licenses/LayerShellQt
        )
    else()
        find_package(LayerShellQt 6.5 QUIET)
    endif()
    if(TARGET LayerShellQt::Interface)
        target_compile_definitions(echo_shell PRIVATE ECHO_WALL_LAYER)
        target_link_libraries(
            echo_shell PRIVATE LayerShellQt::Interface PkgConfig::ECHO_WAYLAND_CLIENT
        )
    endif()
endif()
