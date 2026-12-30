set_directory_properties(PROPERTIES QT_EXCLUDE_FROM_TRANSLATION ON)

# windows.h reaches many of these translation units through the platform and
# shell headers, and its min/max macros swallow the std:: calls the code (and
# Qt's own headers) write - an MSVC-only breakage the per-file guards used
# elsewhere in the repo cannot scale to.
if(MSVC)
    add_compile_definitions(NOMINMAX)
endif()

qt_add_executable(echo-translation-test TranslationTest.cpp)
target_link_libraries(echo-translation-test PRIVATE echo_platform Qt6::Qml Qt6::Test)
qt_add_translations(
    echo-translation-test
    LUPDATE_TARGET
    echo_translation_fixture_lupdate
    SOURCE_TARGETS
    echo-translation-test
    TS_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/fixture_en_US.ts"
    RESOURCE_PREFIX
    /test-i18n
    NO_GENERATE_PLURALS_TS_FILE
)
add_test(NAME translations COMMAND echo-translation-test)
set_tests_properties(translations PROPERTIES TIMEOUT 15)

qt_add_executable(echo-application-lifecycle-test ApplicationLifecycleTest.cpp)
target_include_directories(echo-application-lifecycle-test PRIVATE ${PROJECT_SOURCE_DIR}/app)
target_link_libraries(echo-application-lifecycle-test PRIVATE Qt6::Test echo_build_options)
add_test(NAME application-lifecycle COMMAND echo-application-lifecycle-test)
set_tests_properties(application-lifecycle PROPERTIES TIMEOUT 15)
option(ECHO_BUILD_LIFECYCLE_SANITIZER_TEST "Build the focused lifecycle ASan/UBSan probe" OFF)
if(ECHO_BUILD_LIFECYCLE_SANITIZER_TEST)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        message(FATAL_ERROR "The focused sanitizer probe requires Clang or GCC")
    endif()
    qt_add_executable(echo-application-lifecycle-sanitized-test ApplicationLifecycleTest.cpp)
    target_include_directories(
        echo-application-lifecycle-sanitized-test PRIVATE ${PROJECT_SOURCE_DIR}/app
    )
    target_compile_options(
        echo-application-lifecycle-sanitized-test PRIVATE -fsanitize=address,undefined
                                                          -fno-omit-frame-pointer
    )
    target_link_options(
        echo-application-lifecycle-sanitized-test PRIVATE -fsanitize=address,undefined
    )
    target_link_libraries(
        echo-application-lifecycle-sanitized-test PRIVATE Qt6::Test echo_build_options
    )
    set_target_properties(
        echo-application-lifecycle-sanitized-test
        PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/architecture-validation"
    )
    add_test(NAME application-lifecycle-sanitized COMMAND echo-application-lifecycle-sanitized-test)
    set_tests_properties(application-lifecycle-sanitized PROPERTIES TIMEOUT 20)
endif()

