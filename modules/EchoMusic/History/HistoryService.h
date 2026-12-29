#pragma once
#include "ApiClient.h"
#include "HistoryOnlineSource.h"
#include "HistoryRecentSource.h"
#include "HistoryStatsShare.h"
#include "HistoryPayloadLease.h"
#include "RouteController.h"
#include "SongCatalogActions.h"
#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "SongSourceCache.h"
namespace EchoMusic
{
/// History page composition. Durable local history/ledger stay in PlaybackService's
/// storage worker; account-scoped online sources never write local statistics.
class HistoryService final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the application")
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(EchoMusic::HistoryStatsShare *statsShare READ statsShare CONSTANT)
    Q_PROPERTY(EchoMusic::HistoryRecentSource *recent READ recent CONSTANT)
    Q_PROPERTY(EchoMusic::HistoryOnlineSource *cloudHistory READ cloudHistory CONSTANT)
    Q_PROPERTY(EchoMusic::HistoryOnlineSource *weekRank READ weekRank CONSTANT)
    Q_PROPERTY(EchoMusic::HistoryOnlineSource *allRank READ allRank CONSTANT)
    Q_PROPERTY(bool localLoaded READ localLoaded NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY changed)
public:
    /// Explicit UI composition; construction alone does not register pages.
    void registerRoutes(RouteController &router);
    HistoryService(ApiClient &, PlaybackService &, SongMetadataService &, RouteController &,
                   bool networkEnabled, QObject *parent = nullptr);
    ~HistoryService() override;
    HistoryRecentSource *recent()
    {
        return &m_recent;
    }
    HistoryOnlineSource *cloudHistory()
    {
        return &m_cloudHistory;
    }
    HistoryOnlineSource *weekRank()
    {
        return &m_weekRank;
    }
    HistoryOnlineSource *allRank()
    {
        return &m_allRank;
    }
    SongCatalogModel *songs()
    {
        return &m_songs;
    }
    SongCatalogActions *actions()
    {
        return &m_actions;
    }
    bool localLoaded() const
    {
        return !m_stats.isEmpty();
    }
    bool loading() const
    {
        return m_load != Load::Idle;
    }
    QString errorMessage() const
    {
        return m_error;
    }
    QVariantMap stats() const
    {
        return m_stats;
    }
    HistoryStatsShare *statsShare()
    {
        return &m_statsShare;
    }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void remove(const QString &id);
    /// Resolve catalog IDs to this account's stable history keys before writing.
    Q_INVOKABLE void removeMany(const QStringList &ids);
    void shutdown();
signals:
    void changed();
    void notice(const QString &message);
    /// Accepted play records also animate when the same top row is played again.
    void recordPromoted();

private:
    friend class HistoryServiceTestAccess;
    void accept(const QJsonArray &entries, HistoryPayloadLease lease = {});
    void fail(const QString &message);
    void completeSongs();
    void refreshStatsPresentations(const QStringList &);
    void acceptMetadata(quint64 ticket, const QJsonArray &values);
    /// Corrected playing-file tags refresh matching history rows in place.
    void applyPlaybackFacts(const QJsonObject &facts);
    void reapplyPlaybackFacts();
    /// Merge one facts snapshot into a history track row; appends the matching
    /// presentation when the row changed.
    bool applyFactsToRow(const QJsonObject &facts, QJsonObject &track, QJsonArray &projected);
    void cancelMetadata();
    void requestLocalHistory();
    void releaseLocalHistory();
    ApiClient &m_api;
    PlaybackService &m_playback;
    SongMetadataService &m_metadata;
    HistoryOnlineSource m_cloudHistory, m_weekRank, m_allRank;
    HistoryRecentSource m_recent;
    SongCatalogModel m_songs;
    SongCatalogActions m_actions;
    HistoryStatsShare m_statsShare;
    std::unique_ptr<SongSourceCache> m_cache;
    std::unique_ptr<QObject> m_ingestion;
    quint64 m_sourceEpoch = 0;
    QHash<QString, QString> m_historyKeys;
    QJsonArray m_entries;
    QHash<quint64, quint64> m_metadataRequests;
    quint64 m_metadataGeneration = 0, m_metadataSession = 0;
    enum class Load
    {
        Idle,
        Reading,
        Ingesting
    };
    Load m_load = Load::Idle;
    bool m_closed = false, m_active = false, m_network = false;
    // Sibling tabs can reuse a snapshot. Leaving the route retires its rows
    // as soon as commands accepted by either catalog have finished reading.
    bool m_followLocal = false, m_localDirty = false, m_releasePending = false;
    QString m_error, m_routeInstance;
    QVariantMap m_stats;
};
} // namespace EchoMusic
