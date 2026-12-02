#pragma once
#include "HistoryOnlineSource.h"
namespace EchoMusic
{
/// Merged membership only: immutable payload leases remain in the shared SQL
/// source; local ledger facts and cloud counters retain their original owners.
class HistoryRecentSource final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by HistoryService")
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(bool deleting READ deleting NOTIFY changed)
    Q_PROPERTY(bool retryAvailable READ retryAvailable NOTIFY changed)
    Q_PROPERTY(QString deletionError READ deletionError NOTIFY changed)
public:
    HistoryRecentSource(ApiClient &, PlaybackService &, SongMetadataService &,
                        HistoryOnlineSource &, bool network, QObject *parent);
    ~HistoryRecentSource() override;
    SongCatalogModel *songs()
    {
        return &m_songs;
    }
    SongCatalogActions *actions()
    {
        return &m_actions;
    }
    bool deleting() const
    {
        return m_deleting;
    }
    bool retryAvailable() const
    {
        return !m_deleting && !m_pending.isEmpty();
    }
    QString deletionError() const
    {
        return m_error;
    }
    void setLocal(const QList<SongDatasetStore::CachedRow> &, const QJsonArray &statistics,
                  const QJsonArray &fallback = {});
    void setActive(bool);
    void applyPresentations(const QJsonArray &);
    Q_INVOKABLE void remove(const QString &id)
    {
        removeMany({id});
    }
    Q_INVOKABLE void removeMany(const QStringList &);
    Q_INVOKABLE void retryDeletion();
    void shutdown();
signals:
    void changed();
    void removed();
    void notice(const QString &);
    void refreshRequested();

private:
    friend class HistoryRecentSourceTestAccess;
    struct Record
    {
        SongDatasetStore::CachedRow row;
        QJsonObject fallback;
        QHash<QString, qint64> local;
        QString group, id;
        quint64 songId = 0;
        qint64 at = -1;
        bool cloudDone = false;
    };
    void rebuild();
    void next();
    void localDelete();
    void fail(const QString &);
    void reset();
    ApiClient &m_api;
    PlaybackService &m_playback;
    HistoryOnlineSource &m_cloud;
    SnapshotRefresh m_publication;
    SongCatalogModel m_songs;
    SongCatalogActions m_actions;
    QList<Record> m_local, m_pending, m_batch;
    QHash<QString, Record> m_records;
    QList<quint64> m_batchIds;
    quint64 m_request = 0, m_revision = 0, m_epoch = 0;
    qint64 m_operatedAt = 0;
    qsizetype m_processed = 0;
    bool m_network, m_sql, m_active = false, m_deleting = false, m_closed = false;
    QString m_error;
};
} // namespace EchoMusic
