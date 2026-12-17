#include "PluginRuntime.h"
#include "PluginManager.h"
#include <QMetaEnum>

namespace EchoMusic
{
void PluginRuntime::attachManager(PluginManager &manager)
{
    m_manager = &manager;
    connect(&manager, &PluginManager::changed, this, [this, busy = manager.busy()]() mutable {
        if (m_manager && busy != m_manager->busy()) {
            busy = m_manager->busy();
            emit managementBusyChanged();
        }
    });
    connect(&manager, &QObject::destroyed, this, &PluginRuntime::managementBusyChanged);
    emit managementBusyChanged();
}

void PluginRuntime::watchInstalled(QObject *owner, const std::function<void()> &notify)
{
    connect(this, &PluginRuntime::catalogChanged, owner, notify);
    connect(this, &PluginRuntime::countsChanged, owner, notify);
    connect(this, &PluginRuntime::loadingChanged, owner, notify);
    connect(this, &PluginRuntime::managementBusyChanged, owner, notify);
    connect(this, &PluginRuntime::safeModeChanged, owner, notify);
}

bool PluginRuntime::managementBusy() const
{
    return m_closing || m_maintenance || loading() || (m_manager && m_manager->busy());
}

// retire() drains consumers of optional providers too. Follow the entire live
// chain once per snapshot, without asking the dependency solver for every row.
QSet<QString> PluginRuntime::protectedProviders(const QString &caller) const
{
    QHash<QString, const Entry *> live;
    for (const auto &entry : m_entries)
        if (entry->context)
            live.insert(entry->package.id, entry.get());
    QSet<QString> providers;
    QList<const Entry *> pending{find(caller)};
    while (!pending.isEmpty()) {
        const auto *entry = pending.takeLast();
        if (!entry || providers.contains(entry->package.id))
            continue;
        providers.insert(entry->package.id);
        for (const auto &id :
             entry->package.dependencies.keys() + entry->package.optionalDependencies.keys())
            if (const auto *provider = live.value(id))
                pending.append(provider);
            else
                // A disabled optional provider can fail during activation and
                // cause retire() to drain the caller before it receives a result.
                providers.insert(id);
    }
    return providers;
}

QVariantMap PluginRuntime::managementRow(const Entry &entry, const QString &caller,
                                         const QSet<QString> &providers, bool busy) const
{
    const auto &package = entry.package;
    QString reason;
    if (package.installationId == caller)
        reason = "SelfTarget";
    else if (entry.state == Invalid || entry.state == Incompatible)
        reason = "Incompatible";
    else if (m_safeMode)
        reason = "SafeMode";
    else if (busy || entry.retirementPending || entry.mutation != Entry::None)
        reason = "Busy";
    else if (providers.contains(package.id))
        reason = "CallerDependency";
    // Do not forward record(): it includes paths, manifest extensions and failure details.
    return {{"installationId", package.installationId},
            {"id", package.id},
            {"name", package.name},
            {"version", package.version},
            {"enabled", entry.enabled},
            {"state", QString::fromLatin1(QMetaEnum::fromType<State>().valueToKey(entry.state))},
            {"canToggle", reason.isEmpty()},
            {"reason", reason}};
}

QVariantList PluginRuntime::installedPlugins(const QString &caller) const
{
    const auto providers = protectedProviders(caller);
    const bool busy = managementBusy();
    QVariantList rows;
    rows.reserve(rowCount());
    for (const auto &entry : m_entries)
        if (!entry->newInstall)
            rows.append(managementRow(*entry, caller, providers, busy));
    return rows;
}

QString PluginRuntime::targetIdentity(const QString &installation) const
{
    const auto *entry = find(installation);
    return entry && !entry->newInstall ? entry->package.contentHash : QString();
}

QString PluginRuntime::changeEnabled(const QString &caller, const QString &installation,
                                     const QString &identity, bool enabled, QVariantMap &result)
{
    const auto *source = find(caller);
    const auto *entry = find(installation);
    if (!entry || entry->newInstall)
        return "NotFound";
    if (!source || source->state != Active || source->retirementPending)
        return "Busy";
    const auto providers = protectedProviders(caller);
    result = managementRow(*entry, caller, providers, managementBusy());
    const auto reason = result.value("reason").toString();
    if (!reason.isEmpty())
        return reason;
    if (identity != entry->package.contentHash)
        return "TargetChanged";
    if (entry->enabled == enabled)
        return {};
    if (enabled) {
        // A conflict, optional dependency or ordering cycle can block the caller
        // indirectly. Only preflight the requested write, never activate here.
        const auto plan = dependencyPlan(nullptr, entry);
        if (plan.errors.contains(source->package.id))
            return "CallerConflict";
    }
    if (!setEnabled(installation, enabled))
        return "StorageError";
    result = managementRow(*entry, caller, providers, managementBusy());
    return {};
}
} // namespace EchoMusic
