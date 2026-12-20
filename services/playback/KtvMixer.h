#pragma once
#include "PlaybackSourceRequest.h"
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
    void loaded();
    bool recover();
signals:
    void changed();
    void balanceChanged();

private:
    friend class PlaybackServiceTestAccess;
    void fail(const QString &message);
    void prepareOriginal();
    void resolve(bool vocal);
    void start(const QString &vocal, int accompanimentTrack, int vocalTrack);
    bool current() const;
    void apply();
    PlaybackService &m_player;
    PlaybackSourceRequest m_request;
    quint64 m_sequence = 0, m_probe = 0;
    bool m_active = false, m_pending = false, m_vocal = false, m_waitingForOriginal = false;
    double m_balance = 0;
    QString m_backing, m_error;
};
} // namespace EchoMusic
