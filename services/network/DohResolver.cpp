#include "DohResolver.h"
#include "ApiClient.h"
#include "NetworkConfiguration.h"
#include <QDeadlineTimer>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace EchoMusic
{
struct DohResolver::Pending
{
    QHash<QObject *, Completion> consumers;
    QList<QPointer<QNetworkReply>> replies;
    QList<DohProtocol::Answer> answers;
    struct Race
    {
        QDeadlineTimer deadline{5000};
        QList<QPointer<QNetworkReply>> attempts;
        int active = 0;
        bool settled = false;
    };
    Race primary, ipv6;
    Race &race(quint16 type)
    {
        return type == 28 ? ipv6 : primary;
    }
    QString host;
    QList<QUrl> endpoints;
    bool ech = false;
    QStringList parallelProviders;
    QString echError;
    quint64 generation;
};
DohResolver::DohResolver(QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), m_network(network)
{
}
DohResolver::~DohResolver()
{
    const auto pending = std::exchange(m_pending, {});
    for (const auto &item : pending) {
        for (auto *ticket : item->consumers.keys())
            delete ticket;
        for (const auto &reply : item->replies)
            if (reply)
                reply->abort();
    }
}
void DohResolver::configure(const QUrl &endpoint)
{
    configureEndpoints(endpoint.isEmpty() ? QList<QUrl>{} : QList<QUrl>{endpoint});
}
void DohResolver::configureEndpoints(const QList<QUrl> &endpoints, const QString &provider)
{
    const auto name = NetworkConfiguration::normalizedDohProvider(provider);
    if (m_endpoints == endpoints && m_provider == name)
        return;
    clear();
    m_endpoints = endpoints;
    m_provider = name;
    m_endpoint = endpoints.value(0);
}
bool DohResolver::privateHost(const QString &host)
{
    if (!host.contains('.'))
        return true;
    for (const auto suffix : {".local", ".localdomain", ".lan", ".home.arpa", ".internal", ".home",
                              ".corp", ".intranet", ".private"})
        if (host.endsWith(QLatin1StringView(suffix)))
            return true;
    return false;
}
void DohResolver::clear()
{
    ++m_generation;
    m_cache.clear();
    const auto pending = std::exchange(m_pending, {});
    for (const auto &item : pending) {
        for (const auto &reply : item->replies)
            if (reply)
                reply->abort();
        const auto consumers = std::exchange(item->consumers, {});
        for (auto it = consumers.cbegin(); it != consumers.cend(); ++it) {
            --m_consumers;
            QTimer::singleShot(0, it.key(),
                               [owner = QPointer(this), ticket = it.key(), complete = it.value()] {
                                   ticket->deleteLater();
                                   if (owner)
                                       complete({{}, 0, QStringLiteral("DNS 配置已变更，请重试")});
                               });
        }
    }
}
QObject *DohResolver::lookup(const QString &raw, QObject *context, Completion complete,
                             bool bootstrap)
{
    return resolve(DohProtocol::normalizedHost(raw), context, std::move(complete), bootstrap, false,
                   false);
}
QObject *DohResolver::lookupEch(const QString &raw, QObject *context, Completion complete,
                                bool refresh)
{
    return resolve(DohProtocol::normalizedHost(raw), context, std::move(complete), false, true,
                   refresh);
}
QObject *DohResolver::resolve(QString host, QObject *context, Completion complete, bool bootstrap,
                              bool ech, bool refresh)
{
    auto *ticket = new QObject(context);
    const auto deliver = [owner = QPointer(this), generation = m_generation, ticket,
                          complete](DohProtocol::Answer result) {
        QTimer::singleShot(0, ticket, [owner, generation, ticket, complete, result] {
            ticket->deleteLater();
            if (!owner)
                return;
            complete(generation == owner->m_generation
                         ? result
                         : DohProtocol::Answer{{}, 0, QStringLiteral("DNS 配置已变更，请重试")});
        });
    };
    const QHostAddress literal(host);
    if (ech && (!literal.isNull() || privateHost(host) || host.endsWith(".localhost"))) {
        deliver({{}, 0, QStringLiteral("ECH 仅支持公共域名")});
        return ticket;
    }
    if (!literal.isNull()) {
        deliver({{literal}, 0, {}});
        return ticket;
    }
    if (host == "localhost" || host.endsWith(".localhost")) {
        deliver({{QHostAddress::LocalHost, QHostAddress::LocalHostIPv6}, 0, {}});
        return ticket;
    }
    if (host.isEmpty()) {
        deliver({{}, 0, QStringLiteral("DNS 域名无效")});
        return ticket;
    }
    if (!ech && (m_endpoint.isEmpty() || bootstrap || privateHost(host))) {
        const auto id = QHostInfo::lookupHost(host, ticket, [deliver](const QHostInfo &result) {
            deliver({result.addresses(), 0,
                     result.error() == QHostInfo::NoError ? QString() : result.errorString()});
        });
        connect(ticket, &QObject::destroyed, this, [id] { QHostInfo::abortHostLookup(id); });
        return ticket;
    }
    const auto key = ech ? "https:" + host : host;
    if (refresh)
        m_cache.remove(key);
    if (auto cached = m_cache.lookup(key)) {
        cached->fromCache = true;
        deliver(*cached);
        return ticket;
    }
    if (m_consumers >= 512 || (!m_pending.contains(key) && m_pending.size() >= 128)) {
        deliver({{}, 0, QStringLiteral("DNS 解析请求过多")});
        return ticket;
    }
    auto pending = m_pending.value(key);
    const bool start = !pending;
    if (start) {
        pending = std::make_shared<Pending>();
        pending->generation = m_generation;
        pending->host = host;
        pending->ech = ech;
        pending->endpoints = m_endpoints;
        if (ech && pending->endpoints.isEmpty()) {
            // Only the HTTPS record goes to these providers, once each. A/AAAA
            // stay on the system resolver, including DoH server bootstrap.
            for (const auto *provider : {"alidns", "dnspod", "cloudflare"}) {
                NetworkConfiguration defaults;
                defaults.dohProvider = provider;
                pending->parallelProviders.append(defaults.dohProvider);
                pending->endpoints.append(defaults.dohEndpoint());
            }
        }
        m_pending.insert(key, pending);
    }
    ++m_consumers;
    pending->consumers.insert(ticket, std::move(complete));
    connect(ticket, &QObject::destroyed, this, [this, key, weak = std::weak_ptr(pending), ticket] {
        const auto item = weak.lock();
        if (!item || !item->consumers.remove(ticket))
            return;
        --m_consumers;
        if (item->consumers.isEmpty() && m_pending.value(key) == item) {
            m_pending.remove(key);
            for (const auto &reply : item->replies)
                if (reply)
                    reply->abort();
        }
    });
    if (start) {
        if (ech) {
            const auto count =
                pending->parallelProviders.isEmpty() ? 1 : pending->parallelProviders.size();
            for (qsizetype i = 0; i < count; ++i)
                query(key, DohProtocol::Https, pending);
        } else {
            query(key, 1, pending);
            query(key, 28, pending);
        }
    }
    return ticket;
}
void DohResolver::query(const QString &key, quint16 type, const std::shared_ptr<Pending> &pending)
{
    const auto question =
        DohProtocol::query(pending->host, type, quint16(QRandomGenerator::global()->generate()));
    if (question.isEmpty()) {
        pending->answers.append({{}, 0, QStringLiteral("DNS 域名无效")});
        finished(key, pending);
        return;
    }
    auto &race = pending->race(type);
    if (race.settled || race.attempts.size() >= pending->endpoints.size() ||
        m_pending.value(key) != pending)
        return;
    const int index = race.attempts.size();
    QNetworkRequest request(pending->endpoints.at(index));
    request.setRawHeader("Accept", "application/dns-message");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/dns-message");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    auto *reply = m_network.post(request, question);
    reply->setReadBufferSize(65537);
    pending->replies.append(reply);
    race.attempts.append(reply);
    ++race.active;
    // A slow address must not consume the full deadline before its siblings start.
    if (pending->parallelProviders.isEmpty() && index + 1 < pending->endpoints.size())
        QTimer::singleShot(250, this, [this, key, type, pending, index] {
            const auto &current = pending->race(type);
            if (current.attempts.size() == index + 1 && !current.settled &&
                !current.deadline.hasExpired())
                query(key, type, pending);
        });
    auto bytes = std::make_shared<QByteArray>();
    auto failed = std::make_shared<QString>();
    auto *deadline = new QTimer(reply);
    deadline->setSingleShot(true);
    connect(deadline, &QTimer::timeout, reply, [reply, failed] {
        *failed = QStringLiteral("DoH 查询超时");
        reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, reply, [reply, bytes, failed] {
        bytes->append(reply->read(65537 - bytes->size()));
        if (bytes->size() > 65536 || reply->bytesAvailable()) {
            *failed = QStringLiteral("DoH 响应过大");
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, bytes, failed, question, key, pending, deadline, type, index] {
                deadline->stop();
                reply->deleteLater();
                if (pending->generation != m_generation || m_pending.value(key) != pending)
                    return;
                auto &current = pending->race(type);
                if (current.settled)
                    return;
                --current.active;
                if (reply->isOpen())
                    bytes->append(reply->read(65537 - bytes->size()));
                DohProtocol::Answer answer;
                const auto status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (!failed->isEmpty())
                    answer.error = *failed;
                else if (bytes->size() > 65536 || reply->bytesAvailable())
                    answer.error = QStringLiteral("DoH 响应过大");
                else if (!status && reply->error() != QNetworkReply::NoError)
                    answer.error =
                        QStringLiteral("DoH 请求失败（网络错误 %1）").arg(int(reply->error()));
                else if (status != 200)
                    answer.error = QStringLiteral("DoH 服务器返回 HTTP %1").arg(status);
                else if (reply->error() != QNetworkReply::NoError)
                    answer.error =
                        QStringLiteral("DoH 请求失败（网络错误 %1）").arg(int(reply->error()));
                else if (reply->header(QNetworkRequest::ContentTypeHeader)
                             .toString()
                             .section(';', 0, 0)
                             .trimmed()
                             .compare("application/dns-message", Qt::CaseInsensitive))
                    answer.error = QStringLiteral("DoH 响应类型无效");
                else
                    answer = DohProtocol::parse(*bytes, question);
                if (pending->ech && !answer.echConfig.isEmpty() &&
                    !ApiClient::supportsEchConfig(answer.echConfig)) {
                    answer.echConfig.clear();
                    answer.error = QStringLiteral("DNS 返回的 ECH 配置无效或不受支持");
                }
                // Empty HTTPS records cannot beat a usable config. Cache a
                // negative only if every response was a valid negative.
                if (!answer.error.isEmpty() || (pending->ech && answer.echConfig.isEmpty())) {
                    if (pending->ech && !answer.error.isEmpty())
                        pending->echError = answer.error;
                    if (current.attempts.size() < pending->endpoints.size() &&
                        !current.deadline.hasExpired()) {
                        query(key, type, pending);
                        return;
                    }
                    if (current.active > 0)
                        return;
                    if (pending->ech)
                        answer.error = pending->echError;
                }
                if (!answer.echConfig.isEmpty())
                    answer.echProvider = pending->parallelProviders.value(index, m_provider);
                current.settled = true;
                for (const auto &other : std::as_const(current.attempts))
                    if (other && other != reply && !other->isFinished())
                        other->abort();
                pending->answers.append(answer);
                finished(key, pending);
            });
    deadline->start(int(race.deadline.remainingTime()));
}
void DohResolver::finished(const QString &key, const std::shared_ptr<Pending> &pending)
{
    if (pending->answers.size() != (pending->ech ? 1 : 2) || m_pending.value(key) != pending)
        return;
    m_pending.remove(key);
    DohProtocol::Answer result;
    result.ttlSeconds = 3600;
    QString error;
    for (const auto &answer : pending->answers) {
        if (!answer.error.isEmpty()) {
            if (error.isEmpty())
                error = answer.error;
            continue;
        }
        if (pending->ech) {
            result.echConfig = answer.echConfig;
            result.echProvider = answer.echProvider;
        }
        result.ttlSeconds = std::min(result.ttlSeconds, answer.ttlSeconds);
        for (const auto &address : answer.addresses)
            if (!result.addresses.contains(address))
                result.addresses.append(address);
    }
    // Preserve A-before-AAAA order regardless of reply completion order, while
    // retaining both families for the socket's address fallback.
    std::stable_sort(result.addresses.begin(), result.addresses.end(),
                     [](const QHostAddress &a, const QHostAddress &b) {
                         return a.protocol() == QAbstractSocket::IPv4Protocol &&
                                b.protocol() != QAbstractSocket::IPv4Protocol;
                     });
    // A usable family survives failure of the other. Only two valid empty
    // responses are negative-cached; transport/server failures never are.
    if (result.addresses.isEmpty())
        result.error = error;
    if (result.error.isEmpty())
        m_cache.insert(key, result, qint64(result.ttlSeconds) * 1000,
                       quint64(256 + key.size() * 2 + result.addresses.size() * 64 +
                               result.echConfig.size() + result.echProvider.size() * 2));
    const auto consumers = std::exchange(pending->consumers, {});
    for (auto it = consumers.cbegin(); it != consumers.cend(); ++it) {
        --m_consumers;
        QTimer::singleShot(
            0, it.key(),
            [owner = QPointer(this), generation = pending->generation, ticket = it.key(),
             complete = it.value(), result] {
                ticket->deleteLater();
                if (owner)
                    complete(
                        generation == owner->m_generation
                            ? result
                            : DohProtocol::Answer{{}, 0, QStringLiteral("DNS 配置已变更，请重试")});
            });
    }
}
} // namespace EchoMusic
