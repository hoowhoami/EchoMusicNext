#include "LogRedaction.h"
#include "SettingsKeys.h"
#include "PluginRuntime.h"
#include "EchoUiPartRegistry.h"
#include "AccountService.h"
#include "AppIconService.h"
#include "ThemeStore.h"
#include "StorageSnapshot.h"
#include "EchoPluginFilePicker.h"
#include "PlaybackService.h"
#include <QCryptographicHash>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QFileInfo>
#include <QDir>
#include <QUuid>
#include <QThread>
#include <QDateTime>
#include <QLoggingCategory>
#include <QMetaEnum>
#include <utility>
#include "PluginRuntimeHelpers_p.h"
namespace EchoMusic
{
using namespace PluginRuntimeDetail;
Q_LOGGING_CATEGORY(pluginRuntimeLog, "echo.plugins.runtime", QtInfoMsg)

void PluginSettlement::resolved()
{
    if (std::exchange(m_done, true))
        return;
    timeout.stop();
    auto callback = std::exchange(complete, {});
    if (callback)
        callback({});
    deleteLater();
}
void PluginSettlement::rejected(const QString &message)
{
    if (std::exchange(m_done, true))
        return;
    timeout.stop();
    auto callback = std::exchange(complete, {});
    if (callback)
        callback(message.isEmpty() ? "Plugin Promise rejected" : message);
    deleteLater();
}
void PluginSettlement::invalidate()
{
    m_done = true;
    timeout.stop();
    complete = {};
    deleteLater();
}
PluginRuntime::PluginRuntime(QQmlEngine &engine, EchoMusic::SettingsStore &preferences,
                             PluginHost host, QString root, bool safeMode)
    : m_engine(engine), m_preferences(preferences), m_host(host), m_root(PluginPaths(root).root()),
      m_safeMode(safeMode ||
                 preferences.value(EchoMusic::SettingsKeys::Plugins::SafeMode, false).toBool())
{
    // Header counts describe installations and user preferences, independent
    // of intermediate activation, retirement and callback notifications.
    connect(this, &PluginRuntime::rowsInserted, this, &PluginRuntime::countsChanged);
    connect(this, &PluginRuntime::rowsRemoved, this, &PluginRuntime::countsChanged);
    auto *uiRegistry = EchoUiPartRegistry::forEngine(engine);
    m_uiAccount = QString::number(m_host.account.userId());
    const auto restoreUi = [this, uiRegistry] {
        m_uiPreferencesLoading = true;
        m_uiAccount = QString::number(m_host.account.userId());
        uiRegistry->setPreferences(m_preferences.value(SettingsKeys::Plugins::UiComposition)
                                       .toMap()
                                       .value(m_uiAccount)
                                       .toMap());
        m_uiPreferencesLoading = false;
    };
    restoreUi();
    connect(uiRegistry, &EchoUiPartRegistry::preferencesChanged, this, [this, uiRegistry] {
        if (m_uiPreferencesLoading)
            return;
        auto accounts = m_preferences.value(SettingsKeys::Plugins::UiComposition).toMap();
        accounts[m_uiAccount] = uiRegistry->preferences();
        m_preferences.setValue(SettingsKeys::Plugins::UiComposition, accounts);
    });
    connect(&m_host.account, &AccountService::changed, this, [this, restoreUi] {
        if (m_uiAccount != QString::number(m_host.account.userId()))
            restoreUi();
    });
    connect(this, &PluginRuntime::pluginFailed, this,
            [this](const QString &id, const QString &message) {
                qCWarning(pluginRuntimeLog).noquote().nospace()
                    << "exception plugin=" << id << " installation=" << installationForId(id)
                    << " error=" << safeLogField(message, 1536);
            });
    connect(this, &PluginRuntime::notice, this, [](const QString &message, bool warning) {
        if (warning)
            qCWarning(pluginRuntimeLog).noquote()
                << "runtime error=" << safeLogField(message, 1536);
    });
    connect(this, &PluginRuntime::managementStarted, this,
            [](const QString &installation, const QString &id) {
                qCInfo(pluginRuntimeLog).noquote().nospace()
                    << "management started plugin=" << id << " installation=" << installation;
            });
    connect(this, &PluginRuntime::managementFinished, this,
            [](const QString &installation, bool success, const QString &error) {
                const auto message =
                    QStringLiteral("management finished installation=%1 success=%2 error=%3")
                        .arg(installation)
                        .arg(success)
                        .arg(safeLogField(error, 1536));
                if (success)
                    qCInfo(pluginRuntimeLog).noquote() << message;
                else
                    qCWarning(pluginRuntimeLog).noquote() << message;
            });
    if (!m_host.appIcons)
        m_host.appIcons = new AppIconService(
            this, QFileInfo(preferences.fileName()).absolutePath() + "/app-icons");
    // Wait for activation and icon decoding/writes to settle before withdrawing
    // persisted shortcuts that no enabled plugin republishes (including safe mode).
    const auto reconcileStartupIcons = [this] {
        if (m_iconsStartupReconciled || !m_started || m_closing || loading() ||
            !m_host.appIcons->drained())
            return;
        m_iconsStartupReconciled = true;
        m_host.appIcons->refresh();
    };
    connect(this, &PluginRuntime::loadingChanged, this, reconcileStartupIcons,
            Qt::QueuedConnection);
    connect(m_host.appIcons, &AppIconService::drainedChanged, this, reconcileStartupIcons,
            Qt::QueuedConnection);
    m_host.management = this;
    m_host.permissions = new PluginPermissionStore(preferences, this);
    m_fileService = new PluginFileService(m_root, this);
    m_host.files = m_fileService;
    connect(m_fileService, &PluginFileService::mediaRevoked, &m_host.playback,
            &PlaybackService::revokePluginMedia);
    connect(m_fileService, &PluginFileService::closed, this, &PluginRuntime::checkClosed);
    connect(m_fileService, &PluginFileService::selectionRequested, this,
            [this](const QVariantMap &grant) {
                if (m_closing || m_maintenance)
                    return;
                if (EchoPluginFilePicker::busy()) {
                    emit notice(tr("另一个文件选择窗口尚未关闭"), true);
                    return;
                }
                const QVariantMap options{
                    {"purpose", tr("重新授权 %1").arg(grant.value("name").toString())},
                    {"access", grant.value("access")},
                    {"persist", grant.value("persistent")},
                    {"defaultPath", grant.value("displayPath")}};
                auto *picker =
                    new EchoPluginFilePicker(grant.value("pluginName").toString(),
                                             grant.value("kind") == "directory", options, this);
                connect(picker, &EchoPluginFilePicker::selected, this,
                        [this, grant](const QStringList &paths) {
                            if (m_closing || paths.isEmpty())
                                return;
                            PluginFileOwner owner{grant.value("installationId").toString(),
                                                  grant.value("pluginId").toString(),
                                                  grant.value("pluginName").toString(),
                                                  {},
                                                  {}};
                            m_fileService->request(owner, "grant",
                                                   {{"paths", paths},
                                                    {"kind", grant.value("kind")},
                                                    {"access", grant.value("access")},
                                                    {"persist", grant.value("persistent")},
                                                    {"replaceId", grant.value("id")}});
                        });
                picker->open();
            });
    connect(this, &PluginRuntime::loadingChanged, this, &PluginRuntime::advanceRefresh,
            Qt::QueuedConnection);
    const auto failRefresh = [this] {
        if (refreshingInstalled())
            m_refreshFeedback = RefreshFeedback::Failed;
    };
    connect(this, &PluginRuntime::pluginFailed, this, failRefresh);
    connect(this, &PluginRuntime::managementFinished, this,
            [failRefresh](const QString &, bool success, const QString &) {
                if (!success)
                    failRefresh();
            });
}
PluginRuntime::~PluginRuntime()
{
    Q_ASSERT(m_imports == 0);
    for (const auto &entry : m_entries)
        Q_ASSERT(!entry->context);
}
int PluginRuntime::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}
QVariant PluginRuntime::data(const QModelIndex &item, int role) const
{
    if (!item.isValid() || item.row() < 0 || item.row() >= rowCount())
        return {};
    const auto &entry = *m_entries[size_t(item.row())];
    switch (role) {
    case IdRole:
        return entry.package.id;
    case NameRole:
        return entry.package.name;
    case VersionRole:
        return entry.package.version;
    case StateRole:
        return int(entry.state);
    case EnabledRole:
        return entry.enabled;
    case ErrorRole:
        return entry.error;
    case InstallationRole:
        return entry.package.installationId;
    case RecordRole:
        return record(entry.package.installationId);
    case InstalledAtRole:
        return entry.installedAt;
    default:
        return {};
    }
}
QHash<int, QByteArray> PluginRuntime::roleNames() const
{
    return {{IdRole, "pluginId"},
            {NameRole, "pluginName"},
            {VersionRole, "pluginVersion"},
            {StateRole, "pluginState"},
            {EnabledRole, "pluginEnabled"},
            {ErrorRole, "pluginError"},
            {InstallationRole, "installationId"},
            {RecordRole, "pluginRecord"},
            {InstalledAtRole, "installedAt"}};
}
PluginRuntime::Entry *PluginRuntime::find(const QString &installation) const
{
    for (const auto &entry : m_entries)
        if (entry->package.installationId == installation)
            return entry.get();
    return nullptr;
}
EchoPluginContext *PluginRuntime::context(const QString &installation) const
{
    auto *entry = find(installation);
    return entry ? entry->context.data() : nullptr;
}
PluginRuntime::State PluginRuntime::state(const QString &installation) const
{
    auto *entry = find(installation);
    return entry ? entry->state : Invalid;
}
bool PluginRuntime::loading() const
{
    if (m_reconcileQueued && !m_closing && !m_safeMode && !m_maintenance)
        return true;
    if (m_imports || m_refreshing || m_startScanPending)
        return true;
    for (const auto &entry : m_entries)
        if (entry->retirementPending || entry->state == Discovered || entry->state == Activating ||
            entry->state == Deactivating)
            return true;
    return false;
}
void PluginRuntime::changed(Entry &entry, Change change)
{
    const auto diagnostic =
        QStringLiteral(
            "state plugin=%1 installation=%2 version=%3 state=%4 enabled=%5 mutation=%6 error=%7")
            .arg(entry.package.id, entry.package.installationId, entry.package.version,
                 QString::fromLatin1(QMetaEnum::fromType<State>().valueToKey(entry.state)))
            .arg(entry.enabled)
            .arg(int(entry.mutation))
            .arg(safeLogField(entry.error, 1536));
    if (entry.lastDiagnostic != diagnostic) {
        entry.lastDiagnostic = diagnostic;
        if (!entry.error.isEmpty())
            qCWarning(pluginRuntimeLog).noquote() << diagnostic;
        else
            qCInfo(pluginRuntimeLog).noquote() << diagnostic;
    }
    queueReconcile();
    emit catalogChanged();
    if (entry.state == Failed && !entry.error.isEmpty() &&
        entry.failure.value("message").toString() != entry.error) {
        entry.failure = {{"message", entry.error},
                         {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                         {"reason", "运行异常"}};
        m_preferences.setValue(EchoMusic::SettingsKeys::Plugins::FailuresPrefix +
                                   entry.package.installationId,
                               entry.failure);
    }
    if (!std::exchange(m_loadingNotification, true)) {
        QTimer::singleShot(0, this, [this] {
            m_loadingNotification = false;
            emit loadingChanged();
        });
    }
    for (size_t i = 0; i < m_entries.size(); ++i)
        if (m_entries[i].get() == &entry) {
            const auto row = index(int(i));
            if (change == Change::Package)
                emit dataChanged(row, row);
            else
                emit dataChanged(row, row, {StateRole, EnabledRole, ErrorRole, RecordRole});
            break;
        }
}
QVariantMap PluginRuntime::installationRecord(const Entry &entry) const
{
    return {{"id", entry.package.id},
            {"installation", entry.package.installationId},
            {"source", entry.source},
            {"origin", entry.origin},
            {"enabled", entry.enabled},
            {"transaction", QFileInfo(entry.transaction).fileName()},
            {"contentHash", entry.package.contentHash},
            {"installedAt", entry.installedAt > 0 ? QVariant(entry.installedAt) : QVariant()}};
}
bool PluginRuntime::persist()
{
    QVariantList catalog;
    for (const auto &entry : m_entries) {
        if (entry->newInstall && entry->mutation != Entry::None)
            continue;
        auto record = installationRecord(*entry);
        if (entry->mutation != Entry::None && !entry->newInstall) {
            record["source"] = entry->previousSource;
            record["origin"] = entry->previousOrigin;
            record["transaction"] = QFileInfo(entry->previousTransaction).fileName();
        }
        if (PluginPaths::validId(record.value("id").toString()))
            catalog.append(record);
    }
    m_storeError = PluginInstallationStore(m_root).save(catalog);
    return m_storeError.isEmpty();
}
bool PluginRuntime::setEnabled(const QString &installation, bool enabled)
{
    auto *entry = find(installation);
    if (entry && !enabled && entry->newInstall && entry->mutation == Entry::Updating &&
        entry->state == Activating && !m_closing && !m_maintenance) {
        entry->enabled = false;
        emit countsChanged();
        entry->transactionError = tr("插件安装已取消");
        entry->mutation = Entry::Rollback;
        entry->applying = false;
        entry->pendingPackage = entry->previousPackage;
        entry->origin = entry->previousOrigin;
        entry->source = entry->previousSource;
        retire(*entry, Disabled);
        return true;
    }
    if (!entry || m_closing || m_maintenance || (enabled && m_imports) ||
        entry->state == Discovered || entry->state == Invalid || entry->state == Incompatible ||
        entry->mutation != Entry::None || entry->state == Deactivating ||
        (enabled && entry->state == Activating)) {
        emit notice(tr("插件启停失败，请稍后重试"), true);
        return false;
    }
    const bool previousEnabled = entry->enabled;
    entry->enabled = enabled;
    if (!persist()) {
        entry->enabled = previousEnabled;
        emit notice(m_storeError, true);
        return false;
    }
    if (!enabled && !entry->context && entry->state == Blocked) {
        entry->state = Disabled;
        entry->error.clear();
    }
    if (previousEnabled != enabled)
        emit countsChanged();
    changed(*entry);
    if (!enabled && entry->context)
        retire(*entry, Disabled);
    else if (enabled && !m_safeMode && !entry->context) {
        if (entry->state == Failed) {
            entry->state = Disabled;
            entry->error.clear();
            changed(*entry);
        }
        queueReconcile();
    }
    emit notice(enabled ? tr("插件已启用") : tr("插件已禁用"), false);
    return true;
}
bool PluginRuntime::reload(const QString &installation)
{
    auto *entry = find(installation);
    if (!entry || m_closing || m_maintenance || m_imports || entry->state == Discovered ||
        entry->state == Deactivating || entry->state == Activating ||
        entry->mutation != Entry::None)
        return false;
    const auto source = QFileInfo::exists(entry->source)
                            ? entry->source
                            : PluginPaths(m_root).code(entry->package.id);
    return installDirectory(source, entry->origin);
}
bool PluginRuntime::retry(const QString &installation)
{
    auto *entry = find(installation);
    if (!entry || m_closing || m_safeMode || entry->context ||
        (entry->state != Failed && entry->state != Blocked))
        return false;
    return setEnabled(installation, true);
}
EchoPluginOperation *PluginRuntime::executeCommand(const QString &installation, const QString &id,
                                                   const QVariantMap &arguments)
{
    auto *entry = find(installation);
    return entry && entry->state == Active && entry->context
               ? entry->context->executeCommand(id, arguments)
               : nullptr;
}
int PluginRuntime::enabledCount() const
{
    return int(std::count_if(m_entries.begin(), m_entries.end(),
                             [](const auto &entry) { return entry->enabled; }));
}
QString PluginRuntime::installationForId(const QString &id) const
{
    for (const auto &entry : m_entries)
        if (entry->package.id == id)
            return entry->package.installationId;
    return {};
}
QVariantMap PluginRuntime::record(const QString &installation) const
{
    const auto *entry = find(installation);
    if (!entry)
        return {};
    QString status =
        !entry->enabled                ? tr("已禁用")
        : m_safeMode                   ? tr("安全模式")
        : entry->state == Active       ? tr("运行中")
        : entry->state == Failed       ? tr("出错")
        : entry->state == Invalid      ? tr("无效")
        : entry->state == Incompatible ? tr("不兼容")
        : entry->state == Blocked      ? tr("依赖未就绪")
        : entry->state == Activating || entry->state == Deactivating || entry->state == Discovered
            ? tr("加载中")
            : tr("未运行");
    auto result = entry->package.manifest;
    if (entry->state == Invalid)
        result.remove("changelog");
    result.insert("installationId", installation);
    result.insert("contentHash", entry->package.contentHash);
    result.insert("installedAt",
                  entry->installedAt > 0 ? QVariant(entry->installedAt) : QVariant());
    result.insert("status", status);
    result.insert("enabled", entry->enabled);
    result.insert("busy", entry->retirementPending || entry->mutation != Entry::None ||
                              entry->state == Discovered || entry->state == Activating ||
                              entry->state == Deactivating);
    result.insert("compatible", entry->state != Invalid && entry->state != Incompatible);
    result.insert("platforms", entry->package.platforms);
    result.insert("platformLabel", entry->package.platformLabel());
    result.insert("platformIncompatible", entry->package.platformIncompatible);
    result.insert("architectureIncompatible", entry->package.architectureIncompatible());
    result.insert("versionIncompatible", entry->package.versionIncompatible);
    // A split archive declares its one exact target. Never infer a previous CPU
    // from a universal package, an OS-only constraint or a version failure.
    result.insert("needsReinstall", entry->package.platformIncompatible &&
                                        entry->package.platforms.size() == 1 &&
                                        PluginPackage::isTarget(entry->package.platforms.first()));
    result.insert("dependencyBlocked", entry->state == Blocked);
    result.insert("error", entry->error);
    result.insert("failure", entry->failure);
    result.insert("active", entry->state == Active);
    result.insert("settingsAvailable", entry->context && entry->context->active() &&
                                           !entry->context->ui()->settingsComponent().isEmpty());
    result.insert("sourceName", entry->origin.value("name", tr("本地安装")));
    result.insert("origin", entry->origin);
    result.insert("codeDirectory", PluginPaths(m_root).code(entry->package.id));
    result.insert("dataDirectory", PluginPaths(m_root).data(entry->package.id));
    result.insert("iconUrl", QUrl::fromLocalFile(entry->package.resolve(
                                 entry->package.manifest.value("icon").toString())));
    return result;
}
void PluginRuntime::openWindow(const QString &installation, const QString &windowId)
{
    auto *scope = context(installation);
    if (!scope || !scope->active() || !scope->committed()) {
        emit notice(tr("请先启用插件"), true);
        return;
    }
    auto *op = scope->windows()->show(windowId);
    const auto done = [this, op] {
        if (op->state() == EchoPluginOperation::Failed)
            emit notice(op->errorMessage(), true);
    };
    if (op->finished())
        done();
    else
        connect(op, &EchoPluginOperation::completed, this, done);
}
bool PluginRuntime::clearFailure(const QString &installation)
{
    auto *entry = find(installation);
    if (!entry || !entry->error.isEmpty())
        return false;
    entry->failure.clear();
    m_preferences.remove(EchoMusic::SettingsKeys::Plugins::FailuresPrefix + installation);
    changed(*entry);
    return true;
}
bool PluginRuntime::setSafeMode(bool enabled)
{
    if (m_closing || m_maintenance || loading())
        return false;
    if (m_safeMode == enabled)
        return true;
    m_safeMode = enabled;
    qCInfo(pluginRuntimeLog) << "safe mode enabled=" << enabled;
    m_preferences.setValue(EchoMusic::SettingsKeys::Plugins::SafeMode, enabled);
    m_preferences.sync();
    // Mode changes the displayed status, not the installed packages or their
    // enabled preferences. Retirement already notifies each affected row.
    if (enabled) {
        for (int i = 0; i < rowCount(); ++i) {
            auto &entry = *m_entries[size_t(i)];
            if (entry.context)
                retire(entry, Disabled);
            else if (entry.enabled)
                emit dataChanged(index(i), index(i), {RecordRole});
        }
    } else if (rowCount()) {
        queueReconcile();
        emit dataChanged(index(0), index(rowCount() - 1), {RecordRole});
    }
    emit safeModeChanged();
    emit loadingChanged();
    emit notice(enabled ? tr("插件安全模式已开启") : tr("插件安全模式已关闭"), false);
    return true;
}
void PluginRuntime::shutdown()
{
    if (std::exchange(m_closing, true))
        return;
    qCInfo(pluginRuntimeLog) << "shutdown started plugins=" << rowCount();
    // Preserve user choices before leases and plugin cleanup callbacks
    // start withdrawing contributions.
    m_host.theme.extensions()->beginShutdown();
    if (m_host.appIcons)
        m_host.appIcons->beginShutdown();
    for (auto *picker : findChildren<EchoPluginFilePicker *>())
        picker->cancel();
    if (auto ready = std::exchange(m_maintenanceReady, {}))
        ready(false);
    for (const auto &entry : m_entries)
        if (entry->context)
            retire(*entry, Disabled);
    checkClosed();
}
bool PluginRuntime::beginBackupSnapshot(std::function<void(bool)> ready)
{
    if (m_closing || m_maintenance || loading())
        return false;
    for (const auto &entry : m_entries)
        if (entry->mutation != Entry::None)
            return false;
    m_maintenance = true;
    emit loadingChanged();
    m_fileService->freezeStorage(true);
    QList<QPointer<EchoPluginContext>> scopes;
    for (const auto &entry : m_entries)
        if (entry->context) {
            entry->context->freezeStorage(true);
            scopes.append(entry->context);
        }
    const auto pending = std::make_shared<int>(scopes.size() + 1);
    const auto valid = std::make_shared<bool>(true);
    const auto arrive = [this, pending, valid, ready](bool ok) {
        *valid = *valid && ok;
        if (--*pending == 0)
            ready(*valid && m_maintenance && !m_closing);
    };
    for (auto scope : scopes)
        scope->storageBarrier([arrive] { arrive(true); });
    m_fileService->snapshotBarrier(arrive);
    return true;
}
bool PluginRuntime::beginMaintenance(std::function<void(bool)> ready)
{
    if (m_closing || m_maintenance || loading())
        return false;
    for (const auto &entry : m_entries)
        if (entry->mutation != Entry::None)
            return false;
    m_maintenance = true;
    emit loadingChanged();
    m_maintenanceReady = std::move(ready);
    for (const auto &entry : m_entries)
        if (entry->context)
            retire(*entry, Disabled);
    QTimer::singleShot(0, this, &PluginRuntime::checkMaintenance);
    return true;
}
void PluginRuntime::checkMaintenance()
{
    if (!m_maintenance || !m_maintenanceReady || m_closing)
        return;
    for (const auto &entry : m_entries)
        if (entry->context)
            return;
    auto ready = std::exchange(m_maintenanceReady, {});
    ready(true);
}
void PluginRuntime::endMaintenance()
{
    if (!m_maintenance)
        return;
    m_maintenance = false;
    m_fileService->freezeStorage(false);
    for (const auto &entry : m_entries)
        if (entry->context)
            entry->context->freezeStorage(false);
    auto ready = std::exchange(m_maintenanceReady, {});
    if (ready)
        ready(false);
    queueReconcile();
    emit loadingChanged();
}
QVariantList PluginRuntime::backupEntries() const
{
    Q_ASSERT(m_maintenance || m_closed);
    QVariantList entries;
    for (const auto &entry : m_entries) {
        if (!entry->package.error.isEmpty() || entry->package.root.isEmpty())
            continue;
        auto origin = entry->origin;
        if (!origin.contains("kind"))
            origin.insert("kind", "local");
        origin.remove("directory");
        origin.remove("file");
        entries.append(QVariantMap{{"id", entry->package.id},
                                   {"name", entry->package.name},
                                   {"installation", entry->package.installationId},
                                   {"root", entry->package.root},
                                   {"origin", origin},
                                   {"enabled", entry->enabled}});
    }
    return entries;
}
void PluginRuntime::checkClosed()
{
    if (!m_closing || m_closed || m_imports)
        return;
    for (const auto &entry : m_entries)
        if (entry->context)
            return;
    if (!m_fileService->isClosed()) {
        if (!std::exchange(m_fileShutdown, true))
            m_fileService->shutdown();
        return;
    }
    m_closed = true;
    qCInfo(pluginRuntimeLog) << "shutdown drained";
    // One queued boundary releases pending page delegates/context deleteLater.
    QTimer::singleShot(0, this, [this] { emit closed(); });
}
} // namespace EchoMusic
