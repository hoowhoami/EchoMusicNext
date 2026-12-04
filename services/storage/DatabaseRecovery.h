#pragma once
#include <QString>
#include <QList>
#include <atomic>
#include <functional>
#include <mutex>

namespace EchoMusic
{
/// Declared by the database owner, independently of installation/app versions.
struct DatabaseSchema
{
    QString path;
    int version = 0;
    QString label;
};
struct DatabaseRecoveryResult
{
    QString error;
    QString notice;
};
/// Shared by a group of storage workers before any of them opens its live SQL
/// connection. All I/O runs on the first caller's worker; other workers wait.
/// Private snapshots may contain credentials and never enter portable backups.
class DatabaseRecovery final
{
public:
    explicit DatabaseRecovery(QList<DatabaseSchema> schemas = {});
    DatabaseRecoveryResult prepare(const std::function<void(const QString &)> &progress = {},
                                   const DatabaseSchema &fallback = {});
    /// Worker-only acknowledgement after the startup owner has shown the notice.
    void acknowledge();
    /// Thread-safe cooperative cancellation; an interrupted restore retains its journal.
    void cancel();

private:
    QList<DatabaseSchema> m_schemas;
    std::mutex m_mutex;
    std::atomic_bool m_cancelled = false;
    bool m_ready = false;
    DatabaseRecoveryResult m_result;
    QString m_noticeId;
};
} // namespace EchoMusic
