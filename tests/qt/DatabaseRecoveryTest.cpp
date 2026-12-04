#include "DatabaseRecovery.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>
#include <cstdlib>

using namespace EchoMusic;
namespace
{
struct Connection
{
    QString name = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", name);
    explicit Connection(const QString &path)
    {
        db.setDatabaseName(path);
    }
    ~Connection()
    {
        db.close();
        db = {};
        QSqlDatabase::removeDatabase(name);
    }
};
QString seed(const QString &path, int version, const QString &value)
{
    Connection connection(path);
    if (!connection.db.open())
        return connection.db.lastError().text();
    QSqlQuery query(connection.db);
    for (const auto &sql :
         {QString("CREATE TABLE IF NOT EXISTS sentinel(value TEXT)"),
          QString("DELETE FROM sentinel"), QString("PRAGMA user_version=%1").arg(version)})
        if (!query.exec(sql))
            return query.lastError().text();
    query.prepare("INSERT INTO sentinel VALUES(?)");
    query.addBindValue(value);
    return query.exec() ? QString() : query.lastError().text();
}
std::pair<int, QString> contents(const QString &path)
{
    Connection connection(path);
    if (!connection.db.open())
        return {-1, connection.db.lastError().text()};
    QSqlQuery query(connection.db);
    if (!query.exec("PRAGMA user_version") || !query.next())
        return {-1, query.lastError().text()};
    const auto version = query.value(0).toInt();
    if (!query.exec("SELECT value FROM sentinel") || !query.next())
        return {version, query.lastError().text()};
    return {version, query.value(0).toString()};
}
QList<DatabaseSchema> schemas(const QString &root, int version)
{
    return {{root + "/one.db", version, "First database"},
            {root + "/two.db", version, "Second database"}};
}
QStringList images(const QString &root)
{
    return QDir(root + "/.database-snapshots")
        .entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
}
QJsonObject manifest(const QString &root, const QString &id)
{
    QFile file(root + "/.database-snapshots/" + id + "/manifest.json");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
QByteArray bytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}
} // namespace

