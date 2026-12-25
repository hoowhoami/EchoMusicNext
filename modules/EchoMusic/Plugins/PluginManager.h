#pragma once
#include "ShareTarget.h"
#include "JsonRecordStore.h"
#include "PluginRuntime.h"
#include "PluginListModel.h"
#include "PluginInstalledModel.h"
#include "TaskCenterModel.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QSet>
#include <QTimer>
#include <optional>
class PluginRuntimeTest;
namespace EchoMusic
{
class NetworkPreferences;
class SharingCommands;
class PluginArchiveDownload;
/// GUI-thread source/catalog owner. Requests carry catalog generations; cache
/// fallback never turns a failed refresh into success. ZIP capture/extraction and
/// immutable installation run on workers, with retirement/rollback in Runtime.
class PluginManager final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the application")
    Q_PROPERTY(EchoMusic::PluginRuntime *runtime READ runtime CONSTANT)
    Q_PROPERTY(EchoMusic::PluginFileService *fileGrants READ fileGrants CONSTANT)
    Q_PROPERTY(EchoMusic::PluginListModel *catalog READ catalog CONSTANT)
    Q_PROPERTY(QAbstractItemModel *installed READ installed CONSTANT)
    Q_PROPERTY(EchoMusic::PluginListModel *sources READ sources CONSTANT)
    Q_PROPERTY(bool catalogLoading READ catalogLoading NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantMap replacementRequest READ replacementRequest NOTIFY changed)
    Q_PROPERTY(int localInstallCount READ localInstallCount NOTIFY changed)
    Q_PROPERTY(bool updatingAll READ updatingAll NOTIFY changed)
    Q_PROPERTY(QString updateAllLabel READ updateAllLabel NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(int catalogCount READ catalogCount NOTIFY changed)
    Q_PROPERTY(int updateCount READ updateCount NOTIFY changed)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY changed)
    Q_PROPERTY(QString sourceFilter READ sourceFilter WRITE setSourceFilter NOTIFY changed)
    Q_PROPERTY(QString sourceError READ sourceError NOTIFY changed)
    Q_PROPERTY(QVariantMap sourceErrorDetail READ sourceErrorDetail NOTIFY changed)
    Q_PROPERTY(QString fetchedAt READ fetchedAt NOTIFY changed)
    Q_PROPERTY(QString installingKey READ installingKey NOTIFY changed)
    Q_PROPERTY(QVariantList sourceOptions READ sourceOptions NOTIFY changed)
    Q_PROPERTY(QString sourceSummary READ sourceSummary NOTIFY changed)
    Q_PROPERTY(QStringList sourceNames READ sourceNames NOTIFY changed)
    Q_PROPERTY(QStringList sourceIds READ sourceIds NOTIFY changed)
    Q_PROPERTY(QString shareState READ shareState NOTIFY changed)
    Q_PROPERTY(QString shareError READ shareError NOTIFY changed)
    Q_PROPERTY(QVariantMap shareTarget READ shareTarget NOTIFY changed)
    Q_PROPERTY(QVariantMap shareRecord READ shareRecord NOTIFY changed)
    Q_PROPERTY(QString shareSourceUrl READ shareSourceUrl NOTIFY changed)
public:
    PluginManager(PluginRuntime &runtime, EchoMusic::SettingsStore &preferences,
                  QObject *parent = nullptr);
    void setNetworkPreferences(NetworkPreferences *network);
    /// Image delegates own visible-only loading, with the catalog's routing policy.
    Q_INVOKABLE QUrl iconRequestUrl(const QUrl &source, bool origin = false) const;
    void attachTasks(TaskCenterModel &tasks);
    /// Main-window startup only; one successful check per process, without polling.
    void startStartupUpdateCheck();
    ~PluginManager() override;
    void attachRecordStore(JsonRecordStore &);
    PluginFileService *fileGrants()
    {
        return m_runtime.fileService();
    }
    PluginRuntime *runtime()
    {
        return &m_runtime;
    }
    PluginListModel *catalog()
    {
        return &m_catalog;
    }
    QAbstractItemModel *installed()
    {
        return &m_installed;
    }
    PluginListModel *sources()
    {
        return &m_sourceModel;
    }
    bool catalogLoading() const
    {
        return m_catalogLoading;
    }
    int localInstallCount() const
    {
        return m_localBatch ? m_localTotal : 1;
    }
    bool busy() const
    {
        return m_busy;
    }
    QVariantMap replacementRequest() const
    {
        return m_replacementRequest;
    }
    Q_INVOKABLE void decideReplacement(const QString &requestId, bool accept);
    bool updatingAll() const
    {
        return m_batch;
    }
    QString updateAllLabel() const;
    bool loaded() const
    {
        return m_loaded && m_catalogComplete;
    }
    int catalogCount() const;
    int updateCount() const;
    QString search() const
    {
        return m_search;
    }
    QString sourceFilter() const
    {
        return m_sourceFilter;
    }
    QString sourceError() const;
    QVariantMap sourceErrorDetail() const;
    QString fetchedAt() const
    {
        return m_fetchedAt;
    }
    QString installingKey() const
    {
        return m_installingKey;
    }
    QVariantList sourceOptions() const;
    QString sourceSummary() const;
    QStringList sourceNames() const;
    QStringList sourceIds() const;
    void setSearch(const QString &value);
    void setSourceFilter(const QString &value);
    Q_INVOKABLE void refreshCatalog(bool force = false, bool reorder = false);
    Q_INVOKABLE void refreshInstalled(bool force = false);
    Q_INVOKABLE bool addSource(const QString &url, const QString &name);
    Q_INVOKABLE bool patchSource(const QString &id, const QString &name, bool enabled);
    Q_INVOKABLE bool removeSource(const QString &id);
    Q_INVOKABLE bool install(const QString &key);
    Q_INVOKABLE void updateAll();
    Q_INVOKABLE bool installLocal(const QUrl &url);
    Q_INVOKABLE bool installLocalBatch(const QList<QUrl> &urls);
    Q_INVOKABLE bool openDirectory();
    Q_INVOKABLE void requestChangelog(const QString &key, const QString &id, const QString &version,
                                      QObject *request);
    Q_INVOKABLE bool openRepository(const QString &key);
    void attachSharing(SharingCommands &);
    Q_INVOKABLE void share(const QString &key);
    Q_INVOKABLE bool openShare(const QUrl &url);
    bool openShare(const ShareTarget &target);
    Q_INVOKABLE bool acceptShareSource();
    Q_INVOKABLE bool installShared();
    QString shareState() const
    {
        return m_shareState;
    }
    QString shareError() const
    {
        return m_shareError;
    }
    QVariantMap shareTarget() const
    {
        return m_shareTarget;
    }
    QVariantMap shareRecord() const
    {
        return m_shareRecord;
    }
    QString shareSourceUrl() const
    {
        return m_shareTarget.value("sourceUrl").toString();
    }
    Q_INVOKABLE void openDocumentation();
    Q_INVOKABLE EchoMusic::EchoPluginContext *requestSettings(const QString &installation);
    void shutdown();
signals:
    void changelogReady(QObject *request, const QString &text, const QString &error);
    void iconNetworkChanged();
    void changed();
    void sourceAdded(bool success);
    void shareOpened();
    void sharedInstalled();
    void notice(const QString &message, bool failure, bool informational = false);

private:
    friend class ::PluginRuntimeTest;
    std::function<QUrl(const QUrl &)> m_resolveUrl;
    QPointer<NetworkPreferences> m_networkPreferences;
    QMetaObject::Connection m_iconSettingsConnection, m_iconPolicyConnection;
    QString m_iconProxy;
    using Completion = std::function<void(QByteArray, QString, QVariantMap)>;
    using ResponseValidator = std::function<QString(const QByteArray &)>;
    struct ManifestSession;
    void getAttempt(const QUrl &url, const QUrl &origin, qint64 limit, Completion complete,
                    const QByteArray &body, int timeout, bool fallback, ResponseValidator validate,
                    bool fresh, const QVariantList &attempts = {}, const QString &requestId = {},
                    QSharedPointer<PluginArchiveDownload> archive = {},
                    QSharedPointer<ManifestSession> manifest = {}, int retries = 0);
    void get(const QUrl &url, qint64 limit, Completion complete, const QByteArray &body = {},
             int timeout = 30000, ResponseValidator validate = {}, bool fresh = false,
             QSharedPointer<PluginArchiveDownload> archive = {},
             QSharedPointer<ManifestSession> manifest = {});
    void fetchSource(QVariantMap source, quint64 generation,
                     std::function<void(QVariantMap, QVariantList)> complete, bool fresh = true,
                     bool installedOnly = false);
    // Internal reloads can require fresh data without overriding a failure cooldown.
    enum class RefreshMode
    {
        IfStale,
        Force,
        Manual
    };
    void refreshCatalogImpl(RefreshMode mode, bool installedOnly);
    void rebuild();
    /// One deterministic publication per ID, with all enabled source memberships.
    QVariantList catalogOffers(const QString &manualSource = {}) const;
    void refreshStatistics(RefreshMode mode, bool reorder);
    void reportInstallation(const QVariantMap &record, bool success);
    void save();
    void finishInstall(bool success, const QString &error, bool cancelled = false);
    void startLocalNext();
    void startUpdateNext();
    void updateBatch(const QStringList &keys);
    struct UpdateJob
    {
        QVariantMap entry;
        QString installedVersion, error;
        TaskCenterModel::Status status = TaskCenterModel::Running;
    };
    static QString updateIdentity(const QVariantMap &entry);
    QList<UpdateJob> updateEntries() const;
    void beginUpdate(const QVariantMap &entry, const QVariantMap &installed);
    void publishUpdates();
    bool updateActionsEnabled() const;
    void tryStartupUpdateCheck();
    void startupNetworkChanged();
    bool catalogCheckSucceeded() const;
    void resolveShared();
    void extractLocal(const QString &archive, const QVariantMap &entry);
    void installPrepared(const QString &directory, const QVariantMap &origin,
                         const QVariantMap &manifest, QSharedPointer<QTemporaryDir> lease = {});
    struct Replacement
    {
        QString directory;
        QVariantMap origin, manifest, installed;
        QSharedPointer<QTemporaryDir> lease;
    };
    Replacement m_replacement;
    QVariantMap m_replacementRequest;
    static QVariantMap normalizeSource(const QString &url, const QString &name);
    static bool safePath(const QString &path);
    QVariantMap entry(const QString &key) const;
    QPointer<SharingCommands> m_sharing;
    PluginRuntime &m_runtime;
    EchoMusic::SettingsStore &m_preferences;
    PluginListModel m_catalog, m_sourceModel;
    PluginInstalledModel m_installed;
    int m_catalogCount = 0;
    QNetworkAccessManager m_network;
    QSet<QNetworkReply *> m_replies;
    QVariantList m_sources, m_entries;
    void cacheManifests();
    void readManifest(const QString &, std::function<void(QVariantMap, QString)>);
    void saveCatalog(QVariantList, quint64, QHash<QString, JsonRecordStore::Reference>);
    JsonRecordStore *m_recordStore = nullptr;
    QHash<QString, JsonRecordStore::Reference> m_manifests;
    quint64 m_saveRevision = 0;
    QString m_search, m_sourceFilter, m_fetchedAt, m_installingKey;
    QStringList m_updateQueue;
    QStringList m_catalogOrder;
    QHash<QString, UpdateJob> m_updateJobs;
    QSet<QString> m_dismissedUpdates;
    QString m_activeUpdate, m_taskFingerprint;
    bool m_updateActionsEnabled = false;
    QPointer<TaskCenterModel> m_tasks;
    TaskCenterModel::Handle m_updateTask;
    TaskCenterModel::Status m_updateTaskStatus = TaskCenterModel::Pending;
    QTimer m_startupCheck;
    bool m_startupStarted = false, m_startupReady = false, m_startupPending = false;
    bool m_startupChecking = false, m_startupChecked = false;
    QList<QUrl> m_localQueue;
    QString m_pendingPluginId, m_pendingInstallation;
    int m_localTotal = 0, m_localDone = 0;
    bool m_localBatch = false, m_localFailed = false, m_localCancelled = false;
    bool m_localWaiting = false;
    QSharedPointer<QTemporaryDir> m_staging;
    QSharedPointer<PluginArchiveDownload> m_archiveDownload;
    quint64 m_generation = 0;
    bool m_catalogLoading = false, m_busy = false, m_loaded = false, m_closing = false;
    bool m_catalogComplete = true, m_manifestRecovery = false;
    bool m_updateFailed = false, m_installWasUpdate = false;
    std::optional<quint64> m_statsGeneration;
    QVariantMap m_stats, m_shareTarget, m_shareRecord;
    QString m_shareState, m_shareError, m_shareInstallError;
    bool m_shareInstalling = false;
    qint64 m_statsAt = 0, m_statsRetryAt = 0;
    int m_statsFailures = 0, m_batchTotal = 0, m_batchDone = 0;
    bool m_batch = false;
};
} // namespace EchoMusic

namespace EchoMusic
{
struct PluginFileGrantsForeign
{
    Q_GADGET
    QML_FOREIGN(PluginFileService)
    QML_NAMED_ELEMENT(PluginFileGrants)
    QML_UNCREATABLE("Owned by PluginRuntime")
};
} // namespace EchoMusic
