#include "DatabaseRecovery.h"
#include "StorageSnapshot.h"
#include "SqlDiagnostics.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QHash>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>
#include <limits>

namespace EchoMusic
{
namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("DatabaseRecovery", text);
}
constexpr auto privatePermissions = QFile::ReadOwner | QFile::WriteOwner;
constexpr int maximumSnapshots = 12;
struct Snapshot
{
    QString id;
    QJsonObject manifest;
};
bool identifier(const QString &value)
{
    static const QRegularExpression pattern("^[a-f0-9]{32}$");
    return pattern.match(value).hasMatch();
}
QString vaultPath(const QList<DatabaseSchema> &schemas)
{
    return QFileInfo(schemas.first().path).absolutePath() + "/.database-snapshots";
}
QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > 65536)
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
bool writeJson(const QString &path, const QJsonObject &object)
{
    if (QFileInfo(path).isSymLink())
        return false;
    QSaveFile file(path);
    file.setPermissions(privatePermissions);
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
QByteArray digest(const QString &path, const std::atomic_bool &cancelled)
{
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        if (cancelled)
            return {};
        const auto bytes = file.read(65536);
        if (bytes.isEmpty() && file.error() != QFile::NoError)
            return {};
        hash.addData(bytes);
    }
    return hash.result().toHex();
}
QString inspect(const DatabaseSchema &schema, int &version, bool checkIntegrity = false,
                bool diagnostics = true, bool recoverJournal = false)
{
    const auto connection = QUuid::createUuid().toString();
    QString error;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(schema.path);
        // Live files may have a hot SQLite rollback journal after a crash.
        // Let SQLite recover it before inspecting the committed schema; images
        // are always inspected read-only and never create/recover SQL state.
        db.setConnectOptions(recoverJournal ? "QSQLITE_BUSY_TIMEOUT=5000"
                                            : "QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
        if (!db.open())
            error = diagnostics ? SqlDiagnostics::failure(db, "open", db.lastError())
                                : db.lastError().text();
        else {
            QSqlQuery query(db);
            if (!query.exec("PRAGMA user_version") || !query.next())
                error = diagnostics
                            ? SqlDiagnostics::failure(db, "read_user_version", query.lastError())
                            : query.lastError().text();
            else
                version = query.value(0).toInt();
            query.finish();
            if (error.isEmpty() && checkIntegrity &&
                (!query.exec("PRAGMA quick_check") || !query.next() || query.value(0) != "ok"))
                error = tr("数据库备份校验失败");
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(connection);
    return error;
}
QString unsupported(const DatabaseSchema &schema, int actual)
{
    const auto connection = QUuid::createUuid().toString();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(schema.path);
        SqlDiagnostics::unsupportedVersion(db, actual, schema.version);
    }
    QSqlDatabase::removeDatabase(connection);
    return tr("%1版本较新（实际版本 %2，当前支持至 %3），未找到可用的自动备份。"
              "请使用新版应用，或恢复升级前的数据备份。")
        .arg(schema.label)
        .arg(actual)
        .arg(schema.version);
}
QList<Snapshot> snapshots(const QString &vault)
{
    QList<Snapshot> result;
    QDirIterator directories(vault, QDir::Dirs | QDir::NoDotAndDotDot);
    int count = 0;
    while (directories.hasNext() && ++count <= 256) {
        directories.next();
        const auto info = directories.fileInfo();
        if (!identifier(info.fileName()) || info.isSymLink())
            continue;
        const auto manifest = readJson(info.filePath() + "/manifest.json");
        if (manifest["format"] != "echo-database-snapshot/1" ||
            !QDateTime::fromString(manifest["createdAt"].toString(), Qt::ISODateWithMs).isValid())
            continue;
        result.append({info.fileName(), manifest});
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        if (a.manifest["generation"].toInteger() != b.manifest["generation"].toInteger())
            return a.manifest["generation"].toInteger() > b.manifest["generation"].toInteger();
        return a.manifest["createdAt"].toString() > b.manifest["createdAt"].toString();
    });
    return result;
}
bool usable(const Snapshot &snapshot, const QString &vault, const QList<DatabaseSchema> &schemas,
            const std::atomic_bool &cancelled)
{
    const QFileInfo directory(vault + '/' + snapshot.id);
    if (!identifier(snapshot.id) || !directory.isDir() || directory.isSymLink() ||
        snapshot.manifest["format"] != "echo-database-snapshot/1")
        return false;
    const auto entries = snapshot.manifest["databases"].toObject();
    // Reject incompatible generations before hashing potentially large files.
    for (const auto &schema : schemas) {
        const auto entry = entries[QFileInfo(schema.path).fileName()].toObject();
        if (!entry["exists"].isBool() ||
            (entry["exists"].toBool() &&
             (entry["version"].toInt(-1) < 0 || entry["version"].toInt() > schema.version)))
            return false;
    }
    for (const auto &schema : schemas) {
        const auto name = QFileInfo(schema.path).fileName();
        if (!entries[name].isObject())
            return false;
        const auto entry = entries[name].toObject();
        if (!entry["exists"].isBool())
            return false;
        if (!entry["exists"].toBool()) {
            if (QFile::exists(vault + '/' + snapshot.id + '/' + name))
                return false;
            continue;
        }
        const auto version = entry["version"].toInt(-1);
        const auto path = vault + '/' + snapshot.id + '/' + name;
        const auto hash = entry["sha256"].toString().toLatin1();
        if (version < 0 || version > schema.version || hash.size() != 64 ||
            QFileInfo(path).size() != entry["size"].toInteger(-1) ||
            digest(path, cancelled) != hash)
            return false;
        int actual = -1;
        if (!inspect({path, schema.version, schema.label}, actual, true, false).isEmpty() ||
            actual != version)
            return false;
    }
    return true;
}
QString capture(const QString &vault, const QList<DatabaseSchema> &schemas, Snapshot &snapshot,
                const std::atomic_bool &cancelled)
{
    snapshot.id = QUuid::createUuid().toString(QUuid::Id128);
    const auto staging = vault + "/.staging-" + snapshot.id;
    if (!QDir().mkpath(staging) ||
        !QFile::setPermissions(staging, privatePermissions | QFile::ExeOwner))
        return tr("无法创建自动备份目录");
    const auto cleanup = qScopeGuard([&] { QDir(staging).removeRecursively(); });
    QJsonObject entries;
    for (const auto &schema : schemas) {
        if (cancelled)
            return tr("数据处理已取消");
        const auto info = QFileInfo(schema.path);
        const auto name = info.fileName();
        if (!info.exists()) {
            entries.insert(name, QJsonObject{{"exists", false}});
            continue;
        }
        const auto target = staging + '/' + name;
        auto error = StorageSnapshot::captureDatabase(schema.path, target);
        if (!error.isEmpty())
            return tr("无法备份%1：%2").arg(schema.label, error);
        if (!QFile::setPermissions(target, privatePermissions))
            return tr("无法设置自动备份权限");
        int version = -1;
        error = inspect({target, schema.version, schema.label}, version, false, false);
        const auto hash = digest(target, cancelled);
        if (!error.isEmpty() || hash.isEmpty())
            return tr("自动备份校验失败");
        entries.insert(name, QJsonObject{{"exists", true},
                                         {"version", version},
                                         {"size", QFileInfo(target).size()},
                                         {"sha256", QString::fromLatin1(hash)}});
    }
    qint64 generation = 0;
    for (const auto &previous : snapshots(vault))
        generation = qMax(generation, previous.manifest["generation"].toInteger());
    if (generation == std::numeric_limits<qint64>::max())
        return tr("自动备份记录无效，无法创建新的备份");
    snapshot.manifest = {{"format", "echo-database-snapshot/1"},
                         {"generation", generation + 1},
                         {"createdAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                         {"databases", entries}};
    if (!writeJson(staging + "/manifest.json", snapshot.manifest) ||
        !QDir().rename(staging, vault + '/' + snapshot.id))
        return tr("无法保存自动备份");
    return {};
}
QString install(const QString &vault, const Snapshot &snapshot,
                const QList<DatabaseSchema> &schemas, const std::atomic_bool &cancelled,
                const std::function<void(const QString &)> &progress)
{
    if (progress)
        progress(tr("正在恢复适用于当前版本的本地数据..."));
    const auto entries = snapshot.manifest["databases"].toObject();
    for (const auto &schema : schemas) {
        if (cancelled)
            return tr("数据处理已取消，下次启动将继续恢复");
        // The journal and a verified guard snapshot are durable before WAL is
        // detached. Never combine a restored main file with old WAL/SHM pages.
        for (const auto suffix : {"-wal", "-shm", "-journal"}) {
            const auto path = schema.path + suffix;
            if (QFile::exists(path) && !QFile::remove(path))
                return tr("无法替换正在使用的本地数据，请退出其他实例后重试");
        }
        const auto name = QFileInfo(schema.path).fileName();
        if (!entries[name].toObject()["exists"].toBool()) {
            if (QFile::exists(schema.path) && !QFile::remove(schema.path))
                return tr("无法恢复本地数据状态");
        } else {
            QFile source(vault + '/' + snapshot.id + '/' + name);
            QSaveFile destination(schema.path);
            destination.setPermissions(privatePermissions);
            if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly))
                return tr("无法写入恢复数据");
            while (!source.atEnd()) {
                if (cancelled)
                    return tr("数据处理已取消，下次启动将继续恢复");
                const auto bytes = source.read(65536);
                if ((bytes.isEmpty() && source.error() != QFile::NoError) ||
                    destination.write(bytes) != bytes.size())
                    return tr("恢复数据写入失败，请检查可用磁盘空间后重试");
            }
            if (!destination.commit())
                return tr("无法提交恢复数据");
        }
        if (progress)
            progress(tr("正在恢复适用于当前版本的本地数据..."));
    }
    return {};
}
QString noticeText(const QJsonObject &notice)
{
    const auto date = QDateTime::fromString(notice["createdAt"].toString(), Qt::ISODateWithMs);
    if (!date.isValid())
        return {};
    return tr("为适配当前版本，已恢复至 %1 的本地备份。之后的本地更改未包含在本次恢复中。")
        .arg(date.toTimeZone(QTimeZone("Asia/Shanghai")).toString("yyyy-MM-dd HH:mm:ss.zzz"));
}
void prune(const QString &vault)
{
    QHash<QByteArray, int> counts;
    int retained = 0;
    for (const auto &snapshot : snapshots(vault)) {
        QJsonObject versions;
        const auto entries = snapshot.manifest["databases"].toObject();
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            const auto entry = it.value().toObject();
            versions.insert(it.key(), entry["exists"].toBool() ? entry["version"] : QJsonValue(-1));
        }
        const auto key = QJsonDocument(versions).toJson(QJsonDocument::Compact);
        if (retained < maximumSnapshots && counts[key] < 2) {
            ++retained;
            ++counts[key];
        } else
            QDir(vault + '/' + snapshot.id).removeRecursively();
    }
}
} // namespace

