#pragma once
#include "StoredAccount.h"
#include <QAbstractListModel>
#include <QQueue>
#include <QJsonObject>
#include <QSet>
#include <QTimer>
#include <optional>
namespace EchoMusic
{
class AccountService;
class ApiClient;
class StorageService;
/// One account catalog owner. Credentials and selection commit in local SQLite.
class SavedAccountModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(quint64 switchingUserId READ switchingUserId NOTIFY changed)
public:
    enum Role
    {
        UserIdRole = Qt::UserRole + 1,
        NicknameRole,
        AvatarRole,
        CurrentRole,
        DurationRole,
        DurationLoadingRole,
        AvatarIdentityIconRole,
        AvatarIdentityLabelRole,
        SwitchCheckingRole,
        SwitchErrorRole,
        LoginExpiredRole
    };
    SavedAccountModel(ApiClient &api, AccountService &account, StorageService &storage,
                      QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const
    {
        return int(m_rows.size());
    }
    bool busy() const
    {
        return m_operation.has_value() || !m_queue.isEmpty();
    }
    bool ready() const
    {
        return m_ready && !m_closing;
    }
    QString errorMessage() const
    {
        return m_error;
    }
    quint64 switchingUserId() const;
    bool ownsSwitchRequest(quint64 requestId) const;
    Q_INVOKABLE bool switchAccount(quint64 userId);
    /// Closing the switcher retires its candidate, including late SQL readback.
    Q_INVOKABLE void cancelSwitch();
    Q_INVOKABLE bool forgetAccount(quint64 userId);
    /// C++-only credential lookup; credentials never become model roles.
    bool findAccount(quint64 userId, StoredAccount &record) const;
    /// Persist an imported account without changing the selected session.
    bool importAccount(const StoredAccount &record, bool overwrite);
    /// Adopt imported credentials for the active session (or restore a signed-out
    /// session), preserving an existing current account's recency timestamp.
    bool adoptImportedSession(const QByteArray &payload);
    Q_INVOKABLE void logout();
    Q_INVOKABLE void beginDurationQueries();
    Q_INVOKABLE void endDurationQueries();
    /// Explicit login owns the UI even while startup SQL I/O is pending.
    void suppressStartupRestoration();
    void setStartupHeld(bool held);
    /// True only during automatic startup adoption, never an explicit switch/login.
    bool restoringStartupAccount() const;
    void shutdown();
signals:
    void changed();
    void switched();
    void importFinished(bool success);
    void notice(const QString &message, bool warning);
    void closed();

private:
    friend class SavedAccountModelTestAccess;
    enum class Kind
    {
        Save,
        Import,
        Switch,
        Remove,
        Deselect
    };
    struct Operation
    {
        quint64 id = 0, generation = 0;
        Kind kind = Kind::Save;
        StoredAccount record;
        QByteArray session;
        // Only Kind::Save/Import uses this; an imported session stays selected.
        bool active = false;
        bool restoring = false, explicitRemoval = false;
        quint64 validationRequest = 0;
        bool committing = false, cancelled = false, rollingBack = false;
        QJsonObject profile;
    };
    void enqueue(Operation operation);
    void pump();
    void sqlReady(quint64 id, const StoredAccounts &accounts, quint64 active);
    void fail();
    bool adoptSwitch();
    void validationSucceeded(quint64 id, const QByteArray &payload);
    void validationFailed(quint64 id, const QByteArray &payload);
    void publishSwitchState();
    void finish();
    void publish(const StoredAccounts &accounts);
    void pumpDurationQueries();
    const StoredAccount *find(quint64 userId) const;
    ApiClient &m_api;
    AccountService &m_account;
    StorageService &m_storage;
    StoredAccounts m_rows;
    QQueue<Operation> m_queue;
    QTimer m_validationDeadline;
    std::optional<Operation> m_operation;
    QByteArray m_lastSession;
    QString m_error;
    QHash<quint64, quint64> m_durationRequests;
    QHash<quint64, qint64> m_durations;
    QHash<quint64, QString> m_switchErrors;
    QSet<quint64> m_expiredAccounts;
    QQueue<quint64> m_durationQueue;
    quint64 m_durationRevision = 0;
    bool m_durationOpen = false;
    quint64 m_next = 0, m_generation = 0;
    quint64 m_presentedUser = 0;
    bool m_ready = false, m_restoring = false, m_closing = false, m_drained = false;
    bool m_startupHeld = false;
    // Bracket adoptImportedSession only. The account.changed persistence echo
    // becomes the import result, and an existing current account keeps its
    // recency timestamp instead of being bumped by the credential rewrite.
    bool m_adoptingImport = false;
    qint64 m_importedTimestamp = 0;
};
} // namespace EchoMusic
