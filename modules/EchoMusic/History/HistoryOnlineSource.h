#pragma once
#include "ApiClient.h"
#include "SnapshotRefresh.h"
#include "SongCatalogActions.h"
#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "SongSourceCache.h"
#include <QSet>
namespace EchoMusic
{
/// One account-scoped cloud history or rank source. Rich songs use the shared
/// session store; only identities, cursor and summary facts live here.
class HistoryOnlineSource final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by HistoryService")
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY changed)
    Q_PROPERTY(bool authenticated READ authenticated NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY changed)
public:
    struct CloudRecord
    {
        SongDatasetStore::CachedRow cached;
        QJsonObject song;
        qint64 playedAt = -1;
        quint64 sequence = 0;
    };
    const QHash<QString, CloudRecord> &records() const
    {
        return m_records;
    }
    /// Apply an acknowledged server tombstone and retire reads started before it.
    void removeAcknowledged(const QList<quint64> &, qint64 operatedAt);
    HistoryOnlineSource(ApiClient &, PlaybackService &, SongMetadataService &, int kind,
                        bool network, QObject *parent);
    ~HistoryOnlineSource() override;
    SongCatalogModel *songs()
    {
        return &m_songs;
    }
    SongCatalogActions *actions()
    {
        return &m_actions;
    }
    bool loading() const
    {
        return m_request != 0 || m_ingesting || m_syncQueued;
    }
    bool hasMore() const
    {
        return m_more;
    }
    bool loaded() const
    {
        return m_loaded;
    }
    bool authenticated() const
    {
        return m_api.currentAccountUserId() != 0;
    }
    QString errorMessage() const
    {
        return m_error;
    }
    QVariantMap summary() const
    {
        auto value = m_summary;
        for (auto it = m_total.begin(); it != m_total.end(); ++it)
            value.insert(it.key(), it.value());
        return value;
    }
    Q_INVOKABLE void setActive(bool);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void retry();
    void shutdown();
signals:
    void changed();
    void recordsChanged();

private:
    friend class HistoryOnlineSourceTestAccess;
    void load(bool replace);
    void succeeded(quint64, const QByteArray &);
    void failed(quint64, const QByteArray &);
    void acceptCloud(const QJsonObject &);
    void finishPage(const QJsonObject &);
    void continueSync();
    void cancel();
    void publish();
    void reset();
    ApiClient &m_api;
    SongCatalogModel m_songs;
    SongCatalogActions m_actions;
    const int m_kind;
    const bool m_network;
    bool m_active = false, m_loaded = false, m_more = false, m_replace = true, m_closed = false;
    quint64 m_request = 0, m_totalRequest = 0, m_revision = 0;
    QString m_cursor, m_error;
    QSet<QString> m_seenCursors;
    std::unique_ptr<SongSourceCache> m_cache;
    SnapshotRefresh m_publication;
    SnapshotRefresh::Token m_publishToken = 0;
    QHash<QString, CloudRecord> m_records, m_staged;
    bool m_staging = false;
    QHash<QString, qint64> m_deletedAt;
    quint64 m_epoch = 0, m_recordSequence = 0;
    bool m_ingesting = false, m_syncQueued = false, m_refreshPending = false;
    QVariantMap m_summary, m_total;
};
} // namespace EchoMusic
