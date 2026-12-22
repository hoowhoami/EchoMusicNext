#include "FavoriteClassificationCache.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

namespace EchoMusic::FavoriteClassificationCache
{
namespace
{
// A missing, locked or unusable cache is a miss. Never hold a connection across
// tasks or allow this disposable index to block opening the music library.
template <class Work> void withCache(const QString &path, Work work)
{
    const auto directory = QFileInfo(path).absoluteDir();
    if (!directory.mkpath("."))
        return;
    const auto name = QUuid::createUuid().toString();
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    db.setDatabaseName(path);
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=150");
    if (!db.open())
        return;
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    QSqlQuery q(db);
    if (!q.exec("PRAGMA max_page_count=8192") ||
        !q.exec("CREATE TABLE IF NOT EXISTS entries(scope INTEGER NOT NULL, key TEXT NOT NULL, "
                "expires INTEGER NOT NULL, data BLOB NOT NULL, PRIMARY KEY(scope,key))") ||
        !q.exec("CREATE INDEX IF NOT EXISTS expiry ON entries(expires)"))
        return;
    work(db);
}
} // namespace

QList<Entry> read(const QString &path, quint64 account, const QList<qint64> &missing)
{
    QList<Entry> entries;
    withCache(path, [&](QSqlDatabase &db) {
        const auto now = QDateTime::currentMSecsSinceEpoch();
        QSqlQuery q(db);
        auto collect = [&] {
            while (q.next()) {
                const auto data = QJsonDocument::fromJson(q.value(2).toByteArray()).object();
                if (!data.isEmpty())
                    entries.append({q.value(0).toString(), q.value(1).toLongLong(), data});
            }
        };
        q.prepare("SELECT key,expires,data FROM entries WHERE scope=? AND expires>? "
                  "ORDER BY key='definitions' DESC, expires DESC LIMIT 33");
        q.addBindValue(account);
        q.addBindValue(now);
        if (q.exec())
            collect();
        for (qsizetype start = 0; start < missing.size(); start += 400) {
            const auto count = qMin<qsizetype>(400, missing.size() - start);
            q.prepare("SELECT key,expires,data FROM entries WHERE scope=0 AND expires>? "
                      "AND key IN (" +
                      QString("?,").repeated(count - 1) + "?)");
            q.addBindValue(now);
            for (qsizetype i = 0; i < count; ++i)
                q.addBindValue(QString::number(missing[start + i]));
            if (q.exec())
                collect();
        }
    });
    return entries;
}

void write(const QString &path, quint64 scope, const QList<Entry> &entries)
{
    withCache(path, [&](QSqlDatabase &db) {
        if (!db.transaction())
            return;
        QSqlQuery q(db);
        q.prepare("DELETE FROM entries WHERE expires<=?");
        q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        if (!q.exec() || !q.prepare("INSERT OR REPLACE INTO entries VALUES(?,?,?,?)"))
            return;
        for (const auto &entry : entries) {
            const auto bytes = QJsonDocument(entry.data).toJson(QJsonDocument::Compact);
            if (bytes.size() > (scope ? 256 * 1024 : 4096))
                continue;
            q.bindValue(0, scope);
            q.bindValue(1, entry.key);
            q.bindValue(2, entry.expires);
            q.bindValue(3, bytes);
            if (!q.exec())
                return;
        }
        if (q.exec("DELETE FROM entries WHERE rowid IN (SELECT rowid FROM entries "
                   "ORDER BY expires DESC LIMIT -1 OFFSET 24000)"))
            db.commit();
    });
}
} // namespace EchoMusic::FavoriteClassificationCache
