#pragma once
#include "ApiClient.h"
#include "PlaybackTrack.h"
#include "ValueCache.h"
#include <QUrl>
#include <optional>
#include <QHash>
#include <QPointer>
namespace EchoMusic
{
class NetworkPreferences;
/// Optional artwork, GUI-thread authority. Signed video URLs are memory-only;
/// visibility/track/session changes cancel pending work and stale deliveries.
class DynamicCoverController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QUrl source READ source NOTIFY changed)
public:
    enum Kind
    {
        Album,
        AlbumDetail,
        Ktv
    };
    explicit DynamicCoverController(ApiClient &api, QObject *parent = nullptr, Kind kind = Album);
    Q_INVOKABLE qint64 videoPosition(qint64 audioMs, qint64 durationMs) const;
    ~DynamicCoverController() override;
    QUrl source() const;
    void setVideoQuality(int quality);
    void setNetworkPreferences(NetworkPreferences *network);
    // An engaged list, even if empty, is the union endpoint's definitive answer.
    void setAlbum(const DynamicCoverController &playerCover, quint64 albumId, quint64 audioId,
                  const std::optional<QStringList> &urls);
    void setTrack(const PlaybackTrack &track);
    Q_INVOKABLE void setSurfaceActive(QObject *surface, bool active);
    Q_INVOKABLE void nextSource(const QUrl &failedSource);
signals:
    void changed();

private:
    friend class DynamicCoverControllerTestAccess;
    void cancel();
    void publish();
    void request();
    void succeeded(quint64 id, const QByteArray &bytes);
    void failed(quint64 id, int, const QByteArray &);
    ApiClient &m_api;
    PlaybackTrack m_track;
    const Kind m_kind;
    struct Clip
    {
        QStringList urls;
        qint64 audioStart = 0, audioEnd = 0, videoStart = 0, videoEnd = 0;
        bool backdrop = false;
    };
    Clip m_clip;
    ValueCache<QString, Clip> m_cache{64};
    QString cacheKey() const;

    quint64 m_request = 0, m_revision = 0;
    int m_index = 0;
    int m_quality = 2;
    QHash<QObject *, QMetaObject::Connection> m_surfaces;
    QPointer<NetworkPreferences> m_network;
    QUrl m_resource, m_resourceOrigin;
};
} // namespace EchoMusic
