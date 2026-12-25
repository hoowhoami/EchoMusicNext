#pragma once
#include <QHostAddress>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QUrl>
#include <QVariantMap>
#include <functional>

namespace EchoMusic
{
class NetworkPreferences;
struct PlaybackTrack;
/// One output session, regardless of the number of providers. The provider only
/// sees a leased relay URL (or a separately authorized public stream).
class RemoteOutputSession final : public QObject
{
    Q_OBJECT
public:
    using Send = std::function<void(const QVariantMap &)>;
    explicit RemoteOutputSession(QObject *parent);
    void setNetwork(NetworkPreferences *);
    void start(const QString &owner, const QVariantMap &device, Send);
    void close();
    bool prefersDirect() const
    {
        return active() && m_preferDirect;
    }
    static bool acceptsDirect(const QString &source);
    void load(const QString &, const PlaybackTrack &, quint64 sequence, bool catalog);
    void transport(const QString &action);
    void volume(double value);
    void seek(qint64 position);
    bool report(const QString &owner, const QVariantMap &event);
    bool matches(const QString &owner, const QVariantMap &message) const
    {
        return selected() && m_owner == owner && message.value("session").toString() == m_session &&
               message.value("generation").toString() == QString::number(m_generation);
    }
    bool active() const
    {
        return m_connected;
    }
    bool selected() const
    {
        return !m_owner.isEmpty();
    }
    bool seekable() const
    {
        return m_mode == "native" || (m_mode == "relay" && m_directUrl.isEmpty());
    }
    int qualityLimit() const
    {
        return active() ? m_limit : 6;
    }
    void setQualityLimit(int limit)
    {
        m_limit = limit;
    }
    QString owner() const
    {
        return m_owner;
    }
signals:
    void connected(int volume);
    void failed(const QString &message);
    void volumeSettled(int volume);
    void outputEvent(const QJsonObject &event);
    void sourceExpired();

private:
    void issue(const QString &, QVariantMap args = {});
    void publish(QJsonObject event);
    void release();
    void stopProgress();
    void sampleProgress(qint64 position, bool playing);
    void tickProgress();
    void deliver(qint64 position, bool seeking);
    void abort(const QString &);
    QPointer<NetworkPreferences> m_network;
    QMetaObject::Connection m_rejection;
    QTimer m_deadline, m_volumeTimer, m_progressTimer;
    QElapsedTimer m_sampleAge;
    qint64 m_sampleMs = -1, m_displayMs = 0, m_correctionMs = 0;
    QElapsedTimer m_volumeGuard;
    int m_requestedVolume = -1;
    QString m_owner, m_id, m_session, m_mode, m_directUrl;
    Send m_send;
    QUrl m_source, m_lease;
    QHostAddress m_receiver;
    quint64 m_generation = 0, m_sequence = 0;
    qint64 m_duration = 0;
    int m_limit = 6;
    bool m_connected = false, m_preferDirect = false, m_ready = false, m_ended = false,
         m_playing = false;
};
} // namespace EchoMusic
