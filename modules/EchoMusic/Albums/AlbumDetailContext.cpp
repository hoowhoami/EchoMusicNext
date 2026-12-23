#include "AlbumDetailContext.h"
#include "SongMetadataService.h"
#include <QJsonDocument>
#include <QQmlEngine>
#include <utility>

namespace EchoMusic
{
AlbumDetailContext::AlbumDetailContext(ApiClient &api, PlaybackService &playback,
                                       RouteContext &route, bool networkEnabled,
                                       CommentAuthorService *authors)
    : QObject(&route), m_api(api), m_route(route), m_playback(playback),
      m_artwork(api, this, DynamicCoverController::AlbumDetail), m_actions(m_songs, playback, this),
      m_comments(api, route, networkEnabled, this, authors), m_network(networkEnabled)
{
    m_songs.enableSessionStorage();
    if (auto *metadata = playback.metadata())
        if (auto *database = metadata->sessionDatabase())
            m_refreshCache = std::make_unique<SongSourceCache>(*database, this);
    connect(&m_songs, &SongCatalogModel::storageReadyChanged, this, [this] {
        if (m_songs.storageReady() && !songsLoading() && !m_complete)
            requestBatch();
    });
    connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &message) {
        m_songError = message;
        emit changed();
    });
    connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
        if (m_closed)
            return;
        m_complete = false;
        reload();
    });
    connect(this, &AlbumDetailContext::changed, this, [this] {
        if (m_complete || !m_songError.isEmpty())
            m_songs.finishCacheRecovery();
    });
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_actions.setQueueContext(tr("专辑"), (route.query().value("category").toString() == "2"
                                               ? QStringLiteral("queue:audiobook:")
                                               : QStringLiteral("queue:album:")) +
                                              route.resourceId());
    connect(&api, &ApiClient::succeeded, this, &AlbumDetailContext::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        m_songs.finishCacheRecovery();
        cancel();
        m_detail = {};
        m_songs.clear();
        m_complete = m_refreshing = false;
        m_detailError.clear();
        m_songError.clear();
        if (m_route.active())
            reload();
        else
            emit changed();
    });
    connect(&api, &ApiClient::closed, this, &AlbumDetailContext::shutdown);
    connect(&route, &RouteContext::activeChanged, this, &AlbumDetailContext::activate);
    connect(&route, &RouteContext::queryChanged, this, &AlbumDetailContext::activateComments);
    connect(this, &AlbumDetailContext::changed, this, &AlbumDetailContext::activateComments);
    activate();
}
AlbumDetailContext::~AlbumDetailContext()
{
    shutdown();
}
bool AlbumDetailContext::detailLoading() const
{
    for (const auto &pending : m_requests)
        if (!pending.page || (m_union && pending.page == 1))
            return true;
    return false;
}
bool AlbumDetailContext::songsLoading() const
{
    for (const auto &pending : m_requests)
        if (pending.page)
            return true;
    return false;
}
void AlbumDetailContext::cancel()
{
    m_comments.suspend();
    ++m_generation;
    m_publication.cancel();
    delete m_stageRead.data();
    const auto ids = m_requests.keys();
    m_requests.clear();
    m_pages.clear();
    m_errors.clear();
    m_refreshSongs = {};
    m_refreshRows.clear();
    m_staging = false;
    ++m_stagingRevision;
    const auto avatarRequest = std::exchange(m_avatarRequest, 0);
    m_avatarArtistId = 0;
    if (avatarRequest)
        m_api.cancel(avatarRequest);
    for (auto id : ids)
        m_api.cancel(id);
}
void AlbumDetailContext::cancelSongRequests()
{
    ++m_stagingRevision;
    delete m_stageRead.data();
    m_staging = false;
    m_refreshRows.clear();
    const auto ids = m_requests.keys();
    for (auto id : ids) {
        if (!m_requests.value(id).page)
            continue; // Keep the independent detail request alive.
        m_requests.remove(id);
        m_api.cancel(id);
    }
    m_pages.clear();
    m_errors.clear();
}
void AlbumDetailContext::shutdown()
{
    m_songs.setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    m_comments.shutdown();
    cancel();
    disconnect(&m_api, nullptr, this, nullptr);
    emit changed();
}
void AlbumDetailContext::activate()
{
    m_songs.setMetadataActive(!m_closed && m_network && m_route.active());
    if (m_closed)
        return;
    if (!m_route.active()) {
        cancel();
        emit changed();
    } else {
        if (m_detail.isEmpty() || !m_complete || m_refreshing)
            reload();
        else
            ensureArtistAvatar();
    }
}
void AlbumDetailContext::ensureArtistAvatar()
{
    if (m_closed || !m_network || !m_route.active() || m_avatarRequest)
        return;
    const auto artists = m_detail["artists"].toArray();
    if (artists.isEmpty())
        return;
    const auto artist = artists.first().toObject();
    const auto artistId = artist["id"].toVariant().toULongLong();
    if (!artistId || !artist["avatar_url"].toString().isEmpty())
        return;
    m_avatarArtistId = artistId;
    m_avatarPending = {0, m_api.sessionRevision(), m_generation};
    m_avatarRequest = m_api.artistDetail(artistId);
}
void AlbumDetailContext::reload()
{
    if (m_closed)
        return;
    if (m_songs.retryStorage()) {
        m_songError.clear();
        emit changed();
        return;
    }
    cancel();
    const auto start = m_publication.begin(m_api.sessionRevision(), m_route.resourceId(),
                                           m_songs.totalCount() > 0);
    m_publishToken = start.token;
    m_refreshing = m_publication.retaining();
    if (!m_refreshing)
        m_songs.clear();
    // A cached refresh must accept new pages even though the previous catalog
    // was complete; completion is re-established when the refresh reaches EOF.
    m_complete = false;
    m_nextPage = 1;
    m_detailError.clear();
    m_songError.clear();
    if (m_network && m_route.active()) {
        bool valid = false;
        const auto albumId = m_route.resourceId().toULongLong(&valid);
        if (!valid || !albumId) {
            m_detailError = tr("专辑标识无效");
        } else {
            // Audio books still use their independent metadata and episode requests.
            m_union = m_route.query().value("category").toString() != "2";
            if (!m_union)
                requestDetail();
            requestPage(1);
        }
    }
    emit changed();
}
void AlbumDetailContext::requestDetail()
{
    const auto id = m_api.albumDetail(m_route.resourceId().toULongLong());
    if (id)
        m_requests.insert(id, {0, m_api.sessionRevision(), m_generation});
    else
        m_detailError = tr("专辑请求未能启动");
}
void AlbumDetailContext::retryLegacyPage(quint32 page)
{
    // The endpoints share page numbers and page size. A single failed later
    // page can be filled without discarding successful in-flight siblings.
    if (page == 1) {
        m_union = false;
        requestDetail();
    }
    requestPage(page, true);
    if (m_errors.contains(page) && !songsLoading())
        consumeBatch();
    emit changed();
}
void AlbumDetailContext::requestPage(quint32 page, bool fallback)
{
    if (m_closed || !m_network || !m_route.active() || !m_songError.isEmpty())
        return;
    const auto albumId = m_route.resourceId().toULongLong();
    const auto aggregate = m_union && !fallback;
    const auto id = aggregate ? m_api.albumAudios(albumId, page, m_pageSize)
                              : m_api.albumSongs(albumId, page, m_pageSize);
    if (id)
        m_requests.insert(id, {page, m_api.sessionRevision(), m_generation, aggregate});
    else if (aggregate)
        retryLegacyPage(page);
    else
        m_errors.insert(page, tr("专辑歌曲请求未能启动"));
}
void AlbumDetailContext::requestBatch()
{
    if (m_staging || !m_songs.storageReady())
        return;
    // Bound resource loading without constraining provider totals
    // or rejecting pages when counts change.
    if (m_nextPage > 100) {
        m_songError = tr("分页超过最大页数限制（100），请重新加载");
        m_refreshing = false;
        return;
    }
    for (quint32 page = m_nextPage; page < m_nextPage + 3 && page <= 100; ++page)
        requestPage(page);
    // requestPage may be unable to start a request (disabled transport or an
    // inactive route). Only continue when this batch produced a page/error;
    // otherwise consumeBatch -> requestBatch would recurse without progress.
    if (!songsLoading() && (m_pages.contains(m_nextPage) || m_errors.contains(m_nextPage)))
        consumeBatch();
}
void AlbumDetailContext::accept(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_avatarRequest) {
        m_avatarRequest = 0;
        if (m_closed || !m_route.active() || m_avatarPending.session != m_api.sessionRevision() ||
            m_avatarPending.generation != m_generation)
            return;
        auto artists = m_detail["artists"].toArray();
        if (artists.isEmpty())
            return;
        auto artist = artists.first().toObject();
        if (artist["id"].toVariant().toULongLong() != m_avatarArtistId)
            return;
        const auto avatar = QJsonDocument::fromJson(bytes).object()["avatar_url"].toString();
        if (!avatar.isEmpty()) {
            artist["avatar_url"] = avatar;
            artists[0] = artist;
            m_detail["artists"] = artists;
            emit changed();
        }
        return;
    }
    if (!m_requests.contains(id))
        return;
    const auto pending = m_requests.take(id);
    if (m_closed || pending.session != m_api.sessionRevision() ||
        pending.generation != m_generation || !m_route.active())
        return;
    // A short page ended the album; discard sibling pages from the same batch
    // instead of appending data beyond the discovered end.
    if (pending.page && m_complete)
        return;
    // Optional details serialize as a scalar null, outside QJsonDocument's
    // object/array root types. Preserve its resource-absence meaning.
    if (!pending.page && bytes.trimmed() == "null") {
        cancelSongRequests();
        m_detail = {};
        m_songs.clear();
        m_detailError = tr("该专辑已下架或暂不可用");
        m_complete = true;
        m_refreshing = false;
        m_refreshSongs = {};
        emit changed();
        return;
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(bytes, &parse);
    if (pending.aggregate) {
        const auto result = doc.object();
        const auto albumId = result["detail"].toObject().value("id").toVariant().toULongLong();
        if (!result["page"].toObject().value("items").isArray() ||
            ((pending.page == 1 || albumId) && albumId != m_route.resourceId().toULongLong())) {
            retryLegacyPage(pending.page);
            return;
        }
    }
    if (parse.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isNull())) {
        if (pending.page)
            finishPage(pending.page, {}, tr("专辑歌曲数据无法解码"));
        else
            m_detailError = tr("专辑详情数据无法解码");
    } else if (!pending.page) {
        applyDetail(doc.object());
    } else {
        if (pending.page == 1 && m_route.query().value("category").toString() != "2") {
            auto detail = doc.object()["detail"].toObject();
            const auto albumId = m_route.resourceId().toULongLong();
            const auto first = doc.object()["page"].toObject()["items"].toArray().at(0).toObject();
            const auto audioId = first["song"].toObject()["id"].toVariant().toULongLong();
            std::optional<QStringList> urls;
            if (pending.aggregate) {
                urls = detail.take("video_urls").toVariant().toStringList();
                applyDetail(detail);
            }
            m_artwork.setAlbum(*m_playback.dynamicCover(), albumId, audioId, urls);
        }
        finishPage(pending.page, doc.object());
    }
    emit changed();
}
void AlbumDetailContext::applyDetail(QJsonObject detail)
{
    if (detail.isEmpty()) {
        m_detailError = tr("该专辑已下架或暂不可用");
        return;
    }
    detail.remove("provider_extension");
    const auto durationMs = detail.value("duration_ms").toInteger();
    if (durationMs > 0) {
        const auto minutes = qMax<qint64>(1, qRound64(durationMs / 60000.));
        detail["duration_text"] = minutes < 60 ? tr("%1 分钟").arg(minutes)
                                  : minutes % 60
                                      ? tr("%1 小时 %2 分钟").arg(minutes / 60).arg(minutes % 60)
                                      : tr("%1 小时").arg(minutes / 60);
    }
    m_detail = std::move(detail);
    m_detailError.clear();
    m_actions.setQueueContext(m_detail["title"].toString(),
                              (m_route.query().value("category").toString() == "2"
                                   ? QStringLiteral("queue:audiobook:")
                                   : QStringLiteral("queue:album:")) +
                                  m_route.resourceId());
    ensureArtistAvatar();
}
void AlbumDetailContext::finishPage(quint32 page, const QJsonObject &value, const QString &error)
{
    if (error.isEmpty())
        m_pages.insert(page, value["page"].toObject());
    else
        m_errors.insert(page, error);
    if (!songsLoading())
        consumeBatch();
}
void AlbumDetailContext::consumeBatch()
{
    if (m_staging)
        return;
    while (m_pages.contains(m_nextPage) || m_errors.contains(m_nextPage)) {
        if (m_errors.contains(m_nextPage)) {
            m_songError = m_errors.take(m_nextPage);
            // A failed refresh keeps the previous complete catalog playable.
            if (m_refreshing)
                m_complete = true;
            m_refreshing = false;
            m_refreshSongs = {};
            m_refreshRows.clear();
            m_pages.clear();
            m_errors.clear();
            return;
        }
        const auto items = m_pages.take(m_nextPage)["items"].toArray();
        QJsonArray songs;
        for (const auto &value : items) {
            const auto entry = value.toObject();
            auto song = entry["song"].toObject();
            auto metadata = entry["metadata"].toObject();
            // Disc/position and the original flag are independent optional
            // facts. Preserve null and raw codes through queue/history SQL.
            for (const auto &key : {"disc", "position", "has_accompaniment", "accompaniment_code"})
                metadata.insert(key, entry.value(key));
            song["metadata"] = metadata;
            songs.append(song);
        }
        if (m_refreshing && m_refreshCache) {
            const auto generation = m_generation, revision = ++m_stagingRevision;
            const bool finished = items.size() < int(m_pageSize);
            m_staging = true;
            auto *request = new QObject(this);
            m_stageRead = request;
            const QPointer<QObject> guard(request);
            m_refreshCache->cache(
                std::move(songs), request,
                [this, generation, revision, finished, guard](auto rows, auto error) {
                    if (!guard)
                        return;
                    guard->deleteLater();
                    if (m_closed || generation != m_generation || revision != m_stagingRevision)
                        return;
                    m_staging = false;
                    if (!error.isEmpty()) {
                        m_songError = error;
                        m_refreshRows.clear();
                        m_refreshing = false;
                        m_complete = true;
                        cancelSongRequests();
                        emit changed();
                        return;
                    }
                    m_refreshRows.append(rows);
                    ++m_nextPage;
                    if (finished) {
                        const QPointer<AlbumDetailContext> owner(this);
                        m_publication.publish(
                            m_publishToken, m_refreshRows, true, {},
                            [](const auto &row) { return row.reference.id; },
                            [this](auto rows) { m_songs.replaceCachedRows(rows, true); });
                        if (!owner || generation != m_generation)
                            return;
                        m_refreshRows.clear();
                        m_refreshing = false;
                        m_complete = true;
                        cancelSongRequests();
                    } else
                        consumeBatch();
                    emit changed();
                });
            return;
        }
        if (m_refreshing) {
            for (const auto &song : songs)
                m_refreshSongs.append(song);
        } else
            m_songs.appendSongs(songs);
        ++m_nextPage;
        // Use returned page length for EOF. A repeated full page is not EOF;
        // deduplication belongs to the model.
        if (items.size() < int(m_pageSize)) {
            const QPointer<AlbumDetailContext> owner(this);
            const auto generation = m_generation;
            if (m_refreshing)
                m_publication.publish(
                    m_publishToken, m_refreshSongs, true, {},
                    [](const auto &song) { return song.toObject().value("id").toString(); },
                    [this](QJsonArray rows) { m_songs.replaceSongs(rows, true); });
            if (!owner || generation != m_generation)
                return;
            m_refreshSongs = {};
            m_complete = true;
            m_refreshing = false;
            cancelSongRequests();
            return;
        }
    }
    requestBatch();
}
void AlbumDetailContext::fail(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_avatarRequest) {
        m_avatarRequest = 0;
        return; // Optional avatar failure retains the shared user placeholder.
    }
    if (!m_requests.contains(id))
        return;
    const auto pending = m_requests.take(id);
    if (m_closed || pending.session != m_api.sessionRevision() ||
        pending.generation != m_generation || !m_route.active())
        return;
    if (pending.aggregate) {
        retryLegacyPage(pending.page);
        return;
    }
    const auto message = ApiClient::errorMessage(bytes, tr("专辑加载失败"));
    if (pending.page) {
        finishPage(pending.page, {}, message);
    } else {
        m_detailError = message;
    }
    emit changed();
    emit notice(message, true);
}
} // namespace EchoMusic

namespace EchoMusic
{
void AlbumDetailContext::activateComments()
{
    if (m_closed)
        return;
    if (!m_route.active() || m_route.query().value("tab").toString() != "comments") {
        m_comments.suspend();
        return;
    }
    const auto id = m_route.resourceId();
    m_comments.configure(ApiClient::CommentResource::Album, id, m_detail.value("title").toString());
    m_comments.start();
}
} // namespace EchoMusic
