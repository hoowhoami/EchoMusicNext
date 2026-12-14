#include "DohResolver.h"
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
    Race ipv4, ipv6;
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
void DohResolver::configureEndpoints(const QList<QUrl> &endpoints)
{
    if (m_endpoints == endpoints)
        return;
    clear();
    m_endpoints = endpoints;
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
    const auto host = DohProtocol::normalizedHost(raw);
    const QHostAddress literal(host);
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
    if (m_endpoint.isEmpty() || bootstrap || privateHost(host)) {
        const auto id = QHostInfo::lookupHost(host, ticket, [deliver](const QHostInfo &result) {
            deliver({result.addresses(), 0,
                     result.error() == QHostInfo::NoError ? QString() : result.errorString()});
        });
        connect(ticket, &QObject::destroyed, this, [id] { QHostInfo::abortHostLookup(id); });
        return ticket;
    }
    if (const auto cached = m_cache.lookup(host)) {
        deliver(*cached);
        return ticket;
    }
    if (m_consumers >= 512 || (!m_pending.contains(host) && m_pending.size() >= 128)) {
        deliver({{}, 0, QStringLiteral("DNS 解析请求过多")});
        return ticket;
    }
    auto pending = m_pending.value(host);
    const bool start = !pending;
    if (start) {
        pending = std::make_shared<Pending>();
        pending->generation = m_generation;
        m_pending.insert(host, pending);
    }
    ++m_consumers;
    pending->consumers.insert(ticket, std::move(complete));
    connect(ticket, &QObject::destroyed, this, [this, host, weak = std::weak_ptr(pending), ticket] {
        const auto item = weak.lock();
        if (!item || !item->consumers.remove(ticket))
            return;
        --m_consumers;
        if (item->consumers.isEmpty() && m_pending.value(host) == item) {
            m_pending.remove(host);
            for (const auto &reply : item->replies)
                if (reply)
                    reply->abort();
        }
    });
    if (start) {
        query(host, 1, pending);
        query(host, 28, pending);
    }
    return ticket;
}
void DohResolver::query(const QString &host, quint16 type, const std::shared_ptr<Pending> &pending)
{
    const auto question =
        DohProtocol::query(host, type, quint16(QRandomGenerator::global()->generate()));
    if (question.isEmpty()) {
        pending->answers.append({{}, 0, QStringLiteral("DNS 域名无效")});
        finished(host, pending);
        return;
    }
    auto &race = type == 1 ? pending->ipv4 : pending->ipv6;
    if (race.settled || race.attempts.size() >= m_endpoints.size() ||
        m_pending.value(host) != pending)
        return;
    const int index = race.attempts.size();
    QNetworkRequest request(m_endpoints.at(index));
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
    if (index + 1 < m_endpoints.size())
        QTimer::singleShot(250, this, [this, host, type, pending, index] {
            const auto &current = type == 1 ? pending->ipv4 : pending->ipv6;
            if (current.attempts.size() == index + 1 && !current.settled &&
                !current.deadline.hasExpired())
                query(host, type, pending);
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
            [this, reply, bytes, failed, question, host, pending, deadline, type] {
                deadline->stop();
                reply->deleteLater();
                if (pending->generation != m_generation || m_pending.value(host) != pending)
                    return;
                auto &current = type == 1 ? pending->ipv4 : pending->ipv6;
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
                if (!answer.error.isEmpty()) {
                    if (current.attempts.size() < m_endpoints.size() &&
                        !current.deadline.hasExpired()) {
                        query(host, type, pending);
                        return;
                    }
                    if (current.active > 0)
                        return;
                }
                current.settled = true;
                for (const auto &other : std::as_const(current.attempts))
                    if (other && other != reply && !other->isFinished())
                        other->abort();
                pending->answers.append(answer);
                finished(host, pending);
            });
    deadline->start(int(race.deadline.remainingTime()));
}
void DohResolver::finished(const QString &host, const std::shared_ptr<Pending> &pending)
{
    if (pending->answers.size() != 2 || m_pending.value(host) != pending)
        return;
    m_pending.remove(host);
    DohProtocol::Answer result;
    result.ttlSeconds = 3600;
    QString error;
    for (const auto &answer : pending->answers) {
        if (!answer.error.isEmpty()) {
            if (error.isEmpty())
                error = answer.error;
            continue;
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
        m_cache.insert(host, result, qint64(result.ttlSeconds) * 1000,
                       quint64(256 + host.size() * 2 + result.addresses.size() * 64));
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
