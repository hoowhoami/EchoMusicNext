#pragma once
#include "DohProtocol.h"
#include "ValueCache.h"
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;
namespace EchoMusic
{
/// Single transport-thread DNS owner. HTTPS queries use the existing proxy
/// router; only resolver bootstrap uses system DNS. Explicit DoH never falls back.
class DohResolver final : public QObject
{
public:
    using Completion = std::function<void(DohProtocol::Answer)>;
    explicit DohResolver(QNetworkAccessManager &network, QObject *parent = nullptr);
    ~DohResolver() override;
    void configure(const QUrl &endpoint);
    void configureEndpoints(const QList<QUrl> &endpoints, const QString &provider = "custom");
    static bool privateHost(const QString &normalized);
    void clear();
    /// Caller and context belong to this thread. Destroying the returned ticket
    /// withdraws the consumer and aborts a query when its last consumer leaves.
    QObject *lookup(const QString &host, QObject *context, Completion complete,
                    bool bootstrap = false);
    QObject *lookupEch(const QString &host, QObject *context, Completion complete,
                       bool refresh = false);
    const QUrl &endpoint() const
    {
        return m_endpoint;
    }

private:
    struct Pending;
    QObject *resolve(QString host, QObject *context, Completion complete, bool bootstrap, bool ech,
                     bool refresh);
    void query(const QString &host, quint16 type, const std::shared_ptr<Pending> &pending);
    void finished(const QString &host, const std::shared_ptr<Pending> &pending);
    QNetworkAccessManager &m_network;
    QUrl m_endpoint;
    QList<QUrl> m_endpoints;
    QString m_provider;
    ValueCache<QString, DohProtocol::Answer> m_cache{512, 512 * 1024};
    QHash<QString, std::shared_ptr<Pending>> m_pending;
    quint64 m_generation = 0;
    int m_consumers = 0;
};
} // namespace EchoMusic