qt_add_executable(echo-foundation-test FoundationTest.cpp)
qt_add_executable(echo-back-to-top-test BackToTopTest.cpp)
qt_add_executable(echo-cover-transition-test CoverTransitionTest.cpp)
set_target_properties(echo-cover-transition-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(
    echo-cover-transition-test PRIVATE echo_controls echo_controlsplugin echo_theme
                                       echo_themeplugin Qt6::Quick Qt6::Test
)
add_test(NAME cover-transition COMMAND echo-cover-transition-test)
set_tests_properties(cover-transition PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
qt_add_executable(echo-cover-rendering-test CoverRenderingTest.cpp)
target_link_libraries(
    echo-cover-rendering-test
    PRIVATE echo_controls
            echo_network
            echo_platform
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            Qt6::Quick
            Qt6::Test
            Qt6::GuiPrivate
)
add_test(NAME cover-rendering
         COMMAND echo-cover-rendering-test imageAtlasBudgetAndLargeImageFallback
                 cropAlphaAndRoundedPixels scrollReturnDoesNotReplayArtworkReveal
)
set_tests_properties(cover-rendering PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
qt_add_executable(echo-image-network-cache-test ImageNetworkCacheTest.cpp)
target_link_libraries(
    echo-image-network-cache-test PRIVATE echo_network echo_playback_service Qt6::Network
                                          Qt6::Concurrent Qt6::Test
)
add_test(NAME image-network-cache COMMAND echo-image-network-cache-test)
set_tests_properties(image-network-cache PROPERTIES TIMEOUT 45)
qt_add_qml_module(echo-back-to-top-test URI EchoMusic.BackToTopTests QML_FILES BackToTopHarness.qml)
target_link_libraries(
    echo-back-to-top-test
    PRIVATE echo_controls
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME back-to-top COMMAND echo-back-to-top-test)
set_tests_properties(back-to-top PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
qt_add_executable(echo-about-service-test AboutServiceTest.cpp)
qt_add_qml_module(
    echo-about-service-test URI EchoMusic.UpdateTests QML_FILES UpdateDialogHarness.qml
)
target_link_libraries(
    echo-about-service-test
    PRIVATE echo_settings
            echo_settingsplugin
            echo_controls
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            echo_network
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME about-service COMMAND echo-about-service-test)
set_tests_properties(about-service PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
find_program(ECHO_NODE_EXECUTABLE NAMES node REQUIRED)
add_test(
    NAME update-release-contract
    COMMAND ${ECHO_NODE_EXECUTABLE} --test ${PROJECT_SOURCE_DIR}/tools/release/contract.test.mjs
            ${PROJECT_SOURCE_DIR}/tools/release/changelog.test.mjs
)
add_test(
    NAME update-helper
    COMMAND
        ${CMAKE_COMMAND} -E env
        "ECHO_UPDATE_HELPER_PROBE=$<TARGET_FILE:echo-update-helper-test-probe>"
        ${ECHO_NODE_EXECUTABLE} --test ${PROJECT_SOURCE_DIR}/tools/update-helper/helper.test.mjs
)
set_tests_properties(update-helper PROPERTIES TIMEOUT 30)
add_test(NAME release-licenses COMMAND ${ECHO_NODE_EXECUTABLE} --test
                                       ${PROJECT_SOURCE_DIR}/tools/release/qt-licenses.test.mjs
)
set_tests_properties(release-licenses PROPERTIES TIMEOUT 30)
qt_add_executable(echo-shortcut-service-test ShortcutServiceTest.cpp)
if(APPLE)
    set_target_properties(
        echo-shortcut-service-test
        PROPERTIES MACOSX_BUNDLE TRUE
                   MACOSX_BUNDLE_GUI_IDENTIFIER "${ECHO_APPLICATION_ID}.shortcut-probe"
                   MACOSX_BUNDLE_BUNDLE_NAME "EchoMusicNext shortcut probe"
    )
endif()
qt_add_executable(echo-settings-backup-test SettingsBackupTest.cpp)
target_link_libraries(
    echo-settings-backup-test PRIVATE echo_settings echo_storage echo_plugin_packages Qt6::Sql
                                      Qt6::Test
)
add_test(NAME settings-backup COMMAND echo-settings-backup-test)
set_tests_properties(settings-backup PROPERTIES TIMEOUT 45)
target_link_libraries(echo-shortcut-service-test PRIVATE echo_shell echo_theme Qt6::Test)
add_test(NAME shortcut-service COMMAND echo-shortcut-service-test)
set_tests_properties(shortcut-service PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
qt_add_executable(echo-taskbar-lyric-geometry-test TaskbarLyricGeometryTest.cpp)
target_link_libraries(echo-taskbar-lyric-geometry-test PRIVATE echo_shell Qt6::Test)
add_test(NAME taskbar-lyric-geometry COMMAND echo-taskbar-lyric-geometry-test)
set_tests_properties(taskbar-lyric-geometry PROPERTIES TIMEOUT 20)
qt_add_executable(echo-taskbar-lyric-preferences-test TaskbarLyricPreferencesTest.cpp)
target_link_libraries(echo-taskbar-lyric-preferences-test PRIVATE echo_shell Qt6::Test)
add_test(NAME taskbar-lyric-preferences COMMAND echo-taskbar-lyric-preferences-test)
set_tests_properties(taskbar-lyric-preferences PROPERTIES TIMEOUT 20)
qt_add_executable(echo-menu-bar-lyric-test MenuBarLyricTest.cpp)
target_link_libraries(echo-menu-bar-lyric-test PRIVATE echo_shell echo_theme Qt6::Test)
add_test(NAME menu-bar-lyric COMMAND echo-menu-bar-lyric-test)
set_tests_properties(menu-bar-lyric PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
if(APPLE)
    qt_add_executable(echo-mac-menu-bar-lyric-test MacMenuBarLyricTest.mm)
    target_link_libraries(
        echo-mac-menu-bar-lyric-test PRIVATE echo_platform Qt6::Test "-framework Cocoa"
                                             "-framework QuartzCore"
    )
    set_source_files_properties(MacMenuBarLyricTest.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    add_test(NAME mac-menu-bar-lyric COMMAND echo-mac-menu-bar-lyric-test)
    set_tests_properties(mac-menu-bar-lyric PROPERTIES TIMEOUT 30)
    add_test(NAME mac-menu-bar-status-lifecycle
             COMMAND echo-menu-bar-lyric-test oneStatusItemOwnsIconLyricsAndBackgroundHiding
    )
    set_tests_properties(
        mac-menu-bar-status-lifecycle PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa" TIMEOUT 30
                                                 RUN_SERIAL TRUE
    )
endif()
qt_add_executable(echo-taskbar-progress-state-test TaskbarProgressStateTest.cpp)
target_link_libraries(echo-taskbar-progress-state-test PRIVATE echo_platform Qt6::Test)
add_test(NAME taskbar-progress-state COMMAND echo-taskbar-progress-state-test)
set_tests_properties(taskbar-progress-state PROPERTIES TIMEOUT 20)
# The preview bitmap follows the size DWM names; a square tile stretched into a
# non-square card is what squashed the cover to the left half.
qt_add_executable(echo-taskbar-thumbnail-layout-test TaskbarThumbnailLayoutTest.cpp)
target_link_libraries(echo-taskbar-thumbnail-layout-test PRIVATE echo_platform Qt6::Test)
add_test(NAME taskbar-thumbnail-layout COMMAND echo-taskbar-thumbnail-layout-test)
set_tests_properties(taskbar-thumbnail-layout PROPERTIES TIMEOUT 20)
# Windows 10 hands a thumbnail toolbar click over with the toolbar control in
# lParam, Windows 11 with null; keying on lParam left the buttons dead on
# Windows 10. The push order is pinned too: buttons go out only once Explorer
# has a taskbar button for the window.
qt_add_executable(echo-taskbar-thumbar-state-test TaskbarThumbarStateTest.cpp)
target_link_libraries(echo-taskbar-thumbar-state-test PRIVATE echo_platform Qt6::Test)
add_test(NAME taskbar-thumbar-state COMMAND echo-taskbar-thumbar-state-test)
set_tests_properties(taskbar-thumbar-state PROPERTIES TIMEOUT 20)
if(WIN32)
    qt_add_executable(echo-windows-app-identity-test WindowsAppIdentityTest.cpp)
    target_link_libraries(echo-windows-app-identity-test PRIVATE echo_platform Qt6::Test)
    add_test(NAME windows-app-identity COMMAND echo-windows-app-identity-test)
    set_tests_properties(windows-app-identity PROPERTIES TIMEOUT 20)
endif()
qt_add_executable(echo-taskbar-button-test TaskbarButtonControllerTest.cpp)
target_link_libraries(echo-taskbar-button-test PRIVATE echo_shell Qt6::Test)
add_test(NAME taskbar-button COMMAND echo-taskbar-button-test)
set_tests_properties(taskbar-button PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
qt_add_executable(echo-cast-discovery-test CastDiscoveryTest.cpp)
qt_add_executable(echo-cast-media-test CastMediaTest.cpp)
target_link_libraries(
    echo-cast-media-test PRIVATE echo_playback_service echo_network Qt6::Gui Qt6::Network Qt6::Test
)
add_test(NAME cast-media COMMAND echo-cast-media-test)
set_tests_properties(cast-media PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
target_link_libraries(echo-cast-discovery-test PRIVATE echo_playback_service Qt6::Test)
add_test(NAME cast-discovery COMMAND echo-cast-discovery-test)
set_tests_properties(cast-discovery PROPERTIES TIMEOUT 20)
qt_add_executable(echo-single-instance-test SingleInstanceTest.cpp)
target_link_libraries(echo-single-instance-test PRIVATE echo_platform Qt6::Test)
add_test(NAME single-instance COMMAND echo-single-instance-test)
set_tests_properties(single-instance PROPERTIES TIMEOUT 30)
qt_add_executable(echo-relaunch-test RelaunchTest.cpp)
set_target_properties(echo-relaunch-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(echo-relaunch-test PRIVATE echo_platform Qt6::Test)
add_test(NAME relaunch COMMAND echo-relaunch-test)
set_tests_properties(relaunch PROPERTIES TIMEOUT 30)
target_link_libraries(
    echo-foundation-test PRIVATE echo_account echo_library echo_network echo_storage Qt6::Test
)
add_test(NAME foundation COMMAND echo-foundation-test)
qt_add_executable(echo-account-persistence-test AccountPersistenceTest.cpp)
target_link_libraries(
    echo-account-persistence-test PRIVATE echo_account echo_storage Qt6::Gui Qt6::Sql Qt6::Test
)
add_test(NAME account-persistence COMMAND echo-account-persistence-test)
set_tests_properties(
    account-persistence PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-account-persistence-test)
qt_add_executable(echo-playlist-mutation-test PlaylistMutationTest.cpp)
target_link_libraries(echo-playlist-mutation-test PRIVATE echo_library Qt6::Test)
add_test(NAME playlist-mutations COMMAND echo-playlist-mutation-test)
qt_add_executable(echo-sidebar-navigation-test SidebarNavigationTest.cpp)
target_link_libraries(echo-sidebar-navigation-test PRIVATE echo_shell echo_libraryui Qt6::Test)
add_test(NAME sidebar-navigation COMMAND echo-sidebar-navigation-test)
echo_copy_rust_runtime(echo-sidebar-navigation-test)
qt_add_executable(echo-song-playback-ui-test SongPlaybackUiTest.cpp)
qt_add_executable(echo-text-ink-metrics-test TextInkMetricsTest.cpp)
target_include_directories(echo-text-ink-metrics-test PRIVATE ../../modules/EchoMusic/Controls)
target_link_libraries(echo-text-ink-metrics-test PRIVATE echo_controls Qt6::Quick Qt6::Test)
add_test(NAME text-ink-metrics COMMAND echo-text-ink-metrics-test)
set_tests_properties(text-ink-metrics PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
target_link_libraries(
    echo-song-playback-ui-test
    PRIVATE echo_search
            echo_controls
            echo_searchplugin
            echo_music
            echo_musicplugin
            echo_theme
            echo_themeplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME song-playback-ui COMMAND echo-song-playback-ui-test)
set_tests_properties(
    song-playback-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-song-playback-ui-test)
qt_add_executable(echo-playback-button-ui-test PlaybackButtonUiTest.cpp)
target_link_libraries(
    echo-playback-button-ui-test
    PRIVATE echo_discovery
            echo_discoveryplugin
            echo_search
            echo_searchplugin
            echo_playback
            echo_playbackplugin
            echo_music
            echo_musicplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME playback-button-ui COMMAND echo-playback-button-ui-test)
set_tests_properties(
    playback-button-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL
                                  TRUE
)
echo_copy_rust_runtime(echo-playback-button-ui-test)
if(APPLE)
    target_link_libraries(echo-playback-button-ui-test PRIVATE echo_native_test_support)
endif()
qt_add_executable(echo-search-model-test SearchModelTest.cpp)
target_link_libraries(echo-search-model-test PRIVATE echo_search echo_music echo_storage Qt6::Test)
add_test(NAME search-model COMMAND echo-search-model-test)
add_test(NAME qml-smoke COMMAND echomusicnext --smoke-test --log-dir
                                "${CMAKE_CURRENT_BINARY_DIR}/logs"
)
# The application has a 30s smoke deadline; reserve time for asynchronous drain
# and the plugin wrapper's own 45s deadline before CTest terminates the process.
set(ECHO_SMOKE_TEST_TIMEOUT 50)
set_tests_properties(
    qml-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT ${ECHO_SMOKE_TEST_TIMEOUT}
)
echo_copy_rust_runtime(echo-search-model-test)
echo_copy_rust_runtime(echo-foundation-test)
echo_copy_rust_runtime(echo-playlist-mutation-test)

# Private binding enumeration is an opt-in diagnostic, not a regular test dependency.
option(ECHO_ENABLE_QML_BINDING_PROBE "Enable Qt-private QML binding diagnostics" OFF)
qt_add_executable(echo-controls-ui-test ControlsUiTest.cpp)
qt_add_executable(
    echo-floating-surface-pixels-test FloatingSurfacePixelsTest.cpp FloatingSurfacePixelsTest.h
)
target_link_libraries(
    echo-floating-surface-pixels-test
    PRIVATE echo_controls
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            Qt6::QuickControls2
            Qt6::QuickPrivate
            Qt6::GuiPrivate
            Qt6::Test
)
add_test(NAME floating-surface-pixels COMMAND echo-floating-surface-pixels-test)
set_tests_properties(
    floating-surface-pixels PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
if(ECHO_ENABLE_QML_BINDING_PROBE)
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS QmlPrivate)
    target_link_libraries(echo-controls-ui-test PRIVATE Qt6::QmlPrivate)
    target_compile_definitions(echo-controls-ui-test PRIVATE ECHO_ENABLE_QML_BINDING_PROBE=1)
endif()
target_include_directories(echo-controls-ui-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(
    echo-controls-ui-test
    PRIVATE controls/ControlsUiTest.h
            controls/ControlsUiTestFixture.h
            controls/ControlsUiInputs.cpp
            controls/ControlsUiPopups.cpp
            controls/ControlsUiTypography.cpp
            controls/ControlsUiMemory.cpp
            controls/ControlsUiEffects.cpp
            controls/ControlsUiBehavior.cpp
            controls/ControlsUiPixelSnap.cpp
            controls/ControlsUiSelectivePixelSnap.cpp
            controls/ControlsUiSelectLifecycle.cpp
)
qt_add_executable(echo-tab-count-alignment-test TabCountAlignmentTest.cpp)
qt_add_executable(echo-background-banding-test BackgroundBandingTest.cpp)
target_link_libraries(
    echo-background-banding-test PRIVATE echo_theme echo_themeplugin Qt6::Quick Qt6::Test
)
add_test(NAME background-banding COMMAND echo-background-banding-test)
set_tests_properties(
    background-banding PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
target_link_libraries(
    echo-tab-count-alignment-test PRIVATE echo_controls echo_controlsplugin echo_theme Qt6::Quick
                                          Qt6::QuickControls2 Qt6::Test
)
add_test(NAME tab-count-alignment COMMAND echo-tab-count-alignment-test)
set_tests_properties(
    tab-count-alignment PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
qt_add_qml_module(
    echo-controls-ui-test
    URI
    EchoMusic.ControlsTests
    VERSION
    1.0
    QML_FILES
    ControlsHarness.qml
    ProgressHarness.qml
    SelectHarness.qml
    BackdropHarness.qml
    PopupScrollHarness.qml
    PopupLoaderHarness.qml
    TypographyHarness.qml
    BadgeTagHarness.qml
    TextTagAlignmentHarness.qml
    DialogLayoutHarness.qml
    ControlSizeHarness.qml
)
target_link_libraries(
    echo-controls-ui-test
    PRIVATE echo_controls
            echo_controlsplugin
            echo_theme
            Qt6::Widgets
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
set(ECHO_CONTROLS_TEST_GROUPS
    controls-ui-inputs controls-ui-popups controls-ui-typography controls-ui-effects
    controls-ui-behavior controls-selective-pixel-snap
)
add_test(NAME popup-loader-optional-properties
         COMMAND echo-controls-ui-test popupLoaderAcceptsOptionalProperties
                 popupTriggersKeepPressToggleAndRetireAcrossInput
)
set_tests_properties(
    popup-loader-optional-properties PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
add_test(
    NAME controls-ui-inputs
    COMMAND
        echo-controls-ui-test continuousAngleWheelPreservesDistanceAndPixelInput
        wheelCancellationAndMotionPreferences pageWheelRegionsPreserveNativeEvents
        imageDensityTracksScaleWithoutTrackingScroll
        imageRequestsCoalesceLayoutAndRetireSynchronously coverRequestsUseSettledBoundedDimensions
        selectProjectionKeepsTypedValuesAndTracksModelChanges selectPublishesPopupAfterConstruction
        filterTriggersShareSelectStyle selectSearchMultiKeyboardPlacementAndVirtualization
        numberInputCommitsAndClampsAcrossAllInputPaths textEditorsShareFocusCaretAndSurfaces
        textEditingMenusShareStyleActionsAndLifetime colorFeedbackDoesNotReenterThemeTransition
        caretsStayOnTheWindowDevicePixelGrid
)
add_test(
    NAME controls-ui-popups
    COMMAND
        echo-controls-ui-test scaledPopupTextKeepsNativePixelResolution
        floatingPanelEdgesAndMenuHeight anchoredPopupsPassOutsideInputAndKeepNestedSurfaces
        menusDrawersAndFileDialogsReleaseAfterClose filePickerPreservesSelectionAndCancelsWithOwner
        businessPopupsAreCreatedOnDemandAndDestroyedAfterExit
        verificationCoverPreservesPopupInstancesAndDrafts tooltipPopupsExistOnlyDuringTheirTrigger
        nativeMenuCancelsVisibleAndDelayedHintsUntilNewHover tooltipPressPreservesClickAndRelease
        dialogHeaderBodyAndFooterShareInsets
        drawerFixedActionsSurviveLongTitlesAndVisibilityChanges
        hintsAvoidTriggersAndWindowEdgesAcrossZoom popupsCancelVisibleAndPendingHints
        popupAndPageTracksShareRightInsetAndRetainDragMapping
)
add_test(
    NAME controls-ui-typography
    COMMAND
        echo-controls-ui-test sendButtonKeepsIconGeometryAndBusyState
        badgeIconAndCountUseSameInkCenter textTagAlignmentAcrossProductionRecipes
        plainTextRetainsInkWithoutTagLayouts sharedControlsRetireUnusedContent
        badgesAndTagsKeepDistinctContracts globalTypographyRetainsFallbackAndLocalStyles
        centeredContentAcrossSizesAndPadding iconTextContentCentersRenderedInk
        allBundledGlyphsTintAndPreserveAlpha
)
add_test(
    NAME controls-ui-effects
    COMMAND
        echo-controls-ui-test scrollContentCannotPaintOverRoundedCornersOrBorder
        popupCornerTilesPreserveCoverageAndHaveNoSeams frostedCornersRetainAntialiasCoverage
        modalCornersTrackAnalyticCoverage modalShadowsPreserveCornerCoverage
        modalFrostedCornersKeepDeviceResolution floatingFrostedLayerKeepsDeviceResolution
        colorPresetsKeepVisibleEdgesInBothThemes backdropSourceIsWindowLocalAndReleasedWhenHidden
        backdropSamplerTracksBothItemTrees floatingSurfaceMatchesRendererCapabilities
        floatingFrostSamplesTheSceneAndStopsOnHide floatingEffectsAreOwnedByVisibleSurfaces
        floatingBorderCompositesOverItsOwnFill themeCustomColorHoverAndRenderedPixels
        sourceActionSurfacesAndSelectStates
)
add_test(
    NAME controls-ui-behavior
    COMMAND
        echo-controls-ui-test actionCursorsFollowAvailabilityAndPreserveEditing
        customActionButtonPreservesQtContentAndInput windowCaptionSeparatesDoubleClickFromDrag
        listLocationPreservesVisibleRowsAndChecksOcclusion
        coverKeepsNativeResolutionUnderAncestorZoom coverCropAndRoundedPixels
        pixelSnapTracksScenePositionAcrossReparentAndWindows thinSurfacesKeepDeviceGrid
        viewPoolResetIsCanceledWithOwner iconRasterTracksZoomAndReleasesWhenHidden
        themeTintKeepsIconsReady clearActionIsOneUserEditButProgrammaticClearIsNot
        boundedListAutoHeightSurvivesReopenAndVariableRows progressClimaxTicksAndWaitPreview
        playPauseTransitionKeepsEndpointsAndInterrupts progressBusyRendersAndRetiresNativeAnimation
        sourcePauseKeepsComparableInkToPlay disabledIconHoverIsOptInAndNeverActivates
        shadowsReleaseTheirNativeMaterials
        sourceControlRolesKeepOrdinaryActionsAndLargeFormsDistinct
)
add_test(NAME controls-ui-hover-scale COMMAND echo-controls-ui-test
                                              iconButtonHoverScalesStableRasterAndHitRegion
)
add_test(NAME controls-selective-pixel-snap
         COMMAND echo-controls-ui-test pixelSnapOnlyTouchesExplicitDrawingSurfaces
                 formerCanvasDrawingsUseNativePixelsAndRelease
)
target_link_libraries(echo-controls-ui-test PRIVATE Qt6::QuickPrivate)
set_tests_properties(controls-selective-pixel-snap PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
set_tests_properties(
    controls-ui-hover-scale PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
add_test(NAME controls-ui-pixel-snap-disabled COMMAND echo-controls-ui-test
                                                      pixelSnapDisabledUsesLogicalGeometry
)
set_tests_properties(
    controls-ui-pixel-snap-disabled
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ECHO_PIXEL_SNAP=0" TIMEOUT 45
)

target_compile_definitions(
    echo-controls-ui-test
    PRIVATE ECHO_ICON_SOURCE_DIR="${PROJECT_SOURCE_DIR}/modules/EchoMusic/Controls/icons"
)
set_tests_properties(
    ${ECHO_CONTROLS_TEST_GROUPS} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
add_test(
    NAME controls-backdrop-software
    COMMAND
        echo-controls-ui-test backdropSourceIsWindowLocalAndReleasedWhenHidden
        backdropSamplerTracksBothItemTrees floatingSurfaceMatchesRendererCapabilities
        floatingFrostSamplesTheSceneAndStopsOnHide floatingEffectsAreOwnedByVisibleSurfaces
)
set_tests_properties(
    controls-backdrop-software
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 30
)

qt_add_executable(echo-shell-test ShellTest.cpp)
qt_add_executable(echo-window-geometry-test WindowGeometryTest.cpp)
target_link_libraries(echo-window-geometry-test PRIVATE echo_shell Qt6::Test)
if(APPLE)
    target_sources(echo-window-geometry-test PRIVATE WindowGeometryMacTest.mm)
    target_link_libraries(echo-window-geometry-test PRIVATE "-framework Cocoa")
endif()
set_target_properties(echo-window-geometry-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
add_test(NAME window-geometry COMMAND echo-window-geometry-test)
set_tests_properties(window-geometry PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
echo_copy_rust_runtime(echo-window-geometry-test)
qt_add_executable(echo-window-resize-test WindowResizeTest.cpp)
target_link_libraries(echo-window-resize-test PRIVATE echo_window_resize Qt6::Qml Qt6::Test)
add_test(NAME window-resize-sync COMMAND echo-window-resize-test)
set_tests_properties(
    window-resize-sync PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
qt_add_executable(echo-native-menus-test NativeMenusTest.cpp)
if(APPLE)
    target_sources(echo-native-menus-test PRIVATE NativeMenusMacTest.mm)
    target_sources(echo-native-menus-test PRIVATE ../../app/assets/icon.icns)
    set_source_files_properties(
        ../../app/assets/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    )
    set_target_properties(
        echo-native-menus-test
        PROPERTIES MACOSX_BUNDLE TRUE
                   MACOSX_BUNDLE_GUI_IDENTIFIER "${ECHO_APPLICATION_ID}.native-menu-probe"
                   MACOSX_BUNDLE_BUNDLE_NAME "EchoMusicNext"
                   MACOSX_BUNDLE_ICON_FILE icon.icns
    )
endif()
target_link_libraries(echo-native-menus-test PRIVATE echo_shell Qt6::Widgets Qt6::Test)
add_test(NAME native-menus COMMAND echo-native-menus-test)
set_tests_properties(native-menus PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
echo_copy_rust_runtime(echo-native-menus-test)
qt_add_qml_module(
    echo-shell-test
    URI
    EchoMusic.ShellTests
    VERSION
    1.0
    QML_FILES
    ShellHarness.qml
    ProbePage.qml
)
target_link_libraries(
    echo-shell-test
    PRIVATE echo_appui
            echo_appuiplugin
            echo_shell
            echo_search
            echo_theme
            Qt6::QuickControls2
            Qt6::Test
)
target_link_libraries(echo-shell-test PRIVATE echo_accountui echo_libraryui)
add_test(NAME shell COMMAND echo-shell-test)
# Includes native input, font/scale matrices and 480 sidebar visibility clicks.
set_tests_properties(shell PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
qt_add_executable(echo-shell-actions-test ShellActionTest.cpp)
target_link_libraries(
    echo-shell-actions-test PRIVATE echo_shell echo_shellplugin echo_controls Qt6::Quick
                                    Qt6::QuickControls2 Qt6::Test
)
add_test(NAME shell-actions COMMAND echo-shell-actions-test)
set_tests_properties(shell-actions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
echo_copy_rust_runtime(echo-shell-test)

qt_add_executable(echo-library-pages-test LibraryPagesTest.cpp)
target_link_libraries(echo-library-pages-test PRIVATE echo_playlists)
target_link_libraries(
    echo-library-pages-test
    PRIVATE echo_theme
            echo_themeplugin
            echo_favorites
            echo_favoritesplugin
            echo_cloud
            echo_cloudplugin
            echo_purchased
            echo_purchasedplugin
            echo_playback_service
            echo_playback
            echo_playbackplugin
            echo_library
            echo_libraryui
            echo_libraryuiplugin
            echo_account
            echo_accountui
            echo_accountuiplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_controls
            echo_controlsplugin
            echo_bridge
            echo_network
            echo_storage
            echo_build_options
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Sql
            Qt6::Test
)
add_test(NAME library-pages COMMAND echo-library-pages-test)
set_tests_properties(library-pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
echo_copy_rust_runtime(echo-library-pages-test)

qt_add_executable(echo-search-ui-test SearchUiTest.cpp)
qt_add_qml_module(
    echo-search-ui-test
    URI
    EchoMusic.SearchUiTests
    VERSION
    1.0
    QML_FILES
    PageScrollHarness.qml
    SongGeometryHarness.qml
)
target_link_libraries(
    echo-search-ui-test
    PRIVATE echo_appui
            echo_appuiplugin
            echo_shell
            echo_search
            echo_theme
            Qt6::QuickControls2
            Qt6::Test
)
target_link_libraries(echo-search-ui-test PRIVATE echo_accountui echo_libraryui)
add_test(NAME search-ui COMMAND echo-search-ui-test)
set_tests_properties(search-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
qt_add_executable(echo-theme-test ThemeTest.cpp)
if(APPLE)
    target_sources(echo-theme-test PRIVATE NativeWindowAppearanceProbe.mm)
    target_link_libraries(echo-theme-test PRIVATE "-framework Cocoa")
endif()
target_compile_definitions(
    echo-theme-test
    PRIVATE ECHO_THEME_GOLDEN="${PROJECT_SOURCE_DIR}/tests/fixtures/theme/accent-goldens.json"
)
target_link_libraries(
    echo-theme-test
    PRIVATE echo_appui
            echo_appuiplugin
            echo_discovery
            echo_shell
            echo_search
            echo_theme
            echo_controls
            Qt6::QuickControls2
            Qt6::Test
)
target_link_libraries(
    echo-theme-test PRIVATE echo_accountui echo_libraryui echo_playlists echo_playlistsplugin
)
add_test(NAME theme COMMAND echo-theme-test)
# Includes async artwork and the finite palette transition/source matrix.
set_tests_properties(theme PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    qt_add_executable(echo-wayland-background-effect-test WaylandBackgroundEffectTest.cpp)
    set_target_properties(
        echo-wayland-background-effect-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE
    )
    target_include_directories(
        echo-wayland-background-effect-test PRIVATE "${CMAKE_BINARY_DIR}/services/platform"
    )
    target_link_libraries(
        echo-wayland-background-effect-test PRIVATE echo_platform Qt6::Test
                                                    PkgConfig::ECHO_WAYLAND_CLIENT
    )
    add_test(NAME wayland-background-effect COMMAND echo-wayland-background-effect-test)
    set_tests_properties(
        wayland-background-effect PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15
    )
endif()
qt_add_executable(echo-system-theme-mode-test SystemThemeModeTest.cpp)
# This test exercises the C++ store only and creates no QML engine or page.
set_target_properties(echo-system-theme-mode-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(echo-system-theme-mode-test PRIVATE echo_theme Qt6::Test)
add_test(NAME system-theme-mode COMMAND echo-system-theme-mode-test)
set_tests_properties(
    system-theme-mode PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15
)
# Exercise the actual Linux D-Bus adapter on an isolated bus, also on macOS
# developer SDKs that provide QtDBus. This is not Linux desktop acceptance.
if(UNIX)
    if(NOT TARGET Qt6::DBus)
        find_package(Qt6 6.12.1 EXACT QUIET COMPONENTS DBus)
    endif()
    if(TARGET Qt6::DBus)
        qt_add_executable(echo-linux-system-theme-test LinuxSystemThemeTest.cpp)
        target_sources(
            echo-linux-system-theme-test PRIVATE ../../modules/EchoMusic/Theme/LinuxSystemTheme.cpp
                                                 ../../modules/EchoMusic/Theme/LinuxSystemTheme.h
        )
        target_include_directories(
            echo-linux-system-theme-test PRIVATE ../../modules/EchoMusic/Theme
        )
        target_link_libraries(echo-linux-system-theme-test PRIVATE Qt6::Gui Qt6::DBus Qt6::Test)
        add_test(NAME linux-system-theme COMMAND echo-linux-system-theme-test)
        set_tests_properties(
            linux-system-theme PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
        )
        if(APPLE)
            # Official macOS Qt loads libdbus dynamically. It is a test-only
            # dependency here; Homebrew's Apple Silicon prefix is not a dyld default.
            find_library(ECHO_TEST_DBUS_LIBRARY NAMES dbus-1)
            if(ECHO_TEST_DBUS_LIBRARY)
                get_filename_component(
                    echo_test_dbus_directory "${ECHO_TEST_DBUS_LIBRARY}" DIRECTORY
                )
                set_tests_properties(
                    linux-system-theme
                    PROPERTIES ENVIRONMENT_MODIFICATION
                               "DYLD_LIBRARY_PATH=path_list_prepend:${echo_test_dbus_directory}"
                )
            endif()
        endif()
    endif()
endif()
if(WIN32)
    add_test(
        NAME windows-window-material
        COMMAND
            echo-theme-test mainWindowCompositionFlags windowsMainWindowMaterialKeepsNativeFrame
            windowsLegacyAccentPreservesTransparentSurface
            windowsCustomCaptionKeepsNativeMouseHover
    )
    set_tests_properties(
        windows-window-material PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" TIMEOUT 45
                                           RUN_SERIAL TRUE
    )
    add_test(NAME windows-window-fullscreen
             COMMAND echo-theme-test windowsFullscreenCoversMonitorAcrossNativeTransitions
    )
    set_tests_properties(
        windows-window-fullscreen PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" TIMEOUT 30
                                             RUN_SERIAL TRUE
    )
    add_test(NAME windows-window-taskbar-toggle
             COMMAND echo-theme-test windowsTaskbarToggleSurvivesEveryBuild
                     windowsTaskbarToggleOnLegacyBuildFlags
    )
    set_tests_properties(
        windows-window-taskbar-toggle PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" TIMEOUT 45
                                                 RUN_SERIAL TRUE
    )
endif()
echo_copy_rust_runtime(echo-search-ui-test)
echo_copy_rust_runtime(echo-theme-test)

qt_add_executable(echo-verification-ui-test VerificationUiTest.cpp)
qt_add_qml_module(
    echo-verification-ui-test
    URI
    EchoMusic.VerificationTests
    VERSION
    1.0
    QML_FILES
    VerificationHarness.qml
)
target_link_libraries(
    echo-verification-ui-test
    PRIVATE echo_accountui
            echo_accountuiplugin
            echo_theme
            Qt6::Core
            Qt6::Gui
            Qt6::Quick
            Qt6::Qml
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME verification-ui COMMAND echo-verification-ui-test)
set_tests_properties(
    verification-ui PROPERTIES ENVIRONMENT
                               "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic" TIMEOUT 45
)
echo_copy_rust_runtime(echo-verification-ui-test)

qt_add_executable(echo-desktop-pages-test DesktopPagesTest.cpp)
target_include_directories(echo-desktop-pages-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(
    echo-desktop-pages-test
    PRIVATE desktop/DesktopPagesDesign.cpp
            desktop/DesktopPagesTest.h
            desktop/DesktopPagesTestFixture.h
            desktop/DesktopPagesSettings1.cpp
            desktop/DesktopPagesSettings2.cpp
            desktop/DesktopPagesSettingsHandoff.cpp
            desktop/DesktopPagesBackground.cpp
            desktop/DesktopPagesPlayback1.cpp
            desktop/DesktopPagesPlayback2.cpp
            desktop/DesktopPagesPlayback3.cpp
            desktop/DesktopPagesNavigation1.cpp
            desktop/DesktopPagesNavigation2.cpp
            desktop/DesktopPagesListeningRanks.cpp
            desktop/DesktopPagesPresentation1.cpp
            desktop/DesktopPagesPresentation2.cpp
            desktop/DesktopPagesPopups.cpp
            desktop/DesktopPagesLibrary.cpp
)
if(APPLE)
    target_sources(echo-desktop-pages-test PRIVATE NativeWindowAppearanceProbe.mm)
    target_link_libraries(echo-desktop-pages-test PRIVATE "-framework Cocoa")
    add_executable(echo-macos-fullscreen-host MACOSX_BUNDLE MacFullscreenHost.mm)
    set_target_properties(
        echo-macos-fullscreen-host
        PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER "${ECHO_APPLICATION_ID}.tests.fullscreen-host"
                   QT_QML_MODULE_NO_IMPORT_SCAN TRUE
    )
    target_compile_options(echo-macos-fullscreen-host PRIVATE -fobjc-arc)
    target_link_libraries(echo-macos-fullscreen-host PRIVATE "-framework Cocoa")
    qt_add_executable(
        echo-mac-floating-test MacFloatingWindowTest.cpp NativeWindowAppearanceProbe.mm
    )
    target_link_libraries(
        echo-mac-floating-test PRIVATE echo_shell Qt6::Widgets Qt6::Test "-framework Cocoa"
    )
    set_target_properties(echo-mac-floating-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    add_dependencies(echo-mac-floating-test echo-macos-fullscreen-host)
    add_test(NAME mac-floating-windows COMMAND echo-mac-floating-test)
    set_tests_properties(
        mac-floating-windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
    )
endif()
qt_add_executable(echo-network-consumers-test NetworkConsumersTest.cpp)
target_link_libraries(
    echo-network-consumers-test PRIVATE echo_network Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
)
set_target_properties(echo-network-consumers-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
add_test(NAME network-consumers COMMAND echo-network-consumers-test)
set_tests_properties(
    network-consumers PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-network-consumers-test)
target_link_libraries(
    echo-desktop-pages-test
    PRIVATE echo_playback
            echo_discovery
            echo_discoveryplugin
            echo_artists
            echo_artistsplugin
            echo_albums
            echo_albumsplugin
            echo_details
            echo_detailsplugin
            echo_startup
            echo_appui
            echo_playlists
            echo_playlistsplugin
            echo_plugins
            echo_plugin_sdk
            echo_plugin_packages
            echo_logging
            echo_appuiplugin
            echo_profile
            echo_profileplugin
            echo_settings
            echo_settingsplugin
            echo_shell
            echo_accountui
            echo_libraryui
            echo_search
            echo_theme
            Qt6::Gui
            Qt6::Qml
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Sql
            Qt6::Test
)
add_test(NAME desktop-lyric-toolbar COMMAND echo-desktop-pages-test desktopLyricToolbarOverflow)
set_tests_properties(
    desktop-lyric-toolbar PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
add_test(NAME compact-window COMMAND echo-desktop-pages-test compactWindowLayout)
set_tests_properties(compact-window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
add_test(
    NAME background-playback
    COMMAND
        echo-desktop-pages-test mainWindowUnloadRestoresProductionUi
        mainWindowBackgroundKeepsPluginPlaybackAndFloating
        mainWindowBackgroundAutoTrackCanChangeQuality
        mainWindowPausedPlaybackResumesAfterOutputRelease
        mainWindowRecoveryRejectsStaleRetirementAndRetriesFailure backgroundRestoresPlaybackPage
)
set_tests_properties(
    background-playback
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic" TIMEOUT 180
)
set(ECHO_DESKTOP_TEST_GROUPS
    desktop-pages-settings
    desktop-pages-settings-handoff
    desktop-pages-playback
    desktop-pages-navigation
    desktop-pages-presentation
    desktop-pages-popups
    desktop-pages-library
)
add_test(NAME playback-minimize-restore COMMAND echo-desktop-pages-test
                                                minimizedWindowRestoresPlaybackPage
)
set_tests_properties(
    playback-minimize-restore
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic" TIMEOUT 60
)
add_test(NAME desktop-pages-settings-handoff
         COMMAND echo-desktop-pages-test lyricSkinGlobalSettingsHandoff
                 lyricSkinSwitchKeepsCatalogAndPageStable
)
add_test(NAME desktop-settings-construction
         COMMAND echo-desktop-pages-test settingsEngineNetworkSwitchAndClose
                 settingsSectionsSurviveGcBetweenCreationSteps
)
set_tests_properties(
    desktop-settings-construction
    PROPERTIES ENVIRONMENT
               "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;MallocScribble=1" TIMEOUT
               180 RUN_SERIAL TRUE
)
add_test(
    NAME desktop-pages-settings
    COMMAND
        echo-desktop-pages-test startupUsesRealFailuresAndReleasesItsEntirePage
        databaseVersionFailureUsesProductionStartupUi
        automaticDatabaseRecoveryShowsNoticeAfterRealStartup
        recoveryStartupWindowRetriesAndExitsWithoutBusinessOwners
        settingsSearchClearRestoresCategoriesAndKeepsFocus
        lyricFontSettingsApplyToProductionWindows
        menuBarLyricsUseMacOnlyProductionSettingsAndRelease
        lyricVariantSettingUsesProductionSelectAndReleasesPopup miniWidthPreferencesClampAndRestore
        lyricSettingsShareCoverPickerAndExcludeTaskbar fullscreenShortcutReachesModalPlaybackPage
        productionExperimentalIdentitySettings productionExperimentalLoggingSettings
        productionNetworkSettingsAutoSaveResetAndTheme settingsSectionIncubationCanBeCancelled
        productionPlayerEngineSettingsDecimalInputAndLifecycle
        productionVariableDialogSizingReopens playbackQueueModeUsesProductionSelection
        settingsDefaultsAndSourceEffectFileManager playbackZoomShortcutsFollowSharedScale
        windowSettingsNeverHideWithoutNativeRecovery startupEntryEscapesBothDesktopParsingLayers
        sidebarLayoutPersistsAndKeepsGroupsAndOneShortcut sidebarShortcutCollapseFrames
        sidebarShortcutHoverDragAcrossThemesAndScales sidebarShortcutHoverDragAndFocus
        signedOutAccountPopoverAndOddShortcutWidths remainingSettingsProductionSections
        settingsFilterAndUnsupportedProviderNeverLoadStub
        globalFontUsesInstalledFamilyAndRestoresPreference
        productionProfileSettingsAndSidebarOverlays
)
add_test(
    NAME desktop-pages-playback
    COMMAND
        echo-desktop-pages-test playbackQueueLocationSkipsVisibleCurrentSong
        playbackFallbackControlsUseProductionUi floatingLyricsFollowRealAudioAndStopMotionOnPause
        desktopLyricToggleDiscardsDepartingSubtitles
        desktopLyricsKeepRenderingUnderTranslucentOcclusion
        miniProgressVolumeBackdropFavoriteAndDesktopBadge miniQueueRendersAndScrolls
        miniScaleAndMenuUseProductionSurfaces miniVolumeDismissesAcrossHost
        nativeInputPreparationSurvivesWindowRetirement
        floatingPreferencesAndFilteredTimelineKeepIdentity
        desktopLyricsMatchSourceChromeAndHoverUnlock desktopLyricWindowShowsWhileMainHidden
        nativeFloatingWindowsShareStateAndReleaseAcrossCycles
        nativePlaybackSurvivesRepeatedAppearanceUpdates
        productionHeaderWindowActionsStayAtRightEdge playbackQueueEmptyIndicatorAndCloseIcon
        playbackChromeMatchesSource playbackLoadingRevealsFinalPlayPauseIcon
        playbackToolbarsMatchSourceAcrossWidths productionPlaybackPopoverSpacingAndEffectMarkers
        productionEmbeddedLyricsFromActualReader productionLyricPreviewKeepsSymmetricInsets
        productionLyricKeywordSearchFromLiveNativeApi
        productionLyricAutomaticFallbackFromLiveNativeApi productionLyricSelectionFromLiveNativeApi
        realPlaybackSurfacesAndBoundedFiftyThousandQueue
)
add_test(
    NAME desktop-pages-navigation
    COMMAND
        echo-desktop-pages-test productionPopupsFollowRequestOwnership
        playerMetadataLinksUseProductionRoutes profileWritesRejectInvalidDraftAndCancelOlderRead
        avatarUploadRejectsInvalidFilesAndIgnoresOldAccountCompletion
        productionCollectionAndSocialEntrypoints productionChatBubblesKeepBalancedTextInsets
        socialAndDeviceCachesBelongToAccountAndTab productionSidebarImportEntranceAndModes
        productionSidebarOrderEditor sidebarHomeAndDragTransaction
        sidebarHistoryNavigationRevealsPlaylistSection productionSidebarScrollbar
        productionSidebarCardsMenusAndLayout sidebarResizeKeepsContinuousGeometryAndIdentity
        sidebarShortcutCandidatesNavigateAndKeepResourceSnapshots
        accountProfileAndGradeRejectOldAccountResult
        profileGrowthSeparatesMembershipAndListeningAcrossAccounts
        fixedProfileSocialAndSidebarActionsKeepIntrinsicWidths
        socialMetadataCentersAcrossTabsAndDetails productionProfileNameTagsStayAligned
        productionProfileFieldsAndMembershipDates profileMembershipDatesUseAllAvailableWidth
        productionAccountSurfacesAndAnchors profileEditorKeepsEqualColumnsAndDateActionsClear
        profileEditorValidationFeedbackStaysVisibleWithoutScrolling
        profileDevicesKeepInlineStatusAndBoundedViewport profileRelatedScrollBarsUseNativeMapping
)
add_test(
    NAME desktop-pages-presentation
    COMMAND
        echo-desktop-pages-test audibleTransitionPublishesOneToastThroughShell
        nativePlaybackFailurePublishesVisibleToast toastKeepsPlacementAcrossPlaybackPageSwitches
        sidebarPluginRegistrationKeepsHeaderVisible nativeOutputDeviceSelectHasOneDefaultChoice
        committedTrackClimaxFromLiveNativeApi productionEffectPanelAlignmentAndCompactContentTabs
        productionResolvedQualityMarksPickerAndToolbar productionCastQualityLimitFollowsDevice
        productionAddToReopenStableHeight productionAddToHeaderAlignment
        productionAddToGroupCollapse productionAddToQueueActions
        productionAddToFailureUsesOnlyToast
        preferencesPreserveUnknownTagsValidateAndKeepFailedDraft
        missingMembershipCodesKeepProductsWithoutInventingKnownRights
        missingPreferenceFactsDoNotBecomeExplicitClears liveSameAvatarThroughQtService
        screenshotTargetSnapshotAndDuplicateConfirmation
        incompleteAndRepeatedLibraryIdsKeepEveryRow
        libraryConsumersAcceptPageEchoAndCountVariations identityProjectionAndSessionIsolation
        productionIdentitySummaryAndAvatarCorners
        transparentAvatarsRetireFallbackInCommentsAndSidebar liveContentBlacklistThroughQtService
        contentBlacklistPaginationRemovalAndSessionIsolation
        productionContentBlacklistKeepsPreferencesDraftAndVirtualScroll
        deviceRemovalRequiresConfirmationRefreshAndCurrentSession
)
add_test(
    NAME desktop-pages-popups
    COMMAND
        echo-desktop-pages-test productionCastPopupUnifiesDeviceSources
        productionQualityPopupContainsAndScrollsAllOptions
        productionPopoversSwitchOnOneOutsideClick productionPopoverButtonsToggleAcrossThemesAndZoom
        productionVolumeGainSurfaces taskIndicatorUsesSingleDot
)
add_test(NAME volume-gain-ui COMMAND echo-desktop-pages-test productionVolumeGainSurfaces)
set_tests_properties(
    volume-gain-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE
)
add_test(
    NAME desktop-pages-library
    COMMAND
        echo-desktop-pages-test livePlaylistImportsThroughQtService
        playlistImportBackgroundResultsStopAndSessionIsolation
        playlistOrderKeepsFixedSlotsAndRejectsChangedVersions
        songMenuBlacklistUsesIndexLoadAndSharedWriteChannel
)

set_tests_properties(
    ${ECHO_DESKTOP_TEST_GROUPS} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-desktop-pages-test)

qt_add_executable(echo-logging-test LoggingTest.cpp)
set_target_properties(echo-logging-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(echo-logging-test PRIVATE echo_logging echo_bridge Qt6::Qml Qt6::Test)
add_test(NAME logging COMMAND echo-logging-test)
set_tests_properties(logging PROPERTIES TIMEOUT 30)
echo_copy_rust_runtime(echo-logging-test)
qt_add_executable(echo-crash-probe CrashProbe.cpp)
qt_add_executable(echo-plugin-import-capture-test PluginImportCaptureTest.cpp)
target_include_directories(
    echo-plugin-import-capture-test PRIVATE ${PROJECT_SOURCE_DIR}/modules/EchoMusic/Plugins
)
target_link_libraries(
    echo-plugin-import-capture-test PRIVATE echo_plugin_packages echo_crash_diagnostics Qt6::Test
                                            Qt6::Concurrent
)
echo_copy_rust_runtime(echo-plugin-import-capture-test)
add_test(NAME plugin-import-capture COMMAND echo-plugin-import-capture-test)
set_tests_properties(plugin-import-capture PROPERTIES TIMEOUT 30)
target_link_libraries(echo-crash-probe PRIVATE echo_logging Qt6::Core)
echo_copy_rust_runtime(echo-crash-probe)
echo_copy_crash_runtime(echo-crash-probe)
qt_add_executable(echo-crash-diagnostics-test CrashDiagnosticsTest.cpp)
target_link_libraries(
    echo-crash-diagnostics-test PRIVATE echo_crash_diagnostics Qt6::Core Qt6::Test crashpad::client
)
add_dependencies(echo-crash-diagnostics-test echo-crash-probe)
add_test(NAME crash-diagnostics COMMAND echo-crash-diagnostics-test)
set_tests_properties(crash-diagnostics PROPERTIES TIMEOUT 180)

add_test(NAME diagnostic-settings COMMAND echo-desktop-pages-test
                                          productionDiagnosticRecordsAndExport
)
set_tests_properties(
    diagnostic-settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)

qt_add_executable(echo-diagnostic-service-test DiagnosticServiceTest.cpp)
target_include_directories(echo-diagnostic-service-test PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(echo-diagnostic-service-test PRIVATE echo_logging Qt6::Test crashpad::client)
add_dependencies(echo-diagnostic-service-test echo-crash-probe)
add_test(NAME diagnostic-service COMMAND echo-diagnostic-service-test)
set_tests_properties(diagnostic-service PROPERTIES TIMEOUT 120)
echo_copy_rust_runtime(echo-diagnostic-service-test)

qt_add_executable(echo-playback-test PlaybackTest.cpp)
qt_add_executable(echo-effect-catalog-test AudioEffectCatalogTest.cpp)
qt_add_qml_module(
    echo-effect-catalog-test URI EchoMusic.EffectSearchTests QML_FILES EffectSearchHarness.qml
)
target_link_libraries(
    echo-effect-catalog-test
    PRIVATE echo_playback
            echo_playbackplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Widgets
            Qt6::QuickControls2
            Qt6::Test
            Qt6::Sql
)
add_test(
    NAME effect-catalog
    COMMAND
        echo-effect-catalog-test searchAcrossPagesAndStableActivation
        relevantOrderAndSupersededSearch categoriesBrandsAndAliasesRetainTheirQueries
        completenessPauseResumeAndRepeatedPage diskCacheNeverRestoresAuthorizationOrSignedUrls
        validationFindsLaterPagesAndRetiresRemovedEntries cacheFailuresAndTruncatedCoverage
        largeDirectorySearchAndCoverageLimit cachedRevalidationKeepsStableRowsAndCovers
        combinedEffectsExposeIrWithoutClaimingVpfSupport artistEffectSwitching
        artistEffectCatalogAndProvider artistEffectReopen
        windowedReadsStayBoundedAndRestoreColdAnchors
        completelyLostCacheRefetchesWithoutLosingSearchOrPosition
        unlinkedCachePreservesReadableRecords legacyCacheUpgradeAndOversizedRecordsStayReadable
        unobservedProjectionKeepsMetadataUpdatesIncremental
)
set_tests_properties(effect-catalog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
add_test(NAME effect-catalog-ui COMMAND echo-effect-catalog-test productionPopupSearchAndReopen)
set_tests_properties(effect-catalog-ui PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
echo_copy_rust_runtime(echo-effect-catalog-test)
qt_add_executable(echo-player-engine-settings-test PlayerEngineSettingsTest.cpp)
target_link_libraries(echo-player-engine-settings-test PRIVATE echo_playback_service Qt6::Test)
add_test(NAME player-engine-settings COMMAND echo-player-engine-settings-test)
set_tests_properties(player-engine-settings PROPERTIES TIMEOUT 45)
echo_copy_rust_runtime(echo-player-engine-settings-test)
target_link_libraries(echo-playback-test PRIVATE echo_playback_service Qt6::Test)
add_test(NAME playback COMMAND echo-playback-test)
set_tests_properties(playback PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
echo_copy_rust_runtime(echo-playback-test)

qt_add_executable(echo-toast-service-test ToastServiceTest.cpp)
target_link_libraries(echo-toast-service-test PRIVATE echo_shell Qt6::Test)
add_test(NAME toast-service COMMAND echo-toast-service-test)
set_tests_properties(toast-service PROPERTIES TIMEOUT 15)
qt_add_executable(echo-plugin-process-fixture plugins/PluginProcessFixture.cpp)
target_link_libraries(echo-plugin-process-fixture PRIVATE Qt6::Core)
qt_add_executable(echo-plugin-runtime-test PluginRuntimeTest.cpp)
qt_add_executable(echo-plugin-management-presentation-test PluginManagementPresentationTest.cpp)
target_link_libraries(
    echo-plugin-management-presentation-test PRIVATE echo_plugins echo_pluginsplugin echo_theme
                                                     echo_themeplugin Qt6::QuickControls2 Qt6::Test
)
echo_copy_rust_runtime(echo-plugin-management-presentation-test)
add_test(NAME plugin-management-presentation COMMAND echo-plugin-management-presentation-test)
set_tests_properties(
    plugin-management-presentation
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 90
)
add_dependencies(echo-plugin-runtime-test echo-plugin-process-fixture)
target_compile_definitions(
    echo-plugin-runtime-test
    PRIVATE ECHO_PLUGIN_PROCESS_FIXTURE="$<TARGET_FILE:echo-plugin-process-fixture>"
)
target_include_directories(echo-plugin-runtime-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(
    echo-plugin-runtime-test
    PRIVATE plugins/PluginRuntimeShaderSources.cpp
            plugins/PluginRuntimeGlyphAtlases.cpp
            plugins/PluginRuntimeTextureSources.cpp
            plugins/PluginRuntimeGraphics.cpp
            plugins/PluginRuntimeGraphicsResources.cpp
            plugins/PluginRuntimeGraphicsSharing.cpp
            plugins/PluginRuntimeTest.h
            plugins/PluginRuntimeTestFixture.h
            plugins/PluginRuntimeManagement1.cpp
            plugins/PluginRuntimeManagement2.cpp
            plugins/PluginRuntimeManagementFirstOpen.cpp
            plugins/PluginRuntimeDistribution.cpp
            plugins/PluginRuntimeArchiveDownload.cpp
            plugins/PluginRuntimeUpdateTasks.cpp
            plugins/PluginRuntimeInstalledCatalog.cpp
            plugins/PluginRuntimeRuntime.cpp
            plugins/PluginRuntimePlatforms.cpp
            plugins/PluginRuntimeCardUx.cpp
            plugins/PluginRuntimeShutdown.cpp
            plugins/PluginRuntimeDependencies.cpp
            plugins/PluginRuntimeInterop.cpp
            plugins/PluginRuntimeJson.cpp
            plugins/PluginRuntimeCommandPackages.cpp
            plugins/PluginRuntimePresentationServices.cpp
            plugins/PluginRuntimeCapabilities.cpp
            plugins/PluginRuntimeComposition.cpp
            plugins/PluginRuntimeCompositionBoundaries.cpp
            plugins/PluginRuntimeUiContracts.cpp
            plugins/PluginRuntimeUiModels.cpp
            plugins/PluginRuntimeUiParts.cpp
            plugins/PluginRuntimeAppearance.cpp
            plugins/PluginRuntimeEcosystemFixture.h
            plugins/PluginRuntimeEcosystem.cpp
            plugins/PluginRuntimeEffects.cpp
            plugins/PluginRuntimeBusiness.cpp
            plugins/PluginRuntimeSources.cpp
            plugins/PluginRuntimeFavorites.cpp
            plugins/PluginRuntimeDynamicCover.cpp
            plugins/PluginRuntimeHostAccess.cpp
            plugins/PluginRuntimeManagement.cpp
            plugins/PluginRuntimeSessionUi.cpp
            plugins/PluginRuntimeSharing.cpp
            plugins/PluginRuntimeInput.cpp
            plugins/PluginRuntimeProcessIntercept.cpp
            plugins/PluginRuntimeWindowNetwork.cpp
            plugins/PluginRuntimeWebSocketClient.cpp
            plugins/PluginRuntimeBackups.cpp
            plugins/PluginRuntimeSqlite.cpp
            plugins/PluginRuntimeFiles.cpp
            plugins/PluginRuntimeLyrics.cpp
)
target_link_libraries(
    echo-plugin-runtime-test
    PRIVATE echo_settings
            echo_logging
            echo_settingsplugin
            echo_music
            echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Multimedia
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
set(ECHO_PLUGINS_TEST_GROUPS
    plugin-runtime-management
    plugin-runtime-runtime
    plugin-runtime-shutdown
    plugin-runtime-dependencies
    plugin-runtime-json
    plugin-runtime-capabilities
    plugin-runtime-ui-parts
    plugin-runtime-appearance
    plugin-runtime-files
    plugin-runtime-sqlite
    plugin-runtime-backups
    plugin-runtime-window-network
    plugin-runtime-ecosystem
)
add_test(
    NAME plugin-native-touchpad
    COMMAND
        echo-plugin-runtime-test nativeTouchpadAccessAndPlatformStatus
        touchpadHybridFramesAndGestures touchpadSubscriptionsAndRetirement photoWallNativeTouchpad
)
set_tests_properties(
    plugin-native-touchpad
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 45
)
add_test(NAME plugin-shared-popup-trigger COMMAND echo-plugin-runtime-test
                                                  pluginSharedPopupTriggersUseHostControls
)
set_tests_properties(
    plugin-shared-popup-trigger
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 45
               RUN_SERIAL TRUE
)
add_test(
    NAME plugin-runtime-favorites
    COMMAND
        echo-plugin-runtime-test favoriteProviderPageAndPlayerbarStaySynchronized
        favoriteProviderErrorsCancellationAndNamespaces
        favoriteProviderTimeoutAbortsLinkedOperation
        favoriteProviderReplacementAndAccountRetireOldResults
)
set_tests_properties(
    plugin-runtime-favorites
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 45
)
add_test(
    NAME plugin-runtime-process-intercept
    COMMAND
        echo-plugin-runtime-test processAuthorizationOwnershipAndTreeRetirement
        processCancellationAccountAndContentGrant hostInterceptorsPriorityForwardOnceAndOrigin
        hostInterceptorsCancellationRetirementAndErrors
        hostInterceptorAuthorizationRevocationAndSessionIsolation
        hostTransportMocksRecoveryAndCancellation
)
set_tests_properties(
    plugin-runtime-process-intercept PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
add_test(
    NAME plugin-runtime-window-network
    COMMAND
        echo-plugin-runtime-test customWindowsRealEntryScopesAndRetirement
        pluginWindowIgnoresMainWindowMinimize resourceAuthorizationDenialCancelAndIsolation
        resourceAuthorizationBatchesAndSerializes resourceAuthorizationCancelBatchAndAccount
        resourceAuthorizationDoesNotConsumeActivationDeadline
        tcpRealBinaryCancellationAndRevocation tcpUsesSharedDohWithoutChangingItsDirectRoute
        tcpHalfCloseReceivesResponseAfterFin localHttpRealRequestsChunkingAndErrors
        localWebSocketUpgradeBinaryPingAndLimits resourceAccountAndDisableDrainRealTransports
)
if(WIN32)
    add_test(NAME windows-floating-windows COMMAND echo-desktop-pages-test
                                                   floatingWindowsIgnoreMainWindowMinimize
    )
    add_test(NAME windows-plugin-floating-window COMMAND echo-plugin-runtime-test
                                                         pluginWindowIgnoresMainWindowMinimize
    )
    set_tests_properties(
        windows-floating-windows windows-plugin-floating-window
        PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" RUN_SERIAL TRUE TIMEOUT 45
    )
endif()
add_test(
    NAME plugin-runtime-backups
    COMMAND
        echo-plugin-runtime-test backupsCreateInspectTokensAndStorageBarrier
        backupsProvidersUseRealUiAndRetire backupsRestoreCommitAndRollback
        builtWebDavProviderAndSettingsLifecycle
)
add_test(
    NAME plugin-runtime-sqlite
    COMMAND
        echo-plugin-runtime-test sqliteBindingsMigrationsAndTransactions
        sqliteValidationReadOnlyAndRollback sqliteIsolationCancellationAndRetirement
        sqliteUpdateFailureRestoresManagedDatabase
)
add_test(NAME plugin-runtime-dynamic-cover
         COMMAND echo-plugin-runtime-test pluginDynamicCoverPresentation
                 pluginOptionalBusinessResponses
)
set_tests_properties(
    plugin-runtime-dynamic-cover PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_test(
    NAME plugin-runtime-ecosystem
    COMMAND
        echo-plugin-runtime-test ecosystemTasksActionsRetentionAndAccountLifetime
        ecosystemSidebarSongMenuAndPresentation ecosystemShortcutsToastAndScroll
        ecosystemLyricsNativeContextsStylesAndReclamation
        ecosystemBusinessRequestsAndSharedVerification
)
add_test(
    NAME plugin-runtime-distribution
    COMMAND
        echo-plugin-runtime-test crossRepositoryCatalogInstallAndFailureIsolation
        flatDirectoriesDataManagementAndReinstallIsolation processLaunchFlagAcrossPluginScopes
        platformManifestValidationAndDependencies platformInstallationUpdateAndStartup
        platformCatalogCacheAndProductionCard
)
set_tests_properties(
    plugin-runtime-distribution PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)

add_test(
    NAME plugin-runtime-management
    COMMAND
        echo-plugin-runtime-test sharedPluginVersionWarnings
        sharedPluginPagePresentationAndRedirect catalogInstallationSourceIsNotCompatibility
        rootDirectoryDiscoveryUpdatesAndRemovesOwnedInput
        rootDiscoverySkipsStoresAndContinuesPastInvalidInput
        refreshReloadsAllInstalledPluginsAndPreservesDisabledState
        installedRefreshKeepsMarketplaceAndReportsOnce directoryActionOpensTheDisplayedRoot
        managementUpdateRollsBackPackageAndPrivateData manualReplacementPreservesDataAndRollsBack
        manualReplacementBatchCancellation manualReplacementConfirmationUi
        localBatchContinuesAfterInvalidPackage localReplacementDuringCatalogRefresh
        arrivingInstallFilesCompleteDependencyBatch qtFileOpenQueuesBeforeServiceInitialization
        githubMirrorFallbackAndPostShareUnifiedProxy
        marketplaceIconsUseAcceleratorAndOriginFallback
        marketplaceFreshContentAndValidationFallback marketplaceManifestRetries
        sourceCatalogNetworkCacheAndOfficialProtection managementHeaderAndLoadingContentStayAligned
        marketplaceNetworkFailureClassification marketplaceNetworkFailureDetailsUi
        managementPageUsesProductionModelsAndDialogs
        marketplaceInstallsActualPackageAndRejectsTampering safeModeSwitch
        pluginCardStateChangesPreserveDelegateAndScroll pluginViewSwitchKeepsHeaderAnchor
        pluginCardPresentationStates pluginCatalogRecyclingRetainsScrollGeometry
        taskProgressPreservesExpandedDialogGeometry
)
add_test(
    NAME plugin-archive-download
    COMMAND
        echo-plugin-runtime-test marketplaceArchiveInstallsStreamedPackage
        archiveDownloadBoundedReceiverAndStorageFailures marketplaceArchiveStreamsToFile
        marketplaceArchiveFailuresClean marketplaceArchiveCancelRetiresStaging
)
set_tests_properties(
    plugin-archive-download PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_test(
    NAME plugin-update-tasks
    COMMAND
        echo-plugin-runtime-test installedCatalogHeatAndOrder marketplaceHeatManualRetry
        marketplaceHeatScaleAndOrder marketplaceCatalogGroupsIdsAndSelectsPublisher
        marketplacePublisherUpdatesRetainIdentityAndData
        marketplaceUpdateTasksFilterDismissAndReplace marketplaceUpdateActionsFollowRuntime
        marketplaceUpdateTasksRunBatchAndRetry marketplaceStartupCheckDefersRecoversAndStops
)
set_tests_properties(
    plugin-update-tasks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_test(
    NAME plugin-runtime-runtime
    COMMAND
        echo-plugin-runtime-test pluginDiagnosticsReachUnifiedLog packageIntegrityAndCompatibility
        reloadUsesNewCodeUrlAndIdentity actualHttpAndCancellation httpOriginReuse
)
add_test(
    NAME plugin-runtime-shutdown
    COMMAND
        echo-plugin-runtime-test dependencyGraphAndVersionFailuresNeverExecuteCode
        metadataCommitFailureRetiresNewCodeAndRetainsRecoverySnapshot
        backupBarrierDrainsScopesWithoutChangingEnabledPreference realActivationSdkAndRetirement
        failureRollsBackAndPendingActivationCancels applicationQuitDrainsPluginIoFixture
        applicationQuitDrainsPluginIo ioDestructionJoinsAcceptedStorageWrites
        interruptedProcessFixture killedProcessRecovery promiseCanceledBeforeCommit
        rejectedPromiseAndLifecycleTimeout persistedInstallAndSafeMode
)
add_test(
    NAME plugin-runtime-dependencies
    COMMAND
        echo-plugin-runtime-test publicPluginCatalogCommandsAndRetirement
        publicPluginCatalogScopeAccountAndReplacement
        dependentServicesActivationCancellationAndProviderReload
        optionalDependencyAndServiceLeasePreserveOwnership
)
add_test(NAME plugin-runtime-management-sdk
         COMMAND echo-plugin-runtime-test installedPluginDirectoryAndControl
                 installedPluginAuthorizationAndLifetime installedPluginDependencyProtection
)
set_tests_properties(
    plugin-runtime-management-sdk PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_test(
    NAME plugin-runtime-host-settings
    COMMAND
        echo-plugin-runtime-test hostNavigationRoutesHistoryCancellationAndAccount
        hostSettingsPersistenceSubscriptionsAndRevocation lyricControlsAndProgressSnapping
        lyricSpacingPerSkin hostNetworkSettingsPersistencePermissionsAndRetirement
        builtGithubAccelerateStartupAndTakeover
)
set_tests_properties(
    plugin-runtime-host-settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)

add_test(
    NAME plugin-runtime-json
    COMMAND
        echo-plugin-runtime-test operationJsonArraysAcrossIoCommandsAndQml
        operationNativeHandlesAndTerminalResults activationStorageReadsPersistedValuesAndErrors
        privateCommandNamesStayWithinQmlPluginScopes privateCommandRoutingThroughSettingsAndDialogs
        pluginQueueValidationReportsFieldAndKeepsState
)
add_test(
    NAME plugin-runtime-capabilities
    COMMAND
        echo-plugin-runtime-test settingsContributionRetiresWithScope
        statisticsUseSampledWireAndRejectInvalidNumbers spectrumCapabilityAndOwnerLifetime
        spectrumTypedFrames builtAuthorPackageCommands builtAuthorPackageSpectrumEntry
        builtAuthorPackageSettingsPaletteAndMaterial
)

add_test(
    NAME plugin-runtime-ui-parts
    COMMAND
        echo-plugin-runtime-test uiStyleLayersRestoreLiveBindings
        uiPartsIdentityObservationAndPublicActions uiPartMountsReplaceAndRetire
        uiPartsProductionPlaybackAndMini uiPartInstanceStylesAndLeasesStayBounded
        uiSemanticDiscoveryAndAncestryStayLazy uiNamedDiscoverySharesOnlyRequestedBranches
        uiAutomaticGeometryObservationIsDemandOwned uiPresentationChangesDoNotRescanStableDelegates
        uiPooledDelegatesRetainDiscoveryObjects uiSemanticVirtualDelegatesRetireWithoutDiscovery
        uiIndexBucketsPreserveSetValues
)

add_test(
    NAME plugin-runtime-appearance
    COMMAND
        echo-plugin-runtime-test appearanceInheritedSettings
        appearanceCatalogConfigurationAndRetirement appearanceProductionThemeSkinAndMini
        appearanceSkinRestart appearanceSkinHostBackground appearanceWallpaperHostBackground
        appearanceNativeFallbackRetirement appearanceErrorsAndActivationRollback
        playbackPresentationAndFloatingSdk
)

qt_add_executable(echo-plugin-file-commit-test PluginFileCommitTest.cpp)
target_include_directories(
    echo-plugin-file-commit-test PRIVATE ${PROJECT_SOURCE_DIR}/services/pluginfiles
)
target_link_libraries(echo-plugin-file-commit-test PRIVATE Qt6::Core)
add_test(NAME plugin-file-commit COMMAND echo-plugin-file-commit-test)

add_test(
    NAME plugin-runtime-files
    COMMAND
        echo-plugin-runtime-test privateCacheFileCommits fileSelectionReadWriteAndIsolation
        mediaLeaseRangesAndLifecycle downloadsResumeChecksumAndRetirement
        unifiedNetworkRequestOptionsAndCancellation binaryNetworkTransferBudgetsAndCancellation
        fileGrantLedgerPersistenceAndIsolation mediaLeaseFeedsPlaybackAndRevocationStopsIt
        fileDownloadTrackRevocationAndAccountCancellation fileGrantManagementDialogUsesRealLedger
)

set_tests_properties(
    ${ECHO_PLUGINS_TEST_GROUPS} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
echo_copy_rust_runtime(echo-plugin-runtime-test)
add_test(NAME plugin-runtime-playback-operations
         COMMAND echo-plugin-runtime-test currentMediaReadAuthorizationLimitsAndCancellation
                 lyricWritesLayersCancellationAndRetirement
)
set_tests_properties(
    plugin-runtime-playback-operations PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT
                                                  60
)
add_test(NAME plugin-runtime-lyric-candidates COMMAND echo-plugin-runtime-test
                                                      lyricCandidateProvidersAndLocalFiles
)
set_tests_properties(
    plugin-runtime-lyric-candidates PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_test(NAME plugin-runtime-lyric-snapshots COMMAND echo-plugin-runtime-test
                                                     lyricSnapshotsShareDocumentsAcrossLineChanges
)
set_tests_properties(
    plugin-runtime-lyric-snapshots PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)

foreach(smoke IN ITEMS plugin-application-smoke plugin-autostart-smoke)
    add_test(
        NAME ${smoke}
        COMMAND
            ${CMAKE_COMMAND} "-DAPP=$<TARGET_FILE:echomusicnext>"
            "-DAUTOSTART=$<STREQUAL:${smoke},plugin-autostart-smoke>"
            "-DPLUGIN=${PROJECT_SOURCE_DIR}/tests/fixtures/plugins/application"
            "-DLOG_DIR=${CMAKE_CURRENT_BINARY_DIR}/${smoke}-logs" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/PluginApplicationSmoke.cmake"
    )
    set_tests_properties(
        ${smoke} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT
                            ${ECHO_SMOKE_TEST_TIMEOUT}
    )
endforeach()

# Real ABI2 library exercises the host catalog and audio actor without network.
add_library(echo-dsp-test-provider SHARED DspTestProvider.cpp)
target_include_directories(echo-dsp-test-provider PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(echo-dsp-test-provider PRIVATE Qt6::Core)
add_dependencies(echo-plugin-runtime-test echo-dsp-test-provider)
set_source_files_properties(
    plugins/PluginRuntimeManagement.cpp
    PROPERTIES COMPILE_DEFINITIONS "DSP_TEST_LIBRARY=\"$<TARGET_FILE:echo-dsp-test-provider>\""
)
add_test(NAME plugin-runtime-dsp COMMAND echo-plugin-runtime-test bundledDspEngineInstallation
                                         bundledDspEngineRemoval
)
set_tests_properties(
    plugin-runtime-dsp PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
add_library(echo-dsp-bare-test-provider SHARED DspTestProvider.cpp)
target_include_directories(echo-dsp-bare-test-provider PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(echo-dsp-bare-test-provider PRIVATE Qt6::Core)
target_compile_definitions(echo-dsp-bare-test-provider PRIVATE DSP_TEST_NO_MANIFEST)
qt_add_executable(echo-dsp-provider-test DspProviderTest.cpp)
target_include_directories(echo-dsp-provider-test PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(echo-dsp-provider-test PRIVATE echo_playback_service Qt6::Test)
target_compile_definitions(
    echo-dsp-provider-test
    PRIVATE ECHO_DSP_IMPORT_SHARED
            DSP_BARE_TEST_LIBRARY="$<TARGET_FILE:echo-dsp-bare-test-provider>"
            DSP_TEST_LIBRARY="$<TARGET_FILE:echo-dsp-test-provider>"
)
add_dependencies(echo-dsp-provider-test echo-dsp-test-provider echo-dsp-bare-test-provider)
add_test(NAME dsp-provider COMMAND echo-dsp-provider-test)
set_tests_properties(dsp-provider PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
echo_copy_rust_runtime(echo-dsp-provider-test)

qt_add_executable(echo-dsp-provider-ui-test DspProviderUiTest.cpp)
qt_add_qml_module(
    echo-dsp-provider-ui-test
    URI
    EchoMusic.DspTests
    VERSION
    1.0
    QML_FILES
    DspHarness.qml
)
target_link_libraries(
    echo-dsp-provider-ui-test
    PRIVATE echo_playback
            echo_playbackplugin
            echo_controls
            echo_controlsplugin
            echo_theme
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
            Qt6::Widgets
)
target_compile_definitions(
    echo-dsp-provider-ui-test PRIVATE DSP_TEST_LIBRARY="$<TARGET_FILE:echo-dsp-test-provider>"
)
add_dependencies(echo-dsp-provider-ui-test echo-dsp-test-provider)
add_test(NAME dsp-provider-ui COMMAND echo-dsp-provider-ui-test)
set_tests_properties(dsp-provider-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
echo_copy_rust_runtime(echo-dsp-provider-ui-test)

add_test(
    NAME plugin-share-application-smoke
    COMMAND
        echomusicnext --smoke-test --open-url
        "echomusicnext://plugin?source=https://github.com/hoowhoami/EchoMusicNextPlugins&id=spectrum-visualizer&version=1.0.0&path=plugins/spectrum-visualizer"
        --log-dir "${CMAKE_CURRENT_BINARY_DIR}/plugin-share-logs"
)
set_tests_properties(
    plugin-share-application-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT
                                              ${ECHO_SMOKE_TEST_TIMEOUT}
)

qt_add_executable(echo-playback-page-test PlaybackPageTest.cpp PlaybackPageTest.h)
qt_add_executable(echo-playback-queue-reorder-test PlaybackQueueReorderTest.cpp)
set_target_properties(echo-playback-queue-reorder-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(
    echo-playback-queue-reorder-test
    PRIVATE echo_playback
            echo_playbackplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            echo_libraryui
            echo_libraryuiplugin
            Qt6::QuickControls2
            Qt6::Widgets
            Qt6::Test
)
add_test(NAME playback-queue-reorder COMMAND echo-playback-queue-reorder-test)
set_tests_properties(
    playback-queue-reorder PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
echo_copy_rust_runtime(echo-playback-queue-reorder-test)
qt_add_qml_module(
    echo-playback-page-test
    URI
    EchoMusic.PlaybackPageTests
    VERSION
    1.0
    QML_FILES
    PlaybackPageHarness.qml
    PlaybackBackgroundHarness.qml
    RESOURCES
    amll-motion-observations.json
    amll-interlude-observations.json
    amll-timeline-observations.json
    amll-background-observations.json
)
target_link_libraries(
    echo-playback-page-test
    PRIVATE Qt6::Multimedia
            echo_playback
            echo_playbackplugin
            echo_shell
            echo_shellplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Widgets
            Qt6::Qml
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME playback-page COMMAND echo-playback-page-test)
target_link_libraries(echo-playback-page-test PRIVATE Qt6::QuickPrivate)
set_tests_properties(playback-page PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
if(APPLE)
    # Only the RenderControl case can run Metal without a platform swapchain.
    add_test(NAME playback-cover-glass-metal COMMAND echo-playback-page-test coverGlassMaterial)
    set_tests_properties(
        playback-cover-glass-metal
        PROPERTIES
            ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=rhi;QSG_RHI_BACKEND=metal;QSG_RENDER_LOOP=basic"
            TIMEOUT
            45
    )
endif()
echo_copy_rust_runtime(echo-playback-page-test)
qt_add_executable(echo-doh-test DohTest.cpp)
set_target_properties(echo-doh-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(echo-doh-test PRIVATE echo_network Qt6::Network Qt6::Test)
add_test(NAME echo-doh COMMAND echo-doh-test)
set_tests_properties(echo-doh PROPERTIES TIMEOUT 45)
qt_add_executable(echo-network-transport-test NetworkTransportTest.cpp)
# This executable evaluates isolated PAC JavaScript only; it must not import
# every application QML plugin found by the source-tree import scanner.
set_target_properties(echo-network-transport-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(
    echo-network-transport-test PRIVATE echo_network Qt6::Network Qt6::Sql Qt6::Test
)
if(APPLE)
    target_link_libraries(echo-network-transport-test PRIVATE "-framework SystemConfiguration")
endif()
add_test(NAME echo-network-transport COMMAND echo-network-transport-test)
set_tests_properties(echo-network-transport PROPERTIES TIMEOUT 45)
qt_add_executable(echo-proxy-authentication-test ProxyAuthenticationTest.cpp)
set_target_properties(echo-proxy-authentication-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(echo-proxy-authentication-test PRIVATE echo_network Qt6::Network Qt6::Test)
add_test(NAME proxy-authentication COMMAND echo-proxy-authentication-test)
set_tests_properties(proxy-authentication PROPERTIES TIMEOUT 45)
if(UNIX AND NOT APPLE)
    find_program(ECHO_GLIB_COMPILE_SCHEMAS glib-compile-schemas REQUIRED)
    set(ECHO_NETWORK_TEST_SCHEMA_DIR "${CMAKE_CURRENT_BINARY_DIR}/network-test-schemas")
    add_custom_command(
        OUTPUT "${ECHO_NETWORK_TEST_SCHEMA_DIR}/gschemas.compiled"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${ECHO_NETWORK_TEST_SCHEMA_DIR}"
        COMMAND
            "${ECHO_GLIB_COMPILE_SCHEMAS}" --strict --targetdir "${ECHO_NETWORK_TEST_SCHEMA_DIR}"
            "${PROJECT_SOURCE_DIR}/tests/fixtures/network/gsettings"
        DEPENDS
            "${PROJECT_SOURCE_DIR}/tests/fixtures/network/gsettings/org.echomusic.network-test.gschema.xml"
        VERBATIM
    )
    qt_add_executable(
        echo-linux-network-monitor-test LinuxNetworkMonitorTest.cpp
        "${ECHO_NETWORK_TEST_SCHEMA_DIR}/gschemas.compiled"
    )
    set_target_properties(
        echo-linux-network-monitor-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE
    )
    target_compile_definitions(
        echo-linux-network-monitor-test
        PRIVATE ECHO_NETWORK_TEST_SCHEMA_DIR="${ECHO_NETWORK_TEST_SCHEMA_DIR}"
    )
    target_link_libraries(
        echo-linux-network-monitor-test PRIVATE echo_network PkgConfig::Gio Qt6::Test
    )
    add_test(NAME linux-network-monitor COMMAND echo-linux-network-monitor-test)
    set_tests_properties(linux-network-monitor PROPERTIES TIMEOUT 15)
endif()
qt_add_executable(echo-network-video-test NetworkVideoTest.cpp)
set_target_properties(echo-network-video-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_link_libraries(
    echo-network-video-test PRIVATE echo_network Qt6::Multimedia Qt6::Gui Qt6::Test
)
add_test(NAME network-video COMMAND echo-network-video-test)
set_tests_properties(network-video PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

# These tests instantiate C++ services only. Their PAC dependency on Qt Qml
# must not scan/import every application UI plugin into a headless executable.
set_target_properties(
    echo-foundation-test echo-player-engine-settings-test echo-playback-test
    PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE
)

qt_add_executable(echo-discovery-test DiscoveryTest.cpp)
target_link_libraries(
    echo-discovery-test
    PRIVATE echo_settings
            echo_settingsplugin
            echo_discovery
            echo_discoveryplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Test
            Qt6::Sql
)
add_test(NAME discovery COMMAND echo-discovery-test)
qt_add_executable(echo-artist-directory-model-test ArtistDirectoryModelTest.cpp)
target_link_libraries(
    echo-artist-directory-model-test PRIVATE echo_discovery echo_shell Qt6::Quick Qt6::Test
)
add_test(NAME artist-directory-model COMMAND echo-artist-directory-model-test)
set_tests_properties(
    artist-directory-model PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
echo_copy_rust_runtime(echo-artist-directory-model-test)
set_tests_properties(discovery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

qt_add_executable(echo-playlist-detail-test PlaylistDetailTest.cpp)
target_link_libraries(
    echo-playlist-detail-test
    PRIVATE echo_playlists
            echo_playlistsplugin
            echo_libraryui
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Test
)
add_test(NAME playlist-detail COMMAND echo-playlist-detail-test)
set_tests_properties(playlist-detail PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)

qt_add_executable(echo-album-detail-test AlbumDetailTest.cpp)
target_link_libraries(
    echo-album-detail-test
    PRIVATE echo_albums
            echo_albumsplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Test
)
add_test(NAME album-detail COMMAND echo-album-detail-test)
set_tests_properties(album-detail PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

qt_add_executable(echo-artist-detail-test ArtistDetailTest.cpp)
target_link_libraries(
    echo-artist-detail-test
    PRIVATE echo_artists
            echo_artistsplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Test
)
add_test(NAME artist-detail COMMAND echo-artist-detail-test)
set_tests_properties(artist-detail PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

qt_add_executable(echo-history-test HistoryTest.cpp)
target_link_libraries(
    echo-history-test
    PRIVATE echo_history
            echo_historyplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Test
)
add_test(NAME history COMMAND echo-history-test)
set_tests_properties(history PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

qt_add_executable(echo-motion-test MotionTest.cpp)
target_link_libraries(
    echo-motion-test
    PRIVATE echo_controls
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            echo_music
            echo_musicplugin
            Qt6::Quick
            Qt6::Test
)
add_test(NAME motion COMMAND echo-motion-test)
set_tests_properties(motion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

# QML-local interaction contracts complement the C++ native-window/service tests.
find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS QuickTest)
qt_add_executable(echo-quick-controls-test QuickControlsTest.cpp)
# Only Controls/Theme are under test; scanning all sibling QML harnesses would
# import the application, Rust playback and browser verification into this small runner.
qt_add_qml_module(
    echo-quick-controls-test
    URI
    EchoMusic.QuickControlsTests
    NO_IMPORT_SCAN
    QML_FILES
    quick/tst_ControlKeyboard.qml
    quick/tst_ArtistLinks.qml
)
target_compile_definitions(
    echo-quick-controls-test PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/quick"
)
target_link_libraries(
    echo-quick-controls-test PRIVATE echo_controls echo_controlsplugin echo_theme echo_themeplugin
                                     Qt6::QuickTest Qt6::QuickControls2
)
add_test(NAME quick-controls COMMAND echo-quick-controls-test)
set_tests_properties(quick-controls PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

qt_add_executable(echo-browser-verification-test BrowserVerificationTest.cpp)
target_link_libraries(
    echo-browser-verification-test
    PRIVATE echo_account
            echo_shell
            echo_shellplugin
            Qt6::Gui
            Qt6::Network
            Qt6::Quick
            Qt6::Widgets
            Qt6::Test
)
add_test(NAME browser-verification COMMAND echo-browser-verification-test)
set_tests_properties(
    browser-verification PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-browser-verification-test)

qt_add_executable(echo-startup-test StartupTest.cpp)
target_link_libraries(
    echo-startup-test PRIVATE echo_startup echo_storage echo_network echo_playback_service
                              Qt6::Test
)
add_test(NAME startup COMMAND echo-startup-test)
set_tests_properties(startup PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
echo_copy_rust_runtime(echo-startup-test)

qt_add_executable(echo-details-test DetailsTest.cpp)
target_link_libraries(
    echo-details-test
    PRIVATE echo_details
            echo_detailsplugin
            echo_albums
            echo_albumsplugin
            echo_artists
            echo_artistsplugin
            echo_playlists
            echo_playlistsplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback
            echo_playbackplugin
            echo_themes
            echo_themesplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Sql
            Qt6::Test
)
add_test(NAME details COMMAND echo-details-test)
set_tests_properties(details PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)

qt_add_executable(echo-personal-fm-test PersonalFmTest.cpp)
qt_add_executable(echo-personal-fm-profile-test PersonalFmProfileTest.cpp)
target_link_libraries(
    echo-personal-fm-profile-test PRIVATE echo_playback_service Qt6::Test Qt6::Sql
)
add_test(NAME personal-fm-profile COMMAND echo-personal-fm-profile-test)
set_tests_properties(personal-fm-profile PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
echo_copy_rust_runtime(echo-personal-fm-profile-test)
target_link_libraries(
    echo-personal-fm-test
    PRIVATE echo_discovery
            echo_discoveryplugin
            echo_music
            echo_musicplugin
            echo_playback
            echo_playbackplugin
            echo_shell
            echo_shellplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME personal-fm COMMAND echo-personal-fm-test)
set_tests_properties(
    personal-fm PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-personal-fm-test)

qt_add_executable(echo-queue-semantics-test QueueSemanticsTest.cpp)
target_link_libraries(
    echo-queue-semantics-test PRIVATE echo_playback_service echo_discovery Qt6::Test
)
target_compile_definitions(
    echo-queue-semantics-test
    PRIVATE
        ECHO_QUEUE_ORACLE="${PROJECT_SOURCE_DIR}/tests/fixtures/playback/queue-order-oracle.json"
)
add_test(NAME queue-semantics COMMAND echo-queue-semantics-test)
set_tests_properties(
    queue-semantics PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-queue-semantics-test)

qt_add_executable(echo-recognition-test RecognitionTest.cpp)
target_link_libraries(
    echo-recognition-test
    PRIVATE echo_discovery
            echo_discoveryplugin
            echo_music
            echo_musicplugin
            echo_playback
            echo_playbackplugin
            echo_shell
            echo_shellplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
target_compile_definitions(
    echo-recognition-test
    PRIVATE
        ECHO_RECOGNITION_DOMAIN="${PROJECT_SOURCE_DIR}/tests/fixtures/domain/recognition-20261018.json"
)
add_test(NAME recognition COMMAND echo-recognition-test)
set_tests_properties(recognition PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

qt_add_executable(echo-playback-discussion-test PlaybackDiscussionTest.cpp)
target_link_libraries(
    echo-playback-discussion-test
    PRIVATE echo_details
            echo_detailsplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            echo_playback_service
            Qt6::Quick
            Qt6::Sql
            Qt6::Test
)
add_test(NAME playback-discussion COMMAND echo-playback-discussion-test)
set_tests_properties(
    playback-discussion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL
                                   TRUE
)

qt_add_executable(echo-listen-together-test ListenTogetherTest.cpp)
target_link_libraries(echo-listen-together-test PRIVATE echo_playback_service Qt6::Test)
add_test(NAME listen-together COMMAND echo-listen-together-test)
set_tests_properties(
    listen-together PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-listen-together-test)

qt_add_executable(echo-listen-together-ui-test ListenTogetherUiTest.cpp)
if(APPLE)
    # Cocoa must give this interactive native probe its own foreground identity,
    # independently of the user's running production application.
    set_target_properties(
        echo-listen-together-ui-test
        PROPERTIES MACOSX_BUNDLE TRUE
                   MACOSX_BUNDLE_GUI_IDENTIFIER "${ECHO_APPLICATION_ID}.tests.listen-together-ui"
                   MACOSX_BUNDLE_BUNDLE_NAME "EchoMusicNext Together UI Test"
    )
endif()
target_link_libraries(
    echo-listen-together-ui-test
    PRIVATE echo_listen_together
            echo_listen_togetherplugin
            echo_playback
            echo_playbackplugin
            echo_music
            echo_musicplugin
            echo_shell
            echo_shellplugin
            echo_theme
            echo_themeplugin
            echo_controls
            echo_controlsplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME listen-together-ui COMMAND echo-listen-together-ui-test)
set_tests_properties(
    listen-together-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL
                                  TRUE
)
echo_copy_rust_runtime(echo-listen-together-ui-test)

qt_add_executable(echo-share-target-test ShareTargetTest.cpp)
target_link_libraries(echo-share-target-test PRIVATE echo_sharing Qt6::Test)
add_test(NAME share-target COMMAND echo-share-target-test)

qt_add_executable(echo-share-resolve-test ShareResolveTest.cpp)
target_link_libraries(
    echo-share-resolve-test
    PRIVATE echo_sharing_ui
            echo_sharing_uiplugin
            echo_details
            echo_theme
            echo_themeplugin
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME share-resolve COMMAND echo-share-resolve-test)
set_tests_properties(share-resolve PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
echo_copy_rust_runtime(echo-share-resolve-test)

qt_add_executable(echo-collection-social-test CollectionSocialTest.cpp)
target_link_libraries(echo-collection-social-test PRIVATE echo_account echo_library Qt6::Test)
set_target_properties(echo-collection-social-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
add_test(NAME collection-social COMMAND echo-collection-social-test)
echo_copy_rust_runtime(echo-collection-social-test)

qt_add_executable(echo-sharing-ui-test SharingUiTest.cpp)
if(APPLE)
    set_target_properties(
        echo-sharing-ui-test
        PROPERTIES MACOSX_BUNDLE TRUE
                   MACOSX_BUNDLE_GUI_IDENTIFIER "${ECHO_APPLICATION_ID}.tests.sharing-ui"
                   MACOSX_BUNDLE_BUNDLE_NAME "EchoMusicNext Sharing UI Test"
    )
endif()
target_link_libraries(
    echo-sharing-ui-test
    PRIVATE echo_sharing_ui
            echo_sharing_uiplugin
            echo_history
            echo_historyplugin
            echo_theme
            echo_themeplugin
            echo_shell
            echo_shellplugin
            echo_music
            echo_musicplugin
            Qt6::Quick
            Qt6::Test
)
add_test(NAME sharing-ui COMMAND echo-sharing-ui-test)
set_tests_properties(
    sharing-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-sharing-ui-test)

# Pixel/mask/input contracts need the production scene graph. Keep the
# explicit controls-backdrop-software fallback test independent.
set(ECHO_RENDERED_TEST_GROUPS
    history
    sharing-ui
    song-playback-ui
    shell
    playback-page
    effect-catalog-ui
    discovery
    details
    ${ECHO_DESKTOP_TEST_GROUPS}
    ${ECHO_CONTROLS_TEST_GROUPS}
)
if(APPLE)
    set(echo_test_platform cocoa)
elseif(WIN32)
    set(echo_test_platform windows)
else()
    # CI supplies Xvfb for xcb. This uses RHI rather than offscreen software.
    set(echo_test_platform xcb)
endif()
set_tests_properties(
    ${ECHO_RENDERED_TEST_GROUPS} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=${echo_test_platform}"
                                            RUN_SERIAL TRUE
)
set_tests_properties(${ECHO_DESKTOP_TEST_GROUPS} playback-page PROPERTIES TIMEOUT 240)
set_tests_properties(${ECHO_CONTROLS_TEST_GROUPS} PROPERTIES TIMEOUT 120)
set_tests_properties(discovery details PROPERTIES TIMEOUT 180)

add_test(
    NAME share-application-smoke
    COMMAND echomusicnext --smoke-test --open-url "echomusicnext://album/123?title=Native%20share"
            --log-dir "${CMAKE_CURRENT_BINARY_DIR}/share-logs"
)
set_tests_properties(
    share-application-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT
                                       ${ECHO_SMOKE_TEST_TIMEOUT}
)

target_link_libraries(
    echo-sharing-ui-test
    PRIVATE echo_albums
            echo_albumsplugin
            echo_artists
            echo_artistsplugin
            echo_playlists
            echo_playlistsplugin
            echo_details
            echo_detailsplugin
)

qt_add_executable(echo-playback-source-fallback-test PlaybackSourceFallbackTest.cpp)
target_link_libraries(echo-playback-source-fallback-test PRIVATE echo_playback_service Qt6::Test)
add_test(NAME playback-source-fallback COMMAND echo-playback-source-fallback-test)
set_tests_properties(
    playback-source-fallback PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
echo_copy_rust_runtime(echo-playback-source-fallback-test)

qt_add_executable(echo-experimental-settings-test ExperimentalSettingsTest.cpp)
target_link_libraries(
    echo-experimental-settings-test
    PRIVATE echo_settings
            echo_account
            echo_storage
            echo_platform
            Qt6::Qml
            Qt6::Test
            Qt6::Gui
)
add_test(NAME experimental-settings COMMAND echo-experimental-settings-test)
set_tests_properties(
    experimental-settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
echo_copy_rust_runtime(echo-experimental-settings-test)

if(APPLE)
    add_library(echo_native_test_support STATIC NativeWindowTestSupport.mm)
    target_link_libraries(
        echo_native_test_support PRIVATE Qt6::Gui "-framework AppKit"
                                         "-framework ApplicationServices"
    )
    foreach(
        echo_test_target IN
        ITEMS echo-song-playback-ui-test
              echo-effect-catalog-test
              echo-controls-ui-test
              echo-tab-count-alignment-test
              echo-background-banding-test
              echo-shell-test
              echo-window-resize-test
              echo-search-ui-test
              echo-theme-test
              echo-desktop-pages-test
              echo-mac-floating-test
              echo-plugin-runtime-test
              echo-playback-page-test
              echo-playback-queue-reorder-test
              echo-discovery-test
              echo-personal-fm-test
              echo-playlist-detail-test
              echo-library-pages-test
              echo-history-test
              echo-details-test
              echo-playback-discussion-test
              echo-listen-together-ui-test
              echo-sharing-ui-test
    )
        target_link_libraries(${echo_test_target} PRIVATE echo_native_test_support)
    endforeach()
endif()

if(APPLE)
    foreach(echo_native_ui_target IN ITEMS echo-controls-ui-test echo-desktop-pages-test
                                           echo-effect-catalog-test
    )
        set_target_properties(
            ${echo_native_ui_target}
            PROPERTIES MACOSX_BUNDLE TRUE
                       MACOSX_BUNDLE_GUI_IDENTIFIER
                       "io.github.hoowhoami.echomusicnext.tests.${echo_native_ui_target}"
                       MACOSX_BUNDLE_BUNDLE_NAME "${echo_native_ui_target}"
        )
    endforeach()
endif()

# Direct SQL consumers declare their own compile/link requirements.
target_link_libraries(echo-settings-backup-test PRIVATE Qt6::Sql)
target_link_libraries(echo-experimental-settings-test PRIVATE Qt6::Sql)
target_link_libraries(echo-account-persistence-test PRIVATE Qt6::Sql)
target_link_libraries(echo-library-pages-test PRIVATE Qt6::Sql)
target_link_libraries(echo-playback-test PRIVATE Qt6::Sql)
target_link_libraries(echo-dsp-provider-test PRIVATE Qt6::Sql)
target_link_libraries(echo-network-transport-test PRIVATE Qt6::Sql)
target_link_libraries(echo-discovery-test PRIVATE Qt6::Sql)
target_link_libraries(echo-startup-test PRIVATE Qt6::Sql)
target_link_libraries(echo-details-test PRIVATE Qt6::Sql)
target_link_libraries(echo-personal-fm-test PRIVATE Qt6::Sql)
target_link_libraries(echo-playback-discussion-test PRIVATE Qt6::Sql)
target_link_libraries(echo-listen-together-test PRIVATE Qt6::Sql)

# QTEST_MAIN chooses QApplication from QT_WIDGETS_LIB. These fixtures formerly
# obtained it through the playback facade; declare the test application choice
# explicitly so PRIVATE service dependencies cannot silently change the harness.
foreach(
    echo_qapplication_test IN
    ITEMS echo-share-resolve-test
          echo-desktop-pages-test
          echo-window-resize-test
          echo-personal-fm-test
          echo-sharing-ui-test
          echo-library-pages-test
          echo-dsp-provider-test
          echo-details-test
          echo-artist-detail-test
          echo-listen-together-test
          echo-discovery-test
          echo-experimental-settings-test
          echo-plugin-runtime-test
          echo-recognition-test
          echo-listen-together-ui-test
          echo-playback-discussion-test
          echo-playlist-detail-test
          echo-account-persistence-test
          echo-album-detail-test
          echo-history-test
          echo-queue-semantics-test
          echo-startup-test
          echo-playback-test
          echo-shell-actions-test
)
    target_link_libraries(${echo_qapplication_test} PRIVATE Qt6::Widgets)
endforeach()

qt_add_executable(echo-lyric-parser-test LyricParserTest.cpp)
target_link_libraries(echo-lyric-parser-test PRIVATE echo_lyrics Qt6::Test)
target_compile_definitions(
    echo-lyric-parser-test
    PRIVATE
        ECHO_LYRIC_CONFORMANCE="${PROJECT_SOURCE_DIR}/tests/fixtures/lyrics/parser-conformance.json"
        ECHO_LYRIC_PRIVATE_CONFORMANCE="${PROJECT_SOURCE_DIR}/tests/fixtures/api/lyric/cpp-parser-conformance.json"
)
add_test(NAME lyric-parser COMMAND echo-lyric-parser-test)
set_tests_properties(lyric-parser PROPERTIES TIMEOUT 45)

target_link_libraries(echo-plugin-runtime-test PRIVATE Qt6::WebSockets)

qt_add_executable(echo-unified-song-metadata-test UnifiedSongMetadataTest.cpp)
qt_add_executable(echo-snapshot-refresh-test SnapshotRefreshTest.cpp)
target_link_libraries(echo-snapshot-refresh-test PRIVATE echo_cache Qt6::Test)
add_test(NAME snapshot-refresh COMMAND echo-snapshot-refresh-test)
qt_add_executable(echo-song-catalog-storage-test SongCatalogStorageTest.cpp)
target_link_libraries(echo-song-catalog-storage-test PRIVATE echo_music Qt6::Test)
add_test(NAME song-catalog-storage COMMAND echo-song-catalog-storage-test)
set_tests_properties(
    song-catalog-storage PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-song-catalog-storage-test)
if(APPLE)
    qt_add_executable(echo-song-catalog-memory-probe SongCatalogMemoryProbe.cpp)
    target_link_libraries(echo-song-catalog-memory-probe PRIVATE echo_music)
    echo_copy_rust_runtime(echo-song-catalog-memory-probe)
endif()
qt_add_executable(echo-cache-test CompactSetTest.cpp)
target_link_libraries(echo-cache-test PRIVATE echo_cache Qt6::Test)
add_test(NAME cache-core COMMAND echo-cache-test)
qt_add_executable(echo-cache-memory-probe CacheMemoryProbe.cpp)
target_sources(
    echo-cache-memory-probe PRIVATE ../../services/library/SongObservationIndex.cpp
                                    ../../services/library/SongObservationIndex.h
)
target_include_directories(echo-cache-memory-probe PRIVATE ../../services/library)
target_link_libraries(echo-cache-memory-probe PRIVATE echo_session_cache)
target_link_libraries(echo-unified-song-metadata-test PRIVATE echo_music echo_search Qt6::Test)
add_test(NAME unified-song-metadata COMMAND echo-unified-song-metadata-test)
set_tests_properties(
    unified-song-metadata PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
echo_copy_rust_runtime(echo-unified-song-metadata-test)

qt_add_executable(echo-embedded-cover-cache-test EmbeddedCoverCacheTest.cpp)
target_link_libraries(
    echo-embedded-cover-cache-test
    PRIVATE echo_music
            echo_search
            echo_settings_keys
            echo_controls
            echo_controlsplugin
            echo_theme
            echo_themeplugin
            Qt6::Quick
            Qt6::Sql
            Qt6::Test
)
add_test(NAME embedded-cover-cache COMMAND echo-embedded-cover-cache-test)
set_tests_properties(
    embedded-cover-cache PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL
                                    TRUE
)
echo_copy_rust_runtime(echo-embedded-cover-cache-test)

qt_add_executable(echo-artist-cover-fallback-test ArtistCoverFallbackTest.cpp)
target_link_libraries(
    echo-artist-cover-fallback-test PRIVATE echo_music echo_search echo_settings_keys Qt6::Test
)
add_test(NAME artist-cover-fallback COMMAND echo-artist-cover-fallback-test)
set_tests_properties(
    artist-cover-fallback PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)
echo_copy_rust_runtime(echo-artist-cover-fallback-test)

qt_add_executable(echo-plugin-text-test PluginTextTest.cpp)
target_include_directories(echo-plugin-text-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-text-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME plugin-text COMMAND echo-plugin-text-test)
set_tests_properties(plugin-text PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
echo_copy_rust_runtime(echo-plugin-text-test)

qt_add_executable(echo-plugin-view-commands-test PluginViewCommandsTest.cpp)
target_include_directories(echo-plugin-view-commands-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-view-commands-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME plugin-view-commands COMMAND echo-plugin-view-commands-test)
set_tests_properties(
    plugin-view-commands PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
echo_copy_rust_runtime(echo-plugin-view-commands-test)

qt_add_executable(echo-lyric-metadata-test LyricMetadataTest.cpp)
target_include_directories(echo-lyric-metadata-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-lyric-metadata-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME lyric-metadata COMMAND echo-lyric-metadata-test)
set_tests_properties(lyric-metadata PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
echo_copy_rust_runtime(echo-lyric-metadata-test)

qt_add_executable(echo-presentation-scope-test PresentationScopeTest.cpp)
target_link_libraries(echo-presentation-scope-test PRIVATE echo_plugin_sdk Qt6::Test)
add_test(NAME presentation-scope COMMAND echo-presentation-scope-test)
set_tests_properties(
    presentation-scope PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)
echo_copy_rust_runtime(echo-presentation-scope-test)

qt_add_executable(
    echo-image-capture-test ImageCaptureTest.cpp ../../modules/EchoMusic/PluginSdk/ImageCapture.cpp
)
set_target_properties(echo-image-capture-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
target_include_directories(
    echo-image-capture-test PRIVATE ${PROJECT_SOURCE_DIR}/modules/EchoMusic/PluginSdk
)
target_link_libraries(echo-image-capture-test PRIVATE Qt6::Quick Qt6::Concurrent Qt6::Test)
add_test(NAME image-capture COMMAND echo-image-capture-test)
set_tests_properties(image-capture PROPERTIES TIMEOUT 45)

qt_add_executable(
    echo-asset-svg-validation-test AssetSvgValidationTest.cpp
    ../../modules/EchoMusic/PluginSdk/AssetSvgValidation.cpp
)
target_include_directories(
    echo-asset-svg-validation-test PRIVATE ${PROJECT_SOURCE_DIR}/modules/EchoMusic/PluginSdk
)
target_link_libraries(echo-asset-svg-validation-test PRIVATE Qt6::Gui Qt6::Svg Qt6::Test)
add_test(NAME asset-svg-validation COMMAND echo-asset-svg-validation-test)
set_tests_properties(
    asset-svg-validation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30
)

qt_add_executable(echo-plugin-asset-archive-test PluginAssetArchiveTest.cpp)
target_include_directories(echo-plugin-asset-archive-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-asset-archive-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME plugin-asset-archive COMMAND echo-plugin-asset-archive-test)
set_tests_properties(
    plugin-asset-archive PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)
echo_copy_rust_runtime(echo-plugin-asset-archive-test)

qt_add_executable(echo-plugin-assets-test PluginAssetsTest.cpp)
target_include_directories(echo-plugin-assets-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-assets-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME plugin-assets COMMAND echo-plugin-assets-test)
set_tests_properties(plugin-assets PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
echo_copy_rust_runtime(echo-plugin-assets-test)

qt_add_executable(echo-plugin-asset-animation-test PluginAssetAnimationTest.cpp)
target_include_directories(echo-plugin-asset-animation-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-asset-animation-test
    PRIVATE echo_themes
            echo_themesplugin
            echo_platform
            echo_plugins
            echo_pluginsplugin
            echo_plugin_sdkplugin
            Qt6::Test
            Qt6::Sql
            Qt6::Widgets
            Qt6::Network
)
add_test(NAME plugin-asset-animation COMMAND echo-plugin-asset-animation-test)
set_tests_properties(
    plugin-asset-animation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
echo_copy_rust_runtime(echo-plugin-asset-animation-test)

qt_add_executable(
    echo-lyric-presentation-test LyricPresentationTest.cpp
    ${PROJECT_SOURCE_DIR}/services/playback/LyricModel.cpp
    ${PROJECT_SOURCE_DIR}/services/playback/LyricModel.h
)
target_include_directories(
    echo-lyric-presentation-test PRIVATE ${PROJECT_SOURCE_DIR}/services/playback
)
target_link_libraries(echo-lyric-presentation-test PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME lyric-presentation COMMAND echo-lyric-presentation-test)
set_tests_properties(
    lyric-presentation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FATAL_WARNINGS=1"
                                  TIMEOUT 15
)

find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS QuickPrivate)
qt_add_executable(
    echo-plugin-render-lifecycle-test PluginRenderLifecycleTest.cpp PluginRenderLifecycleTest.h
)
target_include_directories(echo-plugin-render-lifecycle-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    echo-plugin-render-lifecycle-test
    PRIVATE echo_plugin_sdk
            echo_plugin_sdkplugin
            echo_plugins
            echo_pluginsplugin
            echo_settings
            echo_logging
            echo_themes
            echo_themesplugin
            Qt6::Test
            Qt6::QuickPrivate
            Qt6::GuiPrivate
            Qt6::Widgets
            Qt6::Sql
            Qt6::Network
)
qt_add_shaders(
    echo-plugin-render-lifecycle-test
    plugin_render_lifecycle_shaders
    PREFIX
    /test-render
    FILES
    shaders/gpu/quick-float.frag
    shaders/gpu/quick-color.frag
    OUTPUTS
    lifecycle/quick-float.frag.qsb
    lifecycle/quick-color.frag.qsb
)
add_test(NAME plugin-render-lifecycle COMMAND echo-plugin-render-lifecycle-test)
set_tests_properties(
    plugin-render-lifecycle PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
echo_copy_rust_runtime(echo-plugin-render-lifecycle-test)

qt_add_executable(echo-point-mesh-test PointMeshTest.cpp)
target_link_libraries(echo-point-mesh-test PRIVATE echo_plugin_sdk Qt6::QuickPrivate Qt6::Test)
add_test(NAME point-mesh COMMAND echo-point-mesh-test)
set_tests_properties(point-mesh PROPERTIES TIMEOUT 15)

qt_add_executable(echo-lyric-ttml-test LyricTtmlTest.cpp)
target_link_libraries(echo-lyric-ttml-test PRIVATE echo_lyrics Qt6::Test)
target_compile_definitions(
    echo-lyric-ttml-test
    PRIVATE ECHO_TTML_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/lyrics/ttml"
)
add_test(NAME lyric-ttml COMMAND echo-lyric-ttml-test)
set_tests_properties(lyric-ttml PROPERTIES TIMEOUT 30)
echo_copy_rust_runtime(echo-lyric-ttml-test)

qt_add_executable(echo-settings-storage-test SettingsStorageTest.cpp)
target_link_libraries(
    echo-settings-storage-test PRIVATE echo_backups echo_storage echo_settings_keys Qt6::Sql
                                       Qt6::Test
)
add_test(NAME settings-storage COMMAND echo-settings-storage-test)
set_tests_properties(settings-storage PROPERTIES TIMEOUT 45)

qt_add_executable(echo-database-diagnostics-test DatabaseDiagnosticsTest.cpp)
qt_add_executable(echo-database-recovery-test DatabaseRecoveryTest.cpp)
target_link_libraries(echo-database-recovery-test PRIVATE echo_storage Qt6::Sql Qt6::Test)
add_test(NAME database-recovery COMMAND echo-database-recovery-test)
set_tests_properties(database-recovery PROPERTIES TIMEOUT 60)
target_link_libraries(
    echo-database-diagnostics-test PRIVATE echo_storage echo_playback_service Qt6::Sql Qt6::Test
)
add_test(NAME database-diagnostics COMMAND echo-database-diagnostics-test)
set_tests_properties(database-diagnostics PROPERTIES TIMEOUT 45)
echo_copy_rust_runtime(echo-database-diagnostics-test)

qt_add_shaders(
    echo-plugin-runtime-test
    plugin_gpu_test_shaders
    PREFIX
    /test-gpu
    GLSL
    "310 es,430"
    FILES
    shaders/gpu/fixture.vert
    shaders/gpu/fixture.frag
    shaders/gpu/fixture.comp
    shaders/gpu/mrt.frag
    shaders/gpu/indirect.comp
    shaders/gpu/solid.frag
    shaders/gpu/blend.frag
    shaders/gpu/depth.vert
    shaders/gpu/depth-only.frag
    shaders/gpu/depth-view.frag
    shaders/gpu/array.frag
    shaders/gpu/array.comp
    shaders/gpu/cube.frag
    shaders/gpu/volume.frag
    shaders/gpu/volume.comp
    shaders/gpu/glyph.frag
    shaders/gpu/source.frag
    shaders/gpu/quick-color.frag
    shaders/gpu/quick-float.frag
    shaders/gpu/quick-data.vert
    shaders/gpu/shared.comp
    shaders/gpu/instanced.vert
    shaders/gpu/instanced.frag
    shaders/gpu/matrix.vert
    shaders/gpu/integer.vert
)
add_test(
    NAME plugin-runtime-graphics
    COMMAND
        echo-plugin-runtime-test graphicsValidationOwnershipAndAccount
        graphicsFloatTextureValidationAndRetirement graphicsNativeShaderPixelsAndRecovery
        graphicsActiveQmlLifecycleAndAccount graphicsVertexFloatTexturePixels
        graphicsNativePipelineBlendModes graphicsDepthTargetsMsaaAndRecovery
        graphicsDeclaredLimitsAndRetirement graphicsNativeInitialOutputIsTransparent
        graphicsQtTextureSourcesLifecycle graphicsBackdropTexture graphicsLiquidGlass
        graphicsSharedResourcesScopesDevicesAndRecovery graphicsNativeGlyphAtlasLifecycle
        graphicsMultipleTargetsMipRenderingAndLifetime graphicsIndirectGpuArgumentsAndRetirement
        graphicsTextureArraysTransfersAndLifetime appearancePreviewCatalogAndFloatingIsolation
        appearanceMaterialsAndRouteLifecycle floatingWindowsNativeStateAuthorizationAndObservation
)
set_tests_properties(
    plugin-runtime-graphics PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60
)

add_test(
    NAME plugin-runtime-presentation-services
    COMMAND
        echo-plugin-runtime-test playbackClockNativeSamplesAndPluginLifetime
        abLoopNativePlaybackAndPluginLifetime temporaryAppearancePriorityLiveBaseAndRevocation
        pluginUninstallRevokesRetainedAppearanceLease
        applicationIconsPriorityNativeOwnersAndCancellation
        completeAudioMetadataRealFilesAndCancellation shortcutIconTransactionPreservesCurrentFields
        shortcutIconRecoveryAcrossSessions applicationIconShutdownKeepsShortcutWinners
        applicationIconStartupRestoresUnclaimedShortcuts
)
add_test(NAME plugin-runtime-climax COMMAND echo-plugin-runtime-test
                                            playbackClimaxReadModelAndEvents
)
set_tests_properties(
    plugin-runtime-climax PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45
)
set_tests_properties(
    plugin-runtime-presentation-services PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT
                                                    120
)

qt_add_executable(echo-glyph-run-test GlyphRunTest.cpp)
target_link_libraries(echo-glyph-run-test PRIVATE echo_plugin_sdk Qt6::Test)
add_test(NAME glyph-run COMMAND echo-glyph-run-test)
set_tests_properties(glyph-run PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
echo_copy_rust_runtime(echo-glyph-run-test)
qt_add_executable(echo-glyph-run-canvas-preparation-test GlyphRunCanvasPreparationTest.cpp)
set_target_properties(
    echo-glyph-run-canvas-preparation-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE
)
target_link_libraries(echo-glyph-run-canvas-preparation-test PRIVATE echo_plugin_sdk Qt6::Test)
add_test(NAME glyph-run-canvas-preparation COMMAND echo-glyph-run-canvas-preparation-test)
set_tests_properties(
    glyph-run-canvas-preparation PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
echo_copy_rust_runtime(echo-glyph-run-canvas-preparation-test)

qt_add_executable(echo-glyph-run-canvas-pixels-test GlyphRunCanvasPixelsTest.cpp)
target_link_libraries(
    echo-glyph-run-canvas-pixels-test PRIVATE echo_plugin_sdk Qt6::Test Qt6::QuickPrivate
                                              Qt6::GuiPrivate
)
add_test(NAME glyph-run-canvas-pixels COMMAND echo-glyph-run-canvas-pixels-test)
set_tests_properties(
    glyph-run-canvas-pixels PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
echo_copy_rust_runtime(echo-glyph-run-canvas-pixels-test)

if(APPLE)
    set_tests_properties(
        glyph-run PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa;QSG_RHI_BACKEND=metal"
    )
endif()

qt_add_executable(echo-song-information-test SongInformationTest.cpp)
target_link_libraries(
    echo-song-information-test
    PRIVATE echo_details
            echo_detailsplugin
            echo_shell
            echo_shellplugin
            echo_theme
            echo_themeplugin
            echo_music
            echo_musicplugin
            Qt6::Quick
            Qt6::QuickControls2
            Qt6::Test
)
add_test(NAME song-information COMMAND echo-song-information-test)
set_tests_properties(
    song-information PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE
)
echo_copy_rust_runtime(echo-song-information-test)
if(APPLE)
    target_link_libraries(echo-song-information-test PRIVATE echo_native_test_support)
endif()

add_test(
    NAME plugin-ui-composition
    COMMAND
        echo-plugin-runtime-test compositionNativeContainers compositionNativeStylesRestoreBindings
        compositionProductionLyricToolbar compositionSemanticTreeAndLayoutRestore
        compositionInsertionParticipatesInLayout compositionWrapPreservesNativeContentAndRetires
        compositionMoveConflictAndRestoration compositionRevisionRollbackAndReplacementLayers
        compositionStateAccountAndPreferences compositionProductionRegionsAndInspector
        nativeUiBatchPreparationCommitAndRollback nativeUiAdjacentFocusAndCapacity
        nativeUiBoundedPublicValues modelProjectionValueForms nativeUiTabModelContentAndSelection
        nativeUiSettingsModelSections nativeUiInspectorPointerPick nativeUiMenuModelActions
        nativeUiStateStylesAndCommands nativeUiPresentationBoundary nativeUiControlContentFactories
        nativeShareButtonReplacementTakesInput nativeUiActionsCommitBusinessIntent
        nativeUiModelSelectionAndLiveCells nativeUiModelRelativeOrderAndRejectedRevision
        nativeUiCompositeColumnsVirtualizationAndRecovery
        nativeUiModelContextProvidersAndStaleCommands nativeUiMixedModelBatchAndPreflight
        nativeUiFocusOrderAndCoordinateMapping modelProjectionNativeDataAndLifecycles
        compositionDecorationDoesNotLayout compositionAddressesAndScopedPreferences
        compositionVirtualDelegateGeneration compositionAnchoredSiblingRestoresBindings
        compositionNativeWindowsDiscoveryAndOwnership compositionProductionAnchoredInputActions
)
set_tests_properties(
    plugin-ui-composition PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90
)

option(ECHO_BUILD_UI_SOAK_TEST "Build the opt-in macOS UI resource comparison workload" OFF)
qt_add_executable(echo-window-update-delivery-test WindowUpdateDeliveryTest.cpp)
target_link_libraries(echo-window-update-delivery-test PRIVATE echo_platform Qt6::Test Qt6::Quick)
if(TARGET echo_native_test_support)
    target_link_libraries(echo-window-update-delivery-test PRIVATE echo_native_test_support)
endif()
add_test(NAME window-update-delivery COMMAND echo-window-update-delivery-test)
set_tests_properties(
    window-update-delivery PROPERTIES ENVIRONMENT "QSG_RENDER_LOOP=threaded" TIMEOUT 30
)

qt_add_executable(echo-quick-animation-driver-test QuickAnimationDriverTest.cpp)
target_link_libraries(
    echo-quick-animation-driver-test PRIVATE echo_controls Qt6::Test Qt6::QuickPrivate
                                             Qt6::CorePrivate Qt6::Widgets
)
if(TARGET echo_native_test_support)
    target_link_libraries(echo-quick-animation-driver-test PRIVATE echo_native_test_support)
endif()
add_test(NAME quick-animation-driver COMMAND echo-quick-animation-driver-test)
set_tests_properties(
    quick-animation-driver
    PROPERTIES
        ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=;QSG_RENDER_LOOP=threaded;QSG_RHI_BACKEND=null"
        TIMEOUT 30
)
if(ECHO_BUILD_UI_SOAK_TEST AND APPLE)
    qt_add_executable(echo-home-resource-test HomeResourceTest.cpp)
    target_link_libraries(
        echo-home-resource-test
        PRIVATE "-lobjc"
                echo_settings
                echo_settingsplugin
                echo_discovery
                echo_discoveryplugin
                echo_favorites
                echo_favoritesplugin
                echo_theme
                echo_themeplugin
                echo_shell
                echo_shellplugin
                echo_platform
                echo_playback_service
                Qt6::QuickPrivate
                Qt6::GuiPrivate
                Qt6::QuickControls2
                Qt6::Test
                Qt6::Sql
    )
    echo_copy_rust_runtime(echo-home-resource-test)
    qt_add_executable(echo-ui-soak-test UiCompositionSoak.cpp plugins/PluginRuntimeTestFixture.h)
    target_include_directories(echo-ui-soak-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(
        echo-ui-soak-test
        PRIVATE echo_settings
                echo_logging
                echo_settingsplugin
                echo_music
                echo_themes
                echo_themesplugin
                echo_platform
                echo_plugins
                echo_pluginsplugin
                echo_plugin_sdkplugin
                echo_accountui
                echo_accountuiplugin
                echo_libraryui
                echo_libraryuiplugin
                echo_appui
                echo_appuiplugin
                echo_search
                Qt6::Test
                Qt6::QuickControls2
                Qt6::Sql
                Qt6::Widgets
                Qt6::Network
                Qt6::WebSockets
    )
    if(TARGET echo_native_test_support)
        target_link_libraries(echo-ui-soak-test PRIVATE echo_native_test_support)
    endif()
    echo_copy_rust_runtime(echo-ui-soak-test)
endif()
qt_add_executable(echo-session-database-test SessionDatabaseTest.cpp)
target_link_libraries(echo-session-database-test PRIVATE echo_session_cache Qt6::Test)
add_test(NAME session-database COMMAND echo-session-database-test)
qt_add_executable(
    echo-song-dataset-store-test SongDatasetStoreTest.cpp ../../services/library/SongDatasetStore.h
    ../../services/library/SongDatasetStore.cpp
)
target_include_directories(echo-song-dataset-store-test PRIVATE ../../services/library)
target_link_libraries(echo-song-dataset-store-test PRIVATE echo_session_cache Qt6::Test)
add_test(NAME song-dataset-store COMMAND echo-song-dataset-store-test)

qt_add_executable(echo-json-record-store-test JsonRecordStoreTest.cpp)
target_link_libraries(echo-json-record-store-test PRIVATE echo_session_cache Qt6::Test)
add_test(NAME json-record-store COMMAND echo-json-record-store-test)

add_test(
    NAME plugin-runtime-websocket-client
    COMMAND
        echo-plugin-runtime-test outboundWebSocketDuplexAndClose
        outboundWebSocketErrorsAuthorizationAndLimits outboundWebSocketConfiguredLimits
        localWebSocketConfiguredLimits outboundWebSocketTls outboundWebSocketLifecycle
        outboundWebSocketHostProxy
)
set_tests_properties(
    plugin-runtime-websocket-client
    PROPERTIES ENVIRONMENT
               "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic"
               TIMEOUT 90
)

add_dependencies(echo-effect-catalog-test echo-dsp-test-provider echo-dsp-bare-test-provider)
target_compile_definitions(
    echo-effect-catalog-test
    PRIVATE DSP_TEST_LIBRARY="$<TARGET_FILE:echo-dsp-test-provider>"
            DSP_BARE_TEST_LIBRARY="$<TARGET_FILE:echo-dsp-bare-test-provider>"
)
add_test(NAME effect-name-layout COMMAND echo-effect-catalog-test
                                         productionEffectNamesStayWithinRows
)
set_tests_properties(
    effect-name-layout
    PROPERTIES ENVIRONMENT
               "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic"
               TIMEOUT 60
)
