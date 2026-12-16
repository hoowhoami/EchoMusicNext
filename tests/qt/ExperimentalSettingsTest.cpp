#include "ExperimentalSettingsService.h"
#include "StorageService.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

using namespace EchoMusic;
namespace
{
QMap<QString, QString> userInfoValues(const ExperimentalSettingsService &service)
{
    QMap<QString, QString> values;
    for (const auto &value : service.userInfo()) {
        const auto entry = value.toMap();
        values.insert(entry.value("label").toString(), entry.value("value").toString());
    }
    return values;
}

DeviceIdentity registeredDevice(SettingsStore &settings)
{
    auto device = DeviceIdentity::load(settings);
    device.dfid = "synthetic-dfid";
    DeviceIdentity::saveRegistration(settings, device);
    return device;
}

/// Shared lifecycle for explicit import commands. Destruction drains the
/// storage thread before the shorter-lived services and API runtime retire.
struct ImportFixture
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings{directory.filePath("settings.ini")};
    DeviceIdentity device{registeredDevice(settings)};
    ApiClient api{device};
    AccountService account{api};
    StorageService storage;
    SavedAccountModel saved{api, account, storage};
    RelaunchService relaunch{{}, {}, false};
    ExperimentalSettingsService service{api, account, saved, settings, relaunch};
    QSignalSpy notices{&service, &ExperimentalSettingsService::notice};
    QSignalSpy completed{&service, &ExperimentalSettingsService::importCompleted};
    QSignalSpy overwrite{&service, &ExperimentalSettingsService::importOverwriteRequested};

    bool initialize()
    {
        storage.initialize(directory.filePath("state.sqlite"));
        return QTest::qWaitFor([&] { return saved.ready(); });
    }
    ~ImportFixture()
    {
        saved.shutdown();
        storage.shutdown();
        api.shutdown();
    }
};
} // namespace

