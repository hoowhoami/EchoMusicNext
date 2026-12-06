#pragma once
#include "ApiClient.h"
#include "PlaybackRepository.h"
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QSet>

namespace EchoMusic
{
class UserPlaylistModel;
class PlaylistMutationService;
/// Playback-owned recommendation projection. Catalog/favorites remain owned by
/// the library; only bounded hash/ID/time facts cross into the history worker.
class PersonalFmProfile final : public QObject
{
    Q_OBJECT
public:
    PersonalFmProfile(ApiClient &, UserPlaylistModel &, PlaylistMutationService &,
                      PlaybackRepository &, QObject *parent = nullptr);
    ~PersonalFmProfile() override;
    void ensure(bool explicitSession = false);
    void shutdown();
    QJsonArray items() const
    {
        return m_scopeSession == m_api.sessionRevision() ? m_items : QJsonArray{};
    }
    bool refreshing() const
    {
        return m_refreshing;
    }
signals:
    void changed();

private:
    friend class PersonalFmProfileTestAccess;
    struct Job
    {
        QString key;
        qint64 updated = 0;
        bool liked = false, canonicalLiked = false, cloud = false;
        bool busy = false, done = false, failed = false;
        quint32 page = 1, pageSize = 300;
        quint64 received = 0;
        std::optional<quint64> revision;
        QJsonArray tracks;
    };
    void reset();
    void readSnapshot(const QSet<QString> &relatedHashes = {});
    void libraryChanged();
    void advance();
    void succeed(quint64, const QByteArray &);
    void fail(quint64);
    void finish();
    int rowFor(const QString &) const;
    void cancelRefresh();
    ApiClient &m_api;
    UserPlaylistModel &m_library;
    PlaybackRepository &m_repository;
    QList<Job> m_jobs;
    QHash<quint64, int> m_requests;
    QJsonArray m_items;
    quint64 m_epoch = 0, m_refreshSerial = 0, m_scopeSession = 0;
    qint64 m_fetchedAt = 0;
    int m_totalFacts = 0;
    bool m_closed = false, m_reading = false, m_readAgain = false, m_loaded = false;
    bool m_refreshing = false, m_attempted = false, m_saving = false;
    bool m_dirty = false, m_advancing = false, m_advanceQueued = false;
    QElapsedTimer m_retryAfter;
};
} // namespace EchoMusic
