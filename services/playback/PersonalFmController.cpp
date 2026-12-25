#include "SettingsKeys.h"
#include "PersonalFmController.h"
#include "PersonalFmProfile.h"
#include "PlaybackService.h"
#include "PlaybackFailureController.h"
#include "SongMetadataService.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
namespace EchoMusic
{
namespace
{
QString identity(const PlaybackTrack &track)
{
    return track.id.isEmpty() ? track.hash.toLower() : track.id;
}
} // namespace
PersonalFmController::PersonalFmController(PlaybackService &playback, ApiClient &api,
                                           EchoMusic::SettingsStore &settings)
    : QObject(&playback), m_playback(playback), m_api(api), m_settings(settings)
{
    connect(playback.songCommands(), &SongCommands::changed, this,
            &PersonalFmController::blacklistChanged);
    connect(&playback, &PlaybackService::metadataServiceChanged, this, [this] {
        if (auto *metadata = m_playback.metadata())
            connect(metadata, &SongMetadataService::cacheCleared, this,
                    &PersonalFmController::watchMetadata, Qt::UniqueConnection);
        watchMetadata();
    });
    m_mode = qBound(0, settings.value(EchoMusic::SettingsKeys::PersonalFm::Mode, 0).toInt(), 3);
    m_pool = qBound(0, settings.value(EchoMusic::SettingsKeys::PersonalFm::SongPool, 0).toInt(), 2);
    connect(&api, &ApiClient::succeeded, this, &PersonalFmController::succeeded);
    connect(&api, &ApiClient::failed, this, [this](quint64 id, int, const QByteArray &bytes) {
        const auto kind = QJsonDocument::fromJson(bytes).object().value("kind").toString();
        failed(id, ApiClient::errorMessage(bytes, tr("私人 FM 加载失败")), kind == "business");
    });
    connect(&api, &ApiClient::sessionChanged, this, &PersonalFmController::resetSession);
    connect(&playback, &PlaybackService::changed, this, &PersonalFmController::playbackChanged);
    connect(playback.queueCatalog(), &PlaybackQueueCatalog::transientQueueRemoved, this,
            [this](const QString &key) {
                if (key == queueKey())
                    abandonQueue();
            });
}
PersonalFmController::~PersonalFmController()
{
    shutdown();
}
void PersonalFmController::attachProfile(UserPlaylistModel &library,
                                         PlaylistMutationService &mutations,
                                         PlaybackRepository &repository)
{
    if (m_profile || m_closed)
        return;
    m_repository = &repository;
    m_profile = std::make_unique<PersonalFmProfile>(m_api, library, mutations, repository, this);
}
bool PersonalFmController::active() const
{
    return m_playback.sourceKey() == queueKey();
}
bool PersonalFmController::signedIn() const
{
    return m_api.currentAccountUserId() != 0;
}
bool PersonalFmController::busy() const
{
    const auto pending = m_requests.constFind(m_resetRequest);
    const bool changing =
        pending != m_requests.cend() && (!pending->preserveQueue || m_playAfterReset);
    return changing || m_waiting || (active() && m_playback.loading());
}
QString PersonalFmController::title() const
{
    return QStringList{tr("红心 Radio"), tr("小众 Radio"), tr("速览 Radio"), tr("电台 Radio")}
        .value(m_mode);
}
QString PersonalFmController::subtitle() const
{
    return QStringList{tr("猜你喜欢"), tr("小众推荐"), tr("速览推荐"), tr("电台推荐")}.value(
        m_mode);
}
QString PersonalFmController::poolLabel() const
{
    return QStringList{tr("根据口味"), tr("根据风格"), tr("探索")}.value(m_pool);
}
PlaybackQueueModel *PersonalFmController::model() const
{
    return m_playback.queueCatalog()->modelForKey(queueKey());
}
const PlaybackTrack *PersonalFmController::displayTrack() const
{
    auto *queue = model();
    if (queue) {
        if (const auto *track = queue->at(queue->currentIndex()))
            return track;
        if (const auto *track = queue->at(queue->rowCount() - 1))
            return track;
    }
    return m_buffer.isEmpty() ? nullptr : &m_buffer.first();
}
const PlaybackTrack *PersonalFmController::presentationTrack() const
{
    if (!m_presentationId.isEmpty() && m_presentationSequence == m_playback.m_sequence) {
        if (m_pendingTrack && identity(*m_pendingTrack) == m_presentationId)
            return &*m_pendingTrack;
        for (const auto &track : m_buffer)
            if (identity(track) == m_presentationId)
                return &track;
        if (const auto *queue = model())
            for (const auto &track : queue->tracks())
                if (identity(track) == m_presentationId)
                    return &track;
    }
    return displayTrack();
}
void PersonalFmController::presentIntent(const PlaybackTrack &track)
{
    const auto id = identity(track);
    if (m_presentationId == id && m_presentationSequence == m_playback.m_sequence)
        return;
    m_presentationId = id;
    m_presentationSequence = m_playback.m_sequence;
    emit changed();
}
void PersonalFmController::presentNextIntent()
{
    if (const auto next = decision(); next && next->source == queueKey())
        presentIntent(next->track);
    else
        clearPresentationIntent();
}
void PersonalFmController::clearPresentationIntent()
{
    if (m_presentationId.isEmpty())
        return;
    m_presentationId.clear();
    emit changed();
}
QVariantMap PersonalFmController::presentation(const PlaybackTrack &track) const
{
    const auto *history = model();
    const bool played = history && std::any_of(history->tracks().cbegin(), history->tracks().cend(),
                                               [&](const auto &entry) {
                                                   return identity(entry) == identity(track);
                                               });
    const auto metadata = track.catalogMetadata;
    const auto fm = metadata.value("personal_fm").toObject();
    QString quality;
    for (const auto &value : metadata.value("related_goods_extension").toArray()) {
        const auto key = value.toObject().value("quality").toString();
        const auto label = key == "320"    ? QStringLiteral("HQ")
                           : key == "flac" ? QStringLiteral("SQ")
                           : key == "high" ? QStringLiteral("Hi-Res")
                                           : QString();
        if (!label.isEmpty())
            quality = label;
    }
    return {
        {"id", track.id},
        {"played", played},
        {"title", track.title},
        {"artist", track.artist},
        {"album", track.album},
        {"cover", track.cover},
        {"duration", track.durationMs
                         ? QString::number(track.durationMs / 60000) + ":" +
                               QString::number(track.durationMs / 1000 % 60).rightJustified(2, '0')
                         : QString()},
        {"reason", metadata.value("recommendation").toObject().value("headline").toString()},
        {"language", metadata.value("language").toString()},
        {"similarity", fm.value("similarity").toString()},
        {"quality", quality}};
}
QVariantMap PersonalFmController::current() const
{
    const auto *track = presentationTrack();
    return track ? presentation(*track) : QVariantMap{};
}
QVariantList PersonalFmController::sideTracks() const
{
    QVariantList result;
    for (const auto *track : sideDiscs())
        result.append(presentation(*track));
    return result;
}
QList<const PlaybackTrack *> PersonalFmController::sideDiscs() const
{
    QList<const PlaybackTrack *> result;
    QSet<QString> seen;
    if (const auto *track = presentationTrack())
        seen.insert(identity(*track));
    const auto add = [&](const PlaybackTrack &track) {
        const auto key = identity(track);
        if (seen.contains(key) || result.size() >= 3)
            return;
        seen.insert(key);
        result.append(&track);
    };
    for (const auto &track : m_buffer) {
        if (result.size() >= 3)
            break;
        add(track);
    }
    if (const auto *queue = model())
        for (auto it = queue->tracks().crbegin();
             it != queue->tracks().crend() && result.size() < 3; ++it)
            add(*it);
    return result;
}
bool PersonalFmController::currentPlaying() const
{
    const auto *track = presentationTrack();
    return track && active() && m_playback.trackId() == track->id && m_playback.playing();
}
void PersonalFmController::savePreferences()
{
    m_settings.setValue(EchoMusic::SettingsKeys::PersonalFm::Mode, m_mode);
    m_settings.setValue(EchoMusic::SettingsKeys::PersonalFm::SongPool, m_pool);
}
void PersonalFmController::setPageActive(bool visible, bool networkEnabled)
{
    m_pageActive = visible;
    m_networkEnabled = networkEnabled;
    watchMetadata();
    if (!visible) {
        if (const auto pending = m_requests.constFind(m_resetRequest);
            pending != m_requests.cend()) {
            m_mode = pending->previousMode;
            m_pool = pending->previousPool;
            savePreferences();
        }
        cancel(m_resetRequest);
        m_playAfterReset = false;
    } else if (signedIn() && networkEnabled &&
               (!displayTrack() || (m_resetPending && m_buffer.isEmpty())) && !m_resetRequest) {
        resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, true);
    }
    emit changed();
}
void PersonalFmController::setMode(int value)
{
    if (value < 0 || value > 3 || value == m_mode || !signedIn() || busy())
        return;
    resetPreview(value, m_pool, ApiClient::FmAction::Login, false);
}
void PersonalFmController::setSongPool(int value)
{
    if (value < 0 || value > 2 || value == m_pool || !signedIn() || busy())
        return;
    resetPreview(m_mode, value, ApiClient::FmAction::ChangeSongPool, false);
}
ApiClient::FmRequest PersonalFmController::parameters(ApiClient::FmAction action,
                                                      const PlaybackTrack *track) const
{
    ApiClient::FmRequest query;
    query.mode = ApiClient::FmMode(m_mode);
    query.pool = quint32(m_pool);
    query.action = action;
    query.remaining = quint32(m_buffer.size());
    query.markList = m_markList;
    query.likedHashes = m_likedHashes.join('-');
    if (action == ApiClient::FmAction::Login)
        query.syncPoint = m_syncPoint;
    if (track) {
        query.hash = track->hash;
        const auto audio = track->catalogMetadata.value("audio_id");
        if (audio.toInteger() > 0)
            query.audioId = quint64(audio.toInteger());
        else if (track->songId)
            query.audioId = track->songId; // Source resolveSongNumericId falls back to MixSongID.
        query.mark = track->catalogMetadata.value("personal_fm")
                         .toObject()
                         .value("mark")
                         .toString()
                         .trimmed();
    }
    return query;
}
quint64 PersonalFmController::request(ApiClient::FmRequest query, Pending pending)
{
    if (m_closed || !signedIn())
        return 0;
    if (pending.reset && !pending.profileFallback && m_profile) {
        query.clientPlaylist = m_profile->items();
        m_profile->ensure(true);
    }
    pending.query = query;
    const auto id = m_api.personalFm(query);
    if (!id) {
        m_error = tr("私人 FM 请求未能发出");
        emit changed();
        return 0;
    }
    pending.epoch = m_epoch;
    pending.session = m_api.sessionRevision();
    pending.requestSequence = ++m_requestSequence;
    auto *deadline = new QTimer(this);
    deadline->setSingleShot(true);
    pending.deadline = deadline;
    m_requests.insert(id, pending);
    connect(deadline, &QTimer::timeout, this, [this, id] {
        m_api.cancel(id);
        failed(id, tr("私人 FM 请求超时"));
    });
    deadline->start(10000);
    return id;
}
void PersonalFmController::resetPreview(int mode, int pool, ApiClient::FmAction action,
                                        bool preserveQueue)
{
    if (m_closed || !signedIn())
        return;
    // A reset revokes all old recommendation responses, including feedback.
    const auto ids = m_requests.keys();
    for (auto id : ids)
        cancel(id);
    ++m_epoch;
    if (mode != m_mode || pool != m_pool)
        clearSyncState();
    if (active())
        m_playback.transition()->clear();
    m_refillAfter.invalidate();
    Pending pending;
    pending.reset = true;
    pending.pageBound = m_pageActive;
    pending.preserveQueue = preserveQueue;
    pending.previousMode = m_mode;
    pending.previousPool = m_pool;
    pending.resume = active() && !preserveQueue;
    pending.playbackSequence = m_playback.m_sequence;
    pending.source = m_playback.sourceKey();
    const auto currentTrack =
        displayTrack() ? std::optional<PlaybackTrack>(*displayTrack()) : std::nullopt;
    m_mode = mode;
    m_pool = pool;
    savePreferences();
    auto query = parameters(action, action == ApiClient::FmAction::ChangeSongPool && currentTrack
                                        ? &*currentTrack
                                        : nullptr);
    query.remaining = 0;
    m_error.clear();
    m_playAfterReset = false;
    m_resetRequest = request(query, pending);
    emit changed();
}
void PersonalFmController::cancel(quint64 id)
{
    if (!id)
        return;
    const auto found = m_requests.find(id);
    if (found == m_requests.end())
        return;
    if (found->deadline) {
        found->deadline->stop();
        found->deadline->deleteLater();
    }
    m_requests.erase(found);
    m_api.cancel(id);
    if (m_resetRequest == id)
        m_resetRequest = 0;
    if (m_refillRequest == id)
        m_refillRequest = 0;
}
void PersonalFmController::resetSession()
{
    abandonQueue(false);
    if (m_pageActive && m_networkEnabled && signedIn())
        resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, true);
}
void PersonalFmController::clearSyncState()
{
    m_markList.clear();
    m_syncPoint.reset();
    m_likedHashes.clear();
    m_appliedSyncSequence = 0;
}
void PersonalFmController::abandonQueue(bool preserveReports)
{
    const auto ids = m_requests.keys();
    for (auto id : ids) {
        const auto pending = m_requests.value(id);
        if (preserveReports && !pending.reset && !pending.refill) {
            // The advance report was already sent. Detach its stale response
            // without aborting the actual feedback when the FM queue is removed.
            if (pending.deadline) {
                pending.deadline->stop();
                pending.deadline->deleteLater();
            }
            m_requests.remove(id);
        } else
            cancel(id);
    }
    ++m_epoch;
    clearSyncState();
    m_buffer.clear();
    watchMetadata();
    m_pendingTrack.reset();
    m_presentationId.clear();
    m_waiting = false;
    m_playAfterReset = false;
    m_committed = m_reported = false;
    m_resetPending = true;
    m_error.clear();
    m_refillAfter.invalidate();
    emit changed();
}
void PersonalFmController::merge(const PlaybackTracks &tracks)
{
    QSet<QString> seen;
    for (const auto &track : m_buffer)
        seen.insert(identity(track));
    for (const auto &track : tracks)
        if (!seen.contains(identity(track))) {
            seen.insert(identity(track));
            m_buffer.append(track);
        }
    watchMetadata();
}
void PersonalFmController::watchMetadata()
{
    auto *metadata = m_playback.metadata();
    if (!metadata)
        return;
    QList<SongMetadataService::Observation> songs;
    if (!m_closed)
        for (int i = 0; i < m_buffer.size(); ++i) {
            auto &track = m_buffer[i];
            track.applyPresentation(metadata->complete(track.toCatalog()));
            songs.append({QString::number(i), track.toCatalog()});
        }
    metadata->watch(
        this, songs,
        [this](const QStringList &rows) {
            auto *service = m_playback.metadata();
            if (!service || m_closed)
                return;
            bool changed = false;
            for (const auto &key : rows) {
                const auto row = key.toInt();
                if (row >= 0 && row < m_buffer.size()) {
                    auto &track = m_buffer[row];
                    changed |= track.applyPresentation(service->complete(track.toCatalog()));
                }
            }
            if (changed)
                emit this->changed();
        },
        m_networkEnabled && (m_pageActive || active()));
}
void PersonalFmController::succeeded(quint64 id, const QByteArray &bytes)
{
    const auto found = m_requests.constFind(id);
    if (found == m_requests.cend())
        return;
    const auto pending = *found;
    cancel(id);
    if (pending.epoch != m_epoch || pending.session != m_api.sessionRevision())
        return;
    const auto root = QJsonDocument::fromJson(bytes).object();
    if (pending.reset && root.value("songs").toArray().isEmpty() && retryWithoutProfile(pending))
        return;
    // Recommendation responses can race with feedback. Their songs may still
    // merge, but an older request cannot roll back the provider's sync cursor.
    if (pending.requestSequence >= m_appliedSyncSequence) {
        m_appliedSyncSequence = pending.requestSequence;
        if (root.value("mark_list").isString())
            m_markList = root.value("mark_list").toString();
        const auto point = root.value("sync_point");
        if (point.isDouble() && point.toInteger(-1) >= 0)
            m_syncPoint = quint64(point.toInteger());
    }
    PlaybackTracks tracks;
    for (const auto &value : root.value("songs").toArray())
        tracks.append(PlaybackTrack::fromDomain(value.toObject()));
    if (pending.reset) {
        m_buffer.clear();
        merge(tracks);
        if (!pending.preserveQueue) {
            m_resetPending = false;
            if (model())
                model()->replace({}, -1);
        }
        const bool resume = (pending.resume || m_playAfterReset) &&
                            (!pending.pageBound || m_pageActive) &&
                            pending.playbackSequence == m_playback.m_sequence &&
                            pending.source == m_playback.sourceKey();
        m_playAfterReset = false;
        m_error.clear();
        emit changed();
        if (resume)
            play();
    } else {
        merge(tracks);
        if (pending.refill)
            m_refillAfter.start();
        emit changed();
        if (m_waiting && m_waitSequence == m_playback.m_sequence &&
            m_waitSource == m_playback.sourceKey()) {
            if (decision()) {
                m_waiting = false;
                advance();
            } else if (m_requests.isEmpty()) {
                m_waiting = false;
                m_error = tr("暂时没有可播放的推荐内容");
                m_playback.stop();
                emit changed();
            }
        }
    }
}
bool PersonalFmController::retryWithoutProfile(const Pending &original)
{
    if (!original.reset || original.profileFallback || original.query.clientPlaylist.isEmpty())
        return false;
    auto pending = original;
    pending.profileFallback = true;
    auto query = pending.query;
    query.clientPlaylist = {};
    m_resetRequest = request(query, pending);
    return m_resetRequest != 0;
}
void PersonalFmController::failed(quint64 id, const QString &message, bool allowProfileFallback)
{
    const auto found = m_requests.constFind(id);
    if (found == m_requests.cend())
        return;
    const auto pending = *found;
    cancel(id);
    if (pending.epoch != m_epoch || pending.session != m_api.sessionRevision())
        return;
    if (allowProfileFallback && retryWithoutProfile(pending))
        return;
    if (pending.reset) {
        m_mode = pending.previousMode;
        m_pool = pending.previousPool;
        savePreferences();
        m_playAfterReset = false;
    }
    if (pending.refill)
        m_refillAfter.start();
    m_error = message;
    if (m_waiting && m_requests.isEmpty()) {
        m_waiting = false;
        m_playback.stop();
    }
    emit changed();
}
void PersonalFmController::retry()
{
    if (!m_resetRequest)
        resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, !active());
}
std::optional<PersonalFmController::Decision> PersonalFmController::decision() const
{
    // Queued-next items in retained ordinary queues take priority over FM recommendations.
    if (active()) {
        const auto key = m_playback.queueCatalog()->priorityKey(queueKey(), m_playback.trackId());
        auto *queue = m_playback.queueCatalog()->modelForKey(key);
        const auto index = queue ? queue->peekNextPriority(m_playback.trackId()) : -1;
        if (const auto *track = queue ? queue->at(index) : nullptr)
            return Decision{*track, key, m_playback.queueCatalog()->titleForKey(key), index};
    }
    const auto *queue = model();
    if (queue && active()) {
        const auto priority = queue->peekNextPriority(m_playback.trackId());
        if (const auto *track = queue->at(priority))
            return Decision{*track, queueKey(), title(), priority};
        for (int index = queue->currentIndex() + 1; index < queue->rowCount(); ++index) {
            const auto *track = queue->at(index);
            if (track && track->playable() && track->id != m_playback.trackId())
                return Decision{*track, queueKey(), title(), index};
        }
    }
    for (const auto &track : m_buffer)
        if (track.playable() && (!active() || track.id != m_playback.trackId()))
            return Decision{track, queueKey(), title(), -1};
    return std::nullopt;
}
std::optional<PlaybackTrack> PersonalFmController::nextTrack() const
{
    const auto next = decision();
    return next ? std::optional<PlaybackTrack>(next->track) : std::nullopt;
}
void PersonalFmController::play(const QString &id)
{
    if (m_closed || !signedIn())
        return;
    if (m_resetRequest) {
        m_playAfterReset = true;
        emit changed();
        return;
    }
    if (m_resetPending) {
        if (m_buffer.isEmpty()) {
            resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, true);
            m_playAfterReset = true;
            emit changed();
            return;
        }
        if (model())
            model()->replace({}, -1);
        m_resetPending = false;
    }
    const auto *shown = displayTrack();
    if (id.isEmpty() && shown && active() && m_playback.trackId() == shown->id &&
        m_playback.m_loaded) {
        m_playback.toggle();
        return;
    }
    std::optional<PlaybackTrack> selected;
    if (id.isEmpty() && shown)
        selected = *shown;
    else {
        for (const auto &track : m_buffer)
            if (track.id == id)
                selected = track;
        if (const auto *queue = model())
            for (const auto &track : queue->tracks())
                if (track.id == id)
                    selected = track;
    }
    if (selected && selected->playable()) {
        if (active() && m_playback.trackId() == selected->id && m_playback.m_loaded) {
            if (!m_playback.playing())
                m_playback.play();
            return;
        }
        startCandidate(*selected);
    } else if (id.isEmpty()) {
        resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, true);
        m_playAfterReset = true;
    }
}
void PersonalFmController::startCandidate(const PlaybackTrack &track, bool preserveFailureChain)
{
    m_playback.cancelPauseFade();
    presentIntent(track);
    if (!track.payloadLoaded) {
        m_playback.hydrateForPlayback(track, [this, preserveFailureChain](auto full) {
            if (!m_closed)
                startCandidate(full, preserveFailureChain);
        });
        return;
    }
    m_starting = true;
    if (m_playback.sourceKey() != queueKey()) {
        PlaybackTracks history;
        int current = -1;
        if (const auto *queue = model()) {
            history = queue->tracks();
            current = queue->currentIndex();
        }
        m_playback.finishHistory();
        m_playback.m_sourceKey = queueKey();
        m_playback.m_queueTitle = title();
        m_playback.queueCatalog()->activate(queueKey(), title(), history, current);
    }
    m_pendingTrack = track;
    m_committed = false;
    m_reported = false;
    m_error.clear();
    m_waiting = false;
    m_playback.startTrack(track, -1, preserveFailureChain);
    m_loadSequence = m_playback.m_sequence;
    m_presentationSequence = m_loadSequence;
    m_starting = false;
    emit changed();
}
void PersonalFmController::commit(const PlaybackTrack &track)
{
    m_committing = true;
    auto *queue = model();
    if (!queue) {
        m_committing = false;
        return;
    }
    queue->append({track}, false);
    for (int row = 0; row < queue->rowCount(); ++row)
        if (identity(*queue->at(row)) == identity(track)) {
            queue->setCurrent(row);
            break;
        }
    m_buffer.removeIf(
        [&](const auto &candidate) { return identity(candidate) == identity(track); });
    watchMetadata();
    m_pendingTrack.reset();
    m_presentationId.clear();
    m_committed = true;
    m_resetPending = false;
    m_reported = false;
    m_committing = false;
    refill();
    emit changed();
}
void PersonalFmController::playbackChanged()
{
    if (m_closed || m_starting || m_committing)
        return;
    if (m_presentationSequence != m_playback.m_sequence ||
        (!m_playback.loading() && !m_playback.errorMessage().isEmpty()))
        m_presentationId.clear();
    if (m_pendingTrack) {
        if (!active() || m_loadSequence != m_playback.m_sequence)
            m_pendingTrack.reset();
        else if (m_playback.m_loaded && !m_playback.loading() &&
                 m_playback.errorMessage().isEmpty())
            commit(m_playback.currentTrack());
        else if (!m_playback.loading() && !m_playback.errorMessage().isEmpty()) {
            const auto failedKey = identity(*m_pendingTrack);
            m_buffer.removeIf([&](const auto &track) { return identity(track) == failedKey; });
            watchMetadata();
            if (auto *queue = model())
                for (int row = queue->rowCount() - 1; row >= 0; --row)
                    if (row != queue->currentIndex() && identity(*queue->at(row)) == failedKey)
                        queue->remove(row);
            m_pendingTrack.reset();
        }
    }
    if (m_waiting &&
        (m_waitSequence != m_playback.m_sequence || m_waitSource != m_playback.sourceKey()))
        m_waiting = false;
    if (!active())
        m_committed = false;
    emit changed();
}
void PersonalFmController::refill()
{
    if (m_closed || !active() || m_refillRequest || m_resetRequest ||
        (m_refillAfter.isValid() && m_refillAfter.elapsed() < 5000))
        return;
    if (std::count_if(m_buffer.cbegin(), m_buffer.cend(),
                      [](const auto &track) { return track.playable(); }) > 4)
        return;
    Pending pending;
    pending.refill = true;
    m_refillRequest = request(parameters(ApiClient::FmAction::Play), pending);
}
void PersonalFmController::reportAdvance(bool disliked, bool natural)
{
    if (!m_committed || m_reported)
        return;
    m_reported = true;
    if (disliked && m_repository)
        m_repository->setFmGarbage(m_api.currentAccountUserId(), m_playback.currentTrack());
    auto query = parameters(disliked ? ApiClient::FmAction::Garbage : ApiClient::FmAction::Play,
                            &m_playback.currentTrack());
    query.playSeconds = quint64(qMax<qint64>(0, m_playback.positionMs()) / 1000);
    query.overplay =
        !disliked && (natural || (m_playback.durationMs() > 0 &&
                                  m_playback.positionMs() >= m_playback.durationMs() - 2000));
    request(query, {});
}
void PersonalFmController::advance(bool natural, bool disliked, bool preserveFailureChain)
{
    if (!active() || m_closed)
        return;
    const auto next = decision();
    reportAdvance(disliked, natural);
    m_playback.queueCatalog()->takePriority(queueKey(), m_playback.trackId());
    if (disliked) {
        m_playback.stop();
        if (auto *queue = model()) {
            const auto row = queue->currentIndex();
            queue->setCurrent(-1);
            queue->remove(row);
        }
    }
    if (next) {
        if (next->source != queueKey()) {
            auto *queue = m_playback.queueCatalog()->modelForKey(next->source);
            const auto tracks = queue->tracks();
            const auto remaining = queue->nextKeys();
            m_playback.playTracks(tracks, next->index, next->title, next->source);
            m_playback.queue()->restoreNext(remaining);
        } else {
            if (auto *queue = model();
                queue && queue->peekNextPriority(m_playback.trackId()) == next->index)
                queue->takeNextPriority(m_playback.trackId());
            startCandidate(next->track, preserveFailureChain);
        }
    } else {
        m_waiting = true;
        m_waitSequence = m_playback.m_sequence;
        m_waitSource = m_playback.sourceKey();
        // Feedback may itself provide the successor. Replenishment is single-flight
        // and cooldown based, never a timer which repeatedly fetches empty feeds.
        refill();
        if (m_requests.isEmpty()) {
            m_waiting = false;
            m_error = tr("暂时没有可播放的推荐内容");
            m_playback.stop();
        }
        emit changed();
    }
}
QString PersonalFmController::transitionKey() const
{
    const auto next = decision();
    return QString::number(m_epoch) + "/" +
           (next ? next->source + "/" + next->track.key() : QString());
}
void PersonalFmController::adoptTransition(const PlaybackTrack &track)
{
    const auto next = decision();
    reportAdvance(false, true);
    m_playback.queueCatalog()->takePriority(queueKey(), m_playback.trackId());
    if (next && next->source != queueKey()) {
        auto *queue = m_playback.queueCatalog()->modelForKey(next->source);
        const auto tracks = queue->tracks();
        const auto remaining = queue->nextKeys();
        m_playback.m_sourceKey = next->source;
        m_playback.m_queueTitle = next->title;
        m_playback.queueCatalog()
            ->activate(next->source, next->title, tracks, next->index)
            ->restoreNext(remaining);
        m_committed = false;
    } else {
        if (auto *queue = model();
            next && queue && queue->peekNextPriority(m_playback.trackId()) == next->index)
            queue->takeNextPriority(m_playback.trackId());
        commit(track);
    }
}
void PersonalFmController::favoriteFeedback(const PlaybackTrack &track, bool favorite)
{
    if (m_closed)
        return;
    // Report only the FM queue's current row, even after another queue takes
    // playback. Preview-only and unrelated rows never send feedback.
    const auto *queue = model();
    const auto *current = queue ? queue->at(queue->currentIndex()) : nullptr;
    if (!current || identity(track) != identity(*current))
        return;
    // Called after the shared favorite writer ACK. Keep only real FM feedback,
    // normalize audio hashes, and bound the session projection independently
    // from the durable favorites index.
    const auto hash = track.hash.trimmed().toLower();
    if (!hash.isEmpty()) {
        if (favorite && !m_likedHashes.contains(hash)) {
            m_likedHashes.append(hash);
            if (m_likedHashes.size() > 600)
                m_likedHashes.removeFirst();
        } else if (!favorite)
            m_likedHashes.removeAll(hash);
    }
    auto query = parameters(
        favorite ? ApiClient::FmAction::ClickRed : ApiClient::FmAction::CancelRed, &track);
    if (query.mark.isEmpty())
        query.mark = current->catalogMetadata.value("personal_fm")
                         .toObject()
                         .value("mark")
                         .toString()
                         .trimmed();
    request(query, {});
}

