#include "HistoryOnlineSource.h"
#include <QJsonDocument>
#include <QQmlEngine>
#include <utility>
#include <algorithm>
namespace EchoMusic
{
namespace
{
constexpr qsizetype MaxAutomaticPages = 100;
}
HistoryOnlineSource::HistoryOnlineSource(ApiClient &api, PlaybackService &playback,
                                         SongMetadataService &metadata, int kind, bool network,
                                         QObject *parent)
    : QObject(parent), m_api(api), m_actions(m_songs, playback, this), m_kind(kind),
      m_network(network), m_revision(api.sessionRevision())
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_songs.attachMetadata(&metadata);
    m_songs.setMetadataActive(false);
    if (auto *database = metadata.sessionDatabase()) {
        m_songs.enableSessionStorage(*database);
        if (m_kind < 0)
            m_cache = std::make_unique<SongSourceCache>(*database, this);
    }
    m_actions.setQueueContext(kind < 0 ? tr("云端播放历史") : tr("听歌排行"),
                              QStringLiteral("queue:history:%1").arg(kind));
    connect(&api, &ApiClient::succeeded, this, &HistoryOnlineSource::succeeded);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { failed(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        reset();
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (m_active)
                    load(true);
            },
            Qt::QueuedConnection);
    });
    connect(&api, &ApiClient::closed, this, &HistoryOnlineSource::shutdown);
    connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &error) {
        m_error = error;
        emit changed();
    });
    connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
        cancel();
        m_loaded = false;
        if (m_active)
            load(true);
    });
}
HistoryOnlineSource::~HistoryOnlineSource()
{
    shutdown();
}
void HistoryOnlineSource::cancel()
{
    ++m_epoch;
    m_publication.cancel();
    m_ingesting = m_syncQueued = false;
    if (const auto id = std::exchange(m_totalRequest, 0))
        m_api.cancel(id);
    if (const auto id = std::exchange(m_request, 0))
        m_api.cancel(id);
}
void HistoryOnlineSource::reset()
{
    cancel();
    m_revision = m_api.sessionRevision();
    m_publication.reset();
    m_loaded = m_more = m_refreshPending = false;
    m_records.clear();
    m_staged.clear();
    m_staging = false;
    m_deletedAt.clear();
    m_recordSequence = 0;
    emit recordsChanged();
    m_cursor.clear();
    m_seenCursors.clear();
    m_error.clear();
    m_summary.clear();
    m_total.clear();
    m_songs.clear();
    emit changed();
}
void HistoryOnlineSource::setActive(bool active)
{
    if (m_closed)
        return;
    m_active = active;
    m_songs.setMetadataActive(active && m_network);
    if (!active)
        cancel();
    else if (m_refreshPending || (!m_loaded && m_error.isEmpty()))
        load(m_refreshPending || m_kind >= 0 || m_cursor.isEmpty());
    emit changed();
}
void HistoryOnlineSource::refresh()
{
    if (m_closed)
        return;
    // The intent survives a replacement view or storage recovery. A previous
    // complete snapshot does not make this new enumeration complete.
    cancel();
    m_refreshPending = true;
    m_error.clear();
    if (m_songs.retryStorage()) {
        emit changed();
        return;
    }
    if (m_active)
        load(true);
    emit changed();
}
void HistoryOnlineSource::retry()
{
    if (!m_songs.retryStorage())
        load(m_replace);
    else {
        m_error.clear();
        emit changed();
    }
}
void HistoryOnlineSource::loadMore()
{
    if (m_more && m_error.isEmpty())
        load(false);
}
void HistoryOnlineSource::load(bool replace)
{
    if (m_closed || !m_active || !m_network || !authenticated() || loading())
        return;
    m_replace = replace;
    if (replace || m_seenCursors.size() >= MaxAutomaticPages)
        m_seenCursors.clear();
    if (replace || !m_publication.active())
        m_publishToken =
            m_publication
                .begin(m_api.sessionRevision(), QString::number(m_kind), m_songs.totalCount() > 0)
                .token;
    m_revision = m_api.sessionRevision();
    m_error.clear();
    if (m_kind >= 0 && !m_totalRequest)
        m_totalRequest = m_api.youthListeningTotal();
    m_request = m_kind < 0 ? m_api.youthHistory(replace ? QString() : m_cursor)
                           : m_api.youthListeningRank(quint32(m_kind));
    if (!m_request)
        m_error = tr("读取听歌记录失败");
    emit changed();
}
void HistoryOnlineSource::succeeded(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_totalRequest && !m_closed && m_revision == m_api.sessionRevision()) {
        m_totalRequest = 0;
        m_total = QJsonDocument::fromJson(bytes).object().toVariantMap();
        emit changed();
        return;
    }
    if (!id || id != m_request || m_closed || m_revision != m_api.sessionRevision())
        return;
    m_request = 0;
    const auto value = QJsonDocument::fromJson(bytes).object();
    if (m_kind < 0) {
        acceptCloud(value);
        return;
    }
    m_publication.publish(
        m_publishToken, value.value("items").toArray(), true, {},
        [](const auto &row) { return row.toObject().value("id").toString(); },
        [this](auto rows) { m_songs.replaceSongs(rows, true); });
    finishPage(value);
}
void HistoryOnlineSource::acceptCloud(const QJsonObject &value)
{
    // Reject loops before a repeated page can apply stale log entries or tombstones.
    const auto next = value.value("cursor").toString();
    if (value.value("has_more").toBool() &&
        (next.isEmpty() || (!m_replace && (next == m_cursor || m_seenCursors.contains(next))))) {
        m_more = m_refreshPending = false;
        m_replace = true;
        m_error = tr("云端历史分页未前进，请重新读取");
        m_songs.finishCacheRecovery();
        emit changed();
        return;
    }
    const auto songs = value.value("items").toArray();
    struct Fact
    {
        QString key;
        qint64 at;
        int operation;
    };
    QList<Fact> facts;
    for (const auto &item : songs) {
        const auto song = item.toObject();
        const auto metadata = song.value("metadata").toObject();
        facts.append({song.value("id").toString(), metadata.value("played_at").toInteger(-1),
                      metadata.value("cloud_operation").toInt(1)});
    }
    const auto epoch = m_epoch;
    m_ingesting = true;
    auto accept = [this, epoch, value, facts, fallback = m_cache ? QJsonArray{} : songs](
                      QList<SongDatasetStore::CachedRow> rows, const QString &error) {
        if (m_closed || epoch != m_epoch)
            return;
        m_ingesting = false;
        if (!error.isEmpty()) {
            m_error = error;
            m_songs.finishCacheRecovery();
            emit changed();
            return;
        }
        if (m_replace || !m_staging) {
            m_staged = m_replace ? QHash<QString, CloudRecord>{} : m_records;
            m_staging = true;
            if (m_replace)
                m_recordSequence = 0;
        }
        for (qsizetype i = 0; i < facts.size(); ++i) {
            const auto &fact = facts[i];
            const auto sequence = ++m_recordSequence;
            const auto key =
                fact.key.isEmpty() ? QStringLiteral("unknown:%1").arg(sequence) : fact.key;
            // Incremental pages advance from old operations to new operations.
            // A later update/tombstone supersedes the earlier record, even if
            // a replayed event carries an old listening timestamp.
            if (fact.operation == 0) {
                m_staged.remove(key);
                // Once this acknowledged tombstone appears in log order,
                // following adds are new even within the same server second.
                const auto deleted = m_deletedAt.constFind(key);
                if (deleted != m_deletedAt.cend() && fact.at >= deleted.value())
                    m_deletedAt.remove(key);
                continue;
            }
            if (m_deletedAt.contains(key) && fact.at <= m_deletedAt.value(key))
                continue;
            m_deletedAt.remove(key);
            m_staged.insert(key,
                            {m_cache ? rows[i] : SongDatasetStore::CachedRow{},
                             m_cache ? QJsonObject{} : fallback[i].toObject(), fact.at, sequence});
        }
        // Keep the accepted snapshot throughout refresh. On a cold source,
        // publish one bounded page promptly, then commit the completed sync.
        // Intermediate pages only update leased references, not two catalogs.
        const bool complete = !value.value("has_more").toBool();
        // Cold reads publish one prefix; subsequent intermediate log pages
        // remain staged. The shared policy decides warm-refresh admission.
        if (complete || m_publication.retaining() || m_records.isEmpty()) {
            const QPointer<HistoryOnlineSource> owner(this);
            m_publication.publishValue(m_publishToken, complete, {}, [this, complete] {
                m_records = complete ? std::move(m_staged) : m_staged;
                if (complete)
                    m_staging = false;
                publish();
            });
            if (!owner)
                return;
        }
        if (!m_closed && epoch == m_epoch)
            finishPage(value);
    };
    if (m_cache)
        m_cache->cache(songs, this, std::move(accept));
    else
        accept({}, {});
}
void HistoryOnlineSource::publish()
{
    QList<const CloudRecord *> ordered;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it)
        ordered.append(&it.value());
    std::sort(ordered.begin(), ordered.end(), [](const auto *a, const auto *b) {
        return a->playedAt != b->playedAt ? a->playedAt > b->playedAt : a->sequence > b->sequence;
    });
    if (m_cache) {
        QList<SongDatasetStore::CachedRow> sorted;
        for (const auto *record : ordered)
            sorted.append(record->cached);
        m_songs.replaceCachedRows(sorted, true);
    } else {
        QJsonArray sorted;
        for (const auto *record : ordered)
            sorted.append(record->song);
        m_songs.replaceSongs(sorted, true);
    }
    emit recordsChanged();
}
void HistoryOnlineSource::removeAcknowledged(const QList<quint64> &ids, qint64 operatedAt)
{
    cancel();
    for (const auto id : ids) {
        const auto key = QString::number(id);
        m_deletedAt.insert(key, operatedAt * 1000);
        m_records.remove(key);
        m_staged.remove(key);
    }
    publish();
    emit changed();
}
void HistoryOnlineSource::continueSync()
{
    if (m_kind >= 0 || !m_active || !m_more || !m_error.isEmpty() || m_closed)
        return;
    const auto epoch = m_epoch;
    m_syncQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this, epoch] {
            if (m_closed || epoch != m_epoch)
                return;
            m_syncQueued = false;
            if (m_active && m_more && m_error.isEmpty())
                load(false);
        },
        Qt::QueuedConnection);
}
void HistoryOnlineSource::finishPage(const QJsonObject &value)
{
    if (m_replace)
        m_refreshPending = false;
    auto summary = value;
    summary.remove("items");
    m_summary = summary.toVariantMap();
    m_more = m_kind < 0 && value.value("has_more").toBool();
    m_cursor = value.value("cursor").toString();
    if (m_replace || !m_more)
        m_seenCursors.clear();
    if (m_more) {
        m_seenCursors.insert(m_cursor);
        if (m_seenCursors.size() >= MaxAutomaticPages) {
            // Keep the staged snapshot and cursor. Only an explicit retry may continue.
            m_error = tr("已连续读取 %1 页云端历史，点击重试继续读取").arg(MaxAutomaticPages);
        }
    }
    m_loaded = !m_more;
    continueSync();
    m_songs.finishCacheRecovery();
    emit changed();
}
void HistoryOnlineSource::failed(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_totalRequest) {
        m_totalRequest = 0;
        // The list has its own cumulative-count fact. This optional artwork
        // summary must not turn a successful rank list into a page failure.
        return;
    }
    if (!id || id != m_request || m_closed || m_revision != m_api.sessionRevision())
        return;
    m_request = 0;
    m_error = ApiClient::errorMessage(bytes, m_kind < 0 ? tr("读取云端播放历史失败")
                                                        : tr("读取听歌排行失败"));
    m_songs.finishCacheRecovery();
    emit changed();
}
void HistoryOnlineSource::shutdown()
{
    if (m_closed)
        return;
    m_closed = true;
    cancel();
    m_songs.setMetadataActive(false);
}
} // namespace EchoMusic
