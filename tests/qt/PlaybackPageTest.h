#pragma once
#include <QObject>
#include <QString>
class PlaybackSurfaceTestScope final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString id READ id CONSTANT)
public:
    QString id() const
    {
        return QStringLiteral("lyric-layout-test");
    }
};
class PlaybackPageTest : public QObject
{
    Q_OBJECT
private slots:
    void liveProgressCapabilities_data();
    void liveProgressCapabilities();
    void liveStatusProductionSurfaces_data();
    void liveStatusProductionSurfaces();
    void abLoopControls_data();
    void abLoopControls();
    void ktvBalanceUsesOneClock();
    void ktvSkinSyncAndSurfaceLifetime();
    void ktvVideoFit();
    void simpleSkinPreferencesLayoutAndLifecycle();
    void progressHoverPreview_data();
    void progressHoverPreview();
    void lyricCopySelection();
    void lyricCopyLifecycle_data();
    void lyricCopyLifecycle();
    void lyricPreviewUsesTimedPresentation();
    void progressReleaseWaitsForSeekConfirmation_data();
    void progressReleaseWaitsForSeekConfirmation();
    void photoWallSkinPreview();
    void photoWallResizeKeepsCardGeometry();
    void photoWallKeepsLoadedPosters();
    void photoWallPlayerLayoutDrag_data();
    void photoWallPlayerLayoutDrag();
    void photoWallWindowAndLifetime();
    void photoWallPlaybackAndHistory();
    void portraitGalleryCancelsCachesAndUsesPreferredCategory();
    void portraitSkinPreferencesAndProductionLifecycle();
    void portraitCollapseKeepsMotionAndAvoidsVisibleControls();
    void restoredTrackLoadsLyricsWithoutStartingPlayback_data();
    void restoredTrackLoadsLyricsWithoutStartingPlayback();
    void queueDrawerClipsScrolledRowsInsideItsBorder();
    void popupFrostSamplesTheVisiblePageAndReleases();
    void untimedLyricsUseFullInkAndKeepRomanizationOnEverySurface();
    void playerBarSweepAdaptsToMotion();
    void desktopUnwrappedReadingUsesNativeCursorPositions();
    void desktopLyricHandoffTracksSourceTime();
    void desktopSubtitlesUseRestingColorInBothLayouts();
    void sceneGraphPlaybackCpu();
    void pageArtworkTransitionPreservesGeometryAndReverses();
    void pageActionsStayOutOfSourceBarDuringTransitions();
    void artworkFlightMatchesFullResolutionCover();
    void artworkFlightMatchesFullResolutionCover_data();
    void emptyArtworkKeepsItsRadiusAcrossPageEntry();
    void firstOpenCoverFlightLandsOnItsLayout_data();
    void firstOpenCoverFlightLandsOnItsLayout();
    void coverGlassMaterial_data();
    void coverGlassMaterial();
    void coverContinuousHover();
    void coverHoverRecovery_data();
    void coverHoverRecovery();
    void coverPointerPressureAndHighlight();
    void coverHandoffPreservesSurfaceAndShadow_data();
    void coverHandoffPreservesSurfaceAndShadow();
    void clearingCurrentQueueClearsLyrics_data();
    void clearingCurrentQueueClearsLyrics();
    void lyricResourcesReleaseAcrossPageCycles();
    void preferencesValidateAndPersistWithoutResettingGlobalBackground();
    void lyricColorLayersResolvePerSlotInQml();
    void secondaryColorsResolveAcrossPageSkins();
    void taskbarPausedLyricsFollowSeek();
    void taskbarLyricsPromotePreviewAndKeepSubtitlesTogether_data();
    void taskbarLyricsPromotePreviewAndKeepSubtitlesTogether();
    void playbackHoverTracksSourceBackgroundPalette();
    void optionalArtworkCancelsStaleTrackAndRestoresBoundedMemoryCache();
    void interludeMotionMatchesObservedReference();
    void interludeHasIndependentRowAndNativePixels();
    void interludeRangesRespectOverlapsOffsetsAndSeek();
    void characterMotionMatchesUpstreamMeasurements();
    void wordBoundarySweepMatchesUpstreamMeasurements();
    void nativeEngineTimelineHasNoPeriodicHold();
    void nativeEngineTimelineHasNoPeriodicHold_data();
    void themeEventBurstKeepsTrayStableDuringNativePlayback();
    void presentationClockHandlesJitterPauseSpeedAndSeek();
    void lyricResizeBatchesMasksAndKeepsMetricsLive();
    void shapedWordPixelsProgressSeekAndWrap();
    void rubySharesWordEffectsAndCachedMasks();
    void shapedClustersKeepCompleteInk();
    void nativeGpuClustersMatchWholeQtInk();
    void lyricRowsMoveIndependentlyAndSettle();
    void rubyReflowKeepsScrollingMotion_data();
    void rubyReflowKeepsScrollingMotion();
    void lateRubyLayoutKeepsRowsSeparated_data();
    void lateRubyLayoutKeepsRowsSeparated();
    void lyricRowBoxClearsRightSideTools();
    void classicCoverLayout();
    void currentArtworkKeepsPhysicalSize();
    void responsiveLyricsReuseMasksUntilSettled();
    void ktvResizeKeepsBothRowsAligned();
    void lyricViewportClearsAboveControlsSurfaces();
    void presentationScheduleMatchesUnmodifiedAmll();
    void scaleSpringMatchesUnmodifiedAmll();
    void springRetargetKeepsMovingDuringStagger();
    void lyricLineBeginningsUseFullInkImmediately();
    void liveWickedWonderlandLineBeginnings();
    void skinSelectionBadgeIsAbovePreviewPixels();
    void skinStyleDefaults();
    void skinSpacingLayoutAndSettings();
    void skinSettingsEditWithoutSwitching();
    void pageSkinLifecycleAndBoundedDelegates();
    void lyricLineDoubleClickSeeksSourceTime_data();
    void lyricLineDoubleClickSeeksSourceTime();
    void browsedLyricDoubleClickWaitsForConfirmedTimeline_data();
    void browsedLyricDoubleClickWaitsForConfirmedTimeline();
    void manualScrollRecoversAndLargeSeeksRemainVirtualized();
    void manualScrollKeepsNeighboringLyricsVisible();
    void manualScrollBrowsesStaticLyrics();
    void renderThemesScaleAndNarrowViewport();
    void coverBackgroundRendersAndReleasesItsSource();
    void artworkStylesAndFullCover();
    void fullCoverTrimPreservesArtwork();
    void fullCoverTrimSettings();
    void fullCoverTrimRendering();
    void fullCoverTrimCachedFrame();
    void backgroundMemoryAndLifecycle();
    void backgroundMeshQualityAndRhythmBudget();
    void backgroundMeshReferenceAndCoverTransitions();
    void fullCoverSurvivesWindowMaterials();
    void fullCoverVideoFollowsPosterAndSurfaceLifetime();
    void transparentBackgroundComposesOnceAndFrostReleasesTextures();
    void liveOptionalArtworkDecodesAndStopsWhenPageCloses();
};
