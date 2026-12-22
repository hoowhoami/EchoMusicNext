#include "KtvMixer.h"
#include "PlaybackService.h"
#include "SettingsKeys.h"
#include "TrackTransitionController.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QSet>
#include <QUrl>
#include <cmath>
#include <utility>
namespace EchoMusic
{
KtvMixer::KtvMixer(PlaybackService &p)
    : QObject(&p), m_player(p), m_request(p.m_api, p.m_membership, this, &p.m_cloudSources,
                                          &p.m_sourceExtensions, &p.m_native)
{
    m_enabled = p.m_settings.value(SettingsKeys::Playback::StemMixEnabled, false).toBool();
    auto saved = p.m_settings.value(SettingsKeys::Playback::StemBalance, 0.).toDouble();
    m_balance = std::isfinite(saved) ? qBound(-1., saved, 1.) : 0.;
    m_idle.setSingleShot(true);
    m_deadline.setSingleShot(true);
    m_save.setSingleShot(true);
    connect(&m_save, &QTimer::timeout, this, [this] {
        m_player.m_settings.setValue(SettingsKeys::Playback::StemBalance, m_balance);
    });
    connect(&m_idle, &QTimer::timeout, this, &KtvMixer::releaseIdle);
    connect(&m_deadline, &QTimer::timeout, this, [this] { unavailable(tr("伴唱音轨准备超时")); });
    connect(&p.m_api, &ApiClient::sessionChanged, this, [this] {
        m_cache.clear();
        reset();
    });
    connect(&p.m_membership, &MembershipService::factsChanged, this, [this] {
        m_cache.clear();
        if (warm())
            releaseIdle();
    });
    connect(&m_request, &PlaybackSourceRequest::failed, this,
            [this](const QString &) { unavailable(tr("这首歌暂无可用的伴唱音轨")); });
    connect(&m_request, &PlaybackSourceRequest::resolved, this,
            [this](const PlaybackTrack &, const QJsonObject &, const QJsonObject &source,
                   bool fallback, const QString &) {
                if (!current()) {
                    unavailable(tr("伴唱音源已变更"));
                    return;
                }
                auto urls = PlaybackSourceRequest::usableUrls(source);
                urls.removeAll(m_original);
                if (fallback || source.value("source_kind") != "catalog" ||
                    source.value("effect").toString() != (m_vocal ? "vocal" : "accompaniment") ||
                    urls.isEmpty()) {
                    unavailable(tr("这首歌暂无完整的人声和伴奏"));
                    return;
                }
                if (m_vocal) {
                    for (const auto &backing : m_backing)
                        urls.removeAll(backing);
                    if (urls.isEmpty())
                        unavailable(tr("未找到独立的人声音轨"));
                    else
                        start(urls, 0, 0);
                    return;
                }
                m_backing = urls;
                probeBacking();
            });
    // A failed secondary reader cannot report a transport error for the original.
    connect(&p, &PlaybackService::positionChanged, this, [this] {
        if (!m_active || !m_player.m_playing || m_player.m_audioSequence != m_sequence)
            return;
        for (int slot : {1, 2}) {
            const auto lane = m_player.laneState(slot);
            if (lane && lane->failed) {
                m_cache.clear();
                m_player.m_transition->clear();
                fail(tr("伴唱音轨不可用，已切回原声"));
                emit m_player.changed();
                return;
            }
        }
    });
    connect(&p.m_native, &NativeBridge::completed, this,
            [this](quint64 id, quint64 revision, bool ok, const QByteArray &bytes) {
                if (!id || id != m_probe || revision != m_revision)
                    return;
                m_probe = 0;
                const auto tracks = QJsonDocument::fromJson(bytes).array();
                if (current() && (!ok || tracks.isEmpty()) && m_backing.size() > 1) {
                    m_backing.removeFirst();
                    probeBacking();
                    return;
                }
                if (!current() || !ok || tracks.isEmpty()) {
                    unavailable(tr("无法读取伴唱音轨"));
                    return;
                }
                const auto backing = effectAudioTrack(tracks, "accompaniment");
                const auto vocal = effectAudioTrack(tracks, "vocal");
                if (tracks.size() > 1 && backing && vocal && backing != vocal)
                    start(m_backing, int(backing), int(vocal));
                else
                    resolve(true);
            });
}
void KtvMixer::probeBacking()
{
    const auto &url = m_backing.first();
    // The catalog's acappella MKV carries backing on track 1 and vocals on 2.
    // Both ordinals are validated together by the decoder, with no probe GET.
    if (QUrl(url).path().endsWith(".mkv", Qt::CaseInsensitive)) {
        start(m_backing, 1, 2);
        return;
    }
    // Extensionless containers can carry either a pair or only the backing.
    m_probe = m_player.m_native.submit(NativeBridge::AudioTracks, url, m_revision);
    if (!m_probe)
        unavailable(tr("无法读取伴唱音轨"));
}
bool KtvMixer::eligible() const
{
    const auto &p = m_player;
    return !p.m_closing && p.m_loaded && !p.m_loading && p.m_error.isEmpty() &&
           p.m_sourceKind == "catalog" && p.m_track.localPath.isEmpty() &&
           !p.m_track.hash.isEmpty() && !p.live() && p.seekable() && !p.m_cast->remote() &&
           !p.m_cast->busy() && p.m_listenTogether->roomId().isEmpty() && p.m_urlIndex > 0 &&
           p.m_urlIndex <= p.m_urls.size();
}
bool KtvMixer::current() const
{
    const auto &p = m_player;
    return m_enabled && eligible() && p.m_audioSequence == m_sequence &&
           m_session == p.m_api.sessionRevision() && p.m_appliedEffect == "none" &&
           p.m_songEffect == "none" && (m_next ? m_active : m_pending && !p.multiSource());
}
void KtvMixer::disablePreference()
{
    m_enabled = false;
    m_player.m_settings.setValue(SettingsKeys::Playback::StemMixEnabled, false);
}
void KtvMixer::setEnabled(bool enabled)
{
    auto &p = m_player;
    if (!enabled) {
        disablePreference();
        if (!m_active) {
            reset();
            return;
        }
        if (!p.m_transition->committing())
            p.m_transition->clear();
        p.m_engine.setStemBalance(0.);
        m_active = false;
        p.m_laneCount = 0;
        p.m_engine.command(AudioEngine::LoopFile, 0);
        m_idle.start(15000);
        emit changed();
        emit p.changed();
        return;
    }
    if (m_active || m_pending || p.m_closing || p.m_loading)
        return;
    if (p.m_cast->remote() || p.m_cast->busy() || !p.m_listenTogether->roomId().isEmpty()) {
        fail(tr("请先退出投放或一起听"));
        return;
    }
    if (!eligible() || p.multiSource()) {
        fail(tr("请使用曲库原声开启伴唱"));
        return;
    }
    const auto previous = p.m_appliedEffect;
    if (p.m_songEffect != "none")
        p.setSongEffect("none");
    else if (previous != "none")
        p.refreshCurrentSource();
    m_enabled = true;
    m_pending = true;
    m_error.clear();
    if (previous == "vocal" || previous == "accompaniment")
        setBalance(previous == "vocal" ? -1. : 1.);
    m_waitingForOriginal = p.m_loading || p.m_seekCheckpoint >= 0;
    if (warm() && m_sequence == p.m_audioSequence && !m_waitingForOriginal) {
        m_idle.stop();
        activate();
    } else if (m_waitingForOriginal)
        emit changed();
    else
        prepareOriginal();
}
void KtvMixer::originalReady()
{
    if (!m_enabled || m_active || !m_error.isEmpty() || (m_pending && !m_waitingForOriginal) ||
        m_player.m_seekCheckpoint >= 0)
        return;
    if (!eligible() || m_player.multiSource() || m_player.m_songEffect != "none" ||
        m_player.m_appliedEffect != "none") {
        if (m_waitingForOriginal)
            fail(tr("原声尚未就绪，暂时无法开启伴唱"));
        return;
    }
    prepareOriginal();
}
void KtvMixer::seeking()
{
    if (!m_pending || m_waitingForOriginal)
        return;
    reset();
    m_pending = m_waitingForOriginal = true;
    emit changed();
}
void KtvMixer::prepareOriginal()
{
    auto &p = m_player;
    p.m_transition->clear();
    m_waitingForOriginal = false;
    m_pending = true;
    m_error.clear();
    m_sequence = p.m_audioSequence;
    emit changed();
    fetch(p.m_track, p.apiQuality(), p.m_privileges, p.m_urls.value(p.m_urlIndex - 1));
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
    disablePreference();
    reset();
    p.setSongEffect(balance < 0 ? "vocal" : balance > 0 ? "accompaniment" : "none");
}
void KtvMixer::prepareNext(const PlaybackTrack &track, ApiClient::PlaybackQuality quality,
                           const QJsonObject &privileges, const QString &original,
                           std::function<void(QByteArray)> done)
{
    cancelNext();
    m_next = std::move(done);
    fetch(track, quality, privileges, original);
}
void KtvMixer::fetch(const PlaybackTrack &track, ApiClient::PlaybackQuality quality,
                     const QJsonObject &privileges, const QString &original)
{
    auto &p = m_player;
    ++m_revision;
    m_session = p.m_api.sessionRevision();
    m_target = track;
    m_quality = quality;
    m_privileges = privileges;
    m_original = original;
    const QJsonArray facts{qint64(m_session),
                           QString::number(p.m_api.currentAccountUserId()),
                           track.stableKey(),
                           track.hash,
                           int(quality),
                           privileges,
                           p.m_preferences.compatibilityMode(),
                           p.m_preferences.viperQualityEnabled()};
    m_key = QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(facts).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
    if (!current() || track.hash.isEmpty() || !track.localPath.isEmpty() || original.isEmpty()) {
        unavailable(tr("伴唱音源已变更"));
        return;
    }
    m_deadline.start(15000);
    for (const auto &key : m_cache.keys())
        if (m_cache.object(key)->expiry.hasExpired())
            m_cache.remove(key);
    if (const auto *entry = m_cache.object(m_key)) {
        const auto pair = entry->pair;
        submit(pair, entry->timeoutMs);
    } else
        resolve(false);
}
void KtvMixer::resolve(bool vocal)
{
    auto &p = m_player;
    m_vocal = vocal;
    m_request.resolve(m_target, m_quality,
                      vocal ? ApiClient::SoundEffect::Vocal : ApiClient::SoundEffect::Accompaniment,
                      m_privileges, p.m_preferences.compatibilityMode(),
                      p.m_preferences.viperQualityEnabled(), {}, "catalog");
}
void KtvMixer::start(const QStringList &vocal, int backingTrack, int vocalTrack)
{
    QSet<QString> downloads;
    const auto lane = [&downloads](const QStringList &urls, int track) {
        QJsonArray backups;
        const auto primary = urls.first();
        const auto network = [](const QString &url) {
            return url.startsWith("https://") || url.startsWith("http://");
        };
        for (const auto &url : urls) {
            if (network(url) != network(primary))
                continue;
            if (network(url))
                downloads.insert(url);
            if (url != primary)
                backups.append(url);
            // Keep the same 32-source bound as PlaybackSourceExtensions.
            if (backups.size() == 31)
                break;
        }
        return QJsonObject{
            {"url", primary}, {"audio_track_id", track}, {"candidate_urls", backups}};
    };
    const QJsonArray lanes{lane(vocal, vocalTrack), lane(m_backing, backingTrack)};
    const auto pair = QJsonDocument(lanes).toJson(QJsonDocument::Compact);
    // Allow a failed CDN attempt and alignment without extending the separate
    // deadline for the upcoming track past its actual handoff.
    const int timeoutMs = qBound(15000, int(downloads.size()) * 8000 + 10000, 60000);
    m_cache.insert(m_key, new Entry{pair, QDeadlineTimer(120000), timeoutMs});
    submit(pair, timeoutMs);
}
void KtvMixer::submit(const QByteArray &pair, int timeoutMs)
{
    if (m_next) {
        auto done = std::exchange(m_next, {});
        cancelFetch();
        done(pair);
        return;
    }
    m_deadline.start(timeoutMs);
    m_attaching = true;
    m_player.m_engine.attachStems(pair, m_sequence, m_revision, m_balance);
}
void KtvMixer::attached(const QJsonObject &event)
{
    if (!m_attaching || quint64(event.value("stem_revision").toInteger()) != m_revision)
        return;
    if (!current() || !event.value("attached").toBool()) {
        m_cache.remove(m_key);
        fail(tr("伴唱音轨不可用，已保留原声"));
        return;
    }
    m_attaching = false;
    cancelFetch();
    activate();
}
void KtvMixer::activate()
{
    auto &p = m_player;
    m_pending = false;
    m_active = true;
    p.m_laneCount = 3;
    p.m_engine.command(AudioEngine::LoopFile, p.m_mode == PlaybackService::SingleLoop);
    p.m_settings.setValue(SettingsKeys::Playback::StemMixEnabled, true);
    apply();
    emit changed();
    emit p.changed();
}
void KtvMixer::adopted(quint64 sequence)
{
    if (m_active || warm())
        m_sequence = sequence;
    else
        originalReady();
}
void KtvMixer::apply()
{
    m_player.setStemBalance(m_balance);
}
void KtvMixer::setBalance(double value)
{
    if ((!m_active && !m_pending) || !std::isfinite(value))
        return;
    value = qBound(-1., value, 1.);
    if (value == m_balance)
        return;
    m_balance = value;
    if (m_active)
        apply();
    m_save.start(150);
    emit balanceChanged();
}
void KtvMixer::cancelFetch()
{
    ++m_revision;
    m_deadline.stop();
    if (m_probe)
        m_player.m_native.cancel(std::exchange(m_probe, 0));
    m_request.cancel();
    m_next = {};
    m_target = {};
    m_privileges = {};
    m_original.clear();
    m_backing.clear();
    m_key.clear();
}
void KtvMixer::cancelNext()
{
    if (m_next)
        cancelFetch();
}
void KtvMixer::releaseIdle()
{
    if (!m_sequence || m_active || m_pending)
        return;
    if (m_player.m_transition->committing()) {
        m_idle.start(1000);
        return;
    }
    m_idle.stop();
    m_player.m_engine.cancelStems(std::exchange(m_sequence, 0), true);
}
void KtvMixer::reset()
{
    if (m_save.isActive()) {
        m_save.stop();
        m_player.m_settings.setValue(SettingsKeys::Playback::StemBalance, m_balance);
    }
    if (!m_active && !m_pending && !warm() && !m_next && m_error.isEmpty())
        return;
    cancelFetch();
    if (m_active) {
        m_player.m_engine.setStemBalance(0.);
        m_player.m_laneCount = 0;
        m_player.m_engine.command(AudioEngine::LoopFile, 0);
    }
    if (m_attaching || m_active || warm())
        m_player.m_engine.cancelStems(m_sequence, true);
    m_idle.stop();
    m_sequence = 0;
    m_active = m_pending = m_attaching = m_waitingForOriginal = false;
    m_error.clear();
    emit changed();
}
void KtvMixer::unavailable(const QString &message)
{
    if (m_next) {
        submit({});
        return;
    }
    if (m_pending)
        fail(message);
}
void KtvMixer::fail(const QString &message)
{
    reset();
    m_enabled = m_player.m_settings.value(SettingsKeys::Playback::StemMixEnabled, false).toBool();
    m_error = message;
    emit changed();
}
} // namespace EchoMusic
