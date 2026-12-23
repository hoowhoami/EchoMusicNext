#pragma once
#include "SettingsStore.h"
#include "PlaybackNetwork.h"
#include <QFutureWatcher>
#include <QJsonObject>
#include <QTimer>
#include <functional>

namespace EchoMusic
{
/// Network names are for display only. Playback attempts use the digest,
/// and signed URLs live only with their source request.
class DomainAffinity final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY enabledChanged)
    Q_PROPERTY(QVariantList networks READ networks NOTIFY scoresChanged)
    Q_PROPERTY(QVariantMap currentNetwork READ currentNetwork NOTIFY currentNetworkChanged)
public:
    using Reader = std::function<PlaybackNetwork::Identity()>;
    explicit DomainAffinity(SettingsStore &settings, QObject *parent, Reader reader = {});
    bool enabled() const
    {
        return m_enabled;
    }
    Q_INVOKABLE bool setEnabled(bool enabled);
    Q_INVOKABLE QString permission() const;
    Q_INVOKABLE void requestPermission();
    Q_INVOKABLE bool openSettings();
    QVariantList networks() const;
    QVariantMap currentNetwork() const;
    Q_INVOKABLE void refreshNetwork();
    Q_INVOKABLE bool resetScores();

    struct Network
    {
        bool ready = false;
        QString key;
    };
    using Probe = std::shared_ptr<Network>;
    struct Candidates
    {
        Probe network;
        QStringList urls;
    };
    struct Attempt
    {
        Probe network;
        QString domain;
        bool succeeded = false, failed = false;
    };
    Probe prefetch();
    /// Ranking is optional. The caller owns the wait and cancels it with its request.
    bool shouldWait(const Candidates &source) const;
    void rank(const Candidates &source, QJsonObject &payload) const;
    static Attempt begin(const Candidates &source, const QString &url);
    void progress(Attempt &attempt);
    void failure(Attempt &attempt, const QJsonObject &event);
    void cancelPending();

signals:
    void networkReady();
    void currentNetworkChanged();
    void scoresChanged();
    void enabledChanged();

private:
    friend class DomainAffinityTestAccess;
    struct Result
    {
        Probe initial;
        QString domain;
        bool success;
    };
    void observe(Attempt &attempt, bool success);
    void finishProbe(const PlaybackNetwork::Identity &network);
    void record(const QString &key, const QString &domain, bool success);
    SettingsStore &m_settings;
    Reader m_reader;
    QFutureWatcher<PlaybackNetwork::Identity> m_worker;
    QTimer m_deadline;
    Probe m_current;
    QList<Result> m_pending;
    QVariantMap m_scores;
    QVariantMap m_names;
    PlaybackNetwork::Identity m_connected;
    bool m_enabled;
};
} // namespace EchoMusic
