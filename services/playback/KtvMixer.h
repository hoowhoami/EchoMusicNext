#pragma once
#include "PlaybackSourceRequest.h"
#include <QCache>
#include <QDeadlineTimer>
#include <QTimer>
#include <functional>
namespace EchoMusic
{
class PlaybackService;
// KTV owns only the three-lane session it assembled. Other host-loaded
// sources have no implied stem order and must never be relabelled or muted.
class KtvMixer final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(double balance READ balance WRITE setBalance NOTIFY balanceChanged)
public:
    explicit KtvMixer(PlaybackService &playback);
    bool active() const
    {
        return m_active;
    }
    bool pending() const
    {
        return m_pending;
    }
    QString error() const
    {
        return m_error;
    }
    double balance() const
    {
        return m_balance;
    }
    void setBalance(double balance);
    Q_INVOKABLE void setEnabled(bool enabled);
    Q_INVOKABLE void selectPreset(int balance);
    void reset();
    void originalReady();
    void seeking();
    void attached(const QJsonObject &event);
    void releaseIdle();
    void disablePreference();
    void prepareNext(const PlaybackTrack &track, ApiClient::PlaybackQuality quality,
                     const QJsonObject &privileges, const QString &original,
                     std::function<void(QByteArray)> done);
    void cancelNext();
    void adopted(quint64 sequence);
    bool warm() const
    {
        return m_idle.isActive();
    }

signals:
    void changed();
    void balanceChanged();

private:
    friend class PlaybackServiceTestAccess;
    void fail(const QString &message);
    void prepareOriginal();
    void resolve(bool vocal);
    void fetch(const PlaybackTrack &track, ApiClient::PlaybackQuality quality,
               const QJsonObject &privileges, const QString &original);
    void cancelFetch();
    void unavailable(const QString &message);
    void submit(const QByteArray &pair, int timeoutMs = 15000);
    void probeBacking();
    bool eligible() const;
    struct Entry
    {
        QByteArray pair;
        QDeadlineTimer expiry;
        int timeoutMs;
    };
    QCache<QString, Entry> m_cache{16};
    QTimer m_idle, m_deadline, m_save;
    PlaybackTrack m_target;
    ApiClient::PlaybackQuality m_quality{};
    QJsonObject m_privileges;
    QString m_original, m_key;
    std::function<void(QByteArray)> m_next;
    quint64 m_revision = 0, m_session = 0;
    bool m_enabled = false, m_attaching = false;
    void start(const QStringList &vocal, int accompanimentTrack, int vocalTrack);
    bool current() const;
    void apply();
    void activate();
    PlaybackService &m_player;
    PlaybackSourceRequest m_request;
    quint64 m_sequence = 0, m_probe = 0;
    bool m_active = false, m_pending = false, m_vocal = false, m_waitingForOriginal = false;
    double m_balance = 0;
    QStringList m_backing;
    QString m_error;
};
} // namespace EchoMusic