DatabaseRecovery::DatabaseRecovery(QList<DatabaseSchema> schemas) : m_schemas(std::move(schemas)) {}
void DatabaseRecovery::cancel()
{
    m_cancelled = true;
}
DatabaseRecoveryResult
DatabaseRecovery::prepare(const std::function<void(const QString &)> &progress,
                          const DatabaseSchema &fallback)
{
    const std::lock_guard guard(m_mutex);
    const auto run = [&]() -> DatabaseRecoveryResult {
        if (m_cancelled)
            return {tr("数据处理已取消"), {}};
        if (m_schemas.isEmpty() && !fallback.path.isEmpty())
            m_schemas.append(fallback);
        if (m_schemas.isEmpty())
            return {tr("未声明需要处理的数据库"), {}};
        if (!fallback.path.isEmpty() &&
            std::none_of(m_schemas.cbegin(), m_schemas.cend(), [&](const auto &schema) {
                return QFileInfo(schema.path).absoluteFilePath() ==
                           QFileInfo(fallback.path).absoluteFilePath() &&
                       schema.version == fallback.version;
            }))
            return {tr("数据库未加入当前启动恢复组"), {}};
        if (m_ready)
            return m_result;
        const auto root = QFileInfo(m_schemas.first().path).absolutePath();
        QSet<QString> names;
        for (const auto &schema : m_schemas) {
            const auto info = QFileInfo(schema.path);
            if (info.exists() && !info.isFile() && !info.isSymLink()) {
                int version = -1;
                const auto error = inspect(schema, version, false, true, true);
                return {error.isEmpty() ? tr("数据库路径不是普通文件") : error, {}};
            }
            if (info.absolutePath() != root || schema.version < 0 || info.isSymLink() ||
                (info.exists() && !info.isFile()) || names.contains(info.fileName()))
                return {tr("本地数据库路径不安全或重复"), {}};
            names.insert(info.fileName());
        }
        const auto vault = vaultPath(m_schemas);
        if (QFileInfo(vault).isSymLink())
            return {tr("自动备份目录不能是链接"), {}};
        if (progress)
            progress(tr("正在检查本地数据..."));
        const auto journalPath = vault + "/restore.json";
        if (QFile::exists(journalPath)) {
            const auto journal = readJson(journalPath);
            const auto id = journal["snapshot"].toString();
            Snapshot snapshot{id, identifier(id) ? readJson(vault + '/' + id + "/manifest.json")
                                                 : QJsonObject{}};
            const auto guardId = journal["guard"].toString();
            const Snapshot preserved{
                guardId, identifier(guardId) ? readJson(vault + '/' + guardId + "/manifest.json")
                                             : QJsonObject{}};
            // Never allow a different build to resume a transaction with weaker
            // guarantees or a different set of database owners.
            if (journal["format"] != "echo-database-restore/1" ||
                journal["files"].toArray().size() != m_schemas.size())
                return {tr("上次数据恢复尚未完成，恢复文件不可用。请使用发起恢复的应用版本重试。"),
                        {}};
            for (const auto &schema : m_schemas)
                if (!journal["files"].toArray().contains(QFileInfo(schema.path).fileName()))
                    return {tr("待恢复的数据与当前应用不匹配"), {}};
            auto unrestricted = m_schemas;
            for (auto &schema : unrestricted)
                schema.version = std::numeric_limits<int>::max();
            if (!usable(preserved, vault, unrestricted, m_cancelled))
                return {tr("恢复前的数据备份缺失或损坏，无法安全继续恢复；原恢复记录已保留。"), {}};
            // A newer build can undo an interrupted downgrade without losing the
            // active newer branch. Older builds resume or find an earlier checkpoint.
            if (usable(preserved, vault, m_schemas, m_cancelled))
                snapshot = preserved;
            else if (!usable(snapshot, vault, m_schemas, m_cancelled)) {
                snapshot = {};
                for (const auto &candidate : snapshots(vault))
                    if (usable(candidate, vault, m_schemas, m_cancelled)) {
                        snapshot = candidate;
                        break;
                    }
            }
            if (snapshot.id.isEmpty())
                return {tr("上次数据恢复尚未完成，未找到可用的自动备份；请使用新版应用重试。"), {}};
            if (snapshot.id != id) {
                auto updated = journal;
                updated["snapshot"] = snapshot.id;
                if (!writeJson(journalPath, updated))
                    return {tr("无法更新数据恢复记录，请检查可用磁盘空间后重试"), {}};
            }
            const auto error = install(vault, snapshot, m_schemas, m_cancelled, progress);
            if (!error.isEmpty())
                return {error, {}};
            if (!writeJson(vault + "/notice.json",
                           {{"id", snapshot.id}, {"createdAt", snapshot.manifest["createdAt"]}}) ||
                !QFile::remove(journalPath))
                return {tr("数据已恢复，但无法完成恢复记录；请重试启动"), {}};
            prune(vault);
        }
        bool upgrade = false;
        int newer = -1;
        QList<int> versions;
        for (const auto &schema : m_schemas) {
            int version = -1;
            if (QFile::exists(schema.path)) {
                const auto error = inspect(schema, version, false, true, true);
                if (!error.isEmpty())
                    return {tr("无法读取%1版本：%2").arg(schema.label, error), {}};
                upgrade |= version < schema.version;
                if (version > schema.version)
                    newer = int(versions.size());
            }
            versions.append(version);
        }
        if (upgrade || newer >= 0) {
            if (!QDir().mkpath(vault) ||
                !QFile::setPermissions(vault, privatePermissions | QFile::ExeOwner))
                return {tr("无法创建自动备份目录，请检查权限和可用磁盘空间"), {}};
            Snapshot compatible;
            if (newer >= 0) {
                for (const auto &snapshot : snapshots(vault))
                    if (usable(snapshot, vault, m_schemas, m_cancelled)) {
                        compatible = snapshot;
                        break;
                    }
                if (compatible.id.isEmpty())
                    return {unsupported(m_schemas[newer], versions[newer]), {}};
            }
            if (progress)
                progress(tr("正在备份本地数据..."));
            Snapshot current;
            const auto error = capture(vault, m_schemas, current, m_cancelled);
            if (!error.isEmpty())
                return {error, {}};
            if (newer >= 0) {
                QJsonArray files;
                for (const auto &schema : m_schemas)
                    files.append(QFileInfo(schema.path).fileName());
                if (!writeJson(journalPath, {{"format", "echo-database-restore/1"},
                                             {"snapshot", compatible.id},
                                             {"guard", current.id},
                                             {"files", files}}))
                    return {tr("无法保存数据恢复记录，原数据保持不变"), {}};
                const auto restored = install(vault, compatible, m_schemas, m_cancelled, progress);
                if (!restored.isEmpty())
                    return {restored, {}};
                if (!writeJson(
                        vault + "/notice.json",
                        {{"id", compatible.id}, {"createdAt", compatible.manifest["createdAt"]}}) ||
                    !QFile::remove(journalPath))
                    return {tr("数据已恢复，但无法完成恢复记录；请重试启动"), {}};
                upgrade = false;
                for (const auto &schema : m_schemas) {
                    const auto entry = compatible.manifest["databases"]
                                           .toObject()[QFileInfo(schema.path).fileName()]
                                           .toObject();
                    upgrade |=
                        entry["exists"].toBool() && entry["version"].toInt() < schema.version;
                }
            }
            prune(vault);
        }
        const auto notice = readJson(vault + "/notice.json");
        m_noticeId = notice["id"].toString();
        m_result = {{}, noticeText(notice)};
        m_ready = true;
        if (progress && upgrade)
            progress(tr("正在升级本地数据..."));
        return m_result;
    };
    const auto result = run();
    // A shared startup attempt has one outcome. A failed group is rebuilt on
    // restart; a standalone SQL owner may retry locally after its error clears.
    if (m_schemas.size() > 1 && !result.error.isEmpty() && !m_cancelled) {
        m_result = result;
        m_ready = true;
    }
    return result;
}
void DatabaseRecovery::acknowledge()
{
    const std::lock_guard guard(m_mutex);
    if (m_schemas.isEmpty() || m_noticeId.isEmpty())
        return;
    const auto path = vaultPath(m_schemas) + "/notice.json";
    if (readJson(path)["id"].toString() == m_noticeId)
        QFile::remove(path);
}
} // namespace EchoMusic
