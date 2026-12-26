#include "PlaybackOutputController.h"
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
void PlaybackOutputController::onEvent(const QJsonObject &event)
{
    if (m_playback.m_closing)
        return;
    m_playback.m_audioControls.handleEvent(event);
    const auto kind = event.value("event").toString();
    if (m_playback.m_cast->remoteMedia() && kind != "ready" && kind != "system-command" &&
        kind != "media-error")
        return;
    consumeOutputEvent(event);
}

void PlaybackOutputController::mediaRouteChanged()
{
    m_playback.cancelPauseFade();
    if (m_playback.m_closing)
        return;
    if (!m_playback.hasTrack()) {
        emit m_playback.changed();
        return;
    }
    m_playback.m_transition->clear();
    m_playback.m_recovery->cancel();
    m_playback.cancelTrackProbe();
    const bool autoplay = m_playback.m_playing || (m_playback.loading() && m_playback.m_autoplay);
    m_playback.m_resumePosition = m_playback.live() ? -1 : m_playback.m_position;
    // A remote renderer owns playback now. Retire only the local engine session
    // without the normal pause grace period. The player retains the queue and
    // position and loads a new local session when the renderer disconnects.
    if (m_playback.m_cast->remoteMedia())
        m_playback.m_engine.command(AudioEngine::Stop);
    m_playback.m_playing = false;
    m_playback.m_startPending = false;
    m_playback.m_loaded = false;
    m_playback.m_loading = true;
    m_playback.m_autoplay = autoplay;
    m_playback.m_seamless = false;
    m_playback.m_error.clear();
    emit m_playback.changed();
    // Re-resolve when the selected renderer imposes a quality ceiling, and
    // restore the user's original preference on return to local playback.
    if (m_playback.m_sourceKind == "catalog" && m_playback.m_ready &&
        (m_playback.m_cast->qualityLimit() < 6 || !m_playback.m_cast->audioFormats().isEmpty() ||
         (!m_playback.m_cast->remoteMedia() &&
          m_playback.quality() != m_playback.m_resolvedQuality))) {
        m_playback.resolve();
    } else if (!m_playback.m_urls.isEmpty()) {
        m_playback.m_urlIndex = qMax(0, m_playback.m_urlIndex - 1);
        m_playback.loadNextUrl();
    } else if (m_playback.m_ready)
        m_playback.resolve();
}

