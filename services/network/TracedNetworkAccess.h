#pragma once
#include "NetworkConfiguration.h"
#include <QNetworkAccessManager>

namespace EchoMusic
{
// A sequential batch shares a Qt connection pool. The loopback bridge records
// the last selected route per authority, including tunnels reused after redirects.
class TracedNetworkAccess final : public QNetworkAccessManager
{
public:
    explicit TracedNetworkAccess(const QUrl &bridge);
    ~TracedNetworkAccess() override;
    QString route(const QUrl &destination) const;
    static QByteArray takeTag(QByteArray &header, const QUrl &destination);
    static void selected(const QByteArray &tag, const QUrl &destination,
                         NetworkProxyEndpoint::Kind kind);

private:
    QByteArray m_tag;
};
} // namespace EchoMusic
