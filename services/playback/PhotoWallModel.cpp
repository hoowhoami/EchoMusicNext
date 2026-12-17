#include "PhotoWallModel.h"
#include "FavoriteSongIndex.h"
#include "PlaybackService.h"
#include "SongMetadataService.h"
#include <QJsonDocument>
#include <utility>
namespace EchoMusic
{
namespace
{
QString imageKey(const PlaybackTrack &t)
{
    return t.hash.toLower() + "/" + QString::number(t.songId);
}
} // namespace
PhotoWallModel::PhotoWallModel(QObject *parent) : QObject(parent)
{
    m_refresh.setSingleShot(true);
    connect(&m_refresh, &QTimer::timeout, this, &PhotoWallModel::readPage);
}
PhotoWallModel::~PhotoWallModel()
{
    cancelImages();
}
PlaybackService *PhotoWallModel::playback() const
{
    return m_playback;
}
void PhotoWallModel::setPlayback(PlaybackService *service)
{
    if (m_playback == service)
        return;
    if (m_playback) {
        cancelImages();
        if (auto *metadata = m_playback->metadata())
            metadata->unwatch(this);
        disconnect(m_playback, nullptr, this, nullptr);
        disconnect(&m_playback->m_api, nullptr, this, nullptr);
        disconnect(m_playback->lyricAppearance(), nullptr, this, nullptr);
    }
    if (m_queue)
        disconnect(m_queue, nullptr, this, nullptr);
    if (m_favorites)
        disconnect(m_favorites, nullptr, this, nullptr);
    m_queue = nullptr;
    m_favorites = nullptr;
    m_playback = service;
    if (service) {
        connect(service, &PlaybackService::changed, this, &PhotoWallModel::syncPlayback);
        connect(service, &PlaybackService::historyLoaded, this, &PhotoWallModel::acceptHistory);
        connect(service, &PlaybackService::historyFailed, this, [this](const QString &error) {
            if (m_source == "history")
                showMessage(error, true);
        });
        connect(service->lyricAppearance(), &LyricAppearance::wallChanged, this,
                &PhotoWallModel::resetSource);
        connect(&service->m_api, &ApiClient::sessionChanged, this, &PhotoWallModel::resetSource);
        connectImages();
        if (auto *actions = service->libraryActions()) {
            m_favorites = actions->favoriteSongs();
            connect(m_favorites, &FavoriteSongIndex::changed, this, [this] {
                if (m_source == "favorites")
                    schedule();
            });
        }
    }
    resetSource();
    emit playbackChanged();
}
void PhotoWallModel::connectImages()
{
    connect(&m_playback->m_api, &ApiClient::succeeded, this, &PhotoWallModel::acceptImages);
    connect(&m_playback->m_api, &ApiClient::failed, this, [this](quint64 id) {
        if (id == m_request) {
            m_request = 0;
            m_pending.clear();
        }
    });
}
void PhotoWallModel::resetSource()
{
    ++m_generation;
    m_source = m_playback ? m_playback->lyricAppearance()->wallSource() : QString();
    m_images = m_playback ? m_playback->lyricAppearance()->wallImages() : QString();
    m_portraits.clear();
    m_page = m_pages = 0;
    m_previousPage = -1;
    if (m_capacity && m_source == "queue" && m_queue)
        m_page = qMax(0, m_queue->currentIndex()) / m_capacity;
    showMessage({});
    syncPlayback();
    if (m_capacity && m_source == "favorites" && m_favorites)
        m_favorites->ensureLoaded();
    schedule();
}
void PhotoWallModel::syncPlayback()
{
    if (!m_playback)
        return;
    const auto key = m_playback->currentTrack().stableKey();
    auto *queue = m_playback->queue();
    const bool switched = m_queue != queue;
    if (switched) {
        if (m_queue)
            disconnect(m_queue, nullptr, this, nullptr);
        m_queue = queue;
        const auto update = [this] {
            if (m_source == "queue")
                schedule();
        };
        connect(queue, &PlaybackQueueModel::changed, this, update);
        connect(queue, &PlaybackQueueModel::presentationChanged, this, update);
    }
    if (switched || key != m_current) {
        m_current = key;
        emit trackChanged();
        // A full page can include the first index of the next block because
        // the current song is already in the centre.
        const bool onPage = !switched && m_page == m_previousPage &&
                            m_queueRevision == queue->revision() &&
                            m_rows.contains(queue->currentIndex());
        if (m_source == "queue" && m_capacity && !onPage)
            m_page = qMax(0, queue->currentIndex()) / m_capacity;
        schedule();
    }
}
void PhotoWallModel::setCapacity(int value)
{
    value = qBound(0, value, 48);
    if (value == m_capacity)
        return;
    const auto first = !m_capacity && m_source == "queue" && m_queue
                           ? qMax(0, m_queue->currentIndex())
                           : m_page * m_capacity;
    const bool waking = !m_capacity && value;
    m_capacity = value;
    m_page = value ? first / value : 0;
    if (waking && m_source == "favorites" && m_favorites)
        m_favorites->ensureLoaded();
    schedule();
    emit capacityChanged();
}
void PhotoWallModel::schedule()
{
    ++m_generation;
    for (auto *block : std::as_const(m_neighbors))
        ++block->m_generation;
    m_refresh.start();
}
QVariantMap PhotoWallModel::neighbors() const
{
    QVariantMap result;
    for (auto it = m_neighbors.cbegin(); it != m_neighbors.cend(); ++it)
        result.insert(QString::number(it.key()), QVariant::fromValue(it.value()));
    return result;
}
void PhotoWallModel::setNeighborhood(const QList<int> &pages)
{
    if (m_origin)
        return;
    bool updated = false;
    for (auto it = m_neighbors.begin(); it != m_neighbors.end();) {
        if (pages.contains(it.key()) && it.key() != m_page && it.key() < m_pages) {
            ++it;
            continue;
        }
        it.value()->cancelImages();
        it.value()->deleteLater();
        it = m_neighbors.erase(it);
        updated = true;
    }
    for (int page : pages) {
        if (page < 0 || page == m_page || page >= m_pages || m_neighbors.contains(page) ||
            m_neighbors.size() >= 9)
            continue;
        auto *block = new PhotoWallModel(this);
        block->m_origin = this;
        block->m_page = page;
        block->m_playback = m_playback;
        block->connectImages();
        m_neighbors.insert(page, block);
        readNeighbor(block);
        updated = true;
    }
    if (updated)
        emit neighborsChanged();
}
void PhotoWallModel::readNeighbor(PhotoWallModel *block)
{
    // Share the manifest and its lease. A pan must never reload history,
    // subscribe to queue notifications again or duplicate the portrait cache.
    ++block->m_generation;
    block->m_capacity = m_capacity;
    block->m_source = m_source;
    block->m_images = m_images;
    block->m_current = m_current;
    block->m_queue = m_queue;
    block->m_favorites = m_favorites;
    block->m_lease = m_lease;
    block->m_historyKeys = m_historyKeys;
    block->readPage();
}
void PhotoWallModel::retry()
{
    if (m_source == "favorites" && m_favorites)
        m_favorites->refresh();
    schedule();
}
void PhotoWallModel::paginate(int count)
{
    m_pages = (count + m_capacity - 1) / m_capacity;
    m_page = qBound(0, m_page, qMax(0, m_pages - 1));
}
void PhotoWallModel::readPage()
{
    if (!m_playback || !m_capacity)
        return showMessage({});
    if (m_source == "history") {
        if (!m_lease) {
            if (m_origin)
                return;
            m_playback->requestHistory();
            return;
        }
        paginate(m_historyKeys.size());
        readHistoryPage(m_historyKeys.mid(m_page * m_capacity, m_capacity));
        return;
    }
    if (m_source == "favorites") {
        if (!m_favorites || !m_playback->m_api.currentAccountUserId())
            return showMessage(tr("登录后查看我最喜爱"));
        paginate(m_favorites->rows().size());
        if (!m_pages) {
            if (!m_favorites->errorMessage().isEmpty())
                return showMessage(m_favorites->errorMessage(), true);
            return showMessage(m_favorites->loading() ? tr("正在读取收藏…") : tr("暂无收藏歌曲"));
        }
        m_favorites->requestSongs(m_page * m_capacity, m_capacity, this,
                                  [this, generation = m_generation](const QList<QJsonObject> &songs,
                                                                    const QString &error) {
                                      if (generation != m_generation || !m_playback)
                                          return;
                                      if (!error.isEmpty())
                                          return showMessage(error, true);
                                      PlaybackTracks tracks;
                                      for (const auto &song : songs)
                                          tracks.append(PlaybackTrack::fromDomain(song));
                                      publish(std::move(tracks));
                                  });
        return;
    }
    if (!m_queue)
        return showMessage({});
    const auto active = m_queue->currentIndex();
    const bool exclude = m_queue->at(active) && m_queue->at(active)->stableKey() == m_current;
    paginate(m_queue->rowCount() - int(exclude));
    const int start = m_page * m_capacity;
    // The current song occupies the central slot, never a hole in the outer ring.
    const int first = start + int(exclude && active < start);
    const int take = m_capacity + int(exclude && active >= start && active < start + m_capacity);
    publish(m_queue->tracks().mid(first, take), first);
}
void PhotoWallModel::acceptHistory(const QJsonArray &entries, HistoryPayloadLease lease)
{
    if (m_source != "history" || !m_capacity || !m_playback)
        return;
    ++m_generation;
    m_refresh.stop();
    m_lease = std::move(lease);
    m_historyKeys.clear();
    // Retain only versioned identifiers. Turning a page must not refresh the
    // entire history route or keep a second copy of its track snapshots.
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        const auto song = entry.value("track").toObject();
        if (PlaybackTrack::fromSnapshot(song).stableKey() != m_current)
            m_historyKeys.append(
                {{"id", song.value("id")}, {"_history_payload_key", entry.value("payload_key")}});
    }
    paginate(m_historyKeys.size());
    if (!m_pages)
        return showMessage(entries.isEmpty() ? tr("本机暂无播放记录") : tr("本机最近播放"));
    readHistoryPage(m_historyKeys.mid(m_page * m_capacity, m_capacity));
}
void PhotoWallModel::readHistoryPage(QList<QJsonObject> keys, PlaybackTracks tracks)
{
    if (keys.isEmpty())
        return publish(std::move(tracks));
    m_playback->requestHistoryTracks(
        keys, this,
        [this, generation = m_generation, keys,
         tracks = std::move(tracks)](const auto &songs, const auto &error) mutable {
            if (!m_playback || generation != m_generation)
                return;
            if (!error.isEmpty() || songs.isEmpty())
                return showMessage(error.isEmpty() ? tr("读取播放历史失败") : error, true);
            for (const auto &song : songs)
                tracks.append(PlaybackTrack::fromDomain(song));
            readHistoryPage(keys.mid(songs.size()), std::move(tracks));
        });
}
void PhotoWallModel::showMessage(const QString &text, bool failed)
{
    if (m_playback && m_playback->metadata())
        m_playback->metadata()->unwatch(this);
    cancelImages();
    m_pages = 0;
    setNeighborhood({});
    m_lease.reset();
    m_historyKeys.clear();
    m_tracks.clear();
    m_rows.clear();
    m_tiles.clear();
    m_message = text;
    m_failed = failed;
    emit itemsChanged();
    emit changed();
}
void PhotoWallModel::publish(PlaybackTracks tracks, int first)
{
    const auto oldRows = m_rows;
    m_failed = false;
    m_message.clear();
    m_rows.clear();
    m_tracks.clear();
    for (int i = 0; i < tracks.size(); ++i) {
        auto &track = tracks[i];
        if (track.stableKey() == m_current)
            continue;
        if (m_source != "queue" && m_playback->metadata())
            track.applyPresentation(m_playback->metadata()->complete(track.toCatalog()));
        m_rows.append(first + i);
        m_tracks.append(std::move(track));
    }
    // Keep the other tiles in place on a same-page track change. Only the
    // chosen tile trades places with the old centre.
    if (m_source == "queue" && m_queue) {
        if (m_previousPage == m_page && oldRows.size() == m_rows.size() &&
            m_queueRevision == m_queue->revision()) {
            for (int i = 0; i < oldRows.size(); ++i) {
                const auto pos = m_rows.indexOf(oldRows.at(i));
                if (pos >= 0 && pos != i) {
                    m_rows.swapItemsAt(i, pos);
                    m_tracks.swapItemsAt(i, pos);
                }
            }
        }
        m_queueRevision = m_queue->revision();
    }
    if (m_source != "queue" && m_playback->metadata()) {
        QList<SongMetadataService::Observation> observations;
        for (int i = 0; i < m_tracks.size(); ++i)
            observations.append({QString::number(i), m_tracks.at(i).toCatalog()});
        m_playback->metadata()->watch(
            this, observations, [this, generation = m_generation](const QStringList &rows) {
                if (generation != m_generation || !m_playback || !m_playback->metadata())
                    return;
                bool updated = false;
                for (const auto &key : rows) {
                    const auto row = key.toInt();
                    if (row < 0 || row >= m_tracks.size())
                        continue;
                    auto &track = m_tracks[row];
                    updated |= track.applyPresentation(
                        m_playback->metadata()->complete(track.toCatalog()));
                }
                if (updated)
                    project();
            });
    }
    m_previousPage = m_page;
    if (oldRows != m_rows || m_source != "queue")
        emit itemsChanged();
    requestImages();
    project();
    for (auto *neighbor : std::as_const(m_neighbors))
        if (neighbor->m_page != m_page && neighbor->m_page < m_pages)
            readNeighbor(neighbor);
}
void PhotoWallModel::cancelImages()
{
    const auto request = std::exchange(m_request, 0);
    if (m_playback && request)
        m_playback->m_api.cancel(request);
    m_pending.clear();
}
void PhotoWallModel::requestImages()
{
    QStringList keys;
    QList<ApiClient::AudioImageResource> resources;
    if (m_images == "portraits") {
        for (const auto &track : m_tracks) {
            const auto key = imageKey(track);
            if (track.hash.size() != 32 || keys.contains(key) || portraitCache().lookup(key))
                continue;
            keys.append(key);
            resources.append({track.hash, 0, track.songId, track.title});
        }
    }
    if (keys == m_pending)
        return;
    cancelImages();
    if (!keys.isEmpty()) {
        m_request = m_playback->m_api.audioImages(resources, 5);
        if (m_request)
            m_pending = keys;
    }
}
void PhotoWallModel::acceptImages(quint64 id, const QByteArray &bytes)
{
    if (!id || id != m_request)
        return;
    m_request = 0;
    const auto groups = QJsonDocument::fromJson(bytes).array();
    for (int i = 0; i < qMin(groups.size(), m_pending.size()); ++i) {
        const auto urls = PortraitController::preferredImages(groups.at(i).toArray());
        portraitCache().insert(m_pending[i], urls, urls.isEmpty() ? 300000 : 1800000);
    }
    m_pending.clear();
    project();
}
void PhotoWallModel::project()
{
    QVariantList tiles;
    QSet<QString> used;
    for (const auto &track : m_tracks) {
        QString photo;
        if (const auto urls = portraitCache().lookup(imageKey(track))) {
            for (const auto &url : *urls)
                if (!used.contains(url)) {
                    used.insert(url);
                    photo = url;
                    break;
                }
        }
        tiles.append(QVariantMap{{"title", track.title},
                                 {"artist", track.artist},
                                 {"cover", track.cover},
                                 {"photo", photo}});
    }
    m_tiles = tiles;
    emit changed();
}
void PhotoWallModel::play(int index)
{
    if (!m_playback || index < 0 || index >= m_tracks.size() || m_refresh.isActive())
        return;
    const auto track = m_tracks.at(index);
    const auto row = m_rows.at(index);

    if (m_source == "queue") {
        const int target = row;
        if (m_queue && m_queue == m_playback->queue() && m_queue->revision() == m_queueRevision &&
            m_queue->at(target) && m_queue->at(target)->stableKey() == track.stableKey())
            m_playback->playIndex(target);
    } else {
        m_playback->playInCurrentQueue(track);
    }
}
} // namespace EchoMusic
