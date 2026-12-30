#pragma once
#include <QTemporaryDir>
#include "EchoPluginContext.h"
#include "PluginDependencyGraph.h"
#include <QAbstractListModel>
#include "SettingsStore.h"
#include <QTimer>
#include <memory>
#include <vector>
namespace EchoMusic
{
/// Private Promise completion bridge. Invalidation drops callbacks; JS delivery
/// catches access to a retired QObject wrapper, so late results safely no-op.
class PluginSettlement final : public QObject
{
    Q_OBJECT
public:
    explicit PluginSettlement(QObject *parent) : QObject(parent) {}
    Q_INVOKABLE void resolved();
    Q_INVOKABLE void rejected(const QString &message);
    void invalidate();
    std::function<void(QString)> complete;
    QTimer timeout;

private:
    bool m_done = false;
};
/// Application-owned manager and QQmlEngine runtime. Every entry has a single
/// scoped context; SQL workers drain before retirement and before host shutdown.
class PluginRuntime final : public QAbstractListModel, private PluginManagementHost
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the application")
    Q_PROPERTY(EchoMusic::PluginPermissionStore *permissions READ permissions CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool safeMode READ safeMode NOTIFY safeModeChanged)
    Q_PROPERTY(QString directory READ directory CONSTANT)
    Q_PROPERTY(int count READ rowCount NOTIFY countsChanged)
    Q_PROPERTY(int enabledCount READ enabledCount NOTIFY countsChanged)
    Q_PROPERTY(QVariantList dataEntries READ dataEntries NOTIFY catalogChanged)
    Q_PROPERTY(QStringList supportedFeatures READ supportedFeatures CONSTANT)
public:
    enum State
    {
        Discovered,
        Disabled,
        Activating,
        Active,
        Deactivating,
        Failed,
        Invalid,
        Incompatible,
        Blocked
    };
    Q_ENUM(State)
    enum Role
    {
        IdRole = Qt::UserRole + 1,
        NameRole,
        VersionRole,
        StateRole,
        EnabledRole,
        ErrorRole,
        InstallationRole,
        RecordRole,
        InstalledAtRole
    };
    PluginRuntime(QQmlEngine &engine, EchoMusic::SettingsStore &preferences, PluginHost host,
                  QString root, bool safeMode = false);
    ~PluginRuntime() override;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool loading() const;
    bool safeMode() const
    {
        return m_safeMode;
    }
    QStringList supportedFeatures() const
    {
        return PluginPackage::supportedFeatures();
    }
    void attachManager(class PluginManager &manager);
    void start(const QStringList &imports = {});
    /// Explicit source import is authorized by the application's local plugin
    /// command/management entry. Persisted installs load even without the source.
    void importDirectory(const QString &source, bool enabled = true);
    Q_INVOKABLE bool setEnabled(const QString &installationId, bool enabled);
    Q_INVOKABLE bool reload(const QString &installationId);
    Q_INVOKABLE bool retry(const QString &installationId);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *executeCommand(const QString &installationId,
                                                               const QString &id,
                                                               const QVariantMap &arguments = {});
    EchoPluginContext *context(const QString &installationId) const;
    State state(const QString &installationId) const;
    QString directory() const
    {
        return m_root;
    }
    int enabledCount() const;
    PluginPermissionStore *permissions() const
    {
        return m_host.permissions;
    }
    PluginFileService *fileService() const
    {
        return m_fileService;
    }
    Q_INVOKABLE bool setSafeMode(bool enabled);
    /// Discovers direct root children, excluding internal stores, then serializes
    /// transactional local updates and reloads. Uninstall removes owned inputs.
    Q_INVOKABLE void refresh();
    bool refreshingInstalled() const
    {
        return m_refreshFeedback != RefreshFeedback::None;
    }
    Q_INVOKABLE QVariantMap record(const QString &installation) const;
    QString installationForId(const QString &id) const;
    /// Copies/validates before retiring an existing scope. Failed activation rolls
    /// back the immutable package, identity and enabled preference after SQL drain.
    bool installDirectory(const QString &directory, const QVariantMap &origin = {},
                          const QVariantMap &expectedManifest = {},
                          QSharedPointer<QTemporaryDir> sourceLease = {},
                          const QString &confirmedSourceIdentity = {});
    /// Initial dialog choices only. Removal uses the user's confirmed values.
    Q_INVOKABLE QVariantMap uninstallOptions(const QString &installation) const;
    Q_INVOKABLE bool uninstall(const QString &installation, bool removeData);
    Q_INVOKABLE bool uninstall(const QString &installation, bool removeData, bool removeEngines);
    Q_INVOKABLE EchoMusic::EchoPluginContext *settingsContext(const QString &installation) const
    {
        return context(installation);
    }
    Q_INVOKABLE void openWindow(const QString &installation, const QString &windowId);
    Q_INVOKABLE bool clearFailure(const QString &installation);
    QVariantList dataEntries() const;
    Q_INVOKABLE bool openPluginDirectory(const QString &installation, bool data = false);
    Q_INVOKABLE bool clearPluginData(const QString &key);
    Q_INVOKABLE bool openDataDirectory(const QString &key);
    void shutdown();
    /// A reversible application-backup barrier. Retire contexts and drain SQL,
    /// jobs and external resources without changing the user's enabled flags.
    bool beginBackupSnapshot(std::function<void(bool)> ready);
    bool beginMaintenance(std::function<void(bool)> ready);
    void endMaintenance();
    void setBackupHost(BackupHost *host)
    {
        m_host.backups = host;
    }
    QVariantList backupEntries() const;
signals:
    void closed();
    void safeModeChanged();
    void countsChanged();
    void catalogChanged();
    void managementBusyChanged();
    void managementStarted(const QString &installation, const QString &pluginId);
    void managementFinished(const QString &installation, bool success, const QString &error);
    void loadingChanged();
    void pluginFailed(const QString &id, const QString &message);
    void notice(const QString &message, bool warning);

private:
    struct Entry
    {
        PluginPackage package, pendingPackage, previousPackage;
        QVariantMap origin, previousOrigin, failure;
        qint64 installedAt = 0;
        enum Mutation
        {
            None,
            Updating,
            Rollback,
            Clearing,
            Removing
        } mutation = None;
        bool snapshotReady = false, dataRestored = false, applying = false, newInstall = false,
             removeData = false, removeEngines = false;
        QString previousSource, transactionError, transaction, previousTransaction, importedInput;
        QString source, error;
        QString lastDiagnostic;
        bool reloadPending = false;
        bool retirementPending = false;
        bool enabled = false, deactivateDone = false;
        State state = Discovered;
        QPointer<EchoPluginContext> context;
        QJSValue module;
        QPointer<PluginSettlement> settlement;
        State afterRetire = Disabled;
    };
    QVariantList installedPlugins(const QString &caller) const override;
    void watchInstalled(QObject *owner, const std::function<void()> &notify) override;
    QString targetIdentity(const QString &installation) const override;
    QString changeEnabled(const QString &caller, const QString &installation,
                          const QString &identity, bool enabled, QVariantMap &result) override;
    QSet<QString> protectedProviders(const QString &caller) const;
    QVariantMap managementRow(const Entry &entry, const QString &caller,
                              const QSet<QString> &providers, bool busy) const;
    bool managementBusy() const;
    QPointer<class PluginManager> m_manager;
    QString m_uiAccount;
    bool m_uiPreferencesLoading = false;
    void discoverRoot(bool reloadInstalled);
    void advanceRefresh();
    void importResolved(const QString &directory, const QString &source,
                        const QString &installation, bool enabled);
    void load(Entry &entry, const QString &directory);
    Entry *find(const QString &installation) const;
    enum class Change
    {
        Runtime,
        Package
    };
    void changed(Entry &entry, Change change = Change::Runtime);
    bool persist();
    QVariantMap installationRecord(const Entry &entry) const;
    void cleanImages(const QString &id, std::function<void()> completed = {});
    void activate(Entry &entry);
    PluginDependencyGraph dependencyPlan(const PluginPackage *replacement = nullptr,
                                         const Entry *enabling = nullptr) const;
    void queueReconcile();
    void reconcile();
    bool dependsOn(const Entry &consumer, const QString &provider) const;
    void advanceRetirements();
    void retire(Entry &entry, State terminal, QString error = {});
    void finishRetire(Entry &entry);
    void settle(Entry &entry, const QJSValue &value, std::function<void(QString)> complete);
    void checkClosed();
    void checkMaintenance();
    void applyMutation(Entry &entry);
    void finishMutation(Entry &entry);
    void removeEntry(Entry &entry);
    void releaseDspEngines(const QString &installation, bool remove, bool deactivating = false);
    void discardSnapshot(const QString &backup, std::function<void()> complete = {},
                         const QString &input = {});
    QQmlEngine &m_engine;
    EchoMusic::SettingsStore &m_preferences;
    PluginHost m_host;
    PluginFileService *m_fileService = nullptr;
    bool m_fileShutdown = false;
    QString m_root, m_sdkError, m_storeError;
    bool m_safeMode = false, m_started = false, m_closing = false, m_closed = false;
    bool m_iconsStartupReconciled = false;
    bool m_loadingNotification = false, m_refreshing = false, m_startScanPending = false;
    // Only an explicit refresh owns a summary. A failed batch still owns its
    // remaining reloads, which must not turn into individual install notices.
    enum class RefreshFeedback
    {
        None,
        Pending,
        Failed
    };
    RefreshFeedback m_refreshFeedback = RefreshFeedback::None;
    bool m_reconcileQueued = false;
    QStringList m_refreshSources, m_refreshInstallations, m_explicitImports;
    QHash<QString, bool> m_importEnabled;
    int m_imports = 0;
    bool m_maintenance = false;
    std::function<void(bool)> m_maintenanceReady;
    quint64 m_generation = 0;
    std::vector<std::unique_ptr<Entry>> m_entries;
};
} // namespace EchoMusic
