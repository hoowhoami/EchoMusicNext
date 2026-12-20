#include "KtvMixer.h"
#include "PlaybackService.h"
#include "TrackTransitionController.h"
#include <QJsonDocument>
#include <cmath>
#include <utility>
namespace EchoMusic
{
KtvMixer::KtvMixer(PlaybackService &p)
    : QObject(&p), m_player(p), m_request(p.m_api, p.m_membership, this, &p.m_cloudSources,
                                          &p.m_sourceExtensions, &p.m_native)
{
    // Both a seamless switch and a paused reload publish changed after adoption.
    // Track invalidation or a newer source selection cancels this intent in reset().
    connect(&p, &PlaybackService::changed, this, [this] {
        if (m_waitingForOriginal && !m_player.m_loading)
            prepareOriginal();
    });
    connect(&m_request, &PlaybackSourceRequest::failed, this,
            [this](const QString &) { fail(tr("这首歌暂无可用的伴唱音轨")); });
    connect(&m_request, &PlaybackSourceRequest::resolved, this,
            [this](const PlaybackTrack &, const QJsonObject &, const QJsonObject &source,
                   bool fallback, const QString &) {
                if (!current()) {
                    reset();
                    return;
                }
                const auto url = PlaybackSourceRequest::usableUrls(source).value(0);
                if (fallback || source.value("source_kind") != "catalog" || url.isEmpty() ||
                    url == m_player.m_urls.value(m_player.m_urlIndex - 1)) {
                    fail(tr("这首歌暂无完整的人声和伴奏"));
                    return;
                }
                if (m_vocal) {
                    if (url == m_backing)
                        fail(tr("未找到独立的人声音轨"));
                    else
                        start(url, 0, 0);
                    return;
                }
                m_backing = url;
                // Probe even extensionless URLs. A single acappella container can
                // expose the accompaniment and vocal as two distinct audio streams.
                m_probe = m_player.m_native.submit(NativeBridge::AudioTracks, url, m_sequence);
                if (!m_probe)
                    fail(tr("无法读取伴唱音轨"));
            });
    connect(&p.m_native, &NativeBridge::completed, this,
            [this](quint64 id, quint64 revision, bool ok, const QByteArray &bytes) {
                if (!id || id != m_probe)
                    return;
                m_probe = 0;
                if (!current() || revision != m_sequence) {
                    reset();
                    return;
                }
                const auto tracks = QJsonDocument::fromJson(bytes).array();
                if (!ok || tracks.isEmpty()) {
                    fail(tr("无法读取伴唱音轨"));
                    return;
                }
                const auto backing = effectAudioTrack(tracks, "accompaniment");
                const auto vocal = effectAudioTrack(tracks, "vocal");
                if (backing != vocal)
                    start(m_backing, int(backing), int(vocal));
                else
                    resolve(true);
            });
}
bool KtvMixer::current() const
{
    const auto &p = m_player;
    return m_pending && !m_active && !p.m_closing && p.m_loaded && !p.m_loading &&
           p.m_audioSequence == m_sequence && p.m_sourceKind == "catalog" &&
           p.m_appliedEffect == "none" && p.m_songEffect == "none" && !p.multiSource() &&
           !p.m_cast->remote() && !p.m_cast->busy() && p.m_listenTogether->roomId().isEmpty() &&
           p.m_urlIndex > 0 && p.m_urlIndex <= p.m_urls.size();
}
void KtvMixer::setEnabled(bool enabled)
{
    auto &p = m_player;
    if (!enabled) {
        const bool reload = m_active;
        reset();
        if (reload && !p.m_closing) {
            p.m_laneCount = 0;
            p.m_engine.command(AudioEngine::LoopFile, 0);
            p.m_loaded = false;
            p.refreshCurrentSource();
        }
        return;
    }
    if (m_active || m_pending || p.m_closing || p.m_loading)
        return;
    if (p.m_cast->remote() || p.m_cast->busy() || !p.m_listenTogether->roomId().isEmpty()) {
        fail(tr("请先退出投放或一起听"));
        return;
    }
    if (p.m_sourceKind != "catalog" || !p.m_track.localPath.isEmpty() || p.m_track.hash.isEmpty() ||
        p.multiSource() || p.live() || !p.seekable()) {
        fail(tr("请使用曲库原声开启伴唱"));
        return;
    }
    const auto previous = p.m_appliedEffect;
    // A single-track effect cannot be used as the original lane. Keep its
    // endpoint when entering the mixer, but first load the unmodified song.
    if (p.m_songEffect != "none")
        p.setSongEffect("none");
    else if (previous != "none")
        p.refreshCurrentSource();
    m_balance = previous == "vocal" ? -1. : previous == "accompaniment" ? 1. : 0.;
    m_pending = true;
    m_error.clear();
    m_waitingForOriginal = p.m_loading;
    emit balanceChanged();
    if (m_waitingForOriginal)
        emit changed();
    else
        prepareOriginal();
}
void KtvMixer::prepareOriginal()
{
    m_waitingForOriginal = false;
    m_sequence = m_player.m_audioSequence;
    if (!current() || !m_player.m_error.isEmpty()) {
        fail(tr("原声尚未就绪，暂时无法开启伴唱"));
        return;
    }
    emit changed();
    resolve(false);
}
void KtvMixer::selectPreset(int balance)
{
    auto &p = m_player;
    if (balance < -1 || balance > 1 || p.m_closing || !p.hasTrack() || p.m_loading || m_pending)
        return;
    if (m_active) {
        setBalance(balance);
        return;
    }
    // Single-track playback remains available even without a complete stem set.
    reset();
    p.setSongEffect(balance < 0 ? "vocal" : balance > 0 ? "accompaniment" : "none");
}
void KtvMixer::resolve(bool vocal)
{
    auto &p = m_player;
    m_vocal = vocal;
    m_request.resolve(p.m_track, p.apiQuality(),
                      vocal ? ApiClient::SoundEffect::Vocal : ApiClient::SoundEffect::Accompaniment,
                      p.m_privileges, p.m_preferences.compatibilityMode(),
                      p.m_preferences.viperQualityEnabled(), {}, "catalog");
}
void KtvMixer::start(const QString &vocal, int backingTrack, int vocalTrack)
{
    auto &p = m_player;
    if (!current()) {
        reset();
        return;
    }
    const QStringList sources{p.m_urls.at(p.m_urlIndex - 1), vocal, m_backing};
    m_backing.clear();
    // Resolve while the song is still playing. At adoption, reuse the existing
    // queue item, lyrics, history and clock position, including a paused seek.
    p.m_transition->clear();
    p.m_engine.cancelSourceReplacement();
    p.m_seamless = false;
    p.m_resumePosition = p.m_position;
    p.m_autoplay = p.m_playing;
    p.m_playing = false;
    p.m_loaded = false;
    p.m_startPending = false;
    p.m_loading = true;
    p.m_laneCount = 3;
    m_active = true;
    p.m_audioSequence = ++p.m_audioSerial;
    p.m_engine.command(AudioEngine::LoopFile, p.m_mode == PlaybackService::SingleLoop);
    p.m_engine.loadLanes(sources, p.m_audioSequence, {0, vocalTrack, backingTrack});
    emit changed();
    emit p.changed();
}
void KtvMixer::loaded()
{
    if (!m_active || !m_pending)
        return;
    m_pending = false;
    apply();
    emit changed();
}
void KtvMixer::apply()
{
    // One output block must observe all three gains at the same slider position.
    m_player.setStemBalance(m_balance);
}
void KtvMixer::setBalance(double value)
{
    if (!m_active || m_pending || !std::isfinite(value))
        return;
    value = qBound(-1., value, 1.);
    if (value == m_balance)
        return;
    m_balance = value;
    apply();
    emit balanceChanged();
}
void KtvMixer::reset()
{
    if (!m_active && !m_pending && m_error.isEmpty())
        return;
    if (m_probe)
        m_player.m_native.cancel(std::exchange(m_probe, 0));
    m_request.cancel();
    if (m_active)
        m_player.setStemBalance(0.);
    m_backing.clear();
    m_active = m_pending = m_waitingForOriginal = false;
    m_error.clear();
    m_balance = 0;
    emit balanceChanged();
    emit changed();
}
void KtvMixer::fail(const QString &message)
{
    reset();
    m_error = message;
    emit changed();
}
bool KtvMixer::recover()
{
    if (!m_active)
        return false;
    setEnabled(false);
    fail(tr("伴唱音轨不可用，已切回原声"));
    return true;
}
} // namespace EchoMusic
