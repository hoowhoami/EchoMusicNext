#include "NetworkPreferences.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTimer>
#include <cstring>
#include <utility>

namespace EchoMusic
{
namespace
{
constexpr auto echDiagnosticAttribute = QNetworkRequest::User;
// Preserve the marketplace's existing QNetworkReply lifetime, failure classifier,
// byte budget and shutdown cancellation across both DNS and native TLS work.
class EchReply final : public QNetworkReply
{
public:
    EchReply(NetworkPreferences &preferences, ApiClient &api, NetworkTransport &transport,
             QNetworkAccessManager &network, const QNetworkRequest &request, QByteArray body,
             EchPolicy policy)
        : QNetworkReply(&network), m_api(&api), m_transport(&transport), m_network(network),
          m_body(std::move(body)), m_policy(policy)
    {
        setRequest(request);
        setUrl(request.url());
        setOperation(QNetworkAccessManager::PostOperation);
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        connect(&preferences, &NetworkPreferences::networkRouteChanged, this, &EchReply::abort);
        connect(&transport, &QObject::destroyed, this, &EchReply::abort);
        connect(&api, &ApiClient::closed, this, &EchReply::abort);
        const auto timeout = request.transferTimeout();
        m_deadline.setRemainingTime(timeout > 0 ? qMin(timeout, 30000) : 10000);
        QTimer::singleShot(int(m_deadline.remainingTime()), this, [this] {
            if (m_lookup)
                failLookup(TimeoutError, QStringLiteral("ECH 配置查询超时"));
            else
                finish(TimeoutError, QStringLiteral("ECH request timeout"));
        });
        QTimer::singleShot(0, this, [this] {
            if (isFinished())
                return;
            if (ordinaryFirst())
                postOrdinary();
            else
                lookup(false);
        });
    }
    ~EchReply() override
    {
        cancelPending();
    }
    void abort() override
    {
        finish(OperationCanceledError, QStringLiteral("ECH request cancelled"));
    }
    qint64 bytesAvailable() const override
    {
        return m_bytes.size() - m_position + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char *data, qint64 maximum) override
    {
        const auto count = qMin<qint64>(maximum, m_bytes.size() - m_position);
        if (count <= 0)
            return isFinished() ? -1 : 0;
        std::memcpy(data, m_bytes.constData() + m_position, size_t(count));
        m_position += count;
        return count;
    }

private:
    void failLookup(NetworkError failure, const QString &detail)
    {
        m_diagnostics.lookupFailed = true;
        finish(failure, detail);
    }
    void lookup(bool refresh)
    {
        if (isFinished())
            return;
        if (!m_transport || !m_api || !m_transport->isReady() || url().scheme() != "https" ||
            url().port(443) != 443 || !url().userInfo().isEmpty()) {
            finish(ProtocolInvalidOperationError, QStringLiteral("Invalid ECH transport"));
            return;
        }
        m_diagnostics.lookup = true;
        m_diagnostics.cached = false;
        m_diagnostics.provider.clear();
        m_lookup = new QObject(this);
        m_transport->lookupEch(
            url().host(), m_lookup, refresh, [this, refresh](const DohProtocol::Answer &answer) {
                const auto &config = answer.echConfig;
                const auto &error = answer.error;
                m_diagnostics.provider = answer.echProvider;
                m_diagnostics.cached = answer.fromCache;
                m_lookup->deleteLater();
                m_lookup = nullptr;
                if (isFinished())
                    return;
                if (!error.isEmpty()) {
                    failLookup(HostNotFoundError, error);
                    return;
                }
                if (config.isEmpty()) {
                    if (m_policy == EchPolicy::Automatic && !refresh)
                        return postOrdinary();
                    failLookup(SslHandshakeFailedError,
                               QStringLiteral("DNS 未返回可用的 ECH 配置"));
                    return;
                }
                if (m_deadline.hasExpired()) {
                    failLookup(TimeoutError, QStringLiteral("ECH 配置查询超时"));
                    return;
                }
                if (!m_api || !m_transport)
                    return abort();
                QJsonObject input{
                    {"url", url().toString(QUrl::FullyEncoded)},
                    {"port", m_transport->endpoint().port()},
                    {"timeout_ms", m_deadline.remainingTime()},
                    {"config", QString::fromLatin1(config.toBase64())},
                    {"body_base64", QString::fromLatin1(m_body.toBase64())},
                    {"user_agent", QString::fromLatin1(request().rawHeader("User-Agent"))}};
                if (request().hasRawHeader("Content-Type"))
                    input.insert("content_type",
                                 QString::fromLatin1(request().rawHeader("Content-Type")));
                m_id = m_api->submitEchPost(input, [this, refresh](int status, QByteArray bytes) {
                    m_id = 0;
                    if (isFinished())
                        return;
                    if (!status) {
                        if (!refresh && bytes == "rejected")
                            return lookup(true);
                        const auto code = bytes == "timeout" ? TimeoutError
                                          : bytes == "read"  ? RemoteHostClosedError
                                          : bytes == "limit" ? ProtocolFailure
                                                             : SslHandshakeFailedError;
                        finish(code, "ECH: " + QString::fromLatin1(bytes));
                        return;
                    }
                    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
                    m_bytes = std::move(bytes);
                    finish(NoError, {});
                });
                if (m_id)
                    ++m_diagnostics.attempts;
                else
                    finish(UnknownNetworkError, QStringLiteral("ECH transport unavailable"));
            });
    }
    bool ordinaryFirst() const
    {
        return m_policy == EchPolicy::OnConnectionFailure ||
               m_policy == EchPolicy::OnConnectionFailureReadOnly;
    }
    bool canRetryWithEch(const QNetworkReply &reply) const
    {
        if (!ordinaryFirst() || m_deadline.hasExpired() || m_certificateError ||
            reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid() ||
            reply.bytesAvailable())
            return false;
        switch (reply.error()) {
        case ConnectionRefusedError:
        case RemoteHostClosedError:
        case TimeoutError:
        case TemporaryNetworkFailureError:
        case SslHandshakeFailedError:
            break;
        default:
            return false;
        }
        // Only a read-only query can tolerate an ambiguous disconnect. For a
        // write require a new connection that failed before TLS or HTTP delivery.
        return m_policy == EchPolicy::OnConnectionFailureReadOnly ||
               (m_connecting && !m_mayHaveSent);
    }
    void postOrdinary()
    {
        auto req = request();
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
        if (ordinaryFirst())
            req.setTransferTimeout(qMax(1, int(m_deadline.remainingTime() / 2)));
        m_plain = m_network.post(req, m_body);
        m_plain->setReadBufferSize(1024 * 1024 + 1);
        connect(m_plain, &QNetworkReply::socketStartedConnecting, this,
                [this] { m_connecting = true; });
        connect(m_plain, &QNetworkReply::sslErrors, this, [this] { m_certificateError = true; });
        const auto delivered = [this] { m_mayHaveSent = true; };
        connect(m_plain, &QNetworkReply::encrypted, this, delivered);
        connect(m_plain, &QNetworkReply::requestSent, this, delivered);
        connect(m_plain, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64) {
            if (sent > 0)
                m_mayHaveSent = true;
        });
        connect(m_plain, &QNetworkReply::readyRead, this, [this] {
            if (m_plain->bytesAvailable() > 1024 * 1024)
                finish(ProtocolFailure, QStringLiteral("Response too large"));
        });
        connect(m_plain, &QNetworkReply::finished, this, [this] {
            auto *reply = m_plain.data();
            m_plain = nullptr;
            reply->deleteLater();
            m_diagnostics.plainStatus =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            m_diagnostics.plainError = int(reply->error());
            if (canRetryWithEch(*reply))
                return lookup(false);
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute,
                         reply->attribute(QNetworkRequest::HttpStatusCodeAttribute));
            if (reply->isOpen())
                m_bytes = reply->readAll();
            finish(reply->error(), reply->errorString());
        });
    }
    void cancelPending()
    {
        if (m_api && m_id)
            m_api->cancelEchPost(std::exchange(m_id, 0));
        delete std::exchange(m_lookup, nullptr);
        if (m_plain) {
            m_plain->disconnect(this);
            m_plain->abort();
            m_plain->deleteLater();
            m_plain = nullptr;
        }
    }
    void finish(NetworkError failure, const QString &detail)
    {
        if (isFinished())
            return;
        if (m_plain)
            m_diagnostics.plainError = int(failure);
        setAttribute(echDiagnosticAttribute, QVariant::fromValue(m_diagnostics));
        setFinished(true);
        cancelPending();
        if (failure != NoError) {
            setError(failure, detail);
            emit errorOccurred(failure);
        }
        if (!m_bytes.isEmpty())
            emit readyRead();
        emit finished();
    }

