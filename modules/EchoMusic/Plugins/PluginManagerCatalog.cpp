#include "LogRedaction.h"
#include "PluginSourceEntry.h"
#include "AppConstants.h"
#include <QMap>
#include <QFileInfo>
#include <algorithm>
#include "PluginPaths.h"
#include "SettingsKeys.h"
#include "PluginManager.h"
#include "SharingCommands.h"
#include "NetworkPreferences.h"
#include "TracedNetworkAccess.h"
#include "PluginPackage.h"
#include "PluginMarketplaceStats.h"
#include "PluginNetworkFailure.h"
#include <QNetworkInformation>
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QDateTime>
#include <QCryptographicHash>
#include <QLoggingCategory>
#include <QMetaEnum>
#include <QElapsedTimer>
#include <QUuid>
#include "PluginManagerHelpers_p.h"
#include "PluginArchiveDownload_p.h"

namespace EchoMusic
{
using namespace PluginManagerDetail;
Q_LOGGING_CATEGORY(pluginMarketplaceLog, "echo.plugins.marketplace", QtInfoMsg)

// One transport summary per statistics POST, including the initial Qt result
// even when a later ECH attempt succeeds. Never log the request or DNS payload.
static void logStatisticsRequest(const QString &id, bool query, const QNetworkReply &reply,
                                 int status, qint64 elapsed)
{
    const auto info = NetworkPreferences::echDiagnostics(reply);
    const auto *plainError =
        QMetaEnum::fromType<QNetworkReply::NetworkError>().valueToKey(info.plainError);
    const auto *ech = !info.lookup        ? "not_used"
                      : info.lookupFailed ? "lookup_failed"
                      : status > 0        ? "connected"
                                          : "failed";
    qCInfo(pluginMarketplaceLog).noquote().nospace()
        << "statistics finished request=" << id << " endpoint=" << (query ? "stats" : "events")
        << " https=" << (info.plainStatus == 200 && !info.plainError ? "ok" : "failed")
        << " https_status=" << info.plainStatus
        << " https_error=" << (plainError ? plainError : "unknown") << " ech=" << ech
        << " ech_attempts=" << info.attempts << " ech_dns="
        << (!info.lookup  ? "none"
            : info.cached ? "cache"
                          : "lookup")
        << " ech_provider=" << (info.provider.isEmpty() ? QStringLiteral("none") : info.provider)
        << " status=" << status << " elapsed_ms=" << elapsed;
}

bool PluginManager::safePath(const QString &path)
{
    if (path.isEmpty() || path.size() > 1024 || path.contains('\\') || path.contains(':') ||
        path.startsWith('/') || path.endsWith('/'))
        return false;
    for (const auto &part : path.split('/'))
        if (part.isEmpty() || part == "." || part == ".." || part.startsWith('.'))
            return false;
    return true;
}
QVariantMap PluginManager::normalizeSource(const QString &text, const QString &name)
{
    QUrl url(text.trimmed());
    if (url.scheme() != "https" || url.host().toLower() != "github.com" ||
        !url.userInfo().isEmpty() || url.port() != -1 || url.hasQuery() || url.hasFragment())
        return {};
    const auto parts = url.path().split('/', Qt::SkipEmptyParts);
    if (parts.size() != 2 || !QRegularExpression("^[A-Za-z0-9_.-]+$").match(parts[0]).hasMatch() ||
        !QRegularExpression("^[A-Za-z0-9_.-]+$").match(parts[1]).hasMatch())
        return {};
    auto repo = parts[1];
    if (repo.endsWith(".git"))
        repo.chop(4);
    const auto repository = parts[0] + '/' + repo;
    const auto canonical = "https://github.com/" + repository;
    return {{"id", "github:" + repository.toLower()},
            {"name", name.trimmed().isEmpty() ? repo : name.trimmed().left(128)},
            {"url", canonical},
            {"repository", repository},
            {"enabled", true},
            {"official",
             canonical.compare(AppConstants::officialPluginSource, Qt::CaseInsensitive) == 0},
            {"pluginCount", 0},
            {"lastError", ""}};
}
void PluginManager::setNetworkPreferences(NetworkPreferences *network)
{
    if (m_networkPreferences == network)
        return;
    disconnect(m_iconSettingsConnection);
    disconnect(m_iconPolicyConnection);
    m_networkPreferences = network;
    m_iconProxy = network ? network->githubProxyUrl() : QString();
    if (network) {
        m_iconSettingsConnection = connect(network, &NetworkPreferences::changed, this, [this] {
            const auto proxy =
                m_networkPreferences ? m_networkPreferences->githubProxyUrl() : QString();
            if (m_iconProxy != proxy) {
                m_iconProxy = proxy;
                emit iconNetworkChanged();
            }
        });
        m_iconPolicyConnection = connect(network, &NetworkPreferences::applied, this,
                                         &PluginManager::iconNetworkChanged);
    }
    emit iconNetworkChanged();
}
QUrl PluginManager::iconRequestUrl(const QUrl &source, bool origin) const
{
    const auto target = !origin && m_networkPreferences
                            ? m_networkPreferences->acceleratedGithubUrl(source)
                            : source;
    return m_resolveUrl ? m_resolveUrl(target) : target;
}
// Each source fetches its manifests serially. Keep a single pool throughout
// that batch so redirects and connection reuse retain the observed route.
struct PluginManager::ManifestSession
{
    quint64 generation;
    QSharedPointer<TracedNetworkAccess> network;
};

static int manifestRetryDelay(const QNetworkReply &reply, int status, int retries)
{
    if (retries >= 2 || (status != 502 && status != 503 && status != 504) ||
        reply.error() == QNetworkReply::OperationCanceledError)
        return 0;
    const int delay = retries == 0 ? 300 : 900;
    const auto after = reply.rawHeader("Retry-After").trimmed();
    if (after.isEmpty())
        return delay;
    // A long Retry-After must not stall the remaining serial catalog entries.
    bool numeric = false;
    const auto seconds = after.toULongLong(&numeric);
    if (numeric)
        return seconds <= 3 ? qMax(delay, int(seconds * 1000)) : 0;
    // HTTP dates end in GMT. Qt's RFC 2822 parser expects a numeric offset.
    if (!after.endsWith(" GMT"))
        return 0;
    const auto date =
        QDateTime::fromString(QString::fromLatin1(after.chopped(3)) + "+0000", Qt::RFC2822Date);
    if (!date.isValid())
        return 0;
    const auto wait = QDateTime::currentDateTimeUtc().msecsTo(date);
    return wait <= 3000 ? int(qMax<qint64>(wait, delay)) : 0;
}

static QString manifestCdnFields(const QNetworkReply &reply)
{
    // Only bounded identifiers and cache status. Never print arbitrary header
    // values, cookies, proxy credentials, redirect targets or response bodies.
    QString fields;
    static const QRegularExpression token(QStringLiteral("^[a-zA-Z0-9._:/-]{1,96}$"));
    for (const auto *key :
         {"server", "x-cache", "x-served-by", "x-github-request-id", "cf-ray", "cf-cache-status"}) {
        const auto value = reply.rawHeader(key);
        if (value.isEmpty() || value.size() > 192)
            continue;
        const auto first = QString::fromLatin1(value.split(',').first().trimmed());
        if (token.match(first).hasMatch())
            fields += ' ' + QString::fromLatin1(key) + '=' + safeLogField(first, 96);
    }
    return fields;
}

void PluginManager::get(const QUrl &url, qint64 limit, Completion complete, const QByteArray &body,
                        int timeout, ResponseValidator validate, bool fresh,
                        QSharedPointer<PluginArchiveDownload> archive,
                        QSharedPointer<ManifestSession> manifest)
{
    if (manifest && !manifest->network && m_networkPreferences)
        manifest->network = QSharedPointer<TracedNetworkAccess>(
            new TracedNetworkAccess(m_networkPreferences->transportEndpoint()),
            &QObject::deleteLater);
    const auto origin = fresh && body.isEmpty() ? freshGithubContentUrl(url) : url;
    const auto target = body.isEmpty() && m_networkPreferences
                            ? m_networkPreferences->acceleratedGithubUrl(origin)
                            : origin;
    getAttempt(target, origin, limit, std::move(complete), body, timeout, target != origin,
               std::move(validate), fresh, {}, {}, std::move(archive), std::move(manifest));
}
void PluginManager::getAttempt(const QUrl &url, const QUrl &origin, qint64 limit,
                               Completion complete, const QByteArray &body, int timeout,
                               bool fallback, ResponseValidator validate, bool fresh,
                               const QVariantList &attempts, const QString &logicalRequestId,
                               QSharedPointer<PluginArchiveDownload> archive,
                               QSharedPointer<ManifestSession> manifest, int retries)
{
    if (m_closing || (manifest && manifest->generation != m_generation))
        return;
    if (archive && !archive->begin()) {
        complete({}, archive->error(), PluginNetworkFailure::storage(archive->error(), url));
        return;
    }
    const auto requestId = logicalRequestId.isEmpty()
                               ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                               : logicalRequestId;
    QElapsedTimer elapsed;
    elapsed.start();
    qCDebug(pluginMarketplaceLog).noquote().nospace()
        << "request started request=" << requestId
        << " method=" << (body.isEmpty() ? "GET" : "POST") << " url="
        << safeLogField(PluginNetworkFailure::address(
                            url.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment)),
                        1024)
        << " attempt=" << attempts.size() + 1 << " fresh=" << fresh;
    QNetworkRequest request(m_resolveUrl ? m_resolveUrl(url) : url);
    request.setTransferTimeout(timeout);
    request.setRawHeader("User-Agent", "EchoMusicNext-Plugin-Marketplace/0.1");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    if (fresh && body.isEmpty()) {
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                             QNetworkRequest::AlwaysNetwork);
        request.setRawHeader("Cache-Control", "no-cache, max-age=0");
        request.setRawHeader("Pragma", "no-cache");
    }
    // Only these two first-party POSTs use JSON and opt into ECH.
    const bool queryStats =
        url == QUrl(AppConstants::marketplaceStatsBase + QStringLiteral("/v1/plugins/stats"));
    const bool statistics =
        !body.isEmpty() && (queryStats || url == QUrl(AppConstants::marketplaceStatsBase +
                                                      QStringLiteral("/v1/plugins/events")));
    if (statistics)
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const auto mode = manifest && m_networkPreferences ? m_networkPreferences->proxyMode()
                                                       : QStringLiteral("unknown");
    auto &access = manifest && manifest->network ? *manifest->network : m_network;
    auto *reply =
        body.isEmpty() ? access.get(request)
        : statistics && m_networkPreferences && request.url() == url
            ? m_networkPreferences->postWithEch(m_network, request, body,
                                                queryStats ? EchPolicy::OnConnectionFailureReadOnly
                                                           : EchPolicy::OnConnectionFailure)
            : m_network.post(request, body);
    if (archive)
        reply->setReadBufferSize(PluginArchiveDownload::ChunkBytes);
    m_replies.insert(reply);
    // Catalog/metadata responses retain their small byte budget. Archive bytes
    // go directly to the transaction's file and never accumulate in this array.
    auto bytes = archive ? std::shared_ptr<QByteArray>() : std::make_shared<QByteArray>();
    auto tooLarge = std::make_shared<bool>(false);
    const auto receive = [reply, bytes, limit, tooLarge, archive] {
        if (*tooLarge)
            return false;
        if (archive) {
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status >= 300 && status < 400)
                return true; // Qt owns redirect bodies; they are not archive bytes.
            const auto ok = archive->receive(*reply, limit);
            *tooLarge = archive->limited();
            return ok;
        }
        bytes->append(reply->read(limit - bytes->size() + 1));
        *tooLarge = bytes->size() > limit;
        return !*tooLarge;
    };
    connect(reply, &QIODevice::readyRead, this, [this, reply, archive, receive] {
        if (!m_closing && !receive()) {
            if (archive)
                archive->cancel();
            reply->abort();
        }
    });
    if (archive)
        connect(reply, &QNetworkReply::metaDataChanged, this, [reply, limit, tooLarge, archive] {
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            bool ok = false;
            const auto length = reply->rawHeader("Content-Length").toLongLong(&ok);
            if (status == 200 && ok && length > limit) {
                *tooLarge = true;
                archive->cancel();
                reply->abort();
            }
        });
    connect(
        reply, &QNetworkReply::finished, this,
        [this, reply, bytes, limit, tooLarge, complete = std::move(complete), origin, body, timeout,
         fallback, validate = std::move(validate), fresh, attempts, requestId, elapsed, archive,
         receive, statistics, queryStats, manifest, retries, mode] {
            m_replies.remove(reply);
            if (!m_closing && reply->isOpen() &&
                reply->error() != QNetworkReply::OperationCanceledError)
                receive();
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QVariantMap failure;
            const auto count = archive ? archive->received() : bytes->size();
            if (archive && archive->storageFailed()) {
                failure = PluginNetworkFailure::storage(archive->error(), reply->url());
            } else if (NetworkPreferences::echLookupFailed(*reply)) {
                failure = PluginNetworkFailure::echConfig(reply->errorString(), reply->url());
            } else if (*tooLarge || count > limit || reply->error() != QNetworkReply::NoError ||
                       status != 200) {
                const auto *network = QNetworkInformation::instance();
                const bool offline = network && network->reachability() ==
                                                    QNetworkInformation::Reachability::Disconnected;
                failure = PluginNetworkFailure::classify(
                    reply->error(), status, reply->url(), reply->errorString(),
                    *tooLarge || count > limit,
                    reply->rawHeader("X-RateLimit-Remaining") == "0" ||
                        !reply->rawHeader("Retry-After").trimmed().isEmpty(),
                    offline);
            } else if (archive && !archive->finish()) {
                failure = archive->storageFailed()
                              ? PluginNetworkFailure::storage(archive->error(), reply->url())
                              : PluginNetworkFailure::content(archive->error(), reply->url());
                failure["title"] = archive->error();
            } else if (!archive && validate) {
                const auto error = validate(*bytes);
                if (!error.isEmpty()) {
                    failure = PluginNetworkFailure::content(error, reply->url());
                    failure["title"] = error;
                }
            }
            if (archive && (!failure.isEmpty() || m_closing))
                archive->cancel();
            if (!failure.isEmpty()) {
                failure["host"] = reply->url().host();
                if (reply->url() != origin)
                    failure["originUrl"] = PluginNetworkFailure::address(origin);
            }
            const auto error = failure.value("title").toString();
            // An explicit cancel must not become a fresh origin request. Local
            // storage failures cannot be repaired by downloading the same file.
            const bool retry =
                !m_closing && fallback && !error.isEmpty() &&
                (!manifest || *tooLarge ||
                 reply->error() != QNetworkReply::OperationCanceledError) &&
                (!archive || (!archive->storageFailed() &&
                              (reply->error() != QNetworkReply::OperationCanceledError ||
                               *tooLarge || !archive->error().isEmpty())));
            const auto elapsedMs = elapsed.elapsed();
            int backoff = 0;
            if (manifest && !fallback && !m_closing && manifest->generation == m_generation &&
                !*tooLarge && !error.isEmpty()) {
                backoff = manifestRetryDelay(*reply, status, retries);
                if (elapsedMs + backoff >= timeout)
                    backoff = 0;
            }
            if (statistics && !m_closing && reply->error() != QNetworkReply::OperationCanceledError)
                logStatisticsRequest(requestId, queryStats, *reply, status, elapsedMs);
            auto diagnostic =
                QStringLiteral("request finished request=%1 url=%2 status=%3 bytes=%4 "
                               "elapsed_ms=%5 attempt=%6 fallback=%7")
                    .arg(requestId,
                         safeLogField(PluginNetworkFailure::address(reply->url().adjusted(
                                          QUrl::RemoveQuery | QUrl::RemoveFragment)),
                                      1024))
                    .arg(status)
                    .arg(count)
                    .arg(elapsedMs)
                    .arg(attempts.size() + 1)
                    .arg(retry);
            if (manifest && (!error.isEmpty() || !attempts.isEmpty())) {
                const auto route = manifest->network ? manifest->network->route(reply->url())
                                                     : QStringLiteral("unknown");
                diagnostic +=
                    QStringLiteral(
                        " resource=manifest proxy_mode=%1 route=%2 accelerated=%3 retry_ms=%4")
                        .arg(mode, route)
                        .arg(fallback)
                        .arg(backoff) +
                    manifestCdnFields(*reply);
            }
            if (!m_closing && !error.isEmpty())
                qCWarning(pluginMarketplaceLog).noquote().nospace()
                    << diagnostic << " category=" << failure.value("category").toString()
                    << " error=" << safeLogField(error, 512)
                    << " detail=" << safeLogField(failure.value("message").toString(), 512);
            else if (!m_closing && manifest && !attempts.isEmpty())
                qCInfo(pluginMarketplaceLog).noquote() << diagnostic;
            else
                qCDebug(pluginMarketplaceLog).noquote() << diagnostic;
            reply->deleteLater();
            if (backoff) {
                auto previous = attempts;
                previous.append(failure);
                QTimer::singleShot(backoff, Qt::PreciseTimer, this,
                                   [this, manifest, origin, limit, complete = std::move(complete),
                                    remaining = int(timeout - elapsedMs - backoff),
                                    validate = std::move(validate), fresh, previous, requestId,
                                    retries]() mutable {
                                       getAttempt(origin, origin, limit, std::move(complete), {},
                                                  remaining, false, std::move(validate), fresh,
                                                  previous, requestId, {}, manifest, retries + 1);
                                   });
            } else if (retry) {
                auto previous = attempts;
                previous.append(failure);
                getAttempt(origin, origin, limit, std::move(complete), body, timeout, false,
                           std::move(validate), fresh, previous, requestId, archive, manifest);
            } else if (!m_closing) {
                if (!failure.isEmpty() && !attempts.isEmpty()) {
                    auto history = attempts;
                    history.append(failure);
                    failure["attempts"] = history;
                }
                complete(bytes ? *bytes : QByteArray(), error, failure);
            }
        });
}
void PluginManager::fetchSource(QVariantMap source, quint64 generation,
                                std::function<void(QVariantMap, QVariantList)> complete, bool fresh,
                                bool installedOnly)
{
    const auto validateIndex = [](const QByteArray &bytes) -> QString {
        QJsonParseError parse;
        const auto doc = QJsonDocument::fromJson(bytes, &parse).object();
        return parse.error != QJsonParseError::NoError || doc.value("schemaVersion").toInt() != 2 ||
                       !doc.value("plugins").isArray() ||
                       doc.value("plugins").toArray().size() > 512
                   ? tr("插件索引无效")
                   : QString();
    };
    get(
        QUrl(raw(source, "echo-plugins.json")), 256 * 1024,
        [this, source, generation, complete, fresh, installedOnly](QByteArray bytes, QString error,
                                                                   QVariantMap failure) mutable {
            if (generation != m_generation)
                return;
            source["catalogValid"] = false;
            source["lastErrorDetail"] = QVariantMap();
            const auto doc = QJsonDocument::fromJson(bytes).object();
            if (!error.isEmpty()) {
                if (failure.isEmpty())
                    failure = PluginNetworkFailure::content(error,
                                                            QUrl(raw(source, "echo-plugins.json")));
                source["lastError"] = error;
                source["lastErrorDetail"] = failure;
                complete(source, {});
                return;
            }
            auto entries = std::make_shared<QVariantList>();
            auto errors = std::make_shared<QStringList>();
            auto details = std::make_shared<QVariantList>();
            QSet<QString> ids;
            for (const auto &value : doc.value("plugins").toArray()) {
                QString parseFailure;
                auto entry =
                    PluginSourceEntry::parse(value.toObject().toVariantMap(),
                                             source.value("repository").toString(), parseFailure);
                const auto id = entry.value("id").toString();
                if (parseFailure.isEmpty() && ids.contains(id))
                    parseFailure = tr("插件索引包含重复 ID：%1").arg(id);
                if (!parseFailure.isEmpty()) {
                    errors->append(parseFailure);
                    if (details->size() < 16)
                        details->append(PluginNetworkFailure::content(
                            parseFailure, QUrl(raw(source, "echo-plugins.json"))));
                    continue;
                }
                ids.insert(id);
                entries->append(entry);
            }
            auto manifest = QSharedPointer<ManifestSession>::create();
            manifest->generation = generation;
            auto results = std::make_shared<QVariantList>();
            auto current = std::make_shared<int>(0);
            auto next = std::make_shared<std::function<void()>>();
            std::weak_ptr<std::function<void()>> weakNext = next;
            *next = [this, source, generation, complete, entries, errors, details, results, current,
                     weakNext, fresh, installedOnly, manifest]() mutable {
                const auto next = weakNext.lock();
                if (!next)
                    return;
                if (generation != m_generation || m_closing) {
                    *next = {};
                    return;
                }
                // Startup reads each source index but only follows installed IDs
                // to their author manifests. Opening the market still loads all.
                while (installedOnly && *current < entries->size() &&
                       m_runtime
                           .installationForId(entries->at(*current).toMap().value("id").toString())
                           .isEmpty())
                    ++*current;
                if (*current >= entries->size()) {
                    source["lastError"] =
                        errors->isEmpty()
                            ? QString()
                            : errors->first() +
                                  (errors->size() > 1
                                       ? tr("（另有 %1 项失败）").arg(errors->size() - 1)
                                       : QString());
                    if (!errors->isEmpty()) {
                        auto detail =
                            details->isEmpty()
                                ? PluginNetworkFailure::content(
                                      errors->first(), QUrl(raw(source, "echo-plugins.json")))
                                : details->first().toMap();
                        detail["failedCount"] = errors->size();
                        detail["failures"] = *details;
                        source["lastErrorDetail"] = detail;
                    }
                    source["catalogValid"] = true;
                    source["pluginCount"] = installedOnly ? entries->size() : results->size();
                    source["lastFetchedAt"] = QDateTime::currentDateTime().toString(Qt::ISODate);
                    auto finish = complete;
                    *next = {};
                    finish(source, *results);
                    return;
                }
                const auto entry = entries->at((*current)++).toMap();
                const auto validatePublication = [entry](const QByteArray &bytes) -> QString {
                    QString error;
                    PluginSourceEntry::publication(entry, bytes, error);
                    return error.isEmpty() ? QString()
                                           : tr("作者仓库的插件发布信息无效，请联系作者修复后刷新");
                };
                get(
                    QUrl(entry.value("manifestUrl").toString()), 256 * 1024,
                    [this, source, generation, entry, errors, details, results,
                     next](QByteArray bytes, QString failure, QVariantMap detail) mutable {
                        if (generation != m_generation) {
                            *next = {};
                            return;
                        }
                        QString publicationError;
                        const auto resolved =
                            PluginSourceEntry::publication(entry, bytes, publicationError);
                        const auto package = PluginPackage::inspectManifest(
                            QJsonDocument::fromVariant(resolved.value("manifest")).toJson());
                        if (!failure.isEmpty()) {
                            errors->append(entry.value("id").toString() + ": " + failure);
                            if (detail.isEmpty())
                                detail = PluginNetworkFailure::content(
                                    failure, QUrl(entry.value("manifestUrl").toString()));
                            detail["pluginId"] = entry.value("id");
                            if (details->size() < 16)
                                details->append(detail);
                            for (const auto &old : m_entries) {
                                auto cached = old.toMap();
                                if (cached.value("sourceId") == source.value("id") &&
                                    cached.value("id") == entry.value("id") &&
                                    cached.value("repository") == entry.value("repository") &&
                                    cached.value("ref") == entry.value("ref") &&
                                    cached.value("path") == entry.value("path")) {
                                    cached["stale"] = true;
                                    cached["refreshError"] = failure;
                                    cached["refreshErrorDetail"] = detail;
                                    results->append(cached);
                                    break;
                                }
                            }
                        } else {
                            auto record = package.manifest;
                            for (auto it = resolved.begin(); it != resolved.end(); ++it)
                                record[it.key()] = it.value();
                            record["key"] = source.value("id").toString() + ':' + package.id;
                            record["sourceId"] = source.value("id");
                            record["sourceName"] = source.value("name");
                            record["sourceUrl"] = source.value("url");
                            applyPackageCompatibility(record, package);
                            const auto icon = package.manifest.value("icon").toString();
                            record["iconUrl"] =
                                icon.isEmpty()
                                    ? QString()
                                    : PluginSourceEntry::raw(
                                          entry.value("repository").toString(),
                                          entry.value("ref").toString(),
                                          entry.value("path").toString().isEmpty()
                                              ? icon
                                              : entry.value("path").toString() + '/' + icon);
                            record["manifest"] = package.manifest;
                            results->append(record);
                        }
                        auto continueFetch = *next;
                        continueFetch();
                    },
                    {}, 30000, validatePublication, fresh, {}, manifest);
            };
            auto begin = *next;
            begin();
        },
        {}, 30000, validateIndex, fresh);
}
void PluginManager::refreshCatalog(bool force, bool reorder)
{
    if (reorder && !m_closing) {
        m_catalogOrder.clear();
        rebuild();
    }
    refreshCatalogImpl(force ? RefreshMode::Manual : RefreshMode::IfStale, false);
}
void PluginManager::refreshInstalled(bool force)
{
    if (m_closing || m_catalogLoading || m_busy || m_runtime.loading() || !m_runtime.rowCount())
        return;
    bool hasMarketInstallation = false;
    for (int row = 0; row < m_runtime.rowCount(); ++row) {
        const auto record = m_runtime.data(m_runtime.index(row), PluginRuntime::RecordRole).toMap();
        if (record.value("origin").toMap().value("kind") == "marketplace") {
            hasMarketInstallation = true;
            break;
        }
    }
    if (!hasMarketInstallation)
        return;
    if (!force && m_loaded)
        refreshStatistics(RefreshMode::IfStale, false);
    else
        refreshCatalogImpl(force ? RefreshMode::Manual : RefreshMode::IfStale, true);
}
void PluginManager::refreshCatalogImpl(RefreshMode mode, bool installedOnly)
{
    const bool force = mode != RefreshMode::IfStale;
    if (force)
        m_shareInstallError.clear();
    if (m_closing || m_catalogLoading || m_busy || m_batch || m_localBatch ||
        (m_loaded && !force && (installedOnly || m_catalogComplete)))
        return;
    m_catalogLoading = true;
    emit changed();
    const auto generation = ++m_generation;
    auto pending = std::make_shared<int>(0);
    for (const auto &value : m_sources)
        if (value.toMap().value("enabled").toBool())
            ++*pending;
    if (!*pending) {
        m_catalogLoading = false;
        m_loaded = true;
        m_catalogComplete = !installedOnly;
        rebuild();
        save();
        return;
    }
    for (const auto &value : m_sources) {
        auto source = value.toMap();
        if (!source.value("enabled").toBool())
            continue;
        fetchSource(
            source, generation,
            [this, generation, pending, mode, installedOnly](QVariantMap source,
                                                             QVariantList plugins) {
                if (generation != m_generation)
                    return;
                const auto id = source.value("id");
                for (auto &value : m_sources)
                    if (value.toMap().value("id") == id)
                        value = source;
                if (source.value("catalogValid").toBool()) {
                    for (int i = int(m_entries.size()) - 1; i >= 0; --i)
                        if (m_entries[i].toMap().value("sourceId") == id &&
                            (!installedOnly ||
                             !m_runtime
                                  .installationForId(m_entries[i].toMap().value("id").toString())
                                  .isEmpty()))
                            m_entries.removeAt(i);
                    m_entries.append(plugins);
                }
                if (--*pending == 0) {
                    m_catalogLoading = false;
                    m_loaded = true;
                    m_catalogComplete = !installedOnly;
                    m_fetchedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
                    save();
                    if (!installedOnly)
                        m_catalogOrder.clear();
                    // A full catalog may introduce identities not covered by
                    // an earlier installed-only pass; fetch its complete stats.
                    const auto statsMode =
                        !installedOnly && mode == RefreshMode::IfStale ? RefreshMode::Force : mode;
                    refreshStatistics(statsMode, !installedOnly);
                }
                rebuild();
            },
            force, installedOnly);
    }
}
QVariantList PluginManager::sourceOptions() const
{
    QVariantList values{QVariantMap{{"label", tr("全部源")}, {"value", ""}}};
    for (const auto &value : m_sources) {
        const auto source = value.toMap();
        values.append(QVariantMap{{"label", source.value("name")},
                                  {"value", source.value("id")},
                                  {"disabled", !source.value("enabled").toBool()}});
    }
    return values;
}
QString PluginManager::sourceSummary() const
{
    const auto enabled = std::count_if(m_sources.cbegin(), m_sources.cend(), [](const auto &value) {
        return value.toMap().value("enabled").toBool();
    });
    return m_sources.isEmpty() ? tr("暂无插件源")
                               : tr("%1/%2 个源启用").arg(enabled).arg(m_sources.size());
}
QStringList PluginManager::sourceNames() const
{
    QStringList values{tr("全部插件源")};
    for (const auto &source : m_sources)
        if (source.toMap().value("enabled").toBool())
            values.append(source.toMap().value("name").toString());
    return values;
}
QStringList PluginManager::sourceIds() const
{
    QStringList values{""};
    for (const auto &source : m_sources)
        if (source.toMap().value("enabled").toBool())
            values.append(source.toMap().value("id").toString());
    return values;
}
QString PluginManager::sourceError() const
{
    for (const auto &value : m_sources) {
        auto s = value.toMap();
        if (s.value("enabled").toBool() && !s.value("lastError").toString().isEmpty())
            return s.value("name").toString() + "：" + s.value("lastError").toString();
    }
    return {};
}
QVariantMap PluginManager::sourceErrorDetail() const
{
    for (const auto &value : m_sources) {
        const auto source = value.toMap();
        if (source.value("enabled").toBool() && !source.value("lastError").toString().isEmpty()) {
            auto detail = source.value("lastErrorDetail").toMap();
            if (!detail.isEmpty())
                detail["sourceName"] = source.value("name");
            return detail;
        }
    }
    return {};
}
QVariantList PluginManager::catalogOffers(const QString &manualSource) const
{
    QHash<QString, int> sourceOrder;
    for (qsizetype i = 0; i < m_sources.size(); ++i) {
        const auto source = m_sources[i].toMap();
        if (source.value("enabled").toBool())
            sourceOrder.insert(source.value("id").toString(),
                               source.value("url").toString().compare(
                                   AppConstants::officialPluginSource, Qt::CaseInsensitive) == 0
                                   ? -1
                                   : int(i));
    }
    QMap<int, QVariantList> bySource;
    for (const auto &value : m_entries) {
        const auto offer = value.toMap();
        const auto sourceId = offer.value("sourceId").toString();
        if (sourceOrder.contains(sourceId))
            bySource[sourceOrder.value(sourceId)].append(value);
    }
    QHash<QString, QVariantList> groups;
    QStringList order;
    // Keep each source's declared plugin order. Source priority, rather than
    // HTTP completion order, determines where an ID first appears.
    for (const auto &offers : bySource)
        for (const auto &value : offers) {
            const auto id = value.toMap().value("id").toString();
            if (!groups.contains(id))
                order.append(id);
            groups[id].append(value);
        }
    QVariantList result;
    for (const auto &id : order) {
        auto offers = groups.value(id);
        // Source priority chooses a publisher, never a version from another author.
        // Sorting also removes network completion order from cards and install actions.
        std::sort(offers.begin(), offers.end(),
                  [&sourceOrder](const QVariant &a, const QVariant &b) {
                      const auto left = a.toMap(), right = b.toMap();
                      const auto l = sourceOrder.value(left.value("sourceId").toString());
                      const auto r = sourceOrder.value(right.value("sourceId").toString());
                      return l != r ? l < r
                                    : left.value("key").toString() < right.value("key").toString();
                  });
        auto first = offers.first().toMap();
        if (!manualSource.isEmpty())
            for (const auto &offer : offers)
                if (offer.toMap().value("sourceId") == manualSource) {
                    first = offer.toMap();
                    break;
                }
        const auto installed =
            m_runtime.record(m_runtime.installationForId(first.value("id").toString()));
        const auto origin = installed.value("origin").toMap();
        const auto installedRepository = origin.value("repository").toString().toLower();
        const auto publisher = manualSource.isEmpty() && origin.value("kind") == "marketplace" &&
                                       !installedRepository.isEmpty()
                                   ? installedRepository
                                   : first.value("repository").toString().toLower();
        QVariantMap selected;
        QStringList ids, names;
        QSet<QString> repositories;
        for (const auto &value : offers) {
            const auto offer = value.toMap();
            const auto sourceId = offer.value("sourceId").toString();
            if (!ids.contains(sourceId)) {
                ids.append(sourceId);
                names.append(offer.value("sourceName").toString());
            }
            const auto repository = offer.value("repository").toString().toLower();
            repositories.insert(repository);
            if (!manualSource.isEmpty() && sourceId != manualSource)
                continue;
            if (repository != publisher)
                continue;
            const bool compatible = offer.value("compatible").toBool();
            const bool selectedCompatible = selected.value("compatible").toBool();
            if (selected.isEmpty() || (compatible && !selectedCompatible) ||
                (compatible == selectedCompatible &&
                 QVersionNumber::fromString(offer.value("version").toString()) >
                     QVersionNumber::fromString(selected.value("version").toString())))
                selected = offer;
        }
        if (selected.isEmpty())
            selected = first;
        selected["catalogSourceIds"] = ids;
        selected["catalogSourceNames"] = names;
        const bool conflict =
            repositories.size() > 1 ||
            (origin.value("kind") == "marketplace" && !installedRepository.isEmpty() &&
             !repositories.contains(installedRepository));
        selected["sourceConflict"] = conflict;
        selected["sourceConflictMessage"] =
            conflict ? tr("此 ID 的发布仓库存在差异。当前发布来自 "
                          "%1；手动覆盖安装可切换来源，更新检查仍沿原来源。")
                           .arg(selected.value("repository").toString())
                     : QString();
        result.append(selected);
    }
    return result;
}
int PluginManager::catalogCount() const
{
    return m_catalogCount;
}
int PluginManager::updateCount() const
{
    int count = 0;
    for (const auto &value : catalogOffers()) {
        const auto e = value.toMap();
        const auto current =
            m_runtime.record(m_runtime.installationForId(e.value("id").toString()));
        if (availableUpdate(current, e))
            ++count;
    }
    return count;
}
void PluginManager::rebuild()
{
    cacheManifests();
    QVariantList rows;
    const auto enabled = sourceIds();
    // A source filter is an explicit browsing choice for manual installation.
    // Update counts/tasks keep using the unfiltered, origin-bound candidates.
    auto offers = catalogOffers(m_sourceFilter);
    QHash<QString, QVariantMap> installedStats;
    const auto statisticsOffers = m_sourceFilter.isEmpty() ? offers : catalogOffers();
    m_catalogCount = int(statisticsOffers.size());
    for (const auto &value : statisticsOffers) {
        const auto offer = value.toMap();
        const auto installation = m_runtime.installationForId(offer.value("id").toString());
        const auto current = m_runtime.record(installation);
        if (sameMarketplacePublisher(current, offer)) {
            const auto stats = m_stats.value(offer.value("key").toString()).toMap();
            if (!stats.isEmpty())
                installedStats.insert(installation, stats);
        }
    }
    m_installed.setStatistics(installedStats);
    if (m_catalogOrder.isEmpty()) {
        // Snapshot the ranking when entering/refreshing the market. Installation
        // statistics update the same cards without moving the reader's viewport.
        std::stable_sort(
            offers.begin(), offers.end(), [this](const QVariant &a, const QVariant &b) {
                const auto left = m_stats.value(a.toMap().value("key").toString()).toMap();
                const auto right = m_stats.value(b.toMap().value("key").toString()).toMap();
                const bool leftKnown = PluginMarketplaceStats::heatStars(left) >= 0;
                const bool rightKnown = PluginMarketplaceStats::heatStars(right) >= 0;
                return leftKnown != rightKnown
                           ? leftKnown
                           : left.value("score").toDouble() > right.value("score").toDouble();
            });
    } else {
        QHash<QString, int> rank;
        for (qsizetype i = 0; i < m_catalogOrder.size(); ++i)
            rank.insert(m_catalogOrder[i], int(i));
        const auto last = int(m_catalogOrder.size());
        std::stable_sort(offers.begin(), offers.end(),
                         [&rank, last](const QVariant &a, const QVariant &b) {
                             return rank.value(a.toMap().value("id").toString(), last) <
                                    rank.value(b.toMap().value("id").toString(), last);
                         });
    }
    m_catalogOrder.clear();
    for (const auto &value : offers)
        m_catalogOrder.append(value.toMap().value("id").toString());
    for (const auto &value : offers) {
        auto e = value.toMap();
        if (!enabled.contains(e.value("sourceId").toString()) ||
            (!m_sourceFilter.isEmpty() &&
             !e.value("catalogSourceIds").toStringList().contains(m_sourceFilter)))
            continue;
        const auto text = e.value("name").toString() + ' ' + e.value("id").toString() + ' ' +
                          e.value("author").toString() + ' ' +
                          e.value("catalogSourceNames").toStringList().join(' ') + ' ' +
                          e.value("description").toString() + ' ' +
                          e.value("tags").toStringList().join(' ');
        if (!text.contains(m_search.trimmed(), Qt::CaseInsensitive))
            continue;
        const auto current =
            m_runtime.record(m_runtime.installationForId(e.value("id").toString()));
        const bool installed = !current.isEmpty();
        const bool update = availableUpdate(current, e);
        const bool reinstall = availableReinstall(current, e);
        e["reinstallAvailable"] = reinstall;
        e["installed"] = installed;
        e["updateAvailable"] = update;
        e["installedVersion"] = current.value("version");
        e["installLabel"] = !e.value("compatible").toBool() ? tr("不兼容")
                            : reinstall                     ? tr("重新安装")
                            : installed                     ? update ? tr("更新") : tr("已安装")
                                                            : tr("安装");
        e["status"] = !e.value("compatible").toBool() ? tr("不兼容")
                      : reinstall                     ? tr("需重新安装")
                      : update                        ? tr("可更新")
                      : installed                     ? tr("已安装")
                                                      : QString();
        e["busy"] = m_busy && e.value("key") == m_installingKey;
        e["stats"] = m_stats.value(e.value("key").toString());
        e["heatStars"] = PluginMarketplaceStats::heatStars(e.value("stats").toMap());
        rows.append(e);
    }
    m_catalog.replace(rows, QStringLiteral("id"));
    m_sourceModel.replace(m_sources, QStringLiteral("id"));
    emit changed();
}
void PluginManager::save()
{
    m_preferences.setValue(EchoMusic::SettingsKeys::Plugins::Sources, m_sources);
    m_preferences.sync();
    cacheManifests();
    saveCatalog(m_entries, ++m_saveRevision, m_manifests);
}
void PluginManager::saveCatalog(QVariantList entries, quint64 revision,
                                QHash<QString, JsonRecordStore::Reference> references)
{
    // Rehydrate only for the existing portable catalog write, never for normal
    // filtering, card reads or update discovery. Superseded saves cannot win.
    if (m_closing || revision != m_saveRevision)
        return;
    if (m_recordStore) {
        for (int i = 0; i < entries.size(); ++i) {
            auto record = entries[i].toMap();
            if (record.contains("manifest"))
                continue;
            const auto ref = references.value(record.value("key").toString());
            if (!ref.snapshot) {
                emit notice(tr("插件目录缓存保存失败：发布清单不可用"), true);
                return;
            }
            m_recordStore->readAll(
                ref.snapshot, this,
                [this, entries = std::move(entries), revision, snapshot = ref.snapshot,
                 references](QJsonArray manifests, QString error) mutable {
                    if (m_closing || revision != m_saveRevision)
                        return;
                    if (!error.isEmpty()) {
                        emit notice(error, true);
                        return;
                    }
                    for (auto &value : entries) {
                        auto row = value.toMap();
                        const auto current = references.value(row.value("key").toString());
                        if (current.snapshot == snapshot && current.row < manifests.size()) {
                            auto full = manifests[current.row].toObject().toVariantMap();
                            for (auto it = row.cbegin(); it != row.cend(); ++it)
                                full.insert(it.key(), it.value());
                            value = std::move(full);
                        }
                    }
                    saveCatalog(std::move(entries), revision, std::move(references));
                });
            return;
        }
    }
    const auto catalog = PluginPaths(m_runtime.directory()).marketplaceCatalog();
    QDir().mkpath(QFileInfo(catalog).absolutePath());
    QSaveFile cache(catalog);
    if (cache.open(QIODevice::WriteOnly)) {
        cache.write(QJsonDocument(QJsonObject{{"schemaVersion", 2},
                                              {"plugins", QJsonArray::fromVariantList(entries)},
                                              {"fetchedAt", m_fetchedAt},
                                              {"statistics", QJsonObject::fromVariantMap(m_stats)},
                                              {"statisticsAt", double(m_statsAt)},
                                              {"statisticsRetryAt", double(m_statsRetryAt)}})
                        .toJson());
        cache.commit();
    }
}

