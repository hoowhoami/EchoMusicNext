#include "DynamicCoverController.h"
#include "NetworkPreferences.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <utility>
namespace EchoMusic
{
DynamicCoverController::DynamicCoverController(ApiClient &api, QObject *parent, Kind kind)
    : QObject(parent), m_api(api), m_kind(kind)
{
    connect(&api, &ApiClient::succeeded, this, &DynamicCoverController::succeeded);
    connect(&api, &ApiClient::failed, this, &DynamicCoverController::failed);
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        cancel();
        m_clip = {};

        m_cache.clear();
        if (m_kind == AlbumDetail)
            m_track = {};
        publish();
        if (!m_surfaces.isEmpty())
            request();
    });
    connect(&api, &ApiClient::closed, this, [this] {
        cancel();
        m_clip = {};
        for (const auto &connection : std::as_const(m_surfaces))
            disconnect(connection);
        m_surfaces.clear();
        publish();
    });
}
DynamicCoverController::~DynamicCoverController()
{
    cancel();
    if (m_network && !m_resource.isEmpty())
        m_network->releaseMedia(m_resource);
}
QUrl DynamicCoverController::source() const
{
    if (m_network)
        return m_resource;
    return m_index >= 0 && m_index < m_clip.urls.size() ? QUrl(m_clip.urls[m_index]) : QUrl();
}
void DynamicCoverController::setNetworkPreferences(NetworkPreferences *network)
{
    if (m_network && !m_resource.isEmpty())
        m_network->releaseMedia(m_resource);
    m_network = network;
    m_resource = QUrl();
    m_resourceOrigin = QUrl();
    publish();
}
void DynamicCoverController::publish()
{
    if (m_network) {
        const QUrl target = !m_surfaces.isEmpty() && m_index >= 0 && m_index < m_clip.urls.size()
                                ? QUrl(m_clip.urls[m_index])
                                : QUrl();
        if (target != m_resourceOrigin) {
            if (!m_resource.isEmpty())
                m_network->releaseMedia(m_resource);
            m_resourceOrigin = target;
            m_resource = target.isEmpty() ? QUrl() : m_network->registerMedia(target);
        }
    }
    emit changed();
}
void DynamicCoverController::setVideoQuality(int quality)
{
    if (m_kind != Ktv || quality < 1 || quality > 4 || m_quality == quality)
        return;
    cancel();
    m_quality = quality;
    m_clip = {};
    publish();
    request();
}
QString DynamicCoverController::cacheKey() const
{
    if (m_kind == Ktv)
        return QString::number(m_track.songId) + "/" + QString::number(m_quality);
    return QString::number(m_track.songId) + "/" + QString::number(m_track.albumId);
}
void DynamicCoverController::cancel()
{
    const auto pending = m_request;
    m_request = 0;
    if (pending)
        m_api.cancel(pending);
}
void DynamicCoverController::setAlbum(const DynamicCoverController &playerCover, quint64 albumId,
                                      quint64 audioId, const std::optional<QStringList> &urls)
{
    Q_ASSERT(m_kind == AlbumDetail);
    cancel();
    setNetworkPreferences(playerCover.m_network);
    m_track = {};
    m_track.albumId = albumId;
    m_track.songId = audioId;
    m_index = 0;
    m_clip = {};
    m_cache.clear();
    if (urls) {
        m_clip.urls = *urls;
        m_cache.insert(cacheKey(), m_clip, 300000);
    } else if (albumId)
        request();
    publish();
}
void DynamicCoverController::setTrack(const PlaybackTrack &track)
{
    if (track.key() == m_track.key() && track.songId == m_track.songId &&
        track.albumId == m_track.albumId)
        return;
    cancel();
    m_track = track;
    m_clip = {};
    m_index = 0;

    publish();
    request();
}
void DynamicCoverController::setSurfaceActive(QObject *surface, bool active)
{
    if (!surface || m_surfaces.contains(surface) == active)
        return;
    // A playback page and several wallpapers may consume the same signed URL.
    // Retiring one view must not revoke the remaining decoders' input.
    if (active) {
        m_surfaces.insert(surface,
                          connect(surface, &QObject::destroyed, this,
                                  [this](QObject *owner) { setSurfaceActive(owner, false); }));
        if (m_surfaces.size() != 1)
            return;
        request();
    } else {
        disconnect(m_surfaces.take(surface));
        if (!m_surfaces.isEmpty())
            return;
        cancel();
    }
    publish();
}
void DynamicCoverController::request()
{
    if (m_surfaces.isEmpty() || m_request || !m_track.localPath.isEmpty() ||
        (!m_track.songId && !(m_kind == AlbumDetail && m_track.albumId)))
        return;
    // Cache up to 64 artwork resources for five minutes, including misses.
    // Credentials and signed artwork URLs stay out of preferences and queue SQL.
    const auto key = cacheKey();
    if (const auto found = m_cache.lookup(key)) {
        m_clip = *found;
        m_index = 0;

        publish();
        return;
    }
    m_cache.remove(key);
    m_clip = {};
    m_index = 0;

    m_revision = m_api.sessionRevision();
    m_request = m_kind == Ktv ? m_api.ktvBgVideo({m_track.songId}, m_quality)
                              : m_api.albumDynamicCover(m_track.songId, m_track.albumId);
    publish();
}
void DynamicCoverController::succeeded(quint64 id, const QByteArray &bytes)
{
    if (!id || id != m_request || m_revision != m_api.sessionRevision() || m_surfaces.isEmpty())
        return;
    m_request = 0;
    const auto document = QJsonDocument::fromJson(bytes);
    auto domain = m_kind == Ktv ? QJsonObject{} : document.object();
    if (m_kind == Ktv) {
        // The batch order need not match the request. Ignore unrelated video sources.
        for (const auto &value : document.array()) {
            const auto row = value.toObject();
            if (row.value("song_id").toVariant().toULongLong() == m_track.songId) {
                domain = row;
                break;
            }
        }
        if (domain.isEmpty())
            return;
        m_clip.backdrop = domain.value("backup").toBool();
        // Partial intervals cannot establish an offset. Keep the ordinary
        // non-looping timeline rather than treating a missing start as zero.
        const auto audioStart = domain.value("audio_start_ms").toInteger(-1);
        const auto audioEnd = domain.value("audio_end_ms").toInteger(-1);
        const auto videoStart = domain.value("video_start_ms").toInteger(-1);
        const auto videoEnd = domain.value("video_end_ms").toInteger(-1);
        if (!m_clip.backdrop && audioStart >= 0 && videoStart >= 0 && audioEnd > audioStart &&
            videoEnd > videoStart &&
            qAbs((audioEnd - audioStart) - (videoEnd - videoStart)) <= 1000) {
            m_clip.audioStart = audioStart;
            m_clip.audioEnd = audioEnd;
            m_clip.videoStart = videoStart;
            m_clip.videoEnd = videoEnd;
        }
    }
    if (m_kind == AlbumDetail && domain["album_id"].toVariant().toULongLong() != m_track.albumId)
        return;
    if (!domain.isEmpty()) {
        for (const auto &entry : domain.value("urls").toArray()) {
            if (!entry.toString().isEmpty())
                m_clip.urls.append(entry.toString());
        }
    } else if (!bytes.trimmed().startsWith("null"))
        return;

    const auto key = cacheKey();
    m_cache.insert(key, m_clip, 300000);
    m_index = 0;
    publish();
}
void DynamicCoverController::failed(quint64 id, int, const QByteArray &)
{
    if (!id || id != m_request || m_revision != m_api.sessionRevision())
        return;
    m_request = 0;
    // Optional artwork failure falls back to the static cover, no playback error.
    m_clip = {};

    publish();
}
// Keep the audio engine authoritative. Only generic background clips loop.
// Zero end times mean the provider supplied no segment boundary.
qint64 DynamicCoverController::videoPosition(qint64 audioMs, qint64 durationMs) const
{
    if (m_clip.backdrop)
        return durationMs > 0 ? audioMs % durationMs : 0;
    if (audioMs < m_clip.audioStart ||
        (m_clip.audioEnd > m_clip.audioStart && audioMs >= m_clip.audioEnd))
        return -1;
    const auto position = audioMs - m_clip.audioStart + m_clip.videoStart;
    if ((m_clip.videoEnd > m_clip.videoStart && position >= m_clip.videoEnd) ||
        (durationMs > 0 && position >= durationMs))
        return -1;
    return position;
}
void DynamicCoverController::nextSource(const QUrl &failedSource)
{
    // A retiring decoder may report an error after a track/backup change.
    // Only the surface which owns the current URL may advance its fallback.
    if (!m_surfaces.isEmpty() && !failedSource.isEmpty() && failedSource == source() &&
        m_index < m_clip.urls.size()) {
        ++m_index;
        publish();
    }
}
} // namespace EchoMusic