class DatabaseRecoveryTest : public QObject
{
    Q_OBJECT
private slots:
    void upgradeDowngradeAndReupgradeKeepIndependentRecoverableGenerations()
    {
        QTemporaryDir directory;
        const auto root = directory.path();
        QVERIFY(seed(root + "/one.db", 1, "one-before").isEmpty());
        QVERIFY(seed(root + "/two.db", 1, "two-before").isEmpty());
        QStringList progress;
        DatabaseRecovery upgrade(schemas(root, 2));
        auto result = upgrade.prepare([&](const QString &message) { progress.append(message); });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.notice.isEmpty());
        QVERIFY(progress.contains(QStringLiteral("正在备份本地数据...")));
        QVERIFY(progress.contains(QStringLiteral("正在升级本地数据...")));
        QCOMPARE(images(root).size(), 1);
        QCOMPARE(contents(root + "/one.db").first, 1); // The owner still runs the migration.
        const auto baseline = images(root).first();
        QCOMPARE(contents(root + "/.database-snapshots/" + baseline + "/one.db").second,
                 QString("one-before"));
        QVERIFY(seed(root + "/one.db", 2, "one-newer").isEmpty());
        QVERIFY(seed(root + "/two.db", 2, "two-newer").isEmpty());
        DatabaseRecovery downgrade(schemas(root, 1));
        result = downgrade.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.notice.contains(QStringLiteral("之后的本地更改未包含在本次恢复中")));
        QVERIFY(!result.notice.contains(QStringLiteral("备份管理")));
        QCOMPARE(contents(root + "/one.db").second, QString("one-before"));
        QCOMPARE(contents(root + "/two.db").second, QString("two-before"));
        bool retainedNewer = false;
        for (const auto &id : images(root))
            retainedNewer |= contents(root + "/.database-snapshots/" + id + "/one.db") ==
                             std::pair(2, QString("one-newer"));
        QVERIFY(retainedNewer);
        DatabaseRecovery pending(schemas(root, 1));
        QCOMPARE(pending.prepare().notice, result.notice); // Survives a process restart.
        downgrade.acknowledge();
        DatabaseRecovery acknowledged(schemas(root, 1));
        QVERIFY(acknowledged.prepare().notice.isEmpty());
        QVERIFY(seed(root + "/one.db", 1, "one-edited-after-downgrade").isEmpty());
        QVERIFY(seed(root + "/two.db", 1, "two-edited-after-downgrade").isEmpty());
        DatabaseRecovery nextUpgrade(schemas(root, 2));
        QVERIFY(nextUpgrade.prepare().error.isEmpty());
        // Upgrading uses the active branch, not the archived newer generation.
        QCOMPARE(contents(root + "/one.db").second, QString("one-edited-after-downgrade"));
        QVERIFY(seed(root + "/one.db", 2, "one-again").isEmpty());
        QVERIFY(seed(root + "/two.db", 2, "two-again").isEmpty());
        DatabaseRecovery nextDowngrade(schemas(root, 1));
        result = nextDowngrade.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(contents(root + "/one.db").second, QString("one-edited-after-downgrade"));
        QCOMPARE(contents(root + "/two.db").second, QString("two-edited-after-downgrade"));
    }
    void compatibleOlderCheckpointStillRequestsForwardMigration()
    {
        QTemporaryDir directory;
        for (const auto &schema : schemas(directory.path(), 1))
            QVERIFY(seed(schema.path, 1, "baseline").isEmpty());
        DatabaseRecovery upgraded(schemas(directory.path(), 3));
        QVERIFY(upgraded.prepare().error.isEmpty());
        for (const auto &schema : schemas(directory.path(), 1))
            QVERIFY(seed(schema.path, 4, "newer").isEmpty());
        DatabaseRecovery restored(schemas(directory.path(), 2));
        QStringList progress;
        const auto result =
            restored.prepare([&](const QString &message) { progress.append(message); });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(contents(directory.filePath("one.db")).first, 1);
        QVERIFY(progress.contains(QStringLiteral("正在升级本地数据...")));
        QVERIFY(!result.notice.isEmpty());
    }
    void failedGroupPreparationIsSharedUntilTheNextStartupAttempt()
    {
        QTemporaryDir directory;
        for (const auto &schema : schemas(directory.path(), 1))
            QVERIFY(seed(schema.path, 2, "newer").isEmpty());
        DatabaseRecovery group(schemas(directory.path(), 1));
        int calls = 0;
        const auto first = group.prepare([&](const QString &) { ++calls; });
        QVERIFY(!first.error.isEmpty());
        QVERIFY(calls > 0);
        calls = 0;
        QCOMPARE(group.prepare([&](const QString &) { ++calls; }).error, first.error);
        QCOMPARE(calls, 0);
        for (const auto &schema : schemas(directory.path(), 1))
            QVERIFY(seed(schema.path, 1, "corrected").isEmpty());
        QCOMPARE(group.prepare().error, first.error);
        DatabaseRecovery restarted(schemas(directory.path(), 1));
        QVERIFY(restarted.prepare().error.isEmpty());
    }
    void snapshotIncludesCommittedWalAndStandaloneImageIsPrivate()
    {
        QTemporaryDir directory;
        const auto root = directory.path();
        Connection writer(root + "/one.db");
        QVERIFY(writer.db.open());
        QSqlQuery query(writer.db);
        QVERIFY(query.exec("PRAGMA journal_mode=WAL"));
        QVERIFY(query.exec("PRAGMA wal_autocheckpoint=0"));
        QVERIFY(query.exec("CREATE TABLE sentinel(value TEXT)"));
        QVERIFY(query.exec("INSERT INTO sentinel VALUES('committed-in-wal')"));
        QVERIFY(query.exec("PRAGMA user_version=1"));
        QVERIFY(QFileInfo(root + "/one.db-wal").size() > 0);
        DatabaseRecovery recovery({{root + "/one.db", 2, "Database"}});
        const auto result = recovery.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        const auto snapshot = root + "/.database-snapshots/" + images(root).first() + "/one.db";
        QCOMPARE(contents(snapshot).second, QString("committed-in-wal"));
        QVERIFY(!QFile::exists(snapshot + "-wal"));
        QVERIFY(!QFile::exists(snapshot + "-shm"));
#ifndef Q_OS_WIN
        QVERIFY(!(QFileInfo(snapshot).permissions() & (QFile::ReadGroup | QFile::ReadOther)));
        QVERIFY(!(QFileInfo(QFileInfo(snapshot).absolutePath()).permissions() &
                  (QFile::ExeGroup | QFile::ExeOther)));
#endif
    }
    void corruptNewestSnapshotFallsBackToEarlierCompatibleGeneration()
    {
        QTemporaryDir directory;
        const auto root = directory.path();
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 1, "oldest").isEmpty());
        DatabaseRecovery first(schemas(root, 2));
        QVERIFY(first.prepare().error.isEmpty());
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 1, "recent").isEmpty());
        DatabaseRecovery second(schemas(root, 2));
        QVERIFY(second.prepare().error.isEmpty());
        qint64 latest = -1;
        QString latestId;
        for (const auto &id : images(root)) {
            const auto generation = manifest(root, id)["generation"].toInteger();
            if (generation > latest) {
                latest = generation;
                latestId = id;
            }
        }
        QFile corrupt(root + "/.database-snapshots/" + latestId + "/one.db");
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(corrupt.write("broken"), 6);
        corrupt.close();
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 2, "current-newer").isEmpty());
        DatabaseRecovery older(schemas(root, 1));
        const auto result = older.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(contents(root + "/one.db").second, QString("oldest"));
        QCOMPARE(contents(root + "/two.db").second, QString("oldest"));
    }
    void missingBackupsAndBackupWriteFailureNeverReplaceLiveData()
    {
        QTemporaryDir directory;
        const auto root = directory.path();
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 2, "newer-without-backup").isEmpty());
        const auto original = bytes(root + "/one.db");
        DatabaseRecovery missing(schemas(root, 1));
        QVERIFY(missing.prepare().error.contains(QStringLiteral("未找到可用的自动备份")));
        QCOMPARE(bytes(root + "/one.db"), original);
        QCOMPARE(contents(root + "/two.db").second, QString("newer-without-backup"));
        QVERIFY(QDir(root + "/.database-snapshots").removeRecursively());
        QFile obstruction(root + "/.database-snapshots");
        QVERIFY(obstruction.open(QIODevice::WriteOnly));
        obstruction.close();
        DatabaseRecovery failedBackup(schemas(root, 3));
        QVERIFY(!failedBackup.prepare().error.isEmpty());
        QCOMPARE(bytes(root + "/one.db"), original);
        QVERIFY(!QFile::exists(root + "/.database-snapshots/restore.json"));
    }
    void backupCancellationDoesNotPublishAnIncompleteSnapshot()
    {
        QTemporaryDir directory;
        for (const auto &schema : schemas(directory.path(), 1))
            QVERIFY(seed(schema.path, 1, "keep").isEmpty());
        DatabaseRecovery recovery(schemas(directory.path(), 2));
        const auto result = recovery.prepare([&](const QString &message) {
            if (message == QStringLiteral("正在备份本地数据..."))
                recovery.cancel();
        });
        QVERIFY(!result.error.isEmpty());
        QVERIFY(images(directory.path()).isEmpty());
        QCOMPARE(contents(directory.filePath("one.db")).second, QString("keep"));
    }
    void retentionIsBoundedWithoutSnapshottingEveryNormalStartup()
    {
        QTemporaryDir directory;
        const auto root = directory.path();
        for (int version = 1; version <= 15; ++version) {
            for (const auto &schema : schemas(root, version))
                QVERIFY(seed(schema.path, version, QString::number(version)).isEmpty());
            DatabaseRecovery recovery(schemas(root, version + 1));
            const auto result = recovery.prepare();
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        }
        QCOMPARE(images(root).size(), 12);
        const auto before = images(root);
        DatabaseRecovery matching(schemas(root, 15));
        QVERIFY(matching.prepare().error.isEmpty());
        QCOMPARE(images(root), before);
        DatabaseRecovery old(schemas(root, 14));
        QVERIFY(old.prepare().error.isEmpty());
        QCOMPARE(contents(root + "/one.db").first, 14);
        QCOMPARE(contents(root + "/one.db").second, QString("14"));
        QVERIFY(images(root).size() <= 12);
    }
    void hotSqliteJournalChild()
    {
        const auto path = qEnvironmentVariable("ECHO_HOT_SQLITE_CHILD");
        if (path.isEmpty())
            QSKIP("Only run by the SQLite journal recovery regression");
        Connection connection(path);
        QVERIFY(connection.db.open());
        QSqlQuery query(connection.db);
        QVERIFY(query.exec("PRAGMA cache_size=1"));
        QVERIFY(query.exec("PRAGMA synchronous=FULL"));
        QVERIFY(connection.db.transaction());
        QVERIFY(query.exec("UPDATE sentinel SET value='uncommitted'"));
        QVERIFY(query.exec("PRAGMA user_version=2"));
        QVERIFY(query.exec("CREATE TABLE spill(value BLOB)"));
        QVERIFY(query.exec("INSERT INTO spill VALUES(zeroblob(1048576))"));
        QVERIFY(QFileInfo(path + "-journal").size() > 512);
        std::_Exit(74);
    }
    void nativeSqliteRollbackIsRecoveredBeforeSnapshotting()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("one.db");
        QVERIFY(seed(path, 1, "committed").isEmpty());
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("ECHO_HOT_SQLITE_CHILD", path);
        child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(), {"hotSqliteJournalChild"});
        QVERIFY(child.waitForStarted());
        QVERIFY(child.waitForFinished(15000));
        QCOMPARE(child.exitCode(), 74);
        QVERIFY(QFile::exists(path + "-journal"));
        DatabaseRecovery recovery({{path, 2, "Database"}});
        const auto result = recovery.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(contents(path), std::pair(1, QString("committed")));
        const auto image = directory.path() + "/.database-snapshots/" +
                           images(directory.path()).first() + "/one.db";
        QCOMPARE(contents(image), std::pair(1, QString("committed")));
    }
    void interruptedRestoreChild()
    {
        const auto root = qEnvironmentVariable("ECHO_DATABASE_RECOVERY_CHILD");
        if (root.isEmpty())
            QSKIP("Only run by the crash-recovery regression");
        DatabaseRecovery recovery(schemas(root, 1));
        recovery.prepare([&](const QString &) {
            if (contents(root + "/one.db").first == 1 && contents(root + "/two.db").first == 3)
                std::_Exit(73);
        });
        QFAIL("Child did not reach the partial-restore checkpoint");
    }
    void interruptedGroupRestoreResumesBeforeOpeningEitherDatabase_data()
    {
        QTest::addColumn<int>("capability");
        QTest::addColumn<bool>("removeTarget");
        QTest::newRow("older-build-resumes") << 1 << false;
        QTest::newRow("newer-build-recovers-original-branch") << 3 << false;
        QTest::newRow("missing-target-uses-earlier-checkpoint") << 1 << true;
    }
    void interruptedGroupRestoreResumesBeforeOpeningEitherDatabase()
    {
        QFETCH(int, capability);
        QFETCH(bool, removeTarget);
        QTemporaryDir directory;
        const auto root = directory.path();
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 1, "earlier").isEmpty());
        DatabaseRecovery earlier(schemas(root, 2));
        QVERIFY(earlier.prepare().error.isEmpty());
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 1, "baseline").isEmpty());
        DatabaseRecovery upgrade(schemas(root, 2));
        QVERIFY(upgrade.prepare().error.isEmpty());
        for (const auto &schema : schemas(root, 1))
            QVERIFY(seed(schema.path, 3, "newer-data-preserved").isEmpty());
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("ECHO_DATABASE_RECOVERY_CHILD", root);
        child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(), {"interruptedRestoreChild"});
        QVERIFY(child.waitForStarted());
        QVERIFY2(child.waitForFinished(15000), child.readAllStandardError().constData());
        QCOMPARE(child.exitCode(), 73);
        QCOMPARE(contents(root + "/one.db").first, 1);
        QCOMPARE(contents(root + "/two.db").first, 3);
        QVERIFY(QFile::exists(root + "/.database-snapshots/restore.json"));
        if (removeTarget) {
            QFile file(root + "/.database-snapshots/restore.json");
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto id = QJsonDocument::fromJson(file.readAll()).object()["snapshot"].toString();
            file.close();
            QVERIFY(QDir(root + "/.database-snapshots/" + id).removeRecursively());
        }
        DatabaseRecovery resume(schemas(root, capability));
        const auto result = resume.prepare();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(!result.notice.isEmpty());
        const auto expected = capability == 3 ? QString("newer-data-preserved")
                              : removeTarget  ? QString("earlier")
                                              : QString("baseline");
        QCOMPARE(contents(root + "/one.db").second, expected);
        QCOMPARE(contents(root + "/two.db").second, expected);
        QVERIFY(!QFile::exists(root + "/.database-snapshots/restore.json"));
        bool retainedGuard = false;
        for (const auto &id : images(root))
            retainedGuard |= contents(root + "/.database-snapshots/" + id + "/two.db") ==
                             std::pair(3, QString("newer-data-preserved"));
        QVERIFY(retainedGuard);
    }
};
QTEST_GUILESS_MAIN(DatabaseRecoveryTest)
#include "DatabaseRecoveryTest.moc"
