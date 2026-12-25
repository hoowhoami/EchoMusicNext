#include "LogRedaction.h"
#include "SettingsKeys.h"
#include "PluginManager.h"
#include "SharingCommands.h"
#include "NetworkPreferences.h"
#include "PluginPackage.h"
#include "PluginPaths.h"
#include "PluginMarketplaceStats.h"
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
#include <QUuid>
#include "PluginManagerHelpers_p.h"
#include "PluginArchiveDownload_p.h"

namespace EchoMusic
{
using namespace PluginManagerDetail;
Q_DECLARE_LOGGING_CATEGORY(pluginMarketplaceLog)

bool PluginManager::install(const QString &key)
{
    if (m_busy || m_catalogLoading || m_closing || m_runtime.loading())
        return false;
    auto e = entry(key);
    if (e.isEmpty() || !e.value("compatible").toBool() ||
        !sourceIds().contains(e.value("sourceId").toString()))
        return false;
    const auto current = m_runtime.record(m_runtime.installationForId(e.value("id").toString()));
    if (m_batch && !availableUpdate(current, e))
        return false;
    m_pendingPluginId = e.value("id").toString();
    m_busy = true;
    m_installWasUpdate = !m_runtime.installationForId(e.value("id").toString()).isEmpty();
    m_installingKey = key;
    qCInfo(pluginMarketplaceLog).noquote().nospace()
        << "install started plugin=" << m_pendingPluginId
        << " source=" << e.value("sourceId").toString()
        << " version=" << e.value("version").toString() << " update=" << m_installWasUpdate;
    if (availableUpdate(current, e))
        beginUpdate(e, current);
    rebuild();
    const auto generation = m_generation;
    readManifest(key, [this, e, key, generation](QVariantMap manifest, QString error) mutable {
        if (m_closing || generation != m_generation || m_installingKey != key)
            return;
        if (!error.isEmpty()) {
            finishInstall(false, error);
            return;
        }
        e.insert("manifest", std::move(manifest));
        m_staging = QSharedPointer<QTemporaryDir>::create();
        if (!m_staging->isValid()) {
            finishInstall(false, tr("无法创建安装暂存目录"));
            return;
        }
        const auto archive = m_staging->path() + "/package.echomod";
        m_archiveDownload =
            QSharedPointer<PluginArchiveDownload>::create(archive, e.value("sha256").toString());
        get(
            QUrl(e.value("artifactUrl").toString()), 128 * 1024 * 1024,
            [this, e, archive](QByteArray, QString error, QVariantMap) {
                if (!error.isEmpty())
                    finishInstall(false, error);
                else
                    extractLocal(archive, e);
            },
            {}, 30000, {}, true, m_archiveDownload);
    });
    return true;
}
void PluginManager::extractLocal(const QString &archive, const QVariantMap &entry)
{
    if (!m_staging)
        m_staging = QSharedPointer<QTemporaryDir>::create();
    const auto stage = m_staging;
    auto *watcher = new QFutureWatcher<QPair<QString, QString>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, entry, stage] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (m_closing)
            return;
        if (!result.second.isEmpty()) {
            finishInstall(false, result.second);
            return;
        }
        const QVariantMap origin = entry.isEmpty()
                                       ? QVariantMap{{"kind", "local"}, {"name", tr("本地安装")}}
                                       : QVariantMap{{"kind", "marketplace"},
                                                     {"id", entry.value("sourceId")},
                                                     {"name", entry.value("sourceName")},
                                                     {"url", entry.value("sourceUrl")},
                                                     {"repository", entry.value("repository")},
                                                     {"ref", entry.value("ref")},
                                                     {"path", entry.value("path")},
                                                     {"artifact", entry.value("artifact")},
                                                     {"sha256", entry.value("sha256")}};
        m_pendingPluginId = localPluginId(result.first);
        installPrepared(result.first, origin,
                        entry.isEmpty() ? PluginPackage::inspectDirectory(result.first).manifest
                                        : entry.value("manifest").toMap(),
                        stage);
    });
    watcher->setFuture(QtConcurrent::run([archive, stage, entry]() -> QPair<QString, QString> {
        const auto unpacked = stage->path() + "/unpacked";
        if (const auto error = PluginPackage::extractArchive(archive, unpacked); !error.isEmpty())
            return {{}, error};
        QString candidate = unpacked;
        if (!QFileInfo(candidate + "/manifest.json").isFile())
            return {{}, "Archive must contain one plugin manifest"};
        const auto package = PluginPackage::inspectDirectory(candidate);
        if (!package.error.isEmpty())
            return {{}, package.error};
        if (!entry.isEmpty() && package.manifest != entry.value("manifest").toMap())
            return {{},
                    tr("插件包内清单与作者发布清单不一致，已停止安装。请刷新插件列表；若仍失败，请"
                       "联系插件作者。")};
        return {candidate, {}};
    }));
}
bool PluginManager::installLocal(const QUrl &url)
{
    if (!url.isLocalFile() || m_busy || m_catalogLoading || m_closing || m_runtime.loading())
        return false;
    const auto path = url.toLocalFile();
    qCInfo(pluginMarketplaceLog).noquote() << "local install path=" << safeLogField(path, 1024);
    if (QFileInfo(path).isDir()) {
        m_busy = true;
        m_installingKey.clear();
        emit changed();
        const auto package = PluginPackage::inspectDirectory(path);
        m_pendingPluginId = package.id;
        if (!package.error.isEmpty()) {
            finishInstall(false, package.error);
            return true;
        }
        installPrepared(path, {{"kind", "local"}, {"name", tr("本地安装")}}, package.manifest);
        return true;
    }
    if (!path.endsWith(".echomod", Qt::CaseInsensitive)) {
        emit notice(tr("请拖入 .echomod 插件包或开发目录"), true);
        return false;
    }
    m_busy = true;
    m_installingKey.clear();
    emit changed();
    extractLocal(path, {});
    return true;
}
void PluginManager::installPrepared(const QString &directory, const QVariantMap &origin,
                                    const QVariantMap &manifest,
                                    QSharedPointer<QTemporaryDir> lease)
{
    const auto id = manifest.value("id").toString();
    const auto current = m_runtime.record(m_runtime.installationForId(id));
    if (!current.isEmpty() && PluginPaths::sourceIdentity(current.value("origin").toMap()) !=
                                  PluginPaths::sourceIdentity(origin)) {
        if (m_batch) {
            finishInstall(false, tr("插件安装来源已变化，请重新检查更新"));
            return;
        }
        m_replacement = {directory, origin, manifest, current, std::move(lease)};
        const auto label = [](const QVariantMap &source) {
            return source.value("kind") == "marketplace"
                       ? source.value("repository", source.value("name")).toString()
                       : tr("本地安装");
        };
        m_replacementRequest = {{"requestId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                {"id", id},
                                {"name", manifest.value("name", id)},
                                {"installedVersion", current.value("version")},
                                {"version", manifest.value("version")},
                                {"previousSource", label(current.value("origin").toMap())},
                                {"source", label(origin)}};
        emit changed();
        return;
    }
    if (!m_runtime.installDirectory(directory, origin, manifest, std::move(lease)))
        finishInstall(false, tr("插件无法安装：清单已变更、依赖不满足或运行时正忙"));
}
void PluginManager::decideReplacement(const QString &requestId, bool accept)
{
    if (m_closing || m_replacementRequest.isEmpty() ||
        m_replacementRequest.value("requestId") != requestId)
        return;
    auto pending = std::move(m_replacement);
    m_replacement = {};
    m_replacementRequest.clear();
    if (!accept) {
        finishInstall(false, tr("已取消覆盖安装"), true);
        return;
    }
    const auto current =
        m_runtime.record(m_runtime.installationForId(pending.manifest.value("id").toString()));
    // A confirmation only applies to the installation/version shown to the user.
    if (current.value("installationId") != pending.installed.value("installationId") ||
        current.value("contentHash") != pending.installed.value("contentHash") ||
        current.value("origin") != pending.installed.value("origin")) {
        finishInstall(false, tr("已安装插件发生变化，请重新安装"));
        return;
    }
    emit changed();
    if (!m_runtime.installDirectory(pending.directory, pending.origin, pending.manifest,
                                    std::move(pending.lease),
                                    PluginPaths::sourceIdentity(current.value("origin").toMap())))
        finishInstall(false, tr("插件无法安装：清单已变更、依赖不满足或运行时正忙"));
}
bool PluginManager::installLocalBatch(const QList<QUrl> &urls)
{
    if (urls.isEmpty() || urls.size() > 128 || m_closing)
        return false;
    if (m_localBatch) {
        if (m_localTotal + urls.size() > 128)
            return false;
        // Native file-open events arrive separately, including while the first
        // file is being captured. Keep them in the same bounded install queue.
        m_localQueue.append(urls);
        m_localTotal += int(urls.size());
        rebuild();
        return true;
    }
    if (m_busy)
        return false;
    m_localQueue = urls;
    m_localTotal = int(urls.size());
    m_localDone = 0;
    m_localFailed = false;
    m_localCancelled = false;
    m_localBatch = true;
    startLocalNext();
    return true;
}
void PluginManager::startLocalNext()
{
    if (m_closing || m_localQueue.isEmpty())
        return;
    if (m_runtime.loading() || m_catalogLoading) {
        m_busy = true;
        m_localWaiting = true;
        qCInfo(pluginMarketplaceLog)
            << "local install queued count=" << m_localQueue.size()
            << "catalogLoading=" << m_catalogLoading << "runtimeLoading=" << m_runtime.loading();
        emit notice(tr("插件列表刷新完成后将自动安装"), false, true);
        rebuild();
        return;
    }
    m_busy = false;
    const auto next = m_localQueue.takeFirst();
    if (!installLocal(next))
        finishInstall(false, tr("无法安装所拖入的插件，请使用 .echomod 插件包或开发目录"));
}
void PluginManager::finishInstall(bool success, const QString &error, bool cancelled)
{
    const auto diagnostic =
        QStringLiteral("install finished plugin=%1 installation=%2 success=%3 error=%4")
            .arg(m_pendingPluginId, m_pendingInstallation)
            .arg(success)
            .arg(safeLogField(error, 1536));
    if (success || cancelled)
        qCInfo(pluginMarketplaceLog).noquote() << diagnostic;
    else
        qCWarning(pluginMarketplaceLog).noquote() << diagnostic;
    if (!m_activeUpdate.isEmpty()) {
        auto &job = m_updateJobs[m_activeUpdate];
        job.status = success ? TaskCenterModel::Completed : TaskCenterModel::Error;
        job.error = error;
        m_activeUpdate.clear();
    }
    const auto selected = entry(m_installingKey);
    if (!selected.isEmpty())
        reportInstallation(selected, success);
    m_busy = false;
    m_installingKey.clear();
    m_archiveDownload.clear();
    m_staging.clear();
    m_replacement = {};
    m_replacementRequest.clear();
    m_pendingPluginId.clear();
    m_pendingInstallation.clear();
    if (m_shareInstalling) {
        m_shareInstalling = false;
        m_shareInstallError = success || cancelled ? QString() : error;
        resolveShared();
        if (success)
            emit sharedInstalled();
    }
    if (m_localBatch) {
        ++m_localDone;
        m_localFailed = m_localFailed || (!success && !cancelled);
        m_localCancelled = m_localCancelled || cancelled;
        if (!success)
            emit notice(error, !cancelled);
        if (!m_localQueue.isEmpty() && !m_closing) {
            m_busy = true;
            rebuild();
            QTimer::singleShot(0, this, &PluginManager::startLocalNext);
            return;
        }
        m_localBatch = false;
        rebuild();
        emit notice(m_localFailed      ? tr("批量安装完成，部分插件安装失败")
                    : m_localCancelled ? tr("批量安装完成，已跳过取消的插件")
                                       : tr("插件安装完成"),
                    m_localFailed);
        return;
    }
    m_updateFailed = m_updateFailed || (!success && !cancelled);
    if (m_batch)
        ++m_batchDone;
    rebuild();
    if (!m_updateQueue.isEmpty() && !m_closing) {
        m_busy = true;
        m_installingKey = m_updateQueue.first();
        rebuild();
        QTimer::singleShot(0, this, &PluginManager::startUpdateNext);
        return;
    }
    const bool wasBatch = m_batch;
    m_batch = false;
    emit changed();
    emit notice(success && !m_updateFailed ? wasBatch ? tr("插件全部更新完成") : tr("插件安装完成")
                : error.isEmpty()          ? tr("部分插件更新失败")
                                           : error,
                (!success && !cancelled) || m_updateFailed);
    m_updateFailed = false;
}
void PluginManager::startUpdateNext()
{
    if (m_closing || m_updateQueue.isEmpty())
        return;
    if (m_runtime.loading()) {
        QTimer::singleShot(25, this, &PluginManager::startUpdateNext);
        return;
    }
    const auto next = m_updateQueue.takeFirst();
    m_busy = false;
    if (!install(next)) {
        const auto selected = entry(next);
        if (!selected.isEmpty())
            beginUpdate(selected, m_runtime.record(m_runtime.installationForId(
                                      selected.value("id").toString())));
        finishInstall(false, tr("插件更新未能开始"));
    }
}
void PluginManager::updateAll()
{
    QStringList keys;
    for (const auto &value : catalogOffers()) {
        const auto e = value.toMap();
        keys.append(e.value("key").toString());
    }
    updateBatch(keys);
}
void PluginManager::updateBatch(const QStringList &keys)
{
    if (m_busy || m_catalogLoading || m_closing || m_batch || m_runtime.loading())
        return;
    QSet<QString> requestedIds;
    for (const auto &key : keys)
        requestedIds.insert(entry(key).value("id").toString());
    for (const auto &value : catalogOffers()) {
        const auto e = value.toMap();
        const auto key = e.value("key").toString();
        const auto current =
            m_runtime.record(m_runtime.installationForId(e.value("id").toString()));
        if (availableUpdate(current, e) && sourceIds().contains(e.value("sourceId").toString()) &&
            requestedIds.contains(e.value("id").toString())) {
            m_updateQueue.append(key);
        }
    }
    if (!m_updateQueue.isEmpty()) {
        m_batch = true;
        m_batchTotal = int(m_updateQueue.size());
        m_batchDone = 0;
        startUpdateNext();
    }
}
} // namespace EchoMusic