class ExperimentalSettingsTest : public QObject
{
    Q_OBJECT
private slots:
    void accountImportParser()
    {
        AccountImport parsed;
        QString error;
        QVERIFY(parseAccountImport("Cookie: token=token-9; userid=9; t1=t1-9; dfid=device-9; "
                                   "KUGOU_API_MID=mid-9",
                                   parsed, &error));
        QCOMPARE(parsed.userId, quint64(9));
        QCOMPARE(parsed.token, QStringLiteral("token-9"));
        QCOMPARE(parsed.refreshCredential, QStringLiteral("t1-9"));
        QVERIFY(parsed.hasRefreshCredential);
        QVERIFY(!parsed.hasNickname);
        QVERIFY(!parsed.hasAvatarUrl);

        QVERIFY(parseAccountImport(
            QStringLiteral(R"({"userid":4,"token":"token-4","nickname":"用户 4","pic":"avatar-4",)"
                           R"("lastUsedAt":1,"vip":{"membership":"x"}})"),
            parsed, &error));
        QCOMPARE(parsed.userId, quint64(4));
        QCOMPARE(parsed.token, QStringLiteral("token-4"));
        QCOMPARE(parsed.nickname, QStringLiteral("用户 4"));
        QCOMPARE(parsed.avatarUrl, QStringLiteral("avatar-4"));
        QVERIFY(parsed.hasNickname && parsed.hasAvatarUrl);
        QVERIFY(!parsed.hasExpiresAtSeconds);

        QVERIFY(parseAccountImport(
            QStringLiteral(R"({"data":{"user_id":"77","token":"token-77","userName":"别名",)"
                           R"("avatar":"avatar-url","expires":123456}})"),
            parsed, &error));
        QCOMPARE(parsed.userId, quint64(77));
        QCOMPARE(parsed.token, QStringLiteral("token-77"));
        QCOMPARE(parsed.nickname, QStringLiteral("别名"));
        QCOMPARE(parsed.avatarUrl, QStringLiteral("avatar-url"));
        QCOMPARE(parsed.expiresAtSeconds, qint64(123456));
        QVERIFY(parsed.hasExpiresAtSeconds);

        QVERIFY(parseAccountImport(QStringLiteral("userid=7\ntoken=token-7"), parsed, &error));
        QCOMPARE(parsed.userId, quint64(7));
        QCOMPARE(parsed.token, QStringLiteral("token-7"));
        QVERIFY(!parsed.hasNickname);

        QVERIFY(
            parseAccountImport(QStringLiteral("\uFEFFuserid=8; token=token-8"), parsed, &error));
        QCOMPARE(parsed.userId, quint64(8));
        QCOMPARE(parsed.token, QStringLiteral("token-8"));

        for (const auto &text :
             {QString(), QStringLiteral("userid=1"), QStringLiteral("token=only-token"),
              QStringLiteral("userid=0; token=x"), QStringLiteral(R"({"userid":1})"),
              QStringLiteral("[]"), QStringLiteral("{bad json}")}) {
            parsed = {};
            error.clear();
            QVERIFY(!parseAccountImport(text, parsed, &error));
            QVERIFY(!error.isEmpty());
            QVERIFY(error.contains("导入") || error.contains("JSON") || error.contains("粘贴"));
        }
    }
    void importUserInfoRestoresLoggedOutSession()
    {
        ImportFixture fixture;
        QVERIFY(fixture.initialize());

        fixture.service.importUserInfo(
            QStringLiteral("userid=51; token=imported-token; t1=imported-t1; nickname=导入账号; "
                           "pic=https://example.com/a.png; expires=123456"));
        QTRY_VERIFY(!fixture.service.busy());
        QTRY_COMPARE(fixture.completed.size(), 1);
        QCOMPARE(fixture.overwrite.size(), 0);
        QCOMPARE(fixture.account.userId(), quint64(51));
        QCOMPARE(fixture.api.currentAccountUserId(), quint64(51));
        QCOMPARE(fixture.notices.last().at(0).toString(), QStringLiteral("已恢复登录"));
        QCOMPARE(fixture.notices.last().at(1).toBool(), false);
        const auto values = userInfoValues(fixture.service);
        QCOMPARE(values.value("用户 ID"), QStringLiteral("51"));
        QCOMPARE(values.value("昵称"), QStringLiteral("导入账号"));
        QCOMPARE(values.value("token"), QStringLiteral("imported-token"));
        QCOMPARE(values.value("t1"), QStringLiteral("imported-t1"));
        QTRY_VERIFY(!fixture.saved.busy());
        QCOMPARE(fixture.saved.count(), 1);
        StoredAccount record;
        QVERIFY(fixture.saved.findAccount(51, record));
        QCOMPARE(record.token, QStringLiteral("imported-token"));
        QCOMPARE(record.refreshCredential, QStringLiteral("imported-t1"));
        QCOMPARE(record.expiresAtSeconds, qint64(123456));
        QCOMPARE(record.nickname, QStringLiteral("导入账号"));
        QCOMPARE(record.avatarUrl, QStringLiteral("https://example.com/a.png"));
        QVERIFY(record.lastUsedAt > 0);
    }
    void failedImportCanRetrySameInput_data()
    {
        QTest::addColumn<bool>("overwrite");
        QTest::newRow("signed-out") << false;
        QTest::newRow("current-account") << true;
    }
    void failedImportCanRetrySameInput()
    {
        QFETCH(bool, overwrite);
        ImportFixture fixture;
        QVERIFY(fixture.initialize());
        if (overwrite) {
            QVERIFY(fixture.account.adoptLoginAuthorization(
                R"({"user_id":51,"token":"old-token","refresh_credential":"old-refresh"})"));
            QTRY_VERIFY(!fixture.saved.busy());
        }
        const auto prior = userInfoValues(fixture.service);
        const auto revision = fixture.api.sessionRevision();
        QSignalSpy adopted(&fixture.account, &AccountService::sessionAdopted);
        QSignalSpy writes(&fixture.storage, &StorageService::saveAccountRequested);
        QSignalSpy failures(&fixture.service, &ExperimentalSettingsService::importFailed);
        const auto connection = QStringLiteral("import-failure");
        const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(fixture.directory.filePath("state.sqlite"));
        QVERIFY(db.open());
        QSqlQuery query(db);
        // Abort the selection update after the credential upsert, so a failed
        // attempt must roll back both fields and leave the live API untouched.
        QVERIFY(query.exec("CREATE TRIGGER reject_import BEFORE UPDATE ON account_selection "
                           "BEGIN SELECT RAISE(ABORT,'test'); END"));
        const auto submit = [&] {
            fixture.service.importUserInfo("userid=51; token=replacement");
            if (overwrite)
                fixture.service.confirmImportUserInfo();
        };
        submit();
        QTRY_VERIFY(!fixture.service.busy());
        QCOMPARE(failures.size(), 1);
        QVERIFY(fixture.completed.isEmpty());
        QVERIFY(fixture.notices.last().at(1).toBool());
        QVERIFY(adopted.isEmpty());
        QCOMPARE(fixture.api.sessionRevision(), revision);
        QCOMPARE(userInfoValues(fixture.service), prior);
        QCOMPARE(fixture.saved.count(), overwrite ? 1 : 0);
        QVERIFY(query.exec("SELECT token FROM accounts WHERE user_id=51"));
        QCOMPARE(query.next(), overwrite);
        if (overwrite)
            QCOMPARE(query.value(0).toString(), QString("old-token"));
        query.finish();
        QVERIFY(query.exec("DROP TRIGGER reject_import"));
        submit();
        QVERIFY(fixture.service.busy());
        QVERIFY(adopted.isEmpty());
        QCOMPARE(fixture.api.sessionRevision(), revision);
        QTRY_COMPARE(fixture.completed.size(), 1);
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(writes.size(), 2);
        QCOMPARE(fixture.api.currentAccountUserId(), quint64(51));
        QCOMPARE(userInfoValues(fixture.service).value("token"), QString("replacement"));
        QVERIFY(query.exec("SELECT token,refresh_credential FROM accounts JOIN account_selection "
                           "ON user_id=account_id WHERE user_id=51"));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), QString("replacement"));
        QCOMPARE(query.value(1).toString(), overwrite ? QString("old-refresh") : QString());
    }
    void importUserInfoExistingAccountRequiresOverwrite()
    {
        ImportFixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.account.adoptLoginAuthorization(QByteArrayLiteral(
            "{\"user_id\":42,\"token\":\"old-token\",\"refresh_credential\":\"old-t1\","
            "\"expires_at_seconds\":999,\"nickname\":\"旧昵称\",\"avatar_url\":\"old-avatar\"}")));
        QTRY_VERIFY(!fixture.saved.busy());
        StoredAccount before;
        QVERIFY(fixture.saved.findAccount(42, before));

        fixture.service.importUserInfo(
            QStringLiteral("userid=42; token=new-token; t1=new-t1; nickname=新昵称"));
        QCOMPARE(fixture.overwrite.size(), 1);
        QCOMPARE(fixture.overwrite.last().at(0).toString(), QStringLiteral("账号 42（新昵称）"));
        QCOMPARE(fixture.account.userId(), quint64(42));
        QCOMPARE(fixture.completed.size(), 0);
        QVERIFY(fixture.notices.isEmpty());
        const auto unchanged = userInfoValues(fixture.service);
        QCOMPARE(unchanged.value("token"), QStringLiteral("old-token"));
        QCOMPARE(unchanged.value("t1"), QStringLiteral("old-t1"));

        fixture.service.confirmImportUserInfo();
        QTRY_VERIFY(!fixture.service.busy());
        QTRY_COMPARE(fixture.completed.size(), 1);
        QCOMPARE(fixture.notices.last().at(0).toString(), QStringLiteral("账号信息已覆盖"));
        const auto updated = userInfoValues(fixture.service);
        QCOMPARE(updated.value("token"), QStringLiteral("new-token"));
        QCOMPARE(updated.value("t1"), QStringLiteral("new-t1"));
        QCOMPARE(updated.value("昵称"), QStringLiteral("新昵称"));
        QTRY_VERIFY(!fixture.saved.busy());
        QCOMPARE(fixture.saved.count(), 1);
        StoredAccount after;
        QVERIFY(fixture.saved.findAccount(42, after));
        QCOMPARE(after.token, QStringLiteral("new-token"));
        QCOMPARE(after.refreshCredential, QStringLiteral("new-t1"));
        QCOMPARE(after.expiresAtSeconds, qint64(999));
        QCOMPARE(after.nickname, QStringLiteral("新昵称"));
        QCOMPARE(after.avatarUrl, QStringLiteral("old-avatar"));
        QCOMPARE(after.lastUsedAt, before.lastUsedAt);

        // Importing a different account while signed in appends without
        // switching the active session; overwriting it requires confirmation.
        fixture.completed.clear();
        fixture.notices.clear();
        fixture.service.importUserInfo(
            QStringLiteral("userid=7; token=old-7; t1=t1-7; nickname=账号7; pic=avatar7"));
        QTRY_VERIFY(!fixture.service.busy());
        QTRY_VERIFY(!fixture.saved.busy());
        QCOMPARE(fixture.completed.size(), 1);
        QCOMPARE(fixture.notices.last().at(0).toString(), QStringLiteral("账号已添加到账号列表"));
        QCOMPARE(fixture.account.userId(), quint64(42));
        QCOMPARE(fixture.saved.count(), 2);
        StoredAccount beforeOther;
        QVERIFY(fixture.saved.findAccount(7, beforeOther));
        const auto revision = fixture.api.sessionRevision();

        fixture.completed.clear();
        fixture.notices.clear();
        fixture.overwrite.clear();
        fixture.service.importUserInfo(QStringLiteral("userid=7; token=new-7; nickname=覆盖7"));
        QCOMPARE(fixture.overwrite.size(), 1);
        QCOMPARE(fixture.overwrite.last().at(0).toString(), QStringLiteral("账号 7（覆盖7）"));
        StoredAccount stillOld;
        QVERIFY(fixture.saved.findAccount(7, stillOld));
        QCOMPARE(stillOld.token, QStringLiteral("old-7"));
        fixture.service.confirmImportUserInfo();
        QTRY_VERIFY(!fixture.service.busy());
        QTRY_VERIFY(!fixture.saved.busy());
        QCOMPARE(fixture.completed.size(), 1);
        QCOMPARE(fixture.notices.last().at(0).toString(), QStringLiteral("账号信息已覆盖"));
        QCOMPARE(fixture.account.userId(), quint64(42));
        QCOMPARE(fixture.api.sessionRevision(), revision);
        QCOMPARE(fixture.saved.count(), 2);
        StoredAccount updatedOther;
        QVERIFY(fixture.saved.findAccount(7, updatedOther));
        QCOMPARE(updatedOther.token, QStringLiteral("new-7"));
        // A token-only overwrite of a non-current account does not retain the
        // old refresh credential or expiry; display metadata still survives.
        QCOMPARE(updatedOther.refreshCredential, QString());
        QCOMPARE(updatedOther.expiresAtSeconds, qint64(0));
        QCOMPARE(updatedOther.nickname, QStringLiteral("覆盖7"));
        QCOMPARE(updatedOther.avatarUrl, QStringLiteral("avatar7"));
        QCOMPARE(updatedOther.lastUsedAt, beforeOther.lastUsedAt);
    }
    void copyUserInfoRoundTripsThroughImport()
    {
        ImportFixture fixture;
        QVERIFY(fixture.initialize());
        auto *clipboard = QGuiApplication::clipboard();
        clipboard->clear();
        fixture.service.copyUserInfo();
        QVERIFY(!fixture.notices.isEmpty());
        QCOMPARE(fixture.notices.last().at(0).toString(),
                 QStringLiteral("当前没有可用的用户信息，请先登录"));

        QVERIFY(fixture.account.adoptLoginAuthorization(QByteArrayLiteral(
            "{\"user_id\":42,\"token\":\"visible-token\",\"refresh_credential\":\"visible-t1\","
            "\"expires_at_seconds\":123456,\"nickname\":\"实验室测试账号\","
            "\"avatar_url\":\"https://example.com/a.png\"}")));
        QTRY_VERIFY(!fixture.saved.busy());
        fixture.notices.clear();
        fixture.service.copyUserInfo();
        QCOMPARE(fixture.notices.last().at(0).toString(), QStringLiteral("用户信息已复制"));
        const auto payload = QJsonDocument::fromJson(clipboard->text().toUtf8()).object();
        QCOMPARE(payload.value("userid").toInteger(), qint64(42));
        QCOMPARE(payload.value("token").toString(), QStringLiteral("visible-token"));
        QCOMPARE(payload.value("t1").toString(), QStringLiteral("visible-t1"));
        QCOMPARE(payload.value("nickname").toString(), QStringLiteral("实验室测试账号"));
        QCOMPARE(payload.value("pic").toString(), QStringLiteral("https://example.com/a.png"));
        QCOMPARE(payload.value("expires").toInteger(), qint64(123456));

        AccountImport parsed;
        QString error;
        QVERIFY(parseAccountImport(clipboard->text(), parsed, &error));
        QCOMPARE(parsed.userId, quint64(42));
        QCOMPARE(parsed.token, QStringLiteral("visible-token"));
        QCOMPARE(parsed.refreshCredential, QStringLiteral("visible-t1"));
        QCOMPARE(parsed.nickname, QStringLiteral("实验室测试账号"));
        QCOMPARE(parsed.avatarUrl, QStringLiteral("https://example.com/a.png"));
        QCOMPARE(parsed.expiresAtSeconds, qint64(123456));
    }
    void invalidImportLeavesStateUntouched()
    {
        ImportFixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.account.adoptLoginAuthorization(QByteArrayLiteral(
            "{\"user_id\":42,\"token\":\"old-token\",\"refresh_credential\":\"old-t1\"}")));
        QTRY_VERIFY(!fixture.saved.busy());
        const auto before = userInfoValues(fixture.service);
        const auto revision = fixture.api.sessionRevision();
        fixture.notices.clear();

        for (const auto &text :
             {QString(), QStringLiteral("userid=1"), QStringLiteral("token=only-token"),
              QStringLiteral("userid=0; token=x"), QStringLiteral(R"({"userid":42})"),
              QStringLiteral("{bad json}")}) {
            fixture.service.importUserInfo(text);
            QVERIFY(!fixture.notices.isEmpty());
            QCOMPARE(fixture.notices.last().at(1).toBool(), true);
        }
        QCOMPARE(fixture.account.userId(), quint64(42));
        QCOMPARE(fixture.api.sessionRevision(), revision);
        QCOMPARE(userInfoValues(fixture.service), before);
        QCOMPARE(fixture.saved.count(), 1);
        QCOMPARE(fixture.completed.size(), 0);
        QCOMPARE(fixture.overwrite.size(), 0);
        StoredAccount record;
        QVERIFY(fixture.saved.findAccount(42, record));
        QCOMPARE(record.token, QStringLiteral("old-token"));

        // Cancelling the overwrite confirmation keeps the session and catalog.
        fixture.service.importUserInfo(QStringLiteral("userid=42; token=new-token"));
        QCOMPARE(fixture.overwrite.size(), 1);
        fixture.service.cancelImportUserInfo();
        fixture.service.confirmImportUserInfo();
        QCOMPARE(fixture.account.userId(), quint64(42));
        QCOMPARE(fixture.completed.size(), 0);
        QCOMPARE(userInfoValues(fixture.service).value("token"), QStringLiteral("old-token"));
    }
    void explicitInspectionAndReset()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        auto device = DeviceIdentity::load(settings);
        device.dfid = "synthetic-dfid";
        QVERIFY(DeviceIdentity::saveRegistration(settings, device));
        settings.setValue("interface/keepAlive", false);
        settings.setValue("network/proxyPolicy", QVariantMap{{"mode", "direct"}});
        ApiClient api(device);
        AccountService account(api);
        StorageService storage;
        SavedAccountModel saved(api, account, storage);
        RelaunchService relaunch({}, {}, false);
        ExperimentalSettingsService service(api, account, saved, settings, relaunch);
        QSignalSpy notices(&service, &ExperimentalSettingsService::notice);
        QSignalSpy readyToQuit(&relaunch, &RelaunchService::readyToQuit);
        storage.initialize(directory.filePath("state.sqlite"));
        QTRY_VERIFY(saved.ready());
        const auto session = QByteArrayLiteral(
            "{\"user_id\":42,\"token\":\"synthetic-token\",\"refresh_credential\":\"synthetic-t1\","
            "\"nickname\":\"实验室测试账号\"}");
        QVERIFY(account.adoptLoginAuthorization(session));
        QTRY_VERIFY(!saved.busy());
        const auto entries = service.userInfo();
        QMap<QString, QString> values;
        for (const auto &value : entries) {
            const auto entry = value.toMap();
            values.insert(entry.value("label").toString(), entry.value("value").toString());
        }
        QCOMPARE(values.value("token"), QString("synthetic-token"));
        QCOMPARE(values.value("t1"), QString("synthetic-t1"));
        QCOMPARE(values.value("guid"), device.guid);
        QCOMPARE(values.value("dev"), QString("EchoMusicNext"));
        auto *clipboard = QGuiApplication::clipboard();
        clipboard->setText("untouched-until-copy");
        service.userInfo();
        QCOMPARE(clipboard->text(), QString("untouched-until-copy"));
        service.copyAuthorization();
        QCOMPARE(
            clipboard->text(),
            QString("token=synthetic-token;userid=42;t1=synthetic-t1;dfid=synthetic-dfid;KUGOU_API_"
                    "MID=%1;uuid=%2;KUGOU_API_GUID=%3;KUGOU_API_DEV=EchoMusicNext;KUGOU_API_MAC=%4")
                .arg(device.mid, device.uuid, device.guid, device.mac));
        clipboard->clear();
        QCOMPARE(notices.size(), 1);
        service.setMaintenanceGuard([] { return false; });
        service.resetDeviceIdentity();
        QCOMPARE(account.userId(), quint64(42));
        QVERIFY(!service.resetPending());
        service.setMaintenanceGuard([] { return true; });
        QSignalSpy accountsReady(&storage, &StorageService::accountsReady);
        StoredAccount other;
        other.userId = 7;
        other.token = "synthetic-other-token";
        storage.saveAccount(999, other, false);
        QTRY_VERIFY(!accountsReady.isEmpty());
        accountsReady.clear();
        service.resetDeviceIdentity();
        QCOMPARE(account.userId(), quint64(0));
        QTRY_VERIFY(!service.busy());
        QVERIFY(service.resetPending());
        QVERIFY(!settings.contains("network/registeredDevice"));
        QVERIFY(!settings.contains("network/deviceGuid"));
        QVERIFY(!accountsReady.isEmpty());
        QCOMPARE(accountsReady.last().at(2).toULongLong(), quint64(0));
        QCOMPARE(qvariant_cast<StoredAccounts>(accountsReady.last().at(1)).size(), 1);
        QCOMPARE(qvariant_cast<StoredAccounts>(accountsReady.last().at(1)).first().userId,
                 quint64(7));
        QCOMPARE(readyToQuit.size(), 0); // Development launch asks for a manual restart.
        QCOMPARE(notices.last().at(0).toString(),
                 QStringLiteral("设备身份已清除，请手动重启应用后再登录"));
        QVERIFY(service.userInfo().isEmpty());
        const auto noticeCount = notices.size();
        service.resetDeviceIdentity();
        QCOMPARE(notices.size(), noticeCount);
        // An already-running registration writer cannot resurrect the old identity.
        QVERIFY(DeviceIdentity::saveRegistration(settings, device));
        EchoMusic::SettingsStore nextLaunch(settings.fileName());
        const auto replacement = DeviceIdentity::load(nextLaunch);
        QVERIFY(replacement.guid != device.guid);
        QVERIFY(replacement.mid != device.mid);
        QCOMPARE(replacement.mid, DeviceIdentity::midForGuid(replacement.guid));
        QCOMPARE(replacement.dfid, QString("-"));
        QVERIFY(!nextLaunch.contains("network/registeredDevice"));
        QVERIFY(!nextLaunch.contains("network/resetDeviceIdentity"));
        QCOMPARE(nextLaunch.value("network/proxyPolicy").toMap().value("mode").toString(),
                 QString("direct"));
        QCOMPARE(nextLaunch.value("interface/keepAlive").toBool(), false);
        QSignalSpy closed(&storage, &StorageService::closed);
        saved.shutdown();
        storage.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        StorageService reopened;
        QSignalSpy reopenedAccounts(&reopened, &StorageService::accountsReady);
        reopened.initialize(directory.filePath("state.sqlite"));
        QTRY_VERIFY(!reopenedAccounts.isEmpty());
        QCOMPARE(reopenedAccounts.last().at(2).toULongLong(), quint64(0));
        QCOMPARE(qvariant_cast<StoredAccounts>(reopenedAccounts.last().at(1)).size(), 1);
        QCOMPARE(qvariant_cast<StoredAccounts>(reopenedAccounts.last().at(1)).first().userId,
                 quint64(7));
        reopened.shutdown();
        api.shutdown();
    }
};
QTEST_MAIN(ExperimentalSettingsTest)
#include "ExperimentalSettingsTest.moc"
