#include "TracedNetworkAccess.h"
#include <QHash>
#include <QMutex>
#include <QNetworkProxy>
#include <QUuid>

namespace EchoMusic
{
namespace
{
constexpr auto traceHeader = "x-echo-local-route";
QMutex mutex;
QHash<QByteArray, QHash<QString, QString>> routes;

QString authority(const QUrl &url)
{
    return url.host().toLower() + ':' +
           QString::number(url.port(url.scheme() == "https" ? 443 : 80));
}
QString routeName(NetworkProxyEndpoint::Kind kind)
{
    using Kind = NetworkProxyEndpoint::Kind;
    switch (kind) {
    case Kind::Direct:
        return QStringLiteral("direct");
    case Kind::Http:
        return QStringLiteral("http");
    case Kind::Https:
        return QStringLiteral("https");
    case Kind::Socks4:
        return QStringLiteral("socks4");
    case Kind::Socks5:
        return QStringLiteral("socks5");
    }
    return QStringLiteral("unknown");
}
} // namespace

TracedNetworkAccess::TracedNetworkAccess(const QUrl &bridge)
{
    if (bridge.host() != "127.0.0.1" || bridge.port() <= 0)
        return;
    m_tag = QUuid::createUuid().toByteArray(QUuid::Id128);
    QNetworkProxy proxy(QNetworkProxy::HttpProxy, bridge.host(), quint16(bridge.port()));
    // Proxy-only header. Do not put a tracking value on the origin request.
    proxy.setRawHeader(traceHeader, m_tag);
    setProxy(proxy);
    QMutexLocker lock(&mutex);
    routes.insert(m_tag, {});
}
TracedNetworkAccess::~TracedNetworkAccess()
{
    QMutexLocker lock(&mutex);
    routes.remove(m_tag);
}
QString TracedNetworkAccess::route(const QUrl &destination) const
{
    QMutexLocker lock(&mutex);
    return routes.value(m_tag).value(authority(destination), QStringLiteral("unknown"));
}
QByteArray TracedNetworkAccess::takeTag(QByteArray &header, const QUrl &destination)
{
    // Consume the local header before the relay or proxy authentication adapter.
    // Header names are case insensitive, including on different Qt backends.
    QByteArray tag;
    auto start = header.indexOf("\r\n") + 2;
    while (start < header.size()) {
        const auto end = header.indexOf("\r\n", start);
        if (end <= start)
            break;
        const auto line = QByteArrayView(header).sliced(start, end - start);
        const auto colon = line.indexOf(':');
        if (colon < 0 || line.first(colon).compare(traceHeader, Qt::CaseInsensitive) != 0) {
            start = end + 2;
            continue;
        }
        const auto value = line.sliced(colon + 1).trimmed();
        if (value.size() == 32)
            tag = value.toByteArray();
        header.remove(start, end + 2 - start);
    }
    if (tag.isEmpty())
        return {};
    // A new tunnel may fail before resolution. Don't reuse a previous selection.
    QMutexLocker lock(&mutex);
    auto it = routes.find(tag);
    if (it == routes.end())
        return {};
    it->remove(authority(destination));
    return tag;
}
void TracedNetworkAccess::selected(const QByteArray &tag, const QUrl &destination,
                                   NetworkProxyEndpoint::Kind kind)
{
    if (tag.isEmpty())
        return;
    QMutexLocker lock(&mutex);
    auto it = routes.find(tag);
    if (it == routes.end())
        return;
    if (it->size() >= 64)
        it->clear();
    it->insert(authority(destination), routeName(kind));
}
} // namespace EchoMusic
