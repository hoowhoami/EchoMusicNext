#include "CloudService.h"
#include "CloudAudioIndex.h"
#include "PlaybackService.h"
#include "SongMetadataService.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QSet>
#include <algorithm>
#include <optional>
#include <utility>
namespace EchoMusic
{
namespace
{
std::optional<quint64> cloudRevision(const QJsonObject &counters)
{
    const auto version = counters.value("list_ver").toInteger();
    return version > 0 ? std::optional<quint64>(version) : std::nullopt;
}
QString cloudFileKey(const QJsonObject &row)
{
    return QString::number(row.value("file_id").toInteger());
}
} // namespace
CloudService::CloudService(ApiClient &api, PlaybackService &playback, SongMetadataService &metadata,
                           RouteController &router, bool network, QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_metadata(metadata), m_router(router),
      m_upload(api, network, this), m_actions(m_songs, playback, this), m_network(network)
{
    m_publishToken = m_publication.begin(m_api.sessionRevision(), "cloud", false).token;
    m_songs.attachMetadata(&metadata);
    if (auto *database = metadata.sessionDatabase()) {
        playback.cloudSources()->enableSessionStorage(*database);
        m_shared = true;
        m_songs.enableSessionStorage(*database);
        connect(playback.cloudSources(), &CloudAudioIndex::changed, this, [this] {
            if (m_active && !m_closed)
                syncShared();
        });
        connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &error) {
            m_error = error;
            emit changed();
        });
    }
    m_songs.setMetadataActive(false);
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    connect(&m_upload, &CloudUploadService::cloudChanged, this, [this] {
        if (!m_shared)
            m_playback.cloudSources()->invalidate();
        m_page = 0;
        m_exhausted = false;
        refresh();
    });
    connect(&m_upload, &CloudUploadService::notice, this, &CloudService::notice);
    m_actions.setQueueContext(tr("云盘音乐"), "queue:cloud");
    connect(&router, &RouteController::pageActivated, this, &CloudService::activate);
    connect(&api, &ApiClient::succeeded, this, &CloudService::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, &CloudService::reset);
    connect(&api, &ApiClient::closed, this, &CloudService::shutdown);
    connect(&metadata, &SongMetadataService::completed, this, &CloudService::acceptMetadata);
    connect(&playback, &PlaybackService::trackFactsApplied, this,
            &CloudService::applyPlaybackFacts);
}
CloudService::~CloudService()
{
    shutdown();
}
bool CloudService::loading() const
{
    return m_shared ? m_playback.cloudSources()->loading() : m_listRequest != 0;
}
bool CloudService::hasMore() const
{
    if (m_shared)
        return !m_playback.cloudSources()->complete() && m_playback.cloudSources()->loading();
    return !m_exhausted && m_total > 0 && m_received < m_total;
}
void CloudService::activate(RouteContext *context)
{
    m_songs.setMetadataActive(!m_closed && m_network && context && context->name() == "cloud");
    if (m_closed)
        return;
    if (!context || context->name() != "cloud") {
        m_active = false;
        cancelAll();
        return;
    }
    const bool replaced = !m_instance.isEmpty() && m_instance != context->instanceId();
    m_instance = context->instanceId();
    m_active = true;
    if (replaced) {
        refresh();
        return;
    }
    if (m_shared) {
        if (m_network && signedIn())
            m_playback.cloudSources()->ensure();
        syncShared();
        return;
    }
    if (m_active && m_network && !m_page && m_api.currentAccountUserId())
        requestPage(1);
    else if (m_page) {
        completeSongs(m_items);
        if (m_error.isEmpty())
            loadMore();
    }
    emit changed();
}
void CloudService::refresh()
{
    if (m_closed || !m_active || !m_network || !m_api.currentAccountUserId())
        return;
    if (m_songs.retryStorage()) {
        m_error.clear();
        emit changed();
        return;
    }
    if (m_shared) {
        m_publishToken =
            m_publication.begin(m_api.sessionRevision(), "cloud", m_songs.totalCount() > 0).token;
        m_refreshingShared = m_publication.retaining();
        m_playback.cloudSources()->invalidate();
        m_playback.cloudSources()->ensure();
        syncShared();
        return;
    }
    cancelMetadata();
    if (m_listRequest) {
        m_api.cancel(m_listRequest);
        m_listRequest = 0;
    }
    m_page = 0;
    m_exhausted = false;
    m_error.clear();
    requestPage(1);
}
void CloudService::loadMore()
{
    if (m_shared)
        return;
    if (m_closed || !m_active || !m_network || m_listRequest || !hasMore())
        return;
    requestPage(m_page + 1);
}
void CloudService::requestPage(quint32 page)
{
    if (m_closed || !m_network || m_listRequest || !m_api.currentAccountUserId())
        return;
    m_listSession = m_api.sessionRevision();
    m_listRequest = m_api.userCloud(page, 100);
    if (!m_listRequest) {
        m_error = tr("加载云盘歌曲失败");
        emit changed();
        return;
    }
    m_error.clear();
    emit changed();
}
bool CloudService::canRemoveSong(const QString &resourceId) const
{
    // Ineligible rows (missing/zero kv_id) are disabled in the menu instead of
    // surfacing a server-side skip; unknown ids are equally ineligible.
    return m_targets.value(resourceId).kvId != 0;
}
bool CloudService::removeSongs(const QStringList &ids)
{
    if (m_closed || m_deleteRequest || ids.isEmpty() || !m_api.currentAccountUserId())
        return false;
    m_deleteTargets.clear();
    m_deleteIds.clear();
    for (const auto &id : ids) {
        const auto target = m_targets.value(id);
        if (!target.kvId)
            continue;
        m_deleteTargets.append(target);
        m_deleteIds.append(id);
    }
    m_deleteRequested = ids.size();
    if (m_deleteTargets.isEmpty()) {
        m_error = tr("缺少云盘文件标识，无法删除");
        // Warn when no selected row carries a file ID.
        // The menu normally prevents this; retain the service guard for other callers.
        emit notice(m_error, true);
        emit changed();
        return false;
    }
    m_deleteSession = m_api.sessionRevision();
    m_deleteRequest = m_api.userCloudDelete(m_deleteTargets);
    if (!m_deleteRequest) {
        m_error = tr("删除云盘歌曲失败");
        emit changed();
        return false;
    }
    m_error.clear();
    emit changed();
    return true;
}
void CloudService::updateCounters(const QJsonObject &counters)
{
    if (counters.isEmpty())
        return;
    const auto used = counters.value("used_size");
    const auto available = counters.value("availble_size");
    const auto capacity = counters.value("max_size");
    if (used.isDouble())
        m_usedBytes = qint64(used.toInteger());
    if (available.isDouble())
        m_availableBytes = qint64(available.toInteger());
    if (capacity.isDouble())
        m_capacityBytes = qint64(capacity.toInteger());
    const auto count = counters.value("list_count");
    if (count.isDouble())
        m_total = quint64(qMax<qint64>(0, count.toInteger()));
}
bool CloudService::filterFiles(QList<QJsonObject> &rows, const QJsonObject &counters, bool complete)
{
    if (!m_publication.active())
        m_publishToken = m_publication.begin(m_api.sessionRevision(), "cloud", false).token;
    // The current page can be displayed, but only EOF can confirm that a
    // removed file is absent. Other uploads may share the same song ID.
    const auto result = m_publication.publish(
        m_publishToken, rows, true, cloudRevision(counters), cloudFileKey,
        [&rows](auto visible) { rows = std::move(visible); }, complete);
    return result == SnapshotRefresh::Result::Published;
}
void CloudService::syncShared()
{
    auto *source = m_playback.cloudSources();
    if (m_refreshingShared && !source->complete()) {
        m_error = source->errorMessage();
        emit changed();
        return;
    }
    m_refreshingShared = false;
    // A complete readback can still include a deleted upload. Filter by file
    // before publishing both the playable records and their deletion targets.
    auto visible = source->rows();
    if (!filterFiles(visible, source->counters(), source->complete())) {
        emit changed();
        return;
    }
    m_total = source->total();
    m_received = source->received();
    m_exhausted = source->complete();
    m_error = source->errorMessage();
    updateCounters(source->counters());
    m_targets.clear();
    for (const auto &row : std::as_const(visible)) {
        const auto id = row.value("song").toObject().value("id").toString();
        m_targets.insert(id, {quint64(row.value("file_id").toInteger()),
                              row.value("catalog_id").toVariant().toULongLong()});
    }
    auto records = source->cachedRows();
    if (visible.size() != source->rows().size()) {
        records.removeIf([this](const auto &row) { return !m_targets.contains(row.reference.id); });
        if (m_exhausted)
            m_total = visible.size();
    }
    m_songs.replaceCachedRows(records, true);
    if (m_exhausted || !m_error.isEmpty())
        m_songs.finishCacheRecovery();
    QSet<QString> replayed;
    for (const auto &row : std::as_const(visible)) {
        const auto hash = row.value("song").toObject().value("hash").toString();
        if (replayed.contains(hash))
            continue;
        replayed.insert(hash);
        const auto facts = m_playback.playbackFacts(hash);
        if (!facts.isEmpty())
            applyPlaybackFacts(facts);
    }
    emit changed();
}
void CloudService::project()
{
    if (m_shared) {
        syncShared();
        return;
    }
    QList<QJsonObject> ordered = m_items;
    // Order by added time descending, then provider sort index ascending.
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const QJsonObject &a, const QJsonObject &b) {
                         const auto aa = a.value("added_at_seconds").toInteger(-1);
                         const auto bb = b.value("added_at_seconds").toInteger(-1);
                         if (aa != bb)
                             return aa > bb;
                         const auto as = a.value("sort_index").toInteger(0);
                         const auto bs = b.value("sort_index").toInteger(0);
                         if (as != bs)
                             return as < bs;
                         return a.value("_arrival").toInteger() < b.value("_arrival").toInteger();
                     });
    QJsonArray songs;
    QSet<QString> used;
    m_targets.clear();
    for (const auto &item : ordered) {
        auto song = item.value("song").toObject();
        auto metadata = item.value("metadata").toObject();
        metadata.insert("cloud_source", CloudAudioIndex::fromRow(item));
        metadata.insert("source_kind", "cloud");
        song.insert("metadata", metadata);
        // The play may have happened before this page loaded; replay the
        // corrected file facts so masked/missing rows do not resurface.
        const auto hash = song.value("hash").toString().trimmed().toLower();
        const auto facts = m_playback.playbackFacts(hash);
        if (!facts.isEmpty())
            applyFactsToSong(song, facts);
        const auto fileId = quint64(item.value("file_id").toInteger());
        // Provider semantics: id "0" (and unparsable values) mean the upload
        // matched no catalog song. The audio hash is then the only stable
        // identity shared with playlists (which strip file ids) and history;
        // file-scoped ids remain the fallback for duplicate uploads.
        bool idOk = false;
        const auto albumAudioId = song.value("id").toString().toULongLong(&idOk);
        QString id;
        if (idOk && albumAudioId)
            id = song.value("id").toString();
        else if (!hash.isEmpty())
            id = QStringLiteral("cloud:%1").arg(hash);
        if (id.isEmpty() || used.contains(id)) {
            id = fileId ? QStringLiteral("cloud-file:%1").arg(fileId)
                        : QStringLiteral("cloud-file:%1")
                              .arg(qint64(item.value("_arrival").toInteger()));
        }
        used.insert(id);
        song.insert("id", id);
        m_targets.insert(id, {fileId, albumAudioId});
        songs.append(song);
    }
    m_songs.replaceSongs(songs, true);
}
void CloudService::accept(quint64 id, const QByteArray &bytes)
{
    if (m_closed)
        return;
    if (m_deleteRequest && id == m_deleteRequest && m_deleteSession == m_api.sessionRevision()) {
        finishDelete(bytes);
        return;
    }
    if (!m_listRequest || id != m_listRequest || m_listSession != m_api.sessionRevision())
        return;
    m_listRequest = 0;
    const auto object = QJsonDocument::fromJson(bytes).object();
    const auto page = object.value("page").toObject();
    const auto items = page.value("items").toArray();
    const auto number = quint32(page.value("page").toInteger(m_page + 1));
    QSet<quint64> seen;
    if (number > 1)
        for (const auto &item : m_items)
            seen.insert(quint64(item.value("file_id").toInteger()));
    QList<QJsonObject> accepted;
    for (const auto &value : items) {
        auto item = value.toObject();
        const auto fileId = quint64(item.value("file_id").toInteger());
        // Keep rows without cloud file IDs visible but disable deletion.
        // Deduplicate only rows with real IDs.
        if (fileId && seen.contains(fileId))
            continue;
        if (fileId)
            seen.insert(fileId);
        item.insert("_arrival", qint64(++m_arrival));
        accepted.append(item);
    }
    // Count the provider's rows, even when every file in a page was removed.
    const auto counters = object.value("counters").toObject();
    const auto received = (number <= 1 ? 0 : m_received) + quint64(items.size());
    const auto total = quint64(qMax<qint64>(
        0, counters.value("list_count").toInteger(page.value("total").toInteger(m_total))));
    const bool exhausted = items.isEmpty() || (total > 0 && received >= total);
    if (number <= 1)
        m_publication.cancel();
    if (!filterFiles(accepted, counters, exhausted)) {
        emit changed();
        return;
    }
    if (number <= 1)
        m_items.clear();
    m_items += accepted;
    m_received = received;
    m_page = number;
    updateCounters(counters);
    m_total = exhausted && received > quint64(m_items.size()) ? quint64(m_items.size()) : total;
    m_exhausted = exhausted;
    m_error.clear();
    project();
    completeSongs(accepted);
    // Like Cloud.vue, publish the first page immediately and drain the rest
    // serially without depending on viewport scrolling. The queued boundary
    // lets navigation/account changes cancel continuation before it starts.
    const auto session = m_listSession;
    const auto acceptedPage = m_page;
    QMetaObject::invokeMethod(
        this,
        [this, session, acceptedPage] {
            if (session == m_api.sessionRevision() && acceptedPage == m_page && m_error.isEmpty())
                loadMore();
        },
        Qt::QueuedConnection);
    emit changed();
}
void CloudService::completeSongs(const QList<QJsonObject> &items)
{
    if (m_closed || !m_active || !m_network || !signedIn())
        return;
    QStringList ids;
    QSet<QString> scheduled;
    for (const auto &item : items) {
        auto song = item.value("song").toObject();
        song["metadata"] = item.value("metadata");
        const auto id = song.value("id").toString();
        if (!id.isEmpty() && !scheduled.contains(id) &&
            SongMetadataService::needsCompletion(song)) {
            scheduled.insert(id);
            ids.append(id);
        }
    }
    if (const auto ticket = m_metadata.request(ids))
        m_metadataRequests.insert(ticket, {m_api.sessionRevision(), m_metadataGeneration});
}
void CloudService::acceptMetadata(quint64 ticket, const QJsonArray &values)
{
    if (!m_metadataRequests.contains(ticket))
        return;
    const auto pending = m_metadataRequests.take(ticket);
    if (m_closed || !m_active || pending.session != m_api.sessionRevision() ||
        pending.generation != m_metadataGeneration)
        return;
    QHash<QString, QJsonObject> presentations;
    for (const auto &value : values) {
        const auto presentation = value.toObject();
        presentations.insert(presentation.value("id").toString(), presentation);
    }
    // Keep every file's source presentation current before a later page/delete
    // projects the list again. File identity, order and rights stay untouched.
    for (auto &item : m_items) {
        auto song = item.value("song").toObject();
        const auto found = presentations.constFind(song.value("id").toString());
        if (found == presentations.cend())
            continue;
        song["metadata"] = item.value("metadata");
        auto completed = SongMetadataService::completeSong(song, *found);
        item["metadata"] = completed.take("metadata");
        item["song"] = completed;
    }
    QJsonArray projected;
    for (auto it = m_targets.cbegin(); it != m_targets.cend(); ++it) {
        const auto found = presentations.constFind(QString::number(it->albumAudioId));
        if (found == presentations.cend())
            continue;
        auto presentation = *found;
        // Apply facts to the existing view ID without changing file identity.
        presentation["id"] = it.key();
        projected.append(presentation);
    }
    m_songs.applyPresentations(projected);
}
void CloudService::cancelMetadata()
{
    ++m_metadataGeneration;
    const auto tickets = m_metadataRequests.keys();
    m_metadataRequests.clear();
    for (const auto ticket : tickets)
        m_metadata.cancel(ticket);
}
bool CloudService::applyFactsToSong(QJsonObject &song, const QJsonObject &facts) const
{
    const auto original = song;
    // Masked provider names ("***") are censored identities; embedded tags
    // carry the real value and replace empty or masked presentation only.
    const auto artists = SongMetadataService::artistRefs(facts.value("artist").toString());
    bool needsArtist = artists.isEmpty();
    for (const auto &value : song.value("artists").toArray()) {
        const auto name = value.toObject().value("name").toString().trimmed();
        if (name.isEmpty() || SongMetadataService::maskedName(name))
            needsArtist = true;
    }
    if (!facts.value("artist").toString().isEmpty() && needsArtist && !artists.isEmpty()) {
        song["artists"] = artists;
        auto metadata = song.value("metadata").toObject();
        metadata["artists"] = artists;
        metadata.remove("filename_artist_name");
        song["metadata"] = metadata;
    }
    const auto album = facts.value("album").toString().trimmed();
    const auto albumId = facts.value("album_id").toString().trimmed();
    if (song.value("album_title").toString().trimmed().isEmpty() && !album.isEmpty() &&
        album != song.value("album_title").toString())
        song["album_title"] = album;
    if (song.value("album_id").toString().trimmed().isEmpty() && !albumId.isEmpty() &&
        albumId != "0")
        song["album_id"] = albumId;
    const auto coverFact = facts.value("cover_url").toString().trimmed();
    if (song.value("cover_url").toString().trimmed().isEmpty() && !coverFact.isEmpty())
        song["cover_url"] = coverFact;
    if (song.value("duration_ms").toDouble() <= 0 && facts.value("duration_ms").toDouble() > 0)
        song["duration_ms"] = facts.value("duration_ms");
    return song != original;
}
void CloudService::applyPlaybackFacts(const QJsonObject &facts)
{
    if (m_closed)
        return;
    const auto cloud = facts.value("cloud_source").toObject();
    const auto fileId = quint64(cloud.value("file_id").toInteger());
    const auto hash = cloud.value("hash").toString().trimmed();
    if (!fileId && hash.isEmpty())
        return;
    const auto factsArtists = SongMetadataService::artistRefs(facts.value("artist").toString());
    const auto factsAlbumId = facts.value("album_id").toString().trimmed();
    // One pass: merge the facts into the source snapshots (so later pages and
    // deletions keep projecting the corrected presentation) and collect the
    // matching file ids for the live presentation channel. Match by file id or
    // audio hash so legacy snapshots without a cloud file record still heal.
    QSet<quint64> matchedFiles;
    if (m_shared)
        for (const auto &row : m_playback.cloudSources()->rows()) {
            const auto id = quint64(row.value("file_id").toInteger());
            const auto rowHash = row.value("song").toObject().value("hash").toString();
            if ((fileId && fileId == id) ||
                (!hash.isEmpty() && rowHash.compare(hash, Qt::CaseInsensitive) == 0))
                matchedFiles.insert(id);
        }
    for (auto &item : m_items) {
        const auto rowCloud = item.value("metadata").toObject().value("cloud_source").toObject();
        const auto itemHash = item.value("song").toObject().value("hash").toString();
        const auto same =
            (fileId && quint64(rowCloud.value("file_id").toInteger()) == fileId) ||
            (!hash.isEmpty() &&
             (itemHash.compare(hash, Qt::CaseInsensitive) == 0 ||
              rowCloud.value("hash").toString().compare(hash, Qt::CaseInsensitive) == 0));
        if (!same)
            continue;
        matchedFiles.insert(quint64(item.value("file_id").toInteger()));
        auto song = item.value("song").toObject();
        if (applyFactsToSong(song, facts))
            item["song"] = song;
    }
    // Apply to the live rows through the existing presentation channel; the
    // domain song of an unmatched upload keeps id "0", which completeSong now
    // accepts as "no catalog identity yet".
    QJsonArray projected;
    for (auto it = m_targets.cbegin(); it != m_targets.cend(); ++it) {
        if (!matchedFiles.contains(it->kvId))
            continue;
        // The row presentation carries the facts; completeSong merges masked
        // and missing values only.
        auto presentation = QJsonObject{{"id", it.key()},
                                        {"title", facts.value("title")},
                                        {"album_title", facts.value("album")},
                                        {"duration_ms", facts.value("duration_ms")},
                                        {"cover_url", facts.value("cover_url")}};
        if (!factsAlbumId.isEmpty() && factsAlbumId != "0")
            presentation["album_id"] = factsAlbumId;
        if (!factsArtists.isEmpty())
            presentation["artists"] = factsArtists;
        projected.append(presentation);
    }
    if (!projected.isEmpty())
        m_songs.applyPresentations(projected);
}
void CloudService::finishDelete(const QByteArray &bytes)
{
    const auto counters = QJsonDocument::fromJson(bytes).object().value("counters").toObject();
    QSet<quint64> removedIds;
    QStringList keys;
    for (const auto &target : m_deleteTargets) {
        removedIds.insert(target.kvId);
        keys.append(QString::number(target.kvId));
    }
    m_publication.remove(keys, cloudRevision(counters));
    if (m_shared) {
        // During a refresh the index can contain only a prefix. Apply the ACK
        // to the accepted catalog, not to the in-flight replacement.
        QStringList removed;
        for (auto it = m_targets.cbegin(); it != m_targets.cend(); ++it)
            if (removedIds.contains(it->kvId))
                removed.append(it.key());
        for (const auto &id : removed)
            m_targets.remove(id);
        m_songs.removeSongs(removed);
        m_publishToken =
            m_publication.begin(m_api.sessionRevision(), "cloud", m_songs.totalCount() > 0).token;
        m_refreshingShared = true;
    }
    m_playback.cloudSources()->invalidate();
    m_deleteRequest = 0;
    const int removed = m_deleteTargets.size();
    m_items.removeIf([&removedIds](const QJsonObject &item) {
        return removedIds.contains(quint64(item.value("file_id").toInteger()));
    });
    m_total = m_total > quint64(removed) ? m_total - quint64(removed) : 0;
    updateCounters(counters);
    m_received = m_items.isEmpty() ? 0 : qMin(m_received, quint64(m_items.size()));
    const int requested = m_deleteRequested;
    const int skipped = requested - removed;
    if (requested <= 1)
        emit notice(tr("已从云盘删除"), false);
    else if (skipped > 0)
        emit notice(tr("已从云盘删除 %1 首，%2 首缺少文件标识").arg(removed).arg(skipped), true);
    else
        emit notice(tr("已从云盘删除 %1 首").arg(removed), false);
    m_deleteTargets.clear();
    m_deleteIds.clear();
    m_deleteRequested = 0;
    project();
    emit changed();
    // Re-read after a committed mutation instead of trusting the ack alone.
    refresh();
}
void CloudService::fail(quint64 id, const QByteArray &bytes)
{
    const auto error = QJsonDocument::fromJson(bytes).object();
    const auto kind = error.value("kind").toString();
    const auto message = ApiClient::errorMessage(bytes);
    if (m_deleteRequest && id == m_deleteRequest && m_deleteSession == m_api.sessionRevision()) {
        m_deleteRequest = 0;
        m_deleteTargets.clear();
        m_deleteIds.clear();
        m_deleteRequested = 0;
        const auto text = kind == QStringLiteral("authentication") ? tr("登录已失效，请重新登录")
                          : !message.isEmpty()                     ? message
                                                                   : tr("删除云盘歌曲失败");
        m_error = text;
        emit notice(text, true);
        emit changed();
        return;
    }
    if (!m_listRequest || id != m_listRequest || m_listSession != m_api.sessionRevision())
        return;
    m_listRequest = 0;
    m_error = kind == QStringLiteral("authentication") ? tr("登录已失效，请重新登录")
              : !message.isEmpty()                     ? message
                                                       : tr("加载云盘歌曲失败");
    emit changed();
}
void CloudService::cancelAll()
{
    cancelMetadata();
    if (m_listRequest) {
        m_api.cancel(m_listRequest);
        m_listRequest = 0;
    }
    if (m_deleteRequest) {
        m_api.cancel(m_deleteRequest);
        m_deleteRequest = 0;
        m_deleteTargets.clear();
        m_deleteIds.clear();
        m_deleteRequested = 0;
    }
}
void CloudService::reset()
{
    m_publication.reset();
    m_publishToken = m_publication.begin(m_api.sessionRevision(), "cloud", false).token;
    m_songs.finishCacheRecovery();
    if (!m_shared && !m_listRequest && !m_deleteRequest && m_items.isEmpty() && m_page == 0)
        return;
    cancelAll();
    m_items.clear();
    m_targets.clear();
    m_songs.clear();
    m_total = m_received = 0;
    m_page = 0;
    m_arrival = 0;
    m_exhausted = false;
    m_refreshingShared = false;
    m_usedBytes = m_availableBytes = m_capacityBytes = -1;
    m_error.clear();
    if (m_active && m_router.current() && m_router.current()->name() == "cloud" && m_network &&
        m_api.currentAccountUserId()) {
        if (m_shared) {
            m_playback.cloudSources()->ensure();
            syncShared();
        } else
            requestPage(1);
    }
    emit changed();
}
void CloudService::shutdown()
{
    m_songs.setMetadataActive(false);
    m_upload.shutdown();
    if (m_closed)
        return;
    m_closed = true;
    cancelAll();
    emit changed();
}
} // namespace EchoMusic

namespace EchoMusic
{
void CloudService::registerRoutes(RouteController &router)
{
    router.registerPage(
        {"cloud",
         "/main/cloud",
         QUrl("qrc:/qt/qml/EchoMusic/Cloud/CloudPage.qml"),
         {},
         true,
         true,
         false,
         {{"service", QVariant::fromValue(this)}},
         false,
         QUrl("qrc:/qt/qml/EchoMusic/Music/SongDetailSkeleton.qml"),
         {{"heading", tr("音乐云盘")},
          {"typeLabel", "CLOUD"},
          {"secondaryActionText", tr("上传")},
          {"secondaryActionGlyph", "cloud-upload"},
          {"coverIconPath",
           "M6.657 18C4.085 18 2 15.993 2 13.517c0-2.475 2.085-4.482 4.657-4.482c.393-1.762 "
           "1.794-3.2 3.675-3.773c1.88-.572 3.956-.193 5.444 1c1.488 1.19 2.162 3.007 1.77 "
           "4.769h.99c1.913 0 3.464 1.56 3.464 3.486c0 1.927-1.551 3.487-3.465 3.487H6.657"}}});
}
} // namespace EchoMusic
