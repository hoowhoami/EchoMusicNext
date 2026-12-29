#pragma once
#include "PlaybackQueueCatalog.h"
#include "HistoryPayloadLease.h"
#include <QJsonArray>
#include <QThread>
#include <functional>
#include <memory>
namespace EchoMusic
{
class PlaybackStorageWorker;
class DatabaseRecovery;
struct DatabaseSchema;

class PlaybackRepository final : public QObject
{
    Q_OBJECT
public:
    // Queue state is shared; history and rooms retain their real account scopes.
    static constexpr quint64 SharedQueueScope = 0;
    explicit PlaybackRepository(const QString &path, QObject *parent = nullptr,
                                std::shared_ptr<DatabaseRecovery> recovery = {});
    static DatabaseSchema schema(const QString &path);
    void acknowledgeRecovery();
    ~PlaybackRepository() override;
    void load(quint64 account, quint64 revision, bool projectionsOnly = false);
    void requestTrack(PlaybackTrack, QObject *, std::function<void(PlaybackTrack, QString)>);
    /// The active queue/current row and its timeline are saved atomically.
    void save(quint64 account, const PlaybackQueueStates &states, const QString &active,
              const QString &lastLocal = {}, qint64 positionMs = 0);
    /// Update only the timeline if the persisted queue/current occurrence still matches.
    void savePosition(quint64 account, const QString &queueKey, int currentRow,
                      const QString &trackKey, qint64 positionMs);
    /// Count/promote a successfully loaded occurrence, even before its first tick.
    void record(quint64 account, const PlaybackTrack &track, qint64 listenedMs = 0,
                quint32 source = 0);
    /// Bounded FM facts share the history worker and account scope; no GUI SQL.
    void requestFmProfile(quint64 account, std::optional<QJsonArray> likedTracks, QObject *,
                          std::function<void(QJsonArray, qint64, QString)>);
    void saveFmProfile(quint64 account, QJsonArray playlists, qint64 fetchedAt, QObject *,
                       std::function<void(QString)>);
    void setFmGarbage(quint64 account, const PlaybackTrack &, bool remove = false);
    /// Settle elapsed time without counting, promoting or recreating a deleted row.
    void addHistoryTime(quint64 account, const PlaybackTrack &track, qint64 listenedMs);
    void loadHistory(quint64 account, quint64 revision, bool projectionsOnly = false);
    void requestHistoryTracks(quint64 account, QStringList payloadKeys, QObject *,
                              std::function<void(QList<QJsonObject>, QString)>);
    void removeHistory(quint64 account, const QStringList &keys);
    void clearHistory(quint64 account);
    /// Delete only the occurrences captured by the command; later plays survive.
    void removeHistoryRecords(quint64 account, QHash<QString, qint64>, QObject *,
                              std::function<void(QString)>);
    void loadResume(quint64 account, quint64 generation);
    void updateResume(quint64 account, const QString &key, const QJsonObject &record);
    void loadRooms(quint64 account, quint64 revision);
    void saveRooms(quint64 account, const QJsonArray &rooms, const QStringList &dissolved);
    void shutdown();
signals:
    void preparationProgress(const QString &message);
    void recovered(const QString &notice);
    void loaded(quint64 account, quint64 revision, const EchoMusic::PlaybackQueueStates &states,
                const QString &active, const QString &lastLocal, qint64 positionMs);
    void historyLoaded(quint64 account, quint64 revision, const QJsonArray &entries,
                       EchoMusic::HistoryPayloadLease lease);
    void saved(const QStringList &payloadKeys, EchoMusic::PlaybackPayloadLease lease);
    /// The read token is echoed on errors as well as success. Writes use zero.
    void historyFailed(const QString &message, quint64 account, quint64 request);
    void historyChanged(quint64 account);
    void fmProfileChanged(quint64 account);
    void resumeLoaded(quint64 account, quint64 generation, const QJsonArray &rows);
    void roomsLoaded(quint64 account, quint64 revision, const QJsonArray &rooms,
                     const QStringList &dissolved);
    void failed(const QString &message);
    void closed();

private:
    std::shared_ptr<DatabaseRecovery> m_recovery;
    QThread m_thread;
    PlaybackStorageWorker *m_worker;
    bool m_closing = false;
};
} // namespace EchoMusic
