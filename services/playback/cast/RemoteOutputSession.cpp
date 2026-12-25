#include "RemoteOutputSession.h"
#include "NetworkPreferences.h"
#include "PlaybackTrack.h"
#include <QUuid>
#include <QDir>
#include <cmath>

namespace EchoMusic
{
RemoteOutputSession::RemoteOutputSession(QObject *parent) : QObject(parent)
{
    m_progressTimer.setInterval(250);
    connect(&m_progressTimer, &QTimer::timeout, this, &RemoteOutputSession::tickProgress);
    m_volumeTimer.setSingleShot(true);
    m_volumeTimer.setInterval(160);
    connect(&m_volumeTimer, &QTimer::timeout, this, [this] {
        if (active())
            issue("volume", {{"volume", m_requestedVolume}});
    });
    m_deadline.setSingleShot(true);
    connect(&m_deadline, &QTimer::timeout, this, [this] { abort(tr("投放设备响应超时")); });
}
void RemoteOutputSession::setNetwork(NetworkPreferences *network)
{
    disconnect(m_rejection);
    m_network = network;
    if (network)
        m_rejection =
            connect(network, &NetworkPreferences::mediaRequestRejected, this,
                    [this](const QString &token, int code) {
                        if (active() && !m_lease.isEmpty() && token == m_lease.path().mid(1) &&
                            (code == 401 || code == 403 || code == 410)) {
                            release();
                            emit sourceExpired();
                        }
                    });
}
void RemoteOutputSession::issue(const QString &action, QVariantMap args)
{
    args.insert("action", action);
    args.insert("device", m_id);
    args.insert("session", m_session);
    args.insert("generation", QString::number(m_generation));
    // A provider may synchronously retire itself. Do not expose a half-applied model update.
    const auto send = m_send;
    if (send)
        send(args);
}
void RemoteOutputSession::start(const QString &owner, const QVariantMap &device, Send send)
{
    m_send = std::move(send);
    m_owner = owner;
    m_session = QUuid::createUuid().toString(QUuid::Id128);
    m_id = device.value("id").toString();
    m_receiver = QHostAddress(device.value("address").toString());
    m_preferDirect = device.value("direct").toBool();
    m_mode = device.value("seek", "none").toString();
    m_limit = device.value("maxQuality", 6).toInt();
    m_deadline.start(20000);
    issue("connect");
}
void RemoteOutputSession::release()
{
    ++m_generation;
    stopProgress();
    m_deadline.stop();
    m_ready = false;
    if (m_network && !m_lease.isEmpty())
        m_network->releaseMedia(m_lease);
    m_lease = QUrl();
}
void RemoteOutputSession::close()
{
    if (!selected())
        return;
    release();
    m_volumeTimer.stop();
    m_volumeGuard.invalidate();
    m_requestedVolume = -1;
    m_connected = m_playing = false;
    m_owner.clear();
    m_directUrl.clear();
    m_source = QUrl();
    issue("disconnect");
    m_send = {};
    m_session.clear();
}
void RemoteOutputSession::abort(const QString &message)
{
    stopProgress();
    if (selected())
        emit failed(message);
}
void RemoteOutputSession::publish(QJsonObject event)
{
    event.insert("track_seq", double(m_sequence));
    emit outputEvent(event);
}
void RemoteOutputSession::stopProgress()
{
    m_progressTimer.stop();
    m_sampleAge.invalidate();
    m_sampleMs = -1;
}
void RemoteOutputSession::sampleProgress(qint64 position, bool playing)
{
    const auto previous = m_sampleMs;
    // Repeated samples can mean the receiver is buffering. Hold the last
    // displayed position instead of running ahead on each identical report.
    if (playing && position == previous) {
        m_progressTimer.stop();
        return;
    }
    const auto age = m_sampleAge.isValid() ? m_sampleAge.elapsed() : 0;
    // Leave frequent samples alone. Ease sub-second network jitter away over
    // the next two seconds without hiding an external seek or a real stall.
    const auto projected = previous + age + m_correctionMs * qMax<qint64>(0, 2000 - age) / 2000;
    const bool smooth = playing && age >= 500 && age <= 5000 && m_progressTimer.isActive() &&
                        position > previous && qAbs(projected - position) <= 1000;
    m_displayMs = smooth ? projected : position;
    if (m_duration > 0)
        m_displayMs = qMin(m_displayMs, m_duration);
    stopProgress();
    if (playing && (m_duration <= 0 || m_displayMs < m_duration)) {
        m_sampleMs = position;
        m_correctionMs = m_displayMs - position;
        m_sampleAge.start();
        m_progressTimer.start();
    }
    publish({{"event", "time-update"}, {"time", double(m_displayMs) / 1000.}});
}
void RemoteOutputSession::tickProgress()
{
    // A local tick is neither a provider heartbeat nor an EOF indication.
    // Allow one slow poll, then wait for a fresh device sample.
    if (!m_sampleAge.isValid() || !m_progressTimer.isActive())
        return;
    const auto age = m_sampleAge.elapsed();
    if (age > 5000) {
        m_progressTimer.stop();
        return;
    }
    const auto drift = m_correctionMs * qMax<qint64>(0, 2000 - age) / 2000;
    m_displayMs = m_sampleMs + age + drift;
    if (m_duration > 0 && m_displayMs >= m_duration) {
        m_displayMs = m_duration;
        m_progressTimer.stop();
    }
    publish({{"event", "time-update"}, {"time", double(m_displayMs) / 1000.}});
}
bool RemoteOutputSession::acceptsDirect(const QString &source)
{
    const QUrl url(source, QUrl::StrictMode);
    const int port = url.scheme() == "https" ? 443 : url.scheme() == "http" ? 80 : 0;
    return port && url.isValid() && url.host().endsWith(".kugou.com") &&
           !url.authority().contains('@') && url.port(port) == port;
}
void RemoteOutputSession::load(const QString &source, const PlaybackTrack &track, quint64 sequence,
                               bool catalog)
{
    // Preserve the exact signed path and query. Never rewrite the protocol or
    // expose a local, substituted or non-catalog URL to a direct provider.
    m_directUrl = m_preferDirect && catalog && acceptsDirect(source) ? source : QString();
    m_source = QUrl(source);
    if (m_source.scheme().isEmpty() || QDir::isAbsolutePath(source))
        m_source = QUrl::fromLocalFile(source);
    m_sequence = sequence;
    m_duration = track.durationMs;
    m_playing = false;
    deliver(0, false);
}
void RemoteOutputSession::deliver(qint64 position, bool seeking)
{
    release();
    m_ended = false;
    const auto generation = m_generation;
    const QPointer<NetworkPreferences> network(m_network);
    auto ready = [self = QPointer(this), generation, network, position,
                  seeking](QUrl url, const QString &error) {
        if (!self || self->m_generation != generation || !self->active()) {
            if (network && !url.isEmpty())
                network->releaseMedia(url);
            return;
        }
        if (!error.isEmpty()) {
            self->abort(error);
            return;
        }
        if (self->m_directUrl.isEmpty())
            self->m_lease = url;
        const auto link =
            self->m_directUrl.isEmpty() ? url.toString(QUrl::FullyEncoded) : self->m_directUrl;
        self->m_deadline.start(30000);
        self->issue(seeking ? "seek" : "load", {{"url", link},
                                                {"durationMs", self->m_duration},
                                                {"positionMs", position},
                                                {"playing", self->m_playing}});
    };
    if (!m_directUrl.isEmpty()) {
        ready(m_source, {});
    } else if (m_receiver.isNull()) {
        abort(tr("当前音源需要局域网中转，请在插件设置中填写接收设备的 IP 地址"));
    } else if (network) {
        const double fraction =
            m_duration > 0 ? qBound(0., double(position) / m_duration, .999999) : 0.;
        network->registerCastMedia(m_source, m_receiver, std::move(ready), true, fraction);
    } else
        abort(tr("投放网络服务不可用"));
}
void RemoteOutputSession::transport(const QString &action)
{
    if (!active())
        return;
    if (action == "stop") {
        release();
        m_directUrl.clear();
        m_source = QUrl();
        m_playing = false;
    } else {
        stopProgress();
        m_playing = action == "play";
        if (!m_ready)
            return;
        m_deadline.start(30000);
    }
    issue(action);
}
void RemoteOutputSession::volume(double value)
{
    if (!active())
        return;
    m_requestedVolume = qBound(0, qRound(value), 100);
    m_volumeGuard.start();
    m_volumeTimer.start();
}
void RemoteOutputSession::seek(qint64 position)
{
    if (!active() || !seekable() || m_source.isEmpty() || position < 0)
        return;
    if (m_mode == "relay") {
        if (m_duration > 0)
            deliver(qMin(position, m_duration), true);
    } else {
        ++m_generation;
        stopProgress();
        m_deadline.start(30000);
        issue("seek", {{"positionMs", position}});
    }
}
bool RemoteOutputSession::report(const QString &owner, const QVariantMap &event)
{
    if (!matches(owner, event))
        return false;
    const auto kind = event.value("event").toString();
    const auto volume = event.value("volume", -1).toInt();
    if (kind == "error" || kind == "disconnected") {
        abort(event.value("message", tr("投放连接已断开")).toString().simplified().left(180));
        return true;
    }
    if (!active()) {
        if (kind != "connected")
            return false;
        m_connected = true;
        m_deadline.stop();
        emit connected(volume >= 0 && volume <= 100 ? volume : -1);
        return true;
    }
    if (kind == "volume" && volume >= 0 && volume <= 100) {
        if (m_volumeGuard.isValid() && m_volumeGuard.elapsed() < 4000 &&
            m_requestedVolume != volume)
            return false;
        emit volumeSettled(volume);
        return true;
    }
    if (m_source.isEmpty() || m_ended)
        return false;
    if (kind == "stopped" && m_ready && !m_playing && m_mode == "relay" && seekable()) {
        const auto target = event.value("positionMs", -1).toLongLong();
        if (target <= 0 || target >= m_duration)
            return false;
        deliver(target, true);
        return true;
    }
    if (kind == "ready" && !m_ready) {
        m_ready = true;
        m_deadline.stop();
        publish({{"event", "file-loaded"},
                 {"seq", double(m_sequence)},
                 {"capabilities", QJsonObject{{"seekable", seekable()}}}});
        return true;
    }
    if (kind == "ended" && m_ready && m_playing) {
        stopProgress();
        m_ended = true;
        m_deadline.stop();
        publish({{"event", "playback-end"}, {"reason", "eof"}});
        return true;
    }
    if (kind != "state" && kind != "seeked")
        return false;
    const auto position = event.value("positionMs", -1).toLongLong();
    const bool validPosition = position >= 0 && position <= 86400000;
    if (kind == "seeked") {
        stopProgress();
        m_ready = true;
        const auto gen = m_generation;
        if (validPosition)
            publish({{"event", "seeked"}, {"time", double(position) / 1000.}});
        if (gen == m_generation) {
            m_deadline.start(30000);
            issue(m_playing ? "play" : "pause");
        }
        return true;
    }
    if (!m_ready || event.value("playing").metaType().id() != QMetaType::Bool)
        return false;
    const bool playing = event.value("playing").toBool();
    const auto gen = m_generation;
    m_deadline.start(30000);
    m_playing = playing;
    if (validPosition)
        sampleProgress(position, playing);
    else if (!playing)
        stopProgress();
    if (gen == m_generation && m_playing == playing)
        publish({{"event", "state-change"},
                 {"state", QJsonObject{{"playing", playing}, {"paused", !playing}}}});
    return true;
}
} // namespace EchoMusic
