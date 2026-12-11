#include "SettingsKeys.h"
#include "NetworkPreferences.h"
#include "QmlImageNetworkFactory.h"
#include "SystemNetworkMonitor.h"
#include <QThread>
#include <QFileInfo>
#include <QStandardPaths>
#include <cmath>
#include <memory>
#include <algorithm>
#include <QRandomGenerator>
#include <QNetworkProxyFactory>
#include <QUuid>
#include <QRegularExpression>
#include <QPointer>
#include <QLoggingCategory>
#include <QNetworkInformation>
#include <QTcpSocket>
#include <QTimer>

namespace EchoMusic
{
NetworkPreferences::~NetworkPreferences() = default;
void NetworkPreferences::enableImageCache(const QString &directory)
{
    if (!m_imageNetwork)
        m_imageNetwork = std::make_unique<QmlImageNetworkFactory>(directory);
}
void NetworkPreferences::eraseCredentialForReset(std::function<void(QString)> complete)
{
    if (m_busy) {
        complete(tr("网络凭证仍在处理中"));
        return;
    }
    m_busy = true;
    auto close = [this, complete = std::move(complete)](bool success, const QByteArray &) {
        if (!success) {
            m_busy = false;
            complete(tr("无法清除本地代理凭证，请重试"));
            return;
        }
        m_pendingSecretOperation = ++m_nextSecretOperation;
        m_secretCompletion = [this, complete](bool closed, const QByteArray &) {
            m_busy = false;
            if (closed) {
                m_password.clear();
                m_passwordId.clear();
            }
            complete(closed ? QString() : tr("无法关闭本地凭证存储"));
        };
        m_store->close(m_pendingSecretOperation);
    };
    if (m_passwordId.isEmpty()) {
        close(true, {});
    } else {
        m_pendingSecretOperation = ++m_nextSecretOperation;
        m_secretCompletion = std::move(close);
        m_store->remove(m_pendingSecretOperation, m_passwordId);
    }
}
namespace
{
Q_LOGGING_CATEGORY(networkPolicyLog, "echo.network.policy")
constexpr auto timeoutsKey = EchoMusic::SettingsKeys::Network::Timeouts;
constexpr auto proxyKey = EchoMusic::SettingsKeys::Network::ProxyPolicy;

class TransportProxyFactory final : public QNetworkProxyFactory
{
public:
    explicit TransportProxyFactory(quint16 port) : m_port(port) {}
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &query) override
    {
        if (query.queryType() == QNetworkProxyQuery::TcpServer ||
            query.queryType() == QNetworkProxyQuery::UdpSocket)
            return {QNetworkProxy::NoProxy};
        // Device discovery/control sockets keep their native LAN transport.
        // HTTP URLs (including loopback) enter the router so the user's ordered
        // <-loopback> override remains meaningful for application HTTP traffic.
        if (QStringList{"http", "https", "ws", "wss"}.contains(query.protocolTag().toLower()) ||
            (query.queryType() == QNetworkProxyQuery::TcpSocket && query.protocolTag().isEmpty() &&
             query.peerHostName().isEmpty()))
            return {QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", m_port)};
        return {QNetworkProxy::NoProxy};
    }

private:
    quint16 m_port;
};
double restoredNumber(const QVariant &value, double fallback, double minimum)
{
    bool valid = false;
    const double number = value.toDouble(&valid);
    return valid && std::isfinite(number) ? qBound(minimum, number, 300.) : fallback;
}
std::unique_ptr<EchoMusic::SettingsStore> freshWriter(const EchoMusic::SettingsStore &settings)
{
    // A new backend retries transient filesystem errors without sharing a thread-bound object.
    return std::make_unique<EchoMusic::SettingsStore>(settings.fileName());
}
} // namespace
NetworkPreferences::NetworkPreferences(EchoMusic::SettingsStore &settings, ApiClient &api,
                                       QObject *parent, LocalCredentialStore *store)
    : QObject(parent), m_settings(settings), m_api(api),
      m_store(store ? store
                    : new SqliteCredentialStore(
                          QFileInfo(settings.deviceFileName()).absolutePath() + "/network.sqlite",
                          this))
{
    connect(m_store, &LocalCredentialStore::finished, this,
            [this](quint64 operation, bool success, const QByteArray &bytes) {
                if (operation != m_pendingSecretOperation || !m_secretCompletion)
                    return;
                m_pendingSecretOperation = 0;
                auto complete = std::exchange(m_secretCompletion, {});
                complete(success, bytes);
            });
    const auto timeouts = settings.value(timeoutsKey).toMap();
    const auto saved = settings.value(proxyKey).toMap();
    m_apiSeconds = restoredNumber(timeouts.value("apiSeconds"), 0, 0);
    m_playerSeconds = restoredNumber(timeouts.value("playerSeconds"), 60, 1);
    m_configuration.mode = NetworkConfiguration::modeFromKey(saved.value("mode").toString());
    m_configuration.pacScript = saved.value("pacScript").toString();
    m_configuration.proxyRules = saved.value("proxyRules").toString();
    m_configuration.username = saved.value("username").toString();
    m_configuration.bypassRules = saved.value("bypassRules", "<local>").toString();
    m_configuration.dohProvider = NetworkConfiguration::normalizedDohProvider(
        saved.value("dohProvider", "system").toString());
    m_configuration.dohCustomUrl = saved.value("dohCustomUrl").toString();
    m_configuration.apiTimeoutSeconds = m_apiSeconds;
    m_configuration.playerTimeoutSeconds = m_playerSeconds;
    m_passwordId = saved.value("passwordId").toString();
    m_githubProxy = settings.value(EchoMusic::SettingsKeys::Network::GithubProxyUrl).toString();
    const auto userAgent = settings.value(SettingsKeys::Network::PlayerUserAgent).toString();
    if (userAgent.size() <= 512 &&
        std::all_of(userAgent.cbegin(), userAgent.cend(),
                    [](QChar ch) { return ch.unicode() >= 0x20 && ch.unicode() <= 0x7e; }) &&
        !userAgent.trimmed().isEmpty())
        m_playerUserAgent = userAgent.trimmed();
    m_transport = std::make_unique<NetworkTransport>();
    connect(m_transport.get(), &NetworkTransport::mediaRequestRejected, this,
            &NetworkPreferences::mediaRequestRejected);
    auto *monitor = new SystemNetworkMonitor(this);
    connect(monitor, &SystemNetworkMonitor::changed, this, [this](bool proxyOnly) {
        if (!proxyOnly || m_configuration.mode == NetworkConfiguration::Mode::System) {
            qCDebug(networkPolicyLog) << "Network configuration changed; retiring cached routes";
            ++m_dnsRevision;
            m_transport->recoverAfterWake();
        }
    });
    if (!m_transport->isReady() ||
        !api.setNetworkTransport(quint16(m_transport->endpoint().port()))) {
        setError(tr("无法初始化统一网络传输"));
    }
    // Application creates this authority before account initialization/request
    // dispatch. Restoring preferences must not advance the account generation.
    if (!api.setNetworkTimeout(m_apiSeconds))
        setError(tr("网络超时设置未被接受"));
    if (m_passwordId.isEmpty()) {
        m_transport->apply(m_configuration, {});
    } else {
        m_busy = true;
        m_secretAvailable = false;
        m_pendingSecretOperation = ++m_nextSecretOperation;
        m_secretCompletion = [this](bool success, const QByteArray &bytes) {
            m_busy = false;
            if (success) {
                m_password = QString::fromUtf8(bytes);
                m_secretAvailable = true;
                m_transport->apply(m_configuration, m_password);
            } else {
                setError(tr("无法读取已保存的代理密码，请重新输入或清除后应用"));
                m_transport->apply(m_configuration, {});
            }
            emit changed();
        };
        m_store->read(m_pendingSecretOperation, m_passwordId);
    }
}
bool NetworkPreferences::ensureStartupTransport()
{
    if (m_busy || !m_api.initializeRuntime())
        return false;
    if (const auto error = m_configuration.validationError(); !error.isEmpty()) {
        setError(error);
        return false;
    }
    if (!m_transport->isReady()) {
        m_transport = std::make_unique<NetworkTransport>();
        connect(m_transport.get(), &NetworkTransport::mediaRequestRejected, this,
                &NetworkPreferences::mediaRequestRejected);
        m_transport->apply(m_configuration, m_password);
    }
    if (!m_transport->isReady() ||
        !m_api.setNetworkTransport(quint16(m_transport->endpoint().port())) ||
        !m_api.setNetworkTimeout(m_apiSeconds))
        return false;
    if (m_error == tr("无法初始化统一网络传输") || m_error == tr("网络超时设置未被接受"))
        setError({});
    installApplicationTransport();
    return true;
}
void NetworkPreferences::installApplicationTransport()
{
    QNetworkProxyFactory::setApplicationProxyFactory(
        new TransportProxyFactory(quint16(m_transport->endpoint().port())));
}
QUrl NetworkPreferences::acceleratedGithubUrl(const QUrl &url) const
{
    const auto host = url.host().toLower();
    const auto accelerator = m_githubProxy.trimmed().remove(QRegularExpression("/+$"));
    if (accelerator.isEmpty() || (url.scheme() != "http" && url.scheme() != "https") ||
        (host != "github.com" && host != "raw.githubusercontent.com" &&
         host != "codeload.github.com" && !host.endsWith(".githubusercontent.com")))
        return url;
    return QUrl(accelerator + '/' + url.toString(QUrl::FullyEncoded));
}
void NetworkPreferences::recoverAfterWake()
{
    ++m_dnsRevision;
    m_transport->recoverAfterWake();
}
QVariantMap NetworkPreferences::record(const NetworkConfiguration &configuration,
                                       const QString &reference) const
{
    return {{"mode", NetworkConfiguration::modeKey(configuration.mode)},
            {"pacScript", configuration.pacScript},
            {"proxyRules", configuration.proxyRules},
            {"username", configuration.username},
            {"bypassRules", configuration.bypassRules},
            {"passwordId", reference},
            {"dohProvider", configuration.dohProvider},
            {"dohCustomUrl", configuration.dohCustomUrl}};
}
bool NetworkPreferences::commit(const NetworkConfiguration &configuration, const QString &password,
                                const QString &reference)
{
    if (!m_transport->isReady() || !m_api.setNetworkTimeout(configuration.apiTimeoutSeconds)) {
        setError(tr("网络设置未被接受"));
        return false;
    }
    auto writer = freshWriter(m_settings);
    const auto previous = writer->value(timeoutsKey);
    const auto previousProxy = writer->value(proxyKey);
    writer->setValue(timeoutsKey,
                     QVariantMap{{"apiSeconds", configuration.apiTimeoutSeconds},
                                 {"playerSeconds", configuration.playerTimeoutSeconds}});
    writer->setValue(proxyKey, record(configuration, reference));
    writer->sync();
    if (writer->status() != EchoMusic::SettingsStore::NoError) {
        if (previous.isValid())
            writer->setValue(timeoutsKey, previous);
        else
            writer->remove(timeoutsKey);
        if (previousProxy.isValid())
            writer->setValue(proxyKey, previousProxy);
        else
            writer->remove(proxyKey);
        writer->sync();
        m_api.setNetworkTimeout(m_apiSeconds);
        setError(tr("无法保存网络设置"));
        return false;
    }
    const bool changedTimeouts = m_apiSeconds != configuration.apiTimeoutSeconds ||
                                 m_playerSeconds != configuration.playerTimeoutSeconds;
    const auto oldReference = m_passwordId;
    if (m_configuration.dohProvider != configuration.dohProvider ||
        m_configuration.dohCustomUrl != configuration.dohCustomUrl ||
        m_configuration.mode != configuration.mode ||
        m_configuration.pacScript != configuration.pacScript ||
        m_configuration.proxyRules != configuration.proxyRules ||
        m_configuration.bypassRules != configuration.bypassRules ||
        m_configuration.username != configuration.username || m_password != password)
        ++m_dnsRevision;
    m_configuration = configuration;
    m_password = password;
    m_passwordId = reference;
    m_secretAvailable = true;
    m_apiSeconds = configuration.apiTimeoutSeconds;
    m_playerSeconds = configuration.playerTimeoutSeconds;
    m_transport->apply(configuration, password);
    if (oldReference != reference)
        discardSecret(oldReference);
    setError({});
    if (changedTimeouts)
        emit timeoutsChanged();
    emit changed();
    return true;
}
void NetworkPreferences::apply(const QString &mode, const QString &pac, const QString &rules,
                               const QString &username, const QString &password, bool clearPassword,
                               const QString &bypass, double apiSeconds, double playerSeconds)
{
    if (m_busy)
        return;
    NetworkConfiguration requested = m_configuration;
    requested.mode = NetworkConfiguration::modeFromKey(mode);
    requested.pacScript = pac;
    requested.proxyRules = rules;
    requested.username = username;
    requested.bypassRules = bypass;
    requested.apiTimeoutSeconds = apiSeconds;
    requested.playerTimeoutSeconds = playerSeconds;
    const auto error = requested.validationError();
    if (!error.isEmpty()) {
        setError(error);
        return;
    }
    const auto next = requested.normalized();
    if (password.isEmpty() && !clearPassword && !m_secretAvailable) {
        setError(tr("请重新输入代理密码或清除已保存密码"));
        return;
    }
    setError({});
    if (password.isEmpty()) {
        m_busy = true;
        emit changed();
        if (commit(next, clearPassword ? QString() : m_password,
                   clearPassword ? QString() : m_passwordId))
            finishApply();
        else {
            m_busy = false;
            emit changed();
        }
        return;
    }
    m_busy = true;
    emit changed();
    const auto reference = QUuid::createUuid().toString(QUuid::WithoutBraces);
    // Store a new local SQLite row before committing the policy record. A failed
    // policy write retains the previously committed password.
    m_pendingSecretOperation = ++m_nextSecretOperation;
    m_secretCompletion = [this, next, password, reference](bool stored, const QByteArray &) {
        bool success = false;
        if (!stored)
            setError(tr("无法保存本地代理密码"));
        else if (!(success = commit(next, password, reference)))
            discardSecret(reference);
        if (success)
            finishApply();
        else {
            m_busy = false;
            emit changed();
        }
    };
    m_store->write(m_pendingSecretOperation, reference, password.toUtf8());
}
bool NetworkPreferences::applyDoh(const QString &provider, const QString &customUrl)
{
    if (m_busy)
        return false;
    if (!m_secretAvailable) {
        setError(tr("请重新输入代理密码或清除已保存密码"));
        return false;
    }
    auto requested = m_configuration;
    requested.dohProvider = NetworkConfiguration::normalizedDohProvider(provider);
    requested.dohCustomUrl = customUrl;
    if (const auto error = requested.validationError(); !error.isEmpty()) {
        setError(error);
        return false;
    }
    m_busy = true;
    emit changed();
    if (!commit(requested.normalized(), m_password, m_passwordId)) {
        m_busy = false;
        emit changed();
        return false;
    }
    finishApply();
    return true;
}
void NetworkPreferences::lookupHost(const QString &host, QObject *receiver,
                                    std::function<void(QList<QHostAddress>, QString)> complete)
{
    const auto revision = m_dnsRevision;
    m_transport->lookupHost(host, receiver,
                            [this, revision, complete = std::move(complete)](
                                QList<QHostAddress> addresses, QString error) {
                                if (revision != m_dnsRevision)
                                    complete({}, tr("DNS 配置已变更，请重试"));
                                else
                                    complete(std::move(addresses), std::move(error));
                            });
}
void NetworkPreferences::checkStartupConnectivity()
{
    if (m_connectivityChecked)
        return;
    m_connectivityChecked = true;
    if (auto *information = QNetworkInformation::instance();
        information &&
        information->reachability() == QNetworkInformation::Reachability::Disconnected) {
        emit notice(tr("当前网络未连接，请恢复网络后重试。"));
        return;
    }
    if (m_configuration.dohEndpoint().isEmpty())
        return;
    const auto revision = m_dnsRevision;
    lookupHost(
        "www.kugou.com", this,
        [this, revision](const QList<QHostAddress> &addresses, const QString &) {
            if (revision != m_dnsRevision || !addresses.isEmpty())
                return;
            const auto report = [this, revision](bool reachable) {
                if (revision != m_dnsRevision)
                    return;
                if (reachable)
                    emit dohUnavailable(
                        tr("安全 DNS 连接失败，请在「设置 → 网络」中更换服务商或切换为系统 DNS。"));
                else
                    emit notice(tr("当前网络无法连接外部服务，请检查网络连接后重试。"));
            };
            if (m_configuration.mode != NetworkConfiguration::Mode::Direct) {
                report(true);
                return;
            }
            // IP-only TCP probes distinguish a general link failure from a resolver
            // failure. They never query DNS, bypass a configured proxy, or change policy.
            auto *probe = new QObject(this);
            auto remaining = std::make_shared<int>(2);
            auto reachable = std::make_shared<bool>(false);
            for (const auto &ip : {"223.5.5.5", "1.1.1.1"}) {
                auto *socket = new QTcpSocket(probe);
                socket->setProxy(QNetworkProxy::NoProxy);
                auto done = std::make_shared<bool>(false);
                const auto finish = [probe, socket, remaining, reachable, done,
                                     report](bool success) {
                    if (std::exchange(*done, true))
                        return;
                    *reachable |= success;
                    socket->abort();
                    if (--*remaining == 0) {
                        report(*reachable);
                        probe->deleteLater();
                    }
                };
                connect(socket, &QTcpSocket::connected, probe, [finish] { finish(true); });
                connect(socket, &QTcpSocket::errorOccurred, probe, [finish] { finish(false); });
                QTimer::singleShot(1500, probe, [finish] { finish(false); });
                socket->connectToHost(QHostAddress(QString::fromLatin1(ip)), 443);
            }
        });
}
void NetworkPreferences::discardSecret(const QString &reference)
{
    if (!reference.isEmpty())
        m_store->remove(++m_nextSecretOperation, reference);
}
void NetworkPreferences::finishApply()
{
    m_transport->afterPendingChanges([guard = QPointer<NetworkPreferences>(this)] {
        if (!guard)
            return;
        guard->m_busy = false;
        emit guard->changed();
        emit guard->applied();
    });
}
void NetworkPreferences::setGithubProxyUrl(const QString &value)
{
    const auto normalized = value;
    if (m_githubProxy == normalized)
        return;
    auto writer = freshWriter(m_settings);
    writer->setValue(EchoMusic::SettingsKeys::Network::GithubProxyUrl, normalized);
    writer->sync();
    if (writer->status() != EchoMusic::SettingsStore::NoError) {
        setError(tr("无法保存 GitHub 加速地址"));
        return;
    }
    m_githubProxy = normalized;
    emit changed();
}
bool NetworkPreferences::applyPlayerUserAgent(const QString &value)
{
    if (value.size() > 512 || !std::all_of(value.cbegin(), value.cend(), [](QChar ch) {
            return ch.unicode() >= 0x20 && ch.unicode() <= 0x7e;
        })) {
        setError(tr("User-Agent 仅支持最多 512 个可打印英文字符"));
        return false;
    }
    const auto normalized = value.trimmed();
    if (normalized == m_playerUserAgent) {
        setError({});
        return true;
    }
    auto writer = freshWriter(m_settings);
    writer->setValue(SettingsKeys::Network::PlayerUserAgent, normalized);
    writer->sync();
    if (writer->status() != SettingsStore::NoError) {
        setError(tr("无法保存音频 User-Agent"));
        return false;
    }
    m_playerUserAgent = normalized;
    setError({});
    emit playerUserAgentChanged();
    return true;
}
void NetworkPreferences::regeneratePlayerUserAgent()
{
    constexpr char alphabet[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    QString value;
    value.reserve(32);
    for (int index = 0; index < 32; ++index)
        value += QLatin1Char(alphabet[QRandomGenerator::global()->bounded(62)]);
    applyPlayerUserAgent(value);
}
bool NetworkPreferences::applyTimeouts(double apiSeconds, double playerSeconds)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (!std::isfinite(apiSeconds) || !std::isfinite(playerSeconds) || apiSeconds < 0 ||
        apiSeconds > 300 || playerSeconds < 1 || playerSeconds > 300) {
        setError(tr("网络超时设置无效"));
        return false;
    }
    if (apiSeconds == m_apiSeconds && playerSeconds == m_playerSeconds) {
        setError({});
        return true;
    }
    auto next = m_configuration;
    next.apiTimeoutSeconds = apiSeconds;
    next.playerTimeoutSeconds = playerSeconds;
    return commit(next, m_password, m_passwordId);
}
void NetworkPreferences::setError(const QString &error)
{
    if (!error.isEmpty())
        emit notice(error);
    if (m_error == error)
        return;
    m_error = error;
    emit errorChanged();
}
} // namespace EchoMusic