void PluginManager::setSearch(const QString &value)
{
    if (m_search == value)
        return;
    m_search = value;
    rebuild();
}
void PluginManager::setSourceFilter(const QString &value)
{
    if (m_sourceFilter == value)
        return;
    m_sourceFilter = value;
    rebuild();
}
bool PluginManager::addSource(const QString &url, const QString &name)
{
    if (m_catalogLoading || m_busy || m_closing)
        return false;
    const auto source = normalizeSource(url, name);
    if (source.isEmpty()) {
        emit notice(tr("请输入有效的GitHub仓库地址"), true);
        return false;
    }
    for (const auto &value : m_sources)
        if (value.toMap().value("id") == source.value("id")) {
            emit notice(tr("插件源已存在"), true);
            return false;
        }
    m_catalogLoading = true;
    emit changed();
    const auto generation = ++m_generation;
    fetchSource(source, generation, [this, generation](QVariantMap source, QVariantList plugins) {
        if (generation != m_generation)
            return;
        m_catalogLoading = false;
        if (!source.value("catalogValid").toBool() ||
            (plugins.isEmpty() && !source.value("lastError").toString().isEmpty())) {
            if (source.value("id") == m_shareTarget.value("sourceId"))
                m_shareInstallError = source.value("lastError").toString();
            emit notice(source.value("lastError").toString(), true);
            emit sourceAdded(false);
        } else {
            m_sources.append(source);
            m_entries.append(plugins);
            m_catalogOrder.clear();
            save();
            emit notice(tr("插件源已添加"), false);
            emit sourceAdded(true);
        }
        rebuild();
    });
    return true;
}
bool PluginManager::patchSource(const QString &id, const QString &name, bool enabled)
{
    if (m_catalogLoading || m_busy || m_closing)
        return false;
    for (auto &value : m_sources) {
        auto source = value.toMap();
        if (source.value("id") != id)
            continue;
        if (!name.trimmed().isEmpty())
            source["name"] = name.trimmed().left(128);
        source["enabled"] = enabled;
        value = source;
        m_sourceFilter.clear();
        save();
        rebuild();
        if (enabled)
            refreshCatalogImpl(RefreshMode::Force, false);
        return true;
    }
    return false;
}
bool PluginManager::removeSource(const QString &id)
{
    if (m_catalogLoading || m_busy || m_closing)
        return false;
    for (int i = 0; i < m_sources.size(); ++i)
        if (m_sources[i].toMap().value("id") == id) {
            if (m_sources[i].toMap().value("official").toBool())
                return false;
            m_sources.removeAt(i);
            for (int j = int(m_entries.size()) - 1; j >= 0; --j)
                if (m_entries[j].toMap().value("sourceId") == id)
                    m_entries.removeAt(j);
            m_sourceFilter.clear();
            save();
            rebuild();
            return true;
        }
    return false;
}
} // namespace EchoMusic
