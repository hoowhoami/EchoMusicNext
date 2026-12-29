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
        return !m_deleting && !m_failed.isEmpty();
    }
    QString deletionError() const
    {
        if (!retryAvailable())
            return {};
        const auto &job = m_failed.last();
        const auto error = job.processed ? tr("已处理 %1 首，剩余 %2 首未完成：%3")
                                               .arg(job.processed)
                                               .arg(job.pending.size())
                                               .arg(job.error)
                                         : job.error;
        return m_failed.size() == 1 ? error
                                    : tr("有 %1 次移除未完成，重试最近一次（%2 首）：%3")
                                          .arg(m_failed.size())
                                          .arg(job.pending.size())
                                          .arg(error);
    }
    void setLocal(const QList<SongDatasetStore::CachedRow> &, const QJsonArray &statistics,
                  const QJsonArray &fallback = {});
    void setActive(bool);
    void releaseRows();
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
    // A local row normally has one ledger key. Only merged identities need
    // several, and only an actual deletion needs indexed lookup by key.
    struct Occurrence
    {
        QString key;
        qint64 playedAt;
    };
    struct Record
    {
        SongDatasetStore::CachedRow row;
        QJsonObject fallback;
        QList<Occurrence> local;
        QString group, id;
        quint64 songId = 0;
        qint64 at = -1;
    };
    struct DeleteTarget
    {
        QString group;
        QList<Occurrence> local;
        quint64 songId;
        bool cloudDone = false;
    };
    struct FailedDeletion
    {
        QList<DeleteTarget> pending;
        qint64 operatedAt;
        qsizetype processed;
        QString error;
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
    QList<Record> m_local;
    QList<DeleteTarget> m_pending, m_batch;
    QList<FailedDeletion> m_failed;
    QHash<QString, DeleteTarget> m_targets;
    QList<quint64> m_batchIds;
    quint64 m_request = 0, m_revision = 0, m_epoch = 0;
    qint64 m_operatedAt = 0;
    qsizetype m_processed = 0;
    bool m_released = false;
    bool m_network, m_sql, m_active = false, m_deleting = false, m_closed = false;
};
} // namespace EchoMusic