void PersonalFmController::dislike()
{
    if (busy() || !displayTrack())
        return;
    if (!active() || !m_playback.hasTrack())
        resetPreview(m_mode, m_pool, ApiClient::FmAction::Login, false);
    else
        advance(false, true);
}
const PlaybackTrack *PersonalFmController::discTrack(const QString &id) const
{
    if (m_closed || !signedIn() || id.isEmpty())
        return nullptr;
    if (const auto *current = presentationTrack(); current && current->id == id)
        return current;
    for (const auto *track : sideDiscs())
        if (track->id == id)
            return track;
    return nullptr;
}
QVariantMap PersonalFmController::discActions(const QString &id) const
{
    // Menu availability is local UI state, not part of the plugin FM snapshot.
    const auto *track = discTrack(id);
    if (!track)
        return {};
    return {{"canOpen", track->songId > 0 || track->id.toULongLong() > 0},
            {"canBlacklist", m_playback.songCommands()->blacklistAvailable(*track)}};
}
void PersonalFmController::openDiscDetails(const QString &id, bool comments)
{
    const auto *track = discTrack(id);
    if (!track || (!track->songId && !track->id.toULongLong()))
        return;
    const auto target = *track;
    if (comments)
        m_playback.songCommands()->openComments(target);
    else
        m_playback.songCommands()->openDetails(target);
}
bool PersonalFmController::blacklistBusy() const
{
    return m_playback.songCommands()->busy();
}
void PersonalFmController::blacklistDisc(const QString &id)
{
    auto *commands = m_playback.songCommands();
    if (const auto *track = discTrack(id); track && !commands->busy())
        commands->addToBlacklist(*track);
}
void PersonalFmController::dislikeDisc(const QString &id, bool current)
{
    const auto *track = discTrack(id);
    if (!track || busy() || current != (track == presentationTrack()))
        return;
    if (current) {
        if (track == displayTrack())
            dislike();
        return;
    }
    // A side disc has no listening session to report. Remove the recommendation
    // and any retained FM row without touching the playing slot or ordinary queues.
    if (active() && (id == m_playback.trackId() || (m_pendingTrack && m_pendingTrack->id == id)))
        return;
    if (m_repository)
        m_repository->setFmGarbage(m_api.currentAccountUserId(), *track);
    m_buffer.removeIf([&](const auto &entry) { return entry.id == id; });
    if (auto *queue = model())
        for (int row = queue->rowCount() - 1; row >= 0; --row)
            if (row != queue->currentIndex() && queue->at(row)->id == id)
                queue->remove(row);
    watchMetadata();
    if (active())
        m_playback.transition()->queueChanged();
    emit changed();
    emit m_playback.notice(tr("已标记不喜欢"), 1);
}
void PersonalFmController::shutdown()
{
    if (m_closed)
        return;
    m_closed = true;
    if (m_profile)
        m_profile->shutdown();
    clearSyncState();
    watchMetadata();
    const auto ids = m_requests.keys();
    for (auto id : ids)
        cancel(id);
    m_buffer.clear();
    watchMetadata();
    m_pendingTrack.reset();
    m_presentationId.clear();
}
} // namespace EchoMusic
