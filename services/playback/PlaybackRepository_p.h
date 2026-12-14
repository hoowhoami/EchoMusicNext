#pragma once
#include "PlaybackRepository.h"
#include <QSqlDatabase>
#include <QTimer>

namespace EchoMusic
{
/// Independent new-project schema. Queues and track identities are structured
/// rows with canonical catalog facts; signed URLs, credentials and raw provider
/// DTOs never enter this database. Own schema upgrades preserve those facts.
class PlaybackStorageWorker final : public QObject
{
    Q_OBJECT
public:
    static constexpr int CurrentSchemaVersion = 10;
    explicit PlaybackStorageWorker(QObject *parent = nullptr,
                                   std::shared_ptr<DatabaseRecovery> recovery = {});
    static DatabaseSchema schema(const QString &path);
    void acknowledgeRecovery();
    ~PlaybackStorageWorker() override;
    void initialize(const QString &path);
    void load(quint64 account, quint64 revision, bool projectionsOnly = false);
    std::pair<PlaybackTrack, QString> hydrate(PlaybackTrack);
    void collectPayloads();
    void save(quint64 account, const PlaybackQueueStates &states, const QString &active,
              const QString &lastLocal = {}, qint64 positionMs = 0);
    /// Update only the timeline if the persisted queue/current occurrence still matches.
    void savePosition(quint64 account, const QString &queueKey, int currentRow,
                      const QString &trackKey, qint64 positionMs);
    void record(quint64 account, const PlaybackTrack &track, qint64 listenedMs, quint32 source = 0);
    struct FmSnapshot
    {
        QJsonArray items;
        qint64 fetchedAt = 0;
        QString error;
    };
    FmSnapshot fmProfile(quint64 account, const std::optional<QJsonArray> &likedTracks);
    QString saveFmProfile(quint64 account, const QJsonArray &playlists, qint64 fetchedAt);
    void setFmGarbage(quint64 account, const PlaybackTrack &, bool remove);
    void addHistoryTime(quint64 account, const PlaybackTrack &track, qint64 listenedMs);
    void loadHistory(quint64 account, quint64 revision, bool projectionsOnly = false);
    std::pair<QList<QJsonObject>, QString> historyTracks(quint64 account, const QStringList &);
    /// Unmatched cloud uploads converge their per-file identities on hash.
    QString historyKey(const PlaybackTrack &track);
    void removeHistory(quint64 account, const QStringList &keys);
    void clearHistory(quint64 account);
    QString removeHistoryRecords(quint64 account, const QHash<QString, qint64> &);
    void loadResume(quint64 account, quint64 generation);
    void updateResume(quint64 account, const QString &key, const QJsonObject &record);
    void loadRooms(quint64 account, quint64 revision);
    void saveRooms(quint64 account, const QJsonArray &rooms, const QStringList &dissolved);
    void close();
signals:
    void preparationProgress(const QString &message);
    void recovered(const QString &notice);
    void loaded(quint64 account, quint64 revision, const EchoMusic::PlaybackQueueStates &states,
                const QString &active, const QString &lastLocal, qint64 positionMs);
    void historyLoaded(quint64 account, quint64 revision, const QJsonArray &entries,
                       EchoMusic::HistoryPayloadLease lease);
    void saved(const QStringList &payloadKeys, EchoMusic::PlaybackPayloadLease lease);
    void historyFailed(const QString &message);
    void historyChanged(quint64 account);
    void fmProfileChanged(quint64 account);
    void resumeLoaded(quint64 account, quint64 generation, const QJsonArray &rows);
    void roomsLoaded(quint64 account, quint64 revision, const QJsonArray &rooms,
                     const QStringList &dissolved);
    void failed(const QString &message);
    void drained();

private:
    std::shared_ptr<DatabaseRecovery> m_recovery;
    PlaybackPayloadLease queueLease(const QStringList &keys);
    void collectQueuePayloads();
    void scheduleQueueCollection();
    QTimer m_queueCollection{this};
    qint64 m_queueCollectionCursor = 0;
    QList<std::weak_ptr<const PlaybackPayloadSnapshot>> m_queueLeases;
    std::shared_ptr<PlaybackPayloadSnapshot::Retirement> m_queueRetirement;
    void collectHistoryPayloads();
    void scheduleHistoryCollection();
    QTimer m_historyCollection{this};
    QList<std::weak_ptr<const HistoryPayloadSnapshot>> m_historyLeases;
    std::shared_ptr<HistoryPayloadSnapshot::Retirement> m_retirement;
    QSqlDatabase m_database;
    bool m_valid = false;
};
} // namespace EchoMusic
