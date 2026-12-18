#pragma once
#include "HistoryPayloadLease.h"
#include "PlaybackTrack.h"
#include "ValueCache.h"
#include <QPointer>
#include <QTimer>

namespace EchoMusic
{
class PlaybackService;
class PlaybackQueueModel;
class FavoriteSongIndex;

/// One data block. The playing block owns the shared source and only the
/// distinct neighbours currently needed by the viewport.
class PhotoWallModel : public QObject
{
    Q_OBJECT
    Q_MOC_INCLUDE("PlaybackService.h")
    Q_PROPERTY(EchoMusic::PlaybackService *playback READ playback WRITE setPlayback NOTIFY
                   playbackChanged REQUIRED)
    Q_PROPERTY(int capacity READ capacity WRITE setCapacity NOTIFY capacityChanged)
    Q_PROPERTY(QVariantList tiles READ tiles NOTIFY changed)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(int total MEMBER m_total NOTIFY changed)
    Q_PROPERTY(int currentIndex MEMBER m_currentIndex NOTIFY changed)
    Q_PROPERTY(int pages READ pages NOTIFY changed)
    Q_PROPERTY(QVariantMap neighbors READ neighbors NOTIFY neighborsChanged)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)
public:
    explicit PhotoWallModel(QObject *parent = nullptr);
    ~PhotoWallModel() override;
    PlaybackService *playback() const;
    void setPlayback(PlaybackService *);
    int capacity() const
    {
        return m_capacity;
    }
    void setCapacity(int);
    QVariantList tiles() const
    {
        return m_tiles;
    }
    int page() const
    {
        return m_page;
    }
    int pages() const
    {
        return m_pages;
    }
    QString message() const
    {
        return m_message;
    }
    bool failed() const
    {
        return m_failed;
    }
    QVariantMap neighbors() const;
    Q_INVOKABLE void setNeighborhood(const QList<int> &pages);
    Q_INVOKABLE void play(int index);
    Q_INVOKABLE void retry();
signals:
    void playbackChanged();
    void changed();
    void itemsChanged();
    void trackChanged();
    void neighborsChanged();
    void capacityChanged();

private:
    void readNeighbor(PhotoWallModel *);
    void connectImages();
    void resetSource();
    void syncPlayback();
    void schedule();
    void readPage();
    void acceptHistory(const QJsonArray &, HistoryPayloadLease);
    void readHistoryPage(QList<QJsonObject>, PlaybackTracks = {});
    void publish(PlaybackTracks, int first = 0);
    void showMessage(const QString &, bool failed = false);
    void cancelImages();
    void requestImages();
    void acceptImages(quint64, const QByteArray &);
    void project();
    void paginate(int count);
    QPointer<PlaybackService> m_playback;
    QPointer<PlaybackQueueModel> m_queue;
    QPointer<FavoriteSongIndex> m_favorites;
    QTimer m_refresh;
    QHash<int, PhotoWallModel *> m_neighbors;
    PhotoWallModel *m_origin = nullptr;
    QString m_source, m_images, m_current, m_message;
    int m_capacity = 0, m_page = 0, m_pages = 0;
    bool m_failed = false;
    quint64 m_generation = 0, m_request = 0;
    quint64 m_queueRevision = 0;
    QList<int> m_rows;
    int m_total = 0, m_currentIndex = 0;
    PlaybackTracks m_tracks;
    QVariantList m_tiles;
    HistoryPayloadLease m_lease;
    QList<QJsonObject> m_historyKeys;
    QStringList m_pending;
    ValueCache<QString, QStringList> m_portraits{96};
    ValueCache<QString, QStringList> &portraitCache()
    {
        return m_origin ? m_origin->m_portraits : m_portraits;
    }
};
} // namespace EchoMusic