void PlaybackOutputController::consumeOutputEvent(const QJsonObject &event)
{
    if (m_playback.m_closing)
        return;
    const auto kind = event.value("event").toString();
    if (kind == "ready") {
        m_playback.m_ready = true;
        m_playback.m_initializationError.clear();
        emit m_playback.engineInitializationChanged();
        // Queue this before transition setup, restored queues or pending loads.
        // Changes made while native initialization was pending are read here.
        m_playback.m_engine.networkTimeout(
            m_playback.m_networkPreferences
                ? m_playback.m_networkPreferences->playerTimeoutSeconds()
                : 60);
        if (m_playback.m_networkPreferences)
            m_playback.m_engine.userAgent(m_playback.m_networkPreferences->playerUserAgent());
        m_playback.m_engine.command(AudioEngine::Volume, m_playback.localVolume());
        m_playback.m_engine.command(AudioEngine::Speed, m_playback.m_speed);
        m_playback.m_audioControls.initialize();
        m_playback.m_transition->initialize();
        m_playback.tryStartupAutoPlay();
        if (m_playback.m_loading)
            m_playback.resolve();
        return;
    }
    if (kind == "system-command") {
        const auto c = event.value("command").toString();
        if (c == "Play")
            m_playback.play();
        else if (c == "Pause")
            m_playback.pause();
        else if (c == "Stop")
            m_playback.stop();
        else if (c == "NextSong")
            m_playback.next();
        else if (c == "PreviousSong")
            m_playback.previous();
        else if (c == "Seek")
            m_playback.seek(qint64(event.value("position_ms").toDouble()));
        else if (c == "SeekForward")
            m_playback.seek(m_playback.m_position +
                            qint64(event.value("offset_ms").toDouble(10000)));
        else if (c == "SeekBackward")
            m_playback.seek(m_playback.m_position -
                            qint64(event.value("offset_ms").toDouble(10000)));
        return;
    }
    if (kind == "media-error") {
        qWarning().noquote() << "System media:" << event.value("message").toString();
        return;
    }
    if (!m_playback.m_cast->remoteMedia() && m_playback.m_transition->handleEvent(event))
        return;
    const auto seq = event.value("track_seq");
    if (!seq.isNull() && !seq.isUndefined() &&
        quint64(seq.toDouble()) != m_playback.m_audioSequence)
        return;
    if (!event.value("source_revision").isNull() && !event.value("source_revision").isUndefined() &&
        quint64(event.value("source_revision").toInteger()) != m_playback.m_sourceRevision)
        return;
    if (kind == "stems-attached") {
        m_playback.m_ktvMixer.attached(event);
        return;
    }
    if (kind == "output-format-changed") {
        // Re-prepare audio tied to the old format, retaining song/queue/media
        // intent. The track checks above reject a late event from an older song.
        m_playback.m_transition->clear();
        return;
    }
    if (!m_playback.m_cast->remoteMedia() && kind != "state-change" &&
        kind != "core-state-change" && m_playback.m_recovery->handleEvent(event))
        return;
    // Recovery may reject old output positions; do not let those clear busy.
    if (kind == "time-update" || kind == "seeked") {
        if (!m_playback.m_cast->remoteMedia() &&
            !m_playback.m_recovery->acceptsPosition(qint64(event.value("time").toDouble() * 1000)))
            return;
    }
    if (kind == "file-loaded" &&
        quint64(event.value("seq").toDouble()) != m_playback.m_audioSequence)
        return;
    if ((kind == "file-loaded" || kind == "source-switched") &&
        event.value("capabilities").isObject()) {
        const auto capabilities = event.value("capabilities").toObject();
        m_playback.m_timelineKind = capabilities.value("timelineKind").toString("unknown");
        m_playback.m_seekable = capabilities.value("seekable").toBool(true);
        if (!m_playback.seekable())
            m_playback.m_seekCheckpoint = -1;
        if (!m_playback.seekable() && m_playback.m_resumePosition >= 0) {
            m_playback.m_resumePosition = -1;
            m_playback.m_position = 0;
            emit m_playback.positionChanged();
        }
        if (m_playback.live()) {
            m_playback.m_duration = 0;
            m_playback.m_resumePosition = -1;
            m_playback.m_transition->clear();
        }
    }
    // A failed open or a reader without a known length can report zero.
    // Only an explicit live input clears the range of the current song.
    if ((kind == "duration-change" || kind == "source-switched") && !m_playback.live()) {
        const auto duration = qint64(event.value("duration").toDouble() * 1000);
        if (duration > 0)
            m_playback.m_duration = duration;
    }
    m_playback.m_progress.observe(event);
    // Core generations/revisions must be adopted before recovery inspects them;
    // a stale snapshot cannot end the current output's startup wait.
    if (!m_playback.m_cast->remoteMedia() && kind == "core-state-change")
        m_playback.m_recovery->handleEvent(event);
    m_playback.publishProgressStatus();
    if (kind == "source-switched" ||
        (kind == "file-loaded" &&
         quint64(event.value("seq").toDouble()) == m_playback.m_audioSequence))
        m_playback.adoptResolvedSource();
    if (kind == "source-switched" ||
        (kind == "file-loaded" &&
         quint64(event.value("seq").toDouble()) == m_playback.m_audioSequence))
        m_playback.requestEmbeddedMetadata();
    if (kind == "source-switched") {
        m_playback.logStartup("source_switched");
        m_playback.m_failure->sourceAdopted();
        m_playback.m_progress.reset();
        m_playback.m_audioControls.setTrackLoudness(m_playback.m_pendingLoudness);
        m_playback.m_loading = false;
        m_playback.m_loaded = true;
        if (!m_playback.m_autoplay || m_playback.m_playing) {
            m_playback.logStartup(m_playback.m_autoplay ? "startup_ready" : "prepared_paused");
            m_playback.m_startupTimer.invalidate();
            m_playback.m_urlTimer.invalidate();
        }
        if (m_playback.m_playing)
            m_playback.beginHistory();
        m_playback.m_appliedEffect = m_playback.m_sourceEffect;
        m_playback.m_seamless = false;
        m_playback.m_position = qint64(event.value("time").toDouble() * 1000);
        m_playback.m_error.clear();
        publishMedia();
        m_playback.m_lyricText.setPosition(m_playback.m_position);
        if (m_playback.m_sourceKind == "mv")
            m_playback.m_climax.clear();
        else
            m_playback.m_climax.load(m_playback.m_track, m_playback.m_duration);
        m_playback.m_lyricSource.setDuration(m_playback.m_duration);
        m_playback.m_ktvMixer.originalReady();
        emit m_playback.changed();
        emit m_playback.timelineReset();
        emit m_playback.positionChanged();
    } else if (kind == "file-loaded") {
        if (quint64(event.value("seq").toDouble()) != m_playback.m_audioSequence)
            return;
        m_playback.logStartup("file_loaded");
        m_playback.m_failure->sourceAdopted();
        m_playback.m_audioControls.setTrackLoudness(m_playback.m_pendingLoudness);
        m_playback.m_loading = false;
        m_playback.m_loaded = true;
        m_playback.m_startPending = m_playback.m_autoplay && !m_playback.m_playing;
        if (!m_playback.m_autoplay || m_playback.m_playing) {
            m_playback.logStartup(m_playback.m_autoplay ? "startup_ready" : "prepared_paused");
            m_playback.m_startupTimer.invalidate();
            m_playback.m_urlTimer.invalidate();
        }
        if (!m_playback.m_autoplay || m_playback.m_playing)
            m_playback.beginHistory();
        m_playback.m_appliedEffect = m_playback.m_sourceEffect;
        m_playback.m_error.clear();
        publishMedia();
        if (m_playback.m_resumePosition >= 0) {
            // A seekable reader may not know its duration yet. Zero is not
            // an upper bound for a position already reached before recovery.
            const auto target = m_playback.m_duration > 0
                                    ? qMin(m_playback.m_resumePosition, m_playback.m_duration)
                                    : m_playback.m_resumePosition;
            if (m_playback.m_cast->remoteMedia())
                m_playback.m_cast->seek(target);
            else {
                m_playback.m_seekCheckpoint = target;
                m_playback.m_engine.command(AudioEngine::Seek, double(target) / 1000.);
            }
            m_playback.m_resumePosition = -1;
        }
        if (m_playback.m_autoplay) {
            if (m_playback.m_cast->remoteMedia())
                m_playback.m_cast->playMedia();
            else
                m_playback.playLocal();
        }
        if (m_playback.m_sourceKind == "mv")
            m_playback.m_climax.clear();
        else
            m_playback.m_climax.load(m_playback.m_track, m_playback.m_duration);
        m_playback.m_lyricSource.setDuration(m_playback.m_duration);
        m_playback.m_listenTogether->nativeTrackReady();
        if (m_playback.m_seekCheckpoint < 0)
            m_playback.m_ktvMixer.originalReady();
        emit m_playback.changed();
    } else if (kind == "duration-change") {
        m_playback.m_climax.setDuration(m_playback.m_duration);
        m_playback.m_lyricSource.setDuration(m_playback.m_duration);
        emit m_playback.changed();
    } else if (kind == "time-update" || kind == "seeked") {
        const auto position = qint64(event.value("time").toDouble() * 1000);
        if (kind == "seeked")
            m_playback.m_listening.resetPosition();
        if (kind == "time-update" && event.value("track_seq").toInteger() > 0 &&
            position > m_playback.m_position + 1 && m_playback.m_playing && m_playback.m_loaded &&
            !m_playback.m_loading && !m_playback.m_clockSeeking &&
            m_playback.m_seekCheckpoint < 0 &&
            (m_playback.m_sourceKind == "catalog" || m_playback.m_sourceKind == "cloud") &&
            m_playback.progressBusyReason() == PlaybackService::ProgressReady)
            m_playback.m_affinity.progress(m_playback.m_affinityAttempt);
        // Only the resolved online catalog source is reported. Cloud files and
        // MV audio keep their own source kind and must not become CSCC plays.
        m_playback.m_listening.tick(m_playback.m_track.key(), m_playback.m_track.songId,
                                    m_playback.m_sourceKind == "catalog",
                                    m_playback.m_playing && !m_playback.m_loading &&
                                        m_playback.progressBusyReason() ==
                                            PlaybackService::ProgressReady,
                                    position, m_playback.speed());
        const auto elapsed = m_playback.m_listenTick.restart();
        if (m_playback.m_playing && elapsed > 0 && elapsed < 2000)
            m_playback.m_listenedMs += elapsed;
        m_playback.m_position = position;
        if (kind == "seeked")
            m_playback.m_listenTogether->nativeSeekCompleted();
        m_playback.m_lyricText.setPosition(m_playback.m_position);
        if (kind == "seeked") {
            if (m_playback.m_seekCheckpoint >= 0 &&
                qAbs(m_playback.m_seekCheckpoint - position) <= 250)
                m_playback.m_seekCheckpoint = -1;
            m_playback.schedulePositionSave();
            emit m_playback.timelineReset();
            emit m_playback.seekCompleted();
            m_playback.m_ktvMixer.originalReady();
        }
        emit m_playback.positionChanged();
    } else if (kind == "state-change") {
        m_playback.m_listening.resetPosition();
        const auto s = event.value("state").toObject();
        if (s.value("playing").toBool() && !s.value("paused").toBool() && !m_playback.m_autoplay &&
            m_playback.m_failure->awaitingOutputRetry()) {
            // A queued Play acknowledgement can arrive after the output error.
            // Only a new explicit play may leave the retained paused source.
            m_playback.m_engine.command(AudioEngine::Pause);
            return;
        }
        const bool wasPlaying = m_playback.m_playing;
        m_playback.m_playing = s.value("playing").toBool() && !s.value("paused").toBool();
        if (m_playback.m_playing) {
            m_playback.m_trackCompleted = false;
            if (!m_playback.m_startupOutputLogged) {
                m_playback.logStartup("output_confirmed");
                m_playback.m_startupOutputLogged = true;
            }
            m_playback.m_startPending = false;
            m_playback.m_failure->succeeded();
            if (m_playback.m_loaded) {
                // Reopening only the output sends a state snapshot, without
                // another file-loaded or duration-change for the retained input.
                const auto duration = qint64(s.value("duration").toDouble() * 1000);
                if (seq.toInteger() > 0 && !m_playback.live() && m_playback.m_duration <= 0 &&
                    duration > 0) {
                    m_playback.m_duration = duration;
                    m_playback.m_climax.setDuration(duration);
                    m_playback.m_lyricSource.setDuration(duration);
                }
                m_playback.logStartup("startup_ready");
                m_playback.m_startupTimer.invalidate();
                m_playback.m_urlTimer.invalidate();
            }
            if (m_playback.m_loaded && !m_playback.m_loading)
                m_playback.beginHistory();
        }
        if (!m_playback.m_cast->remoteMedia())
            m_playback.m_recovery->handleEvent(event);
        m_playback.m_listenTick.restart();
        publishTimeline();
        emit m_playback.changed();
        if (!m_playback.m_playing && !m_playback.m_autoplay && m_playback.live() &&
            m_playback.m_loaded && !m_playback.m_failure->awaitingOutputRetry()) {
            m_playback.m_loaded = false;
            m_playback.m_resumePosition = -1;
            // Retire requests/PCM while retaining the output's normal three
            // second paused release policy. The next Play opens a fresh input.
            m_playback.m_engine.beginSourceChange();
            m_playback.m_engine.command(AudioEngine::Pause);
        }
        if (wasPlaying && !m_playback.m_playing)
            m_playback.schedulePositionSave();
        if (!m_playback.m_playing)
            m_playback.completePauseFade(quint64(event.value("fade_request_id").toInteger()));
    } else if (kind == "playback-end") {
        if (event.value("reason").toString() != "eof")
            return;
        if (m_playback.live()) {
            m_playback.m_recovery->liveInputEnded();
            return;
        }
        m_playback.m_startPending = false;
        // The engine queues a paused state before EOF. An AB endpoint at the
        // physical end may win the race with the projected clock deadline.
        if (m_playback.m_abLoop.restartAtEnd())
            return;
        m_playback.completeTrack();
        m_playback.schedulePositionSave();
        emit m_playback.playbackEnded();
        m_playback.m_listening.flush(true);
        m_playback.m_playing = false;
        if (m_playback.m_sleepTimer.trackEnded())
            return;
        if (m_playback.m_pauseFadePending) {
            // A short remaining tail may reach EOF before the ramp completes.
            // Fulfil only the admitted pause/skip, never an extra automatic next.
            m_playback.m_engine.command(AudioEngine::Pause);
            m_playback.completePauseFade(m_playback.m_pauseFadeSerial);
        } else if (m_playback.m_autoplay)
            m_playback.next(true);
        else
            emit m_playback.changed();
    } else if (kind == "error") {
        m_playback.m_affinity.failure(m_playback.m_affinityAttempt, event);
        m_playback.cancelPauseFade();
        m_playback.m_startPending = false;
        if (!m_playback.m_ready) {
            m_playback.m_initializationError = event.value("message").toString();
            emit m_playback.engineInitializationChanged();
        }
        m_playback.m_progress.reset();
        m_playback.m_seekCheckpoint = -1;
        m_playback.m_error = event.value("message").toString();
        if (!m_playback.m_seamless)
            m_playback.m_playing = false;
        if (m_playback.m_startupTimer.isValid())
            m_playback.logStartup("input_or_output_failed");
        else if (m_playback.m_loaded)
            m_playback.logStartup("playback_failed");
        if (event.value("error_code").toString().startsWith("output-")) {
            m_playback.m_startupTimer.invalidate();
            m_playback.m_urlTimer.invalidate();
            // Output errors belong to the device, not the song. Keep the loaded
            // reader/cache and selection so a later play can reopen only the AO.
            m_playback.m_loading = false;
            m_playback.m_startPending = false;
            m_playback.m_playing = false;
            m_playback.pauseImmediately();
            m_playback.m_failure->failed(PlaybackFailureController::Kind::Output);
            publishMedia();
            emit m_playback.changed();
            return;
        }

        // The original owns transport failures. Drop its stems before retrying
        // a backup URL so that the ordinary catalog recovery path remains usable.
        if (m_playback.m_ktvMixer.active() || m_playback.m_ktvMixer.pending() ||
            m_playback.m_ktvMixer.warm()) {
            m_playback.m_transition->clear();
            m_playback.m_ktvMixer.reset();
        }
        const bool mediaFailure =
            !m_playback.multiSource() && PlaybackSourceRequest::mediaError(event);
        if (mediaFailure && !m_playback.m_urls.isEmpty() &&
            m_playback.m_urlIndex < m_playback.m_urls.size()) {
            m_playback.m_loaded = false;
            m_playback.m_seamless = false;
            m_playback.m_loading = true;
            // A fresh decoder already starts at zero. Only restore real progress.
            m_playback.m_resumePosition =
                m_playback.loadingSourceKind() != "mv" && m_playback.m_position > 0
                    ? m_playback.m_position
                    : -1;
            if (m_playback.m_startupTimer.isValid())
                m_playback.logStartup("backup_url_selected");
            else
                m_playback.beginStartupTiming("backup_url_selected");
            m_playback.loadNextUrl();
        } else if (mediaFailure && m_playback.recoverSource(m_playback.m_error)) {
            emit m_playback.changed();
        } else {
            m_playback.logStartup("startup_failed");
            m_playback.m_startupTimer.invalidate();
            m_playback.m_urlTimer.invalidate();
            // Recoverable URL/source fallbacks keep the wall-clock segment
            // open. Only a terminal failure actually ends this listen.
            if (!m_playback.m_seamless)
                m_playback.m_listening.flush();
            m_playback.m_loading = false;
            m_playback.m_pendingSourceIdentity.reset();
            m_playback.m_failure->failed();
            m_playback.m_seamless = false;
            emit m_playback.changed();
        }
    }
}

