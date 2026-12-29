#include "HistoryRecentSource.h"
#include "PlaybackService.h"
#include <QDateTime>
#include <QQmlEngine>
#include <algorithm>
#include <utility>
namespace EchoMusic
{
namespace
{
QString groupKey(quint64 catalog, const SongDatasetStore::Identity &identity,
                 const QJsonObject &song, const QString &fallback)
{
    const auto id = identity.id.isEmpty() ? song.value("id").toString() : identity.id;
    if (catalog)
        return QStringLiteral("catalog:%1").arg(catalog);
    const auto path = identity.path.isEmpty() ? song.value("local_path").toString() : identity.path;
    const auto hash = (identity.hash.isEmpty() ? song.value("hash").toString() : identity.hash)
                          .trimmed()
                          .toLower();
    if (!hash.isEmpty())
        return QStringLiteral("audio:%1").arg(hash);
    if (!path.isEmpty())
        return QStringLiteral("file:%1").arg(path);
    return QStringLiteral("identity:%1").arg(id.isEmpty() ? fallback : id);
}
} // namespace
HistoryRecentSource::HistoryRecentSource(ApiClient &api, PlaybackService &playback,
                                         SongMetadataService &metadata, HistoryOnlineSource &cloud,
                                         bool network, QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_cloud(cloud),
      m_actions(m_songs, playback, this), m_revision(api.sessionRevision()), m_network(network),
      m_sql(metadata.sessionDatabase() != nullptr)
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_songs.attachMetadata(&metadata);
    if (auto *database = metadata.sessionDatabase())
        m_songs.enableSessionStorage(*database);
    m_songs.setMetadataActive(false);
    // The cloud model supplies membership to this model, never a hidden second
    // viewport retaining full song presentations.
    m_cloud.songs()->setPresentationWindow(this, -1, -1);
    m_actions.setQueueContext(tr("播放历史"), "queue:history");
    connect(&cloud, &HistoryOnlineSource::recordsChanged, this, &HistoryRecentSource::rebuild);
    connect(&api, &ApiClient::sessionChanged, this, &HistoryRecentSource::reset);
    connect(&api, &ApiClient::closed, this, &HistoryRecentSource::shutdown);
    connect(&api, &ApiClient::succeeded, this, [this](quint64 id, const QByteArray &) {
        if (!id || id != m_request || m_closed || m_revision != m_api.sessionRevision())
            return;
        m_request = 0;
        for (auto &record : m_batch)
            record.cloudDone = true;
        m_cloud.removeAcknowledged(m_batchIds, m_operatedAt);
        localDelete();
    });
    connect(&api, &ApiClient::failed, this, [this](quint64 id, int, const QByteArray &error) {
        if (!id || id != m_request || m_closed || m_revision != m_api.sessionRevision())
            return;
        m_request = 0;
        fail(ApiClient::errorMessage(error, tr("删除云端播放历史失败")));
    });
    connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
        emit refreshRequested();
        m_cloud.refresh();
    });
}
HistoryRecentSource::~HistoryRecentSource()
{
    shutdown();
}
void HistoryRecentSource::reset()
{
    ++m_epoch;
    if (const auto id = std::exchange(m_request, 0))
        m_api.cancel(id);
    m_revision = m_api.sessionRevision();
    m_released = false;
    m_local.clear();
    m_targets.clear();
    m_pending.clear();
    m_batch.clear();
    m_batchIds.clear();
    m_songs.clear();
    m_deleting = false;
    m_failed.clear();
    m_operatedAt = 0;
    m_processed = 0;
    emit changed();
}
void HistoryRecentSource::releaseRows()
{
    // Active and failed deletions own their captured keys and acknowledgements.
    // Do not cancel them or let a late completion repopulate the hidden list.
    m_released = true;
    m_local = {};
    m_targets = {};
    m_songs.replaceSongs({});
    emit changed();
}
void HistoryRecentSource::setLocal(const QList<SongDatasetStore::CachedRow> &rows,
                                   const QJsonArray &statistics, const QJsonArray &fallback)
{
    if (m_closed)
        return;
    m_released = false;
    m_local.clear();
    m_local.reserve(statistics.size());
    for (qsizetype i = 0; i < statistics.size(); ++i) {
        const auto entry = statistics[i].toObject();
        const auto track = entry.value("track").toObject();
        Record record;
        if (m_sql)
            record.row = rows[i];
        else
            record.fallback = fallback[i].toObject();
        record.id = m_sql ? record.row.reference.id : track.value("id").toString();
        // Use the same public catalog identity for grouping and deletion. Private
        // plugin sources and local files must never target a cloud history write.
        record.songId = (m_sql ? record.row.identity.completionId
                               : SongMetadataService::completionId(record.fallback))
                            .toULongLong();
        record.group = groupKey(record.songId, record.row.identity, m_sql ? track : record.fallback,
                                QStringLiteral("local:%1").arg(entry.value("key").toString()));
        record.at = entry.value("played_at").toInteger(-1);
        record.local.append({entry.value("key").toString(), record.at});
        m_local.append(std::move(record));
    }
    rebuild();
}
void HistoryRecentSource::rebuild()
{
    if (m_closed || m_released)
        return;
    QHash<QString, Record> groups;
    for (const auto &local : std::as_const(m_local)) {
        auto found = groups.find(local.group);
        if (found == groups.end())
            groups.insert(local.group, local);
        else {
            auto keys = std::move(found->local);
            keys.append(local.local);
            if (local.at > found->at)
                *found = local;
            found->local = std::move(keys);
        }
    }
    const auto &cloud = m_cloud.records();
    for (auto it = cloud.cbegin(); it != cloud.cend(); ++it) {
        const auto &online = it.value();
        const auto songId = it.key().toULongLong();
        const auto group = groupKey(songId, online.cached.identity, online.song,
                                    QStringLiteral("cloud:%1").arg(it.key()));
        auto found = groups.find(group);
        if (found != groups.end()) {
            found->at = std::max(found->at, online.playedAt);
            continue;
        }
        Record record;
        record.row = online.cached;
        record.fallback = online.song;
        record.group = group;
        record.id = m_sql ? online.cached.reference.id : it.key();
        record.songId = songId;
        record.at = online.playedAt;
        groups.insert(group, std::move(record));
    }
    QList<Record> ordered = groups.values();
    groups.clear();
    std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) {
        return a.at != b.at ? a.at > b.at : a.id < b.id;
    });
    const auto token =
        m_publication.begin(m_api.sessionRevision(), "history:merged", m_songs.totalCount() > 0)
            .token;
    const QPointer<HistoryRecentSource> owner(this);
    m_publication.publishValue(token, true, {}, [&] {
        m_targets.clear();
        m_targets.reserve(ordered.size());
        QList<SongDatasetStore::CachedRow> rows;
        if (m_sql)
            rows.reserve(ordered.size());
        QJsonArray songs;
        for (const auto &record : std::as_const(ordered)) {
            m_targets.insert(record.id, DeleteTarget{record.group, record.local, record.songId});
            if (m_sql)
                rows.append(record.row);
            else
                songs.append(record.fallback);
        }
        if (m_sql)
            m_songs.replaceCachedRows(rows, true);
        else
            m_songs.replaceSongs(songs, true);
        m_songs.finishCacheRecovery();
    });
    if (!owner)
        return;
    emit changed();
}
void HistoryRecentSource::applyPresentations(const QJsonArray &values)
{
    m_songs.applyPresentations(values);
    if (!m_sql)
        for (auto &record : m_local)
            for (const auto &value : values) {
                const auto presentation = value.toObject();
                if (presentation.value("id").toString() == record.id)
                    record.fallback =
                        SongMetadataService::completeSong(record.fallback, presentation);
            }
}
void HistoryRecentSource::setActive(bool active)
{
    m_active = active;
    if (active && std::exchange(m_released, false) && !m_cloud.records().isEmpty())
        rebuild();
    m_songs.setMetadataActive(active && m_network);
    m_cloud.setActive(active && !m_deleting);
}
void HistoryRecentSource::removeMany(const QStringList &ids)
{
    if (m_closed || m_deleting)
        return;
    QSet<QString> selected;
    for (const auto &id : ids) {
        const auto row = m_targets.constFind(id);
        if (row == m_targets.cend() || selected.contains(row->group))
            continue;
        selected.insert(row->group);
        m_pending.append(*row);
    }
    if (m_pending.isEmpty())
        return;
    // Only retryDeletion resumes a previous ACK. A new confirmation must
    // request a fresh write even if a replay has not reached the view yet.
    for (auto &job : m_failed)
        job.pending.removeIf([&](const DeleteTarget &old) { return selected.contains(old.group); });
    m_failed.removeIf([](const FailedDeletion &job) { return job.pending.isEmpty(); });
    m_batch.clear();
    m_processed = 0;
    m_operatedAt = QDateTime::currentSecsSinceEpoch();
    m_deleting = true;
    m_cloud.setActive(false);
    next();
}
void HistoryRecentSource::next()
{
    if (m_closed)
        return;
    if (m_pending.isEmpty() && m_batch.isEmpty()) {
        const bool completed = m_deleting;
        m_deleting = false;
        m_operatedAt = 0;
        m_cloud.setActive(m_active);
        emit changed();
        if (completed) {
            emit notice(tr("已从播放历史移除"));
            emit removed();
        }
        return;
    }
    m_deleting = true;
    if (m_batch.isEmpty()) {
        const auto count = std::min<qsizetype>(100, m_pending.size());
        m_batch = m_pending.mid(0, count);
        m_pending.remove(0, count);
    }
    m_batchIds.clear();
    for (const auto &record : std::as_const(m_batch))
        if (record.songId && !record.cloudDone && !m_batchIds.contains(record.songId))
            m_batchIds.append(record.songId);
    emit changed();
    if (m_batchIds.isEmpty() || !m_network || !m_cloud.authenticated()) {
        localDelete();
        return;
    }
    m_revision = m_api.sessionRevision();
    m_request = m_api.deleteYouthHistory(m_batchIds, m_operatedAt);
    if (!m_request)
        fail(tr("删除云端播放历史失败"));
}
void HistoryRecentSource::localDelete()
{
    QHash<QString, qint64> keys;
    for (const auto &record : std::as_const(m_batch))
        for (const auto &occurrence : record.local)
            keys.insert(occurrence.key, occurrence.playedAt);
    const auto epoch = m_epoch;
    auto complete = [this, epoch, keys](const QString &error) {
        if (m_closed || epoch != m_epoch || m_revision != m_api.sessionRevision())
            return;
        if (!error.isEmpty()) {
            const bool cloudAccepted =
                std::any_of(m_batch.cbegin(), m_batch.cend(),
                            [](const auto &record) { return record.songId && record.cloudDone; });
            fail((cloudAccepted ? tr("云端已处理，本机记录删除失败：%1")
                                : tr("删除本机播放历史失败：%1"))
                     .arg(error));
            return;
        }
        m_local.removeIf([&keys](const Record &record) {
            // The unmerged source keeps one occurrence per ledger row.
            const auto &occurrence = record.local.first();
            const auto captured = keys.constFind(occurrence.key);
            return captured != keys.cend() && occurrence.playedAt <= *captured;
        });
        m_processed += m_batch.size();
        m_batch.clear();
        rebuild();
        next();
    };
    if (keys.isEmpty())
        complete({});
    else
        m_playback.removeHistoryRecords(keys, this, std::move(complete));
}
void HistoryRecentSource::fail(const QString &error)
{
    // A server acknowledgement remains authoritative if the local SQL step
    // fails. Retrying these rows only repeats the unfinished local deletion.
    m_failed.append({m_batch + m_pending, m_operatedAt, m_processed, error});
    m_pending.clear();
    m_batch.clear();
    m_deleting = false;
    m_cloud.setActive(m_active);
    emit changed();
}
void HistoryRecentSource::retryDeletion()
{
    if (m_closed || !retryAvailable())
        return;
    auto job = m_failed.takeLast();
    m_pending = std::move(job.pending);
    m_processed = job.processed;
    m_operatedAt = job.operatedAt;
    m_deleting = true;
    m_cloud.setActive(false);
    next();
}
void HistoryRecentSource::shutdown()
{
    if (std::exchange(m_closed, true))
        return;
    reset();
    m_songs.setMetadataActive(false);
}
} // namespace EchoMusic