    QPointer<ApiClient> m_api;
    QPointer<NetworkTransport> m_transport;
    QNetworkAccessManager &m_network;
    QObject *m_lookup = nullptr;
    QPointer<QNetworkReply> m_plain;
    bool m_connecting = false;
    bool m_mayHaveSent = false;
    bool m_certificateError = false;
    QDeadlineTimer m_deadline;
    quint64 m_id = 0;
    QByteArray m_body, m_bytes;
    qint64 m_position = 0;
    EchPolicy m_policy;
    EchDiagnostics m_diagnostics;
};
} // namespace

EchDiagnostics NetworkPreferences::echDiagnostics(const QNetworkReply &reply)
{
    const auto value = reply.attribute(echDiagnosticAttribute);
    if (value.canConvert<EchDiagnostics>())
        return value.value<EchDiagnostics>();
    EchDiagnostics ordinary;
    ordinary.plainStatus = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    ordinary.plainError = int(reply.error());
    return ordinary;
}

bool NetworkPreferences::echLookupFailed(const QNetworkReply &reply)
{
    return reply.attribute(echDiagnosticAttribute).value<EchDiagnostics>().lookupFailed;
}

QNetworkReply *NetworkPreferences::postWithEch(QNetworkAccessManager &network,
                                               const QNetworkRequest &request,
                                               const QByteArray &body, EchPolicy policy)
{
    if (policy == EchPolicy::Disabled || m_configuration.dohProvider == "off")
        return network.post(request, body);
    return new EchReply(*this, m_api, *m_transport, network, request, body, policy);
}
} // namespace EchoMusic