void PlaybackOutputController::publishMedia()
{
    if (!m_playback.m_ready || m_playback.m_closing)
        return;
    m_playback.m_engine.mediaMetadata(
        m_playback.m_track.title, m_playback.m_track.artist, m_playback.m_track.album,
        m_playback.m_duration, m_playback.m_coverPng, m_playback.live(), m_playback.seekable());
    publishTimeline();
}

bool PlaybackOutputController::mediaPlaying() const
{
    // Like EchoMusic's buildMediaState: a requested track remains Playing in
    // SMTC/Now Playing/MPRIS throughout EOF, source loading and the native Play ACK.
    // A transient Paused here can hand Bluetooth multipoint audio to another
    // device. Keep this projection separate from the actual engine/UI state.
    return !m_playback.m_closing && m_playback.hasTrack() &&
           (m_playback.m_playing ||
            (m_playback.m_autoplay && (m_playback.loading() || m_playback.m_progress.draining())));
}

void PlaybackOutputController::publishTimeline()
{
    if (!m_playback.m_ready || m_playback.m_closing)
        return;
    const auto playing = mediaPlaying();
    m_playback.m_engine.mediaTimeline(m_playback.m_position, m_playback.m_duration, playing,
                                      m_playback.speed());
    m_publishedPlaying = playing;
}

void PlaybackOutputController::syncMediaState()
{
    // Covers terminal source errors and explicit pause/stop without waiting
    // for the periodic timeline tick. Metadata/lyric-only changes do no work.
    if (m_publishedPlaying != mediaPlaying())
        publishTimeline();
}
} // namespace EchoMusic
