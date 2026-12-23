#include "PlaybackSessionController.h"
#include "PersonalFmClientPlaylist.h"
#include "PlaybackService.h"
#include "TrackTransitionController.h"
#include "PlaybackRecoveryController.h"
#include "PlaybackFailureController.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QCoreApplication>
#include <cmath>

namespace EchoMusic
{
void PlaybackSessionController::invalidate(bool preserveLyrics, bool preserveMetadata)
{
    m_playback.cancelPauseFade();
    m_playback.m_trackCompleted = false;
    m_playback.m_startupCheckpoint = -1;
    m_playback.m_seekCheckpoint = -1;
    m_playback.m_startPending = false;
    m_restoredMetadataPending = false;
    if (!preserveMetadata) {
        m_reusableMetadataKey.clear();
        m_reusableMetadataHash.clear();
        m_playback.m_climax.clear();
    }
    m_playback.m_progress.reset();
    m_playback.publishProgressStatus();
    m_playback.m_resolvedQuality.clear();
    m_playback.m_pendingSourceIdentity.reset();
    m_playback.m_failure->cancel();
    m_playback.m_failure->sourceAdopted();
    m_playback.m_recovery->cancel();
    m_playback.m_transition->clear();
    ++m_playback.m_sequence;
    m_playback.m_audioSequence = ++m_playback.m_audioSerial;
    ++m_playback.m_sourceRevision;
    m_playback.m_engine.cancelSourceReplacement();
    m_playback.m_artwork.cancel();
    m_playback.m_embeddedCover.clear();
    if (!preserveMetadata) {
        if (preserveLyrics)
            m_playback.m_lyricSource.suspend();
        else
            m_playback.m_lyricSource.clear();
    }
    m_playback.m_source.cancel();
    m_playback.m_affinityAttempt = {};
    m_playback.m_affinityCandidates = {};
    m_playback.m_urls.clear();
    m_playback.m_urlIndex = 0;
    m_playback.cancelTrackProbe();
    if (const auto embedded = std::exchange(m_playback.m_embeddedRequest, 0))
        m_playback.m_native.cancel(embedded);
    m_playback.m_probedSource.clear();
    m_playback.m_audioTrack = 0;
}

void PlaybackSessionController::restoreCurrentMetadata()
{
    if (m_playback.m_closing || !m_playback.hasTrack())
        return;
    const auto sequence = m_playback.m_sequence;
    const auto revision = m_playback.m_api.sessionRevision();
    const auto key = m_playback.m_track.stableKey();
    const auto complete = [this, sequence, revision, key](PlaybackTrack full,
                                                          const QString &error) {
        if (m_playback.m_closing || sequence != m_playback.m_sequence ||
            revision != m_playback.m_api.sessionRevision() || key != m_playback.m_track.stableKey())
            return;
        if (!error.isEmpty()) {
            m_playback.m_error = error;
            emit m_playback.changed();
            return;
        }
        // The queue projection may already have gained a cached cover while
        // the worker was reading the full payload. No identity change follows.
        const auto beforeCover = m_playback.cover();
        m_playback.completePresentation(full);
        m_playback.m_track = std::move(full);
        if (m_playback.cover() != beforeCover)
            m_playback.loadCurrentArtwork();
        m_restoredMetadataPending = true;
        ensureRestoredMetadata();
        emit m_playback.changed();
    };
    if (m_playback.m_repository)
        m_playback.m_repository->requestTrack(m_playback.m_track, &m_playback, complete);
    else
        complete(m_playback.m_track, {});
}
void PlaybackSessionController::ensureRestoredMetadata()
{
    if (!m_restoredMetadataPending || m_playback.m_closing || m_playback.m_startupHeld ||
        m_playback.m_restoring || m_playback.m_queueRestorePending || !m_playback.hasTrack())
        return;
    // Consume before model notifications can re-enter from a visible lyric surface.
    m_restoredMetadataPending = false;
    const auto sequence = m_playback.m_sequence;
    ensureLyrics();
    if (m_playback.m_closing || sequence != m_playback.m_sequence)
        return;
    m_playback.m_climax.load(m_playback.m_track, m_playback.m_duration);
    m_reusableMetadataKey = m_playback.m_track.stableKey();
    m_reusableMetadataHash = m_playback.m_track.hash;
}
bool PlaybackSessionController::canReuseRestoredMetadata(const PlaybackTrack &track) const
{
    return !m_reusableMetadataKey.isEmpty() && m_reusableMetadataKey == track.stableKey() &&
           m_reusableMetadataHash.compare(track.hash, Qt::CaseInsensitive) == 0;
}

void PlaybackSessionController::ensureLyrics()
{
    if (m_playback.m_closing || m_playback.m_startupHeld || m_playback.m_queueRestorePending ||
        !m_playback.hasTrack() || !m_playback.m_track.payloadLoaded ||
        m_playback.m_lyricState != "idle" || m_playback.m_lyrics.rowCount())
        return;
    // load() emits changed while resetting its previous source; leave idle first
    // so presentation observers cannot start a second request reentrantly.
    m_playback.m_lyricState = "loading";
    requestLyrics();
}

void PlaybackSessionController::requestLyrics()
{
    if (!canReuseRestoredMetadata(m_playback.m_track) || m_playback.m_lyricState == "error" ||
        m_playback.m_lyricState == "idle")
        m_playback.m_lyricSource.load(m_playback.m_track);
    m_playback.m_lyricSource.setDuration(m_playback.m_duration);
}

void PlaybackSessionController::requestEmbeddedMetadata()
{
    if (m_playback.m_embeddedRequest)
        m_playback.m_native.cancel(m_playback.m_embeddedRequest);
    m_playback.m_embeddedRequest = m_playback.m_native.submit(
        NativeBridge::EmbeddedMetadata,
        QJsonObject{{"seq", qint64(m_playback.m_audioSequence)},
                    {"cover_cache_dir", m_playback.m_embeddedDirectory.path()}},
        m_playback.m_sequence);
}

void PlaybackSessionController::shutdown()
{
    if (m_playback.m_listenTogether)
        m_playback.m_listenTogether->shutdown();
    m_playback.m_personalFm->shutdown();
    m_playback.m_discoverQueue->shutdown();
    if (std::exchange(m_playback.m_closing, true))
        return;
    m_playback.m_affinity.cancelPending();
    m_playback.m_sleepInhibitor.setRequired(false);
    m_playback.m_recovery->cancel();
    finishHistory();
    m_playback.m_listening.shutdown();
    m_playback.persist();
    m_playback.m_saveTimer.stop();
    m_playback.m_positionSaveTimer.stop();
    m_playback.m_checkpointTimer.stop();
    m_playback.m_playbackFacts.clear();
    m_playback.m_spectrum.stop();
    m_playback.m_mediaTimer.stop();
    invalidate();
    m_playback.m_sleepTimer.cancel();
    m_playback.m_effectCatalog.shutdown();
    m_playback.m_audioControls.shutdownImports();
    // The selected remote renderer must acknowledge Stop before the native
    // actor starts cancellation/join. Audio/SQL owners can drain in parallel.
    m_playback.m_cast->shutdown([guard = QPointer<PlaybackService>(&m_playback)] {
        if (guard)
            guard->m_native.shutdown();
    });
    if (m_playback.m_repository)
        m_playback.m_repository->shutdown();
    m_playback.m_engine.shutdown();
}

void PlaybackSessionController::beginHistory()
{
    // Local paused loads can be recorded below, but cloud history starts only
    // after actual playback. Repeated confirmations belong to one occurrence.
    m_playback.m_listening.observeHistory(m_playback.m_track.key(), m_playback.m_track.songId,
                                          m_playback.m_loaded && !m_playback.m_loading &&
                                              m_playback.m_track.playable() &&
                                              m_playback.m_sourceKind == "catalog",
                                          m_playback.m_playing);
    if (!m_playback.m_repository || m_playback.m_historyRecorded || !m_playback.m_track.playable())
        return;
    // One occurrence spans pause/resume, quality changes and source recovery.
    // Queue restoration and next-track preparation do not commit a load.
    m_playback.m_historyRecorded = true;
    m_playback.m_repository->record(
        m_playback.m_account, m_playback.m_track, 0,
        PersonalFmClientPlaylist::historySource(m_playback.sourceKey()));
}

void PlaybackSessionController::finishHistory()
{
    m_playback.checkpointResume();
    m_playback.m_listening.flush();
    if (m_playback.m_repository && m_playback.m_historyRecorded && m_playback.m_listenedMs > 0)
        m_playback.m_repository->addHistoryTime(m_playback.m_account, m_playback.m_track,
                                                m_playback.m_listenedMs);
    m_playback.m_historyRecorded = false;
    m_playback.m_listenedMs = 0;
    m_playback.m_listenTick.restart();
}
} // namespace EchoMusic
