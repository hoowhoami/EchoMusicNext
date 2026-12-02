#include <QQmlEngine>
#include "PlaylistDetailContext.h"
#include "FavoriteSongIndex.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <algorithm>
#include <utility>
namespace EchoMusic
{
PlaylistDetailContext::PlaylistDetailContext(ApiClient &api, PlaybackService &playback,
                                             UserPlaylistModel &library,
                                             PlaylistMutationService &mutations,
                                             SongMetadataService &metadata, RouteContext &route,
                                             bool networkEnabled, CommentAuthorService *authors,
                                             const SnapshotRefresh *previousPublication)
    : PlaylistDetailContext(api, playback, library, mutations, metadata, &route, route.resourceId(),
                            networkEnabled, &route, authors, previousPublication)
{
}
PlaylistDetailContext::PlaylistDetailContext(ApiClient &api, PlaybackService &playback,
                                             UserPlaylistModel &library,
                                             PlaylistMutationService &mutations,
                                             SongMetadataService &metadata,
                                             const QString &resourceId, bool networkEnabled,
                                             QObject *parent)
    : PlaylistDetailContext(api, playback, library, mutations, metadata, nullptr, resourceId,
                            networkEnabled, parent, nullptr)
{
}
PlaylistDetailContext::PlaylistDetailContext(ApiClient &api, PlaybackService &playback,
                                             UserPlaylistModel &library,
                                             PlaylistMutationService &mutations,
                                             SongMetadataService &metadata, RouteContext *route,
                                             const QString &resourceId, bool networkEnabled,
                                             QObject *parent, CommentAuthorService *authors,
                                             const SnapshotRefresh *previousPublication)
    : QObject(parent),
      m_publication(previousPublication ? *previousPublication : SnapshotRefresh{}), m_api(api),
      m_playback(playback), m_library(library), m_metadata(metadata), m_mutations(mutations),
      m_route(route), m_resourceId(resourceId), m_actions(m_songs, playback, this),
      m_comments(
          route ? std::make_unique<CommentsController>(api, *route, networkEnabled, this, authors)
                : nullptr),
      m_network(networkEnabled)
{
    m_songs.attachMetadata(&metadata);
    m_library.favoriteSongs()->attachMutations(mutations);
    if (auto *database = metadata.sessionDatabase()) {
        m_library.favoriteSongs()->enableSessionStorage(*database);
        m_sourceCache = std::make_unique<SongSourceCache>(*database, this);
        m_songs.enableSessionStorage(*database);
        connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &error) {
            delete m_hintRead.data();
            m_enriching = false;
            m_hintAttempted.clear();
            m_error = error;
            emit changed();
        });
        connect(&m_songs, &SongCatalogModel::presentationProgress, this,
                &PlaylistDetailContext::enrichStoredEntries);
        connect(m_playback.cloudSources(), &CloudAudioIndex::listingSettled, this, [this] {
            if (m_playback.cloudSources()->complete()) {
                m_hintAttempted.clear();
                enrichStoredEntries();
            }
        });
    }
    // QML borrows this application-owned object, including explicit invokable
    // returns. GC and engine teardown must never delete a C++ member/context.
    connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
        if (m_closed)
            return;
        m_complete = false;
        reload();
    });
    connect(this, &PlaylistDetailContext::changed, this, [this] {
        if (m_complete || !m_error.isEmpty())
            m_songs.finishCacheRecovery();
    });
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);

    connect(&api, &ApiClient::succeeded, this, &PlaylistDetailContext::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        m_songs.finishCacheRecovery();
        reload();
    });
    connect(&api, &ApiClient::closed, this, &PlaylistDetailContext::shutdown);
    connect(&mutations, &PlaylistMutationService::changed, this, [this] {
        if (m_removeSession && m_removeSession != m_api.sessionRevision())
            m_removeSession = 0;
        if (m_removeSession && m_mutations.state() == PlaylistMutationService::State::Ready) {
            m_removeSession = 0;
            const auto error = m_mutations.errorMessage();
            emit notice(error.isEmpty() ? tr("已从歌单移除") : error, !error.isEmpty());
        }
        emit changed();
    });
    if (route)
        connect(route, &RouteContext::activeChanged, this, &PlaylistDetailContext::activate);
    connect(&library, &UserPlaylistModel::changed, this, [this] {
        if (m_resolving)
            resolveSource();
        emit changed();
    });
    connect(&library, &UserPlaylistModel::coverChanged, this, [this](const QString &global) {
        if (global == m_detail["global_id"].toString())
            emit changed();
    });
    connect(&metadata, &SongMetadataService::completed, this,
            [this](quint64 ticket, const QJsonArray &values) {
                if (!m_metadataRequests.contains(ticket))
                    return;
                const auto pending = m_metadataRequests.take(ticket);
                if (m_closed || !active() || pending.session != m_api.sessionRevision() ||
                    pending.generation != m_generation)
                    return;
                m_songs.applyPresentations(values);
                // Keep the ordered source entries current so a later page/reorder cannot
                // restore the pre-completion cover/artist snapshot.
                QHash<QString, QJsonObject> presentations;
                for (const auto &v : values) {
                    const auto p = v.toObject();
                    presentations.insert(p["id"].toString(), p);
                }
                for (auto &entry : m_cloudEntries) {
                    const auto song = entry["song"].toObject();
                    const auto id = song["id"].toString();
                    if (presentations.contains(id)) {
                        auto full = song;
                        full["metadata"] = entry["metadata"];
                        const auto completed =
                            SongMetadataService::completeSong(full, presentations[id]);
                        auto updated = completed;
                        updated.remove("metadata");
                        entry["song"] = updated;
                        entry["metadata"] = completed["metadata"];
                    }
                }
                if (m_complete && m_metadataRequests.isEmpty())
                    publishCover();
            });
    connect(
        &m_songs, &SongCatalogModel::presentationsApplied, this, [this](const QStringList &rows) {
            // Source pages also follow cache replay from another consumer. Keep
            // later pagination and automatic playlist covers on the same snapshot.
            if (m_closed)
                return;
            if (m_sourceCache) {
                if (m_complete)
                    publishCover();
                return;
            }
            for (const auto &id : rows) {
                const auto found = m_cloudEntryRows.constFind(id);
                const auto track = m_songs.trackProjection(id);
                if (found == m_cloudEntryRows.cend() || !track)
                    continue;
                auto &entry = m_cloudEntries[*found];
                auto song = entry["song"].toObject();
                const auto presentation = track->toCatalog();
                for (const auto &field :
                     {"title", "artists", "album_id", "album_title", "cover_url", "duration_ms"})
                    song[field] = presentation[field];
                entry["song"] = song;
                auto meta = entry["metadata"].toObject();
                meta["artist_refs"] = track->catalogMetadata["artist_refs"];
                for (const auto &key : {"embedded_cover_url", "artist_cover_url"})
                    if (track->catalogMetadata.contains(key))
                        meta[key] = track->catalogMetadata[key];
                    else
                        meta.remove(key);
                if (!track->catalogMetadata.contains("filename_artist_name"))
                    meta.remove("filename_artist_name");
                entry["metadata"] = meta;
            }
            if (m_complete)
                publishCover();
        });
    connect(&m_playback, &PlaybackService::trackFactsApplied, this,
            &PlaylistDetailContext::applyPlaybackFacts);
    connect(m_playback.cloudSources(), &CloudAudioIndex::settled, this, [this] {
        if (m_sourceCache || m_closed || m_reconcilingTracks || !m_cloud || !active() ||
            !enrichCloudEntries())
            return;
        QJsonArray songs;
        for (const auto &entry : std::as_const(m_cloudEntries)) {
            auto song = entry["song"].toObject();
            song.insert("metadata", entry["metadata"]);
            songs.append(song);
        }
        m_songs.replaceSongs(songs, true);
        if (m_complete)
            publishCover();
    });
    connect(&mutations, &PlaylistMutationService::trackPageReconciled, this,
            &PlaylistDetailContext::applyTrackReadback);
    connect(m_library.favoriteSongs(), &FavoriteSongIndex::snapshotChanged, this,
            &PlaylistDetailContext::syncFavoriteSongs);
    connect(m_library.favoriteSongs(), &FavoriteSongIndex::changed, this, [this] {
        if (usesFavoriteSongs()) {
            m_complete = m_library.favoriteSongs()->complete();
            m_error = m_library.favoriteSongs()->errorMessage();
            emit changed();
        }
    });
    connect(&mutations, &PlaylistMutationService::trackFilesRemoved, this,
            &PlaylistDetailContext::removeAcknowledgedFiles);
    connect(&mutations, &PlaylistMutationService::tracksReconciled, this,
            [this](quint64 list, quint64 revision, qint64 count, quint64 session) {
                if (session == m_api.sessionRevision() && list == m_snapshotCloudId) {
                    if (usesFavoriteSongs())
                        return;
                    m_publication.confirmRemovalVersion(revision);
                    if (count >= 0) {
                        m_total = quint64(count);
                        m_detail.insert("song_count", count);
                    }
                    emit changed();
                }
            });
    // Directory membership/metadata already flows through the shared library.
    // It does not invalidate the songs of every retained playlist page.
    if (route)
        connect(route, &RouteContext::queryChanged, this, &PlaylistDetailContext::activateComments);
    connect(this, &PlaylistDetailContext::changed, this, &PlaylistDetailContext::activateComments);
    activate();
}
PlaylistDetailContext::~PlaylistDetailContext()
{
    shutdown();
}
void PlaylistDetailContext::cancelPageRequests()
{
    // Completion already settled every page needed by the catalog. Cancelling
    // sibling requests prevents late pages from extending past EOF.
    const auto ids = m_requests.keys();
    for (auto id : ids) {
        if (!m_requests.value(id).page)
            continue;
        m_requests.remove(id);
        m_api.cancel(id);
    }
    m_pages.clear();
    m_pageErrors.clear();
}
void PlaylistDetailContext::shutdown()
{
    m_removeSession = 0;
    m_songs.setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    if (m_comments)
        m_comments->shutdown();
    cancel();
    disconnect(&m_api, nullptr, this, nullptr);
}
void PlaylistDetailContext::cancel()
{
    if (m_comments)
        m_comments->suspend();
    ++m_generation;
    m_publication.cancel();
    delete m_sourceRead.data();
    delete m_hintRead.data();
    delete m_coverRead.data();
    m_storingPage = m_enriching = false;
    m_hintAttempted.clear();
    for (auto ticket : m_metadataRequests.keys())
        m_metadata.cancel(ticket);
    m_metadataRequests.clear();
    const auto ids = m_requests.keys();
    m_requests.clear();
    for (auto id : ids)
        m_api.cancel(id);
    m_pages.clear();
    m_pageErrors.clear();
    m_resolving = false;
}
void PlaylistDetailContext::activate()
{
    m_songs.setMetadataActive(!m_closed && m_network && active());
    if (m_closed)
        return;
    if (!active()) {
        cancel();
        emit changed();
        return;
    }
    if (m_detail.isEmpty()) {
        reload();
        return;
    }
    if (usesFavoriteSongs()) {
        m_library.favoriteSongs()->ensureLoaded();
        syncFavoriteSongs();
        return;
    }
    if (!m_pendingTrackReadback.isEmpty()) {
        const auto snapshot = std::exchange(m_pendingTrackReadback, {});
        applyTrackReadback(snapshot, m_api.sessionRevision());
        return;
    }
    // A kept-alive page can have finished pagination while optional metadata
    // was canceled on hide. Resume those consumers without reloading tracks.
    if (!m_sourceCache && m_network && m_metadataRequests.isEmpty())
        if (const auto ticket = m_metadata.request(m_songs.incompletePresentationIds()))
            m_metadataRequests.insert(ticket, {0, m_api.sessionRevision(), m_generation});
    if (m_sourceCache)
        enrichStoredEntries();
    if (!m_complete && m_error.isEmpty()) {
        m_publishToken =
            m_publication.begin(m_api.sessionRevision(), m_resourceId, m_songs.totalCount() > 0)
                .token;
        resolveSource();
    }
}
void PlaylistDetailContext::reload()
{
    if (m_closed)
        return;
    if (m_songs.retryStorage()) {
        m_error.clear();
        emit changed();
        return;
    }
    const bool keep = m_publication.sameScope(m_api.sessionRevision(), m_resourceId) &&
                      !m_detail.isEmpty() && m_songs.totalCount() > 0;
    cancel();
    const auto start = m_publication.begin(m_api.sessionRevision(), m_resourceId, keep);
    m_publishToken = start.token;
    if (start.clear) {
        m_fileRows.clear();
        m_snapshotCloudId = 0;
    }
    clearStoredRows();
    m_refreshFavoriteSongs = true;
    m_refreshSongs = {};
    m_pendingTrackReadback = {};
    m_reconcilingTracks = keep;
    m_cloudEntries.clear();
    m_cloudEntryRows.clear();
    m_cloudEntryIds.clear();
    if (!keep) {
        m_songs.clear();
        m_detail = {};
        m_cloud.reset();
    }
    m_publicId.clear();
    m_revision.reset();
    m_revisionsKnown = true;
    m_total = 0;
    m_received = 0;
    m_filteredInvalidCount = 0;
    m_nextPage = 1;
    m_complete = false;
    m_error.clear();
    if (active() && m_network) {
        const auto id =
            m_api.playlistDetails({{m_resourceId}}, {AuthenticationMode::CurrentAccount, false});
        if (id)
            m_requests.insert(id, {0, m_api.sessionRevision(), m_generation});
        else
            m_error = tr("歌单请求未能启动");
    }
    emit changed();
}
void PlaylistDetailContext::applyTrackReadback(const QJsonObject &snapshot, quint64 session)
{
    // The account index owns the liked playlist's journal, paging and readback.
    // Reading the same ACK independently here would bypass pending/committed likes.
    if (usesFavoriteSongs())
        return;
    const auto revision = snapshot["revision"].isDouble()
                              ? std::optional<quint64>(quint64(snapshot["revision"].toInteger()))
                              : std::nullopt;
    if (m_closed || session != m_api.sessionRevision() || !m_cloud ||
        quint64(snapshot["cloud_list_id"].toInteger()) != m_cloud->value ||
        (m_revision && revision && *revision < *m_revision))
        return;
    if (!active()) {
        m_pendingTrackReadback = snapshot;
        return;
    }
    cancel();
    m_publishToken =
        m_publication.begin(m_api.sessionRevision(), m_resourceId, m_songs.totalCount() > 0).token;
    clearStoredRows();
    m_refreshSongs = {};
    m_reconcilingTracks = true;
    m_revision = revision;
    m_revisionsKnown = revision.has_value();
    m_cloudEntries.clear();
    m_cloudEntryRows.clear();
    m_cloudEntryIds.clear();
    m_received = 0;
    m_filteredInvalidCount = 0;
    m_nextPage = 1;
    m_pageSize = 300; // Same first-page size used by the shared write readback.
    m_complete = false;
    m_error.clear();
    m_pages.insert(1, snapshot["page"].toObject());
    consumeBatch();
    emit changed();
}
quint64 PlaylistDetailContext::orderListId() const
{
    const auto global = m_detail["global_id"].toString();
    if (m_closed || global.isEmpty() || !m_api.currentAccountUserId())
        return 0;
    for (int row = 0; row < m_library.rowCount(); ++row) {
        if (m_library.index(row).data(UserPlaylistModel::GlobalIdRole).toString() != global)
            continue;
        const auto id = m_library.cloudIdAt(row);
        // The numeric editor property requires an ID exactly representable by QML.
        return id && id->value <= 9007199254740991ULL ? id->value : 0;
    }
    return 0;
}
quint64 PlaylistDetailContext::editListId() const
{
    const auto global = m_detail["global_id"].toString();
    if (m_closed || global.isEmpty() || !m_api.currentAccountUserId())
        return 0;
    for (int row = 0; row < m_library.rowCount(); ++row) {
        const auto index = m_library.index(row);
        const auto kind = index.data(UserPlaylistModel::KindRole).toString();
        const auto target = index.data(UserPlaylistModel::GlobalIdRole).toString();
        if (target != global || kind != "owned" ||
            index.data(UserPlaylistModel::SourceCodeRole).toUInt() == 2 ||
            index.data(UserPlaylistModel::DefaultKindRole).toUInt())
            continue;
        const auto id = m_library.libraryIdAt(row);
        if (id && id->value <= 9007199254740991ULL)
            return id->value;
    }
    return 0;
}
void PlaylistDetailContext::resolveSource()
{
    if (m_closed || !active() || !m_network || m_detail.isEmpty())
        return;
    m_resolving = false;
    m_cloud.reset();
    const auto global = m_detail["global_id"].toString();
    for (int row = 0; row < m_library.rowCount(); ++row) {
        const auto index = m_library.index(row);
        if (index.data(UserPlaylistModel::GlobalIdRole).toString() != global)
            continue;
        m_cloud = m_library.cloudIdAt(row);
        break;
    }
    const auto creator = quint64(m_detail["creator_id"].toInteger());
    if (!m_cloud && creator && creator == m_api.currentAccountUserId()) {
        // Ownership alone is insufficient for the account-local cloud list ID.
        // Read the canonical user library; never decode it from collection_3_*.
        if (m_library.state() == UserPlaylistModel::State::Loading)
            m_resolving = true;
        else if (m_library.canFetchMore({})) {
            m_resolving = true;
            m_library.fetchMore({});
        } else {
            failMessage(m_library.errorMessage().isEmpty()
                            ? tr("当前账号目录中未找到此歌单，请刷新后重试")
                            : m_library.errorMessage());
            return;
        }
        emit changed();
        return;
    }
    m_pageSize = m_cloud ? 300 : 200;
    m_publicId = m_detail["creator_global_id"].toString();
    if (m_publicId.isEmpty())
        m_publicId = global;
    if (m_cloud)
        m_snapshotCloudId = m_cloud->value;
    m_actions.setQueueContext(detail().value("title").toString(), "queue:playlist:" + global);
    if (usesFavoriteSongs()) {
        auto *favorites = m_library.favoriteSongs();
        favorites->ensureLoaded(std::exchange(m_refreshFavoriteSongs, false));
        syncFavoriteSongs();
        emit changed();
        return;
    }
    requestPage(m_nextPage);
    emit changed();
}
bool PlaylistDetailContext::usesFavoriteSongs() const
{
    const auto liked = m_library.cloudIdAt(m_library.likedRow());
    return !m_closed && m_cloud && liked && m_cloud->value == liked->value;
}
bool PlaylistDetailContext::loading() const
{
    return !m_requests.isEmpty() || m_resolving || m_storingPage ||
           (usesFavoriteSongs() && m_library.favoriteSongs()->loading());
}
void PlaylistDetailContext::syncFavoriteSongs()
{
    auto *favorites = m_library.favoriteSongs();
    if (!usesFavoriteSongs() || !active() || favorites->listId() != m_cloud->value)
        return;
    m_error = favorites->errorMessage();
    m_complete = favorites->complete();
    m_revision = favorites->revision();
    m_revisionsKnown = favorites->coverConsistent() && m_revision.has_value();
    m_received = favorites->received();
    // Reuse the account's immutable records. No independent page requests or
    // payload copies may override its optimistic projection and ACK journal.
    if (m_sourceCache && !favorites->cached()) {
        emit changed();
        return;
    }
    m_cloudEntries.clear();
    m_cloudEntryRows.clear();
    m_cloudEntryIds.clear();
    m_fileRows.clear();
    m_sourceRows.clear();
    m_sparseIds.clear();
    m_cachedRows.clear();
    m_recordFiles.clear();
    m_filteredInvalidCount = 0;
    const auto cached =
        m_sourceCache ? favorites->cachedRows() : QList<SongDatasetStore::CachedRow>{};
    QJsonArray songs;
    for (qsizetype i = 0; i < favorites->rows().size(); ++i) {
        const auto entry = favorites->rows()[i].toObject();
        auto song = entry.value("song").toObject();
        if (song.value("hash").toString().trimmed().isEmpty()) {
            ++m_filteredInvalidCount;
            continue;
        }
        const auto id = m_sourceCache ? cached[i].reference.id : song.value("id").toString();
        m_cloudEntryRows.insert(id, m_cloudEntries.size());
        m_cloudEntryIds.insert(id);
        m_cloudEntries.append(entry);
        const auto file = quint64(qMax<qint64>(0, entry.value("file_id").toInteger()));
        if (file)
            m_fileRows.insert(file, id);
        if (m_sourceCache) {
            m_cachedRows.append(cached[i]);
            m_sourceRows.insert(id, cached[i]);
            m_recordFiles.insert(cached[i].reference.record, file);
            if (cached[i].identity.incomplete)
                m_sparseIds.insert(id);
        } else {
            song.insert("metadata", entry.value("metadata"));
            songs.append(song);
        }
    }
    m_total = quint64(favorites->rows().size());
    m_hintAttempted.intersect(m_sparseIds);
    m_detail.insert("song_count", qint64(m_total));
    m_reconcilingTracks = false;
    const QPointer<PlaylistDetailContext> guard(this);
    if (m_sourceCache)
        m_songs.replaceCachedRows(m_cachedRows, true);
    else
        m_songs.replaceSongs(songs, true);
    if (!guard)
        return;
    if (m_complete)
        publishCover();
    if (m_sourceCache) {
        if (m_network && !m_sparseIds.isEmpty() && !m_playback.cloudSources()->complete())
            m_playback.cloudSources()->ensure();
        enrichStoredEntries();
    } else
        completePage(songs);
    emit changed();
}
void PlaylistDetailContext::requestPage(quint32 page)
{
    if (m_closed || !m_network || !active() || !m_error.isEmpty())
        return;
    const auto id = m_cloud
                        ? m_api.cloudPlaylistTracks(*m_cloud, page, m_pageSize)
                        : m_api.publicPlaylistTracks({m_publicId}, page, m_pageSize,
                                                     {AuthenticationMode::CurrentAccount, false});
    if (id)
        m_requests.insert(id, {page, m_api.sessionRevision(), m_generation});
    else
        failMessage(tr("歌曲请求未能启动"));
}
void PlaylistDetailContext::accept(quint64 id, const QByteArray &bytes)
{
    if (!m_requests.contains(id))
        return;
    const auto pending = m_requests.take(id);
    if (m_closed || pending.session != m_api.sessionRevision() ||
        pending.generation != m_generation || !active())
        return;
    if (pending.page && m_complete)
        return;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!pending.page) {
        if (doc.array().isEmpty()) {
            failMessage(tr("未找到此歌单"));
            return;
        }
        m_detail = doc.array().first().toObject();
        m_total = quint64(m_detail["song_count"].toInteger());
        resolveSource();
    } else {
        auto page = doc.object();
        if (m_cloud) {
            const auto revision =
                page["revision"].isDouble()
                    ? std::optional<quint64>(quint64(page["revision"].toInteger()))
                    : std::nullopt;
            if (m_revision && revision && *m_revision != *revision) {
                failMessage(tr("歌单在加载期间已改变，请重新加载"));
                return;
            }
            if (revision)
                m_revision = revision;
            else
                m_revisionsKnown = false;
            page = page["page"].toObject();
        }
        m_pages.insert(pending.page, page);
        // Load page one, then bounded batches of three;
        // accept pages in request order after each batch settles.
        if (m_requests.isEmpty())
            consumeBatch();
    }
    emit changed();
}
void PlaylistDetailContext::consumeBatch()
{
    if (m_sourceCache) {
        consumeStoredBatch();
        return;
    }
    while (m_pages.contains(m_nextPage) || m_pageErrors.contains(m_nextPage)) {
        if (m_pageErrors.contains(m_nextPage)) {
            failMessage(m_pageErrors.take(m_nextPage));
            return;
        }
        const auto page = m_pages.take(m_nextPage);
        const auto items = page["items"].toArray();
        m_received += quint64(items.size());
        // Hashless entries cannot be played. Count every upstream entry for
        // pagination, but keep hashless rows out of the catalog and play queue.
        QJsonArray visibleItems;
        for (const auto &value : items)
            if (!value.toObject()["song"].toObject()["hash"].toString().trimmed().isEmpty())
                visibleItems.append(value);
        m_filteredInvalidCount += quint64(items.size() - visibleItems.size());
        QJsonArray songs;
        const auto total = quint64(page["total"].toInteger());
        m_total = total;
        QJsonArray accepted;
        QSet<QString> acceptedIds;
        for (const auto &v : visibleItems) {
            const auto entry = v.toObject();
            auto song = entry["song"].toObject();
            song.insert("metadata", entry["metadata"]);
            songs.append(song);
            const auto id = song["id"].toString();
            if (!acceptedIds.contains(id) && !m_songs.trackProjection(id)) {
                acceptedIds.insert(id);
                accepted.append(song);
            }
        }
        if (m_cloud) {
            // Cloud order is supplied by the server sort index, not transport
            // array order. Sorting inside each page is insufficient; merge all
            // loaded entries below before replacing only if their order differs.
            for (const auto &v : visibleItems) {
                auto entry = v.toObject();
                // Unmatched uploads reach playlists with id "0" and most facts
                // stripped. The audio hash is the only identity shared with the
                // cloud file list, so it becomes the view id here as well.
                auto song = entry["song"].toObject();
                bool idOk = false;
                const auto albumAudioId = song["id"].toString().toULongLong(&idOk);
                if (!idOk || !albumAudioId) {
                    const auto hash = song["hash"].toString().trimmed().toLower();
                    if (!hash.isEmpty()) {
                        song["id"] = QStringLiteral("cloud:%1").arg(hash);
                        entry["song"] = song;
                    }
                }
                if (!m_publication.admit(QString::number(entry.value("file_id").toInteger()),
                                         m_revision))
                    continue;
                // The play may predate this page load; replay the corrected
                // file facts first (authoritative), then let the cloud file
                // index fill whatever the tags did not carry.
                const auto entryHash = entry["song"].toObject()["hash"].toString().toLower();
                const auto facts = m_playback.playbackFacts(entryHash);
                if (!facts.isEmpty())
                    applyFactsToEntry(entry, facts);
                enrichEntry(entry);
                const auto id = entry["song"].toObject()["id"].toString();
                if (!m_cloudEntryIds.contains(id)) {
                    m_cloudEntryIds.insert(id);
                    m_cloudEntries.append(entry);
                }
            }
            // Facts may still be missing while the cloud file index loads; the
            // settled() handler enriches and re-projects those rows once.
            const auto sparse =
                std::any_of(m_cloudEntries.cbegin(), m_cloudEntries.cend(), [](const auto &value) {
                    const auto song = value["song"].toObject();
                    return song["duration_ms"].toInteger() <= 0 ||
                           song["cover_url"].toString().trimmed().isEmpty();
                });
            if (sparse)
                m_playback.cloudSources()->ensure();
            std::stable_sort(m_cloudEntries.begin(), m_cloudEntries.end(),
                             [](const auto &a, const auto &b) {
                                 return a["sort_index"].toInteger() < b["sort_index"].toInteger();
                             });
            songs = {};
            m_cloudEntryRows.clear();
            for (int i = 0; i < m_cloudEntries.size(); ++i) {
                const auto &entry = m_cloudEntries[i];
                m_cloudEntryRows.insert(entry["song"].toObject()["id"].toString(), i);
                auto song = entry["song"].toObject();
                song.insert("metadata", entry["metadata"]);
                songs.append(song);
            }
            const bool finished = items.isEmpty() || (m_total > 0 && m_received >= m_total);
            const QPointer<PlaylistDetailContext> owner(this);
            const auto generation = m_generation;
            const auto publication = m_publication.publish(
                m_publishToken, songs, finished, m_revision,
                [this](const auto &song) {
                    const auto index =
                        m_cloudEntryRows.value(song.toObject().value("id").toString(), -1);
                    return index >= 0
                               ? QString::number(m_cloudEntries[index].value("file_id").toInteger())
                               : QString();
                },
                [this](QJsonArray rows) {
                    acceptMembershipRows();
                    m_songs.replaceSongs(rows, true);
                });
            if (!owner || generation != m_generation)
                return;
            if (publication == SnapshotRefresh::Result::Outdated) {
                failMessage(tr("歌单已更新，请重新加载"));
                return;
            }
        } else {
            for (const auto &song : songs)
                m_refreshSongs.append(song);
            const bool finished = items.isEmpty() || (m_total > 0 && m_received >= m_total);
            const QPointer<PlaylistDetailContext> owner(this);
            const auto generation = m_generation;
            const auto publication = m_publication.publish(
                m_publishToken, m_refreshSongs, finished, {},
                [](const auto &song) { return song.toObject().value("id").toString(); },
                [this](QJsonArray rows) { m_songs.replaceSongs(rows, true); });
            if (!owner || generation != m_generation)
                return;
            if (publication == SnapshotRefresh::Result::Outdated) {
                failMessage(tr("歌单已更新，请重新加载"));
                return;
            }
        }
        // Only newly accepted identities need optional presentation enrichment.
        completePage(accepted);
        ++m_nextPage;
        if (items.isEmpty() || (m_total > 0 && m_received >= m_total)) {
            m_complete = true;
            m_reconcilingTracks = false;
            cancelPageRequests();
            publishCover();
            return;
        }
    }
    const auto first = m_nextPage;
    for (quint32 p = first; p < first + 3; ++p)
        requestPage(p);
}
void PlaylistDetailContext::completePage(const QJsonArray &songs)
{
    if (m_sourceCache || !m_network)
        return;
    QStringList ids;
    for (const auto &value : songs) {
        const auto song = value.toObject();
        if (SongMetadataService::needsCompletion(song))
            ids.append(song["id"].toString());
    }
    if (const auto ticket = m_metadata.request(ids))
        m_metadataRequests.insert(ticket, {0, m_api.sessionRevision(), m_generation});
}
void PlaylistDetailContext::publishCover()
{
    if (!m_cloud || !m_complete || !m_revision || !m_revisionsKnown || !active())
        return;
    if (m_sourceCache) {
        publishStoredCover();
        return;
    }
    QString cover;
    // Entries already have stable sort ascending order, independent of arrival.
    // Use original covers first; enrichment only fills missing presentation.
    for (const auto &entry : m_cloudEntries) {
        const auto candidate = entry["song"].toObject()["cover_url"].toString();
        const QUrl url(candidate);
        if (url.isValid() && (url.scheme() == "https" || url.scheme() == "http")) {
            cover = candidate;
            break;
        }
    }
    m_library.publishAutoCover(*m_cloud, *m_revision, cover, m_api.sessionRevision());
}
bool PlaylistDetailContext::enrichEntry(QJsonObject &entry, std::optional<QJsonObject> known)
{
    auto song = entry["song"].toObject();
    const auto hash = song["hash"].toString().trimmed();
    if (hash.isEmpty())
        return false;
    // Masked provider names ("***") are placeholders, not facts.
    bool hasArtist = false;
    for (const auto &value : song["artists"].toArray()) {
        const auto name = value.toObject()["name"].toString().trimmed();
        if (!name.isEmpty() && !SongMetadataService::maskedName(name)) {
            hasArtist = true;
            break;
        }
    }
    const auto cover = song["cover_url"].toString().trimmed();
    const auto album = song["album_title"].toString().trimmed();
    if (hasArtist && song["duration_ms"].toInteger() > 0 && !cover.isEmpty() && !album.isEmpty())
        return false;
    // Cloud playlist entries keep only title + hash; the cloud file index knows
    // the same audio by hash and carries the remaining presentation facts.
    const auto cloud = known ? *known : m_playback.cloudSources()->byHash(hash);
    if (cloud.isEmpty())
        return false;
    bool changed = false;
    if (!hasArtist) {
        bool usable = false;
        for (const auto &value : cloud["artists"].toArray()) {
            const auto name = value.toObject()["name"].toString().trimmed();
            if (!name.isEmpty() && !SongMetadataService::maskedName(name)) {
                usable = true;
                break;
            }
        }
        if (usable) {
            song["artists"] = cloud["artists"];
            changed = true;
        }
    }
    if (song["duration_ms"].toInteger() <= 0 && cloud["duration_ms"].toInteger() > 0) {
        song["duration_ms"] = cloud["duration_ms"];
        changed = true;
    }
    if (cover.isEmpty() && !cloud["cover_url"].toString().trimmed().isEmpty()) {
        song["cover_url"] = cloud["cover_url"];
        changed = true;
    }
    if (album.isEmpty() && !cloud["album"].toString().trimmed().isEmpty()) {
        song["album_title"] = cloud["album"].toString().trimmed();
        changed = true;
    }
    if (song["title"].toString().trimmed().isEmpty() &&
        !cloud["title"].toString().trimmed().isEmpty()) {
        song["title"] = cloud["title"];
        changed = true;
    }
    if (changed)
        entry["song"] = song;
    return changed;
}
bool PlaylistDetailContext::enrichCloudEntries()
{
    bool changed = false;
    for (auto &entry : m_cloudEntries)
        changed = enrichEntry(entry) || changed;
    return changed;
}
bool PlaylistDetailContext::applyFactsToEntry(QJsonObject &entry, const QJsonObject &facts,
                                              QJsonArray *projected)
{
    const auto song = entry["song"].toObject();
    auto presentation = QJsonObject{{"id", song["id"]},
                                    {"title", facts.value("title")},
                                    {"album_title", facts.value("album")},
                                    {"duration_ms", facts.value("duration_ms")},
                                    {"cover_url", facts.value("cover_url")}};
    const auto albumId = facts.value("album_id").toString().trimmed();
    if (!albumId.isEmpty() && albumId != "0")
        presentation["album_id"] = albumId;
    const auto refs = SongMetadataService::artistRefs(facts.value("artist").toString());
    if (!refs.isEmpty())
        presentation["artists"] = refs;
    auto updated = SongMetadataService::completeSong(song, presentation);
    if (updated == song)
        return false;
    updated.remove("metadata");
    entry["song"] = updated;
    if (projected)
        projected->append(presentation);
    return true;
}
void PlaylistDetailContext::applyPlaybackFacts(const QJsonObject &facts)
{
    if (m_closed || !m_cloud)
        return;
    const auto cloud = facts.value("cloud_source").toObject();
    const auto fileId = quint64(cloud.value("file_id").toInteger());
    const auto cloudHash = cloud.value("hash").toString().trimmed();
    if (!fileId && cloudHash.isEmpty())
        return;
    QJsonArray projected;
    for (auto &entry : m_cloudEntries) {
        const auto rowFile = quint64(entry.value("file_id").toInteger());
        const auto rowHash = entry["song"].toObject()["hash"].toString();
        const auto same =
            (fileId && rowFile == fileId) ||
            (!cloudHash.isEmpty() && rowHash.compare(cloudHash, Qt::CaseInsensitive) == 0);
        if (!same)
            continue;
        if (m_sourceCache) {
            auto transient = entry;
            applyFactsToEntry(transient, facts, &projected);
        } else
            applyFactsToEntry(entry, facts, &projected);
    }
    if (!projected.isEmpty())
        m_songs.applyPresentations(projected);
}
void PlaylistDetailContext::fail(quint64 id, const QByteArray &bytes)
{
    if (!m_requests.contains(id))
        return;
    const auto pending = m_requests.take(id);
    if (m_closed || !active() || pending.session != m_api.sessionRevision() ||
        pending.generation != m_generation)
        return;
    const auto message = ApiClient::errorMessage(bytes, tr("歌单加载失败"));
    if (!pending.page) {
        failMessage(message);
        return;
    }
    m_pageErrors.insert(pending.page, message);
    emit notice(message, true);
    if (m_requests.isEmpty())
        consumeBatch();
    emit changed();
}
void PlaylistDetailContext::acceptMembershipRows()
{
    // This map addresses the accepted visible snapshot, never pending refresh
    // pages. An ACK for a new membership must not remove an old file that
    // happens to refer to the same audio. Rebuilding also retires old IDs.
    m_fileRows.clear();
    for (const auto &entry : m_cloudEntries) {
        const auto file = quint64(entry.value("file_id").toInteger());
        if (file && m_publication.allows(QString::number(file), m_revision))
            m_fileRows.insert(file, entry.value("song").toObject().value("id").toString());
    }
}
void PlaylistDetailContext::removeAcknowledgedFiles(quint64 list, const QList<quint64> &files,
                                                    quint64 session)
{
    if (usesFavoriteSongs())
        return;
    if (m_closed || session != m_api.sessionRevision() || !list || list != m_snapshotCloudId)
        return;
    QStringList ids;
    for (const auto file : files)
        if (const auto found = m_fileRows.constFind(file); found != m_fileRows.cend())
            ids.append(*found);
    if (files.isEmpty())
        return;
    QStringList keys;
    for (const auto file : files)
        keys.append(QString::number(file));
    m_publication.remove(keys);
    // Retire pre-ACK HTTP/SQL work. The independent writer readback starts a
    // fresh generation; a read failure cannot reverse a successful removal.
    cancel();
    m_publishToken = m_publication.begin(m_api.sessionRevision(), m_resourceId, true).token;
    m_complete = false;
    m_reconcilingTracks = true;
    const QSet<QString> removed(ids.cbegin(), ids.cend());
    m_cloudEntries.removeIf([&](const auto &entry) {
        return removed.contains(entry.value("song").toObject().value("id").toString());
    });
    m_cloudEntryRows.clear();
    for (int row = 0; row < m_cloudEntries.size(); ++row)
        m_cloudEntryRows.insert(m_cloudEntries[row].value("song").toObject().value("id").toString(),
                                row);
    m_cachedRows.removeIf([&](const auto &row) { return removed.contains(row.reference.id); });
    for (const auto &id : ids) {
        m_sourceRows.remove(id);
        m_cloudEntryIds.remove(id);
        m_sparseIds.remove(id);
    }
    m_songs.removeSongs(ids);
    emit changed();
}
bool PlaylistDetailContext::removeSong(const QString &id)
{
    return removeSongs({id});
}
bool PlaylistDetailContext::removeSongs(const QStringList &ids)
{
    // 只有歌单所有者可删除曲目；写操作由共享服务串行执行。
    // 成功后复用 trackPageReconciled 读回，增量同步受影响的歌曲行。
    if (m_closed || !m_cloud || !m_revision || !m_revisionsKnown || !m_complete || !active() ||
        orderListId() != m_cloud->value || removeBusy())
        return false;
    const QSet<QString> selected(ids.begin(), ids.end());
    QSet<quint64> seen;
    QList<ApiClient::PlaylistTrackFileId> files;
    for (const auto &entry : m_cloudEntries)
        if (selected.contains(entry["song"].toObject()["id"].toString())) {
            const auto file = quint64(entry["file_id"].toInteger());
            if (!file)
                return false;
            if (!seen.contains(file)) {
                seen.insert(file);
                files.append(ApiClient::PlaylistTrackFileId{file});
            }
        }
    if (files.isEmpty())
        return false;
    m_removeSession = m_api.sessionRevision();
    if (m_mutations.removeTracks(*m_cloud, files))
        return true;
    m_removeSession = 0;
    return false;
}
void PlaylistDetailContext::failMessage(const QString &message)
{
    cancel();
    m_error = message;
    emit changed();
    if (!m_closed && active())
        emit notice(message, true);
}
} // namespace EchoMusic

namespace EchoMusic
{
void PlaylistDetailContext::activateComments()
{
    if (m_closed || !m_comments || !m_route)
        return;
    if (!active() || m_route->query().value("tab").toString() != "comments") {
        m_comments->suspend();
        return;
    }
    auto id = m_detail.value("global_id").toString();
    if (id.isEmpty())
        id = m_detail.value("creator_global_id").toString();
    if (id.isEmpty()) {
        const auto creator = m_detail.value("creator_id").toInteger();
        const auto list = m_detail.value("creator_list_id").toInteger();
        if (creator > 0 && list > 0)
            id = QString("collection_3_%1_%2_0").arg(creator).arg(list);
    }
    if (id.isEmpty())
        id = m_resourceId;
    m_comments->configure(ApiClient::CommentResource::Playlist, id,
                          m_detail.value("title").toString());
    m_comments->start();
}
} // namespace EchoMusic
