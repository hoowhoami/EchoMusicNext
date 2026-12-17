#include "StartupController.h"
#include "StorageService.h"
#include "DatabaseWorker.h"
#include "AccountService.h"
#include "SavedAccountModel.h"
#include "ApiClient.h"
#include "DeviceRegistrationService.h"
#include "NetworkPreferences.h"
#include "PlaybackService.h"
#include "PlaybackRepository_p.h"
#include "AudioEngine.h"
#include <QTemporaryDir>
#include "SettingsStore.h"
#include <QFile>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <QSignalSpy>
#include <QElapsedTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDataStream>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static void holdEvents(PlaybackService &playback)
    {
        QObject::disconnect(&playback.m_engine, &AudioEngine::eventReceived, &playback,
                            &PlaybackService::onEvent);
    }
    static void deliverSeek(PlaybackService &playback, qint64 position)
    {
        playback.consumeOutputEvent({{"event", "seeked"},
                                     {"track_seq", qint64(playback.m_audioSequence)},
                                     {"time", double(position) / 1000.}});
    }
    static bool queueRestored(const PlaybackService &playback)
    {
        return !playback.m_queueRestorePending;
    }
};
class DeviceRegistrationServiceTestAccess
{
public:
    static quint64 request(const DeviceRegistrationService &device)
    {
        return device.m_request;
    }
};
} // namespace EchoMusic
namespace
{
DeviceIdentity registeredDevice()
{
    auto value = DeviceIdentity::temporary();
    value.dfid =
        "stored-device-state-fixture"; // Existing domain identity, not a provider response.
    return value;
}
struct Fixture
{
    QTemporaryDir directory;
    QString dataDirectory;
    EchoMusic::SettingsStore settings;
    ApiClient api;
    NetworkPreferences network{settings, api};
    std::shared_ptr<DatabaseRecovery> recovery;
    StorageService storage;
    DeviceRegistrationService device{api, settings};
    AccountService account{api};
    SavedAccountModel accounts{api, account, storage};
    PlaybackService playback;
    StartupController startup;
    Fixture(bool cachedDevice = true, const QString &suffix = "music.sqlite",
            const QString &sharedDirectory = {})
        : dataDirectory(sharedDirectory.isEmpty() ? directory.path() : sharedDirectory),
          settings(dataDirectory + "/settings.ini"),
          api(cachedDevice ? registeredDevice() : DeviceIdentity::temporary()),
          recovery(suffix == "music.sqlite"
                       ? std::make_shared<DatabaseRecovery>(QList<DatabaseSchema>{
                             StorageService::schema(dataDirectory + "/music.sqlite"),
                             PlaybackRepository::schema(dataDirectory + "/playback.sqlite")})
                       : nullptr),
          storage(nullptr, recovery),
          playback(api, settings, nullptr, dataDirectory + "/playback.sqlite", &network, recovery),
          startup(storage, api, device, playback, network, accounts, dataDirectory + "/" + suffix)
    {
    }
    bool close()
    {
        startup.shutdown();
        QSignalSpy a(&playback, &PlaybackService::closed),
            b(&device, &DeviceRegistrationService::closed), c(&storage, &StorageService::closed),
            d(&api, &ApiClient::closed);
        playback.shutdown();
        device.shutdown();
        QSignalSpy catalogClosed(&accounts, &SavedAccountModel::closed);
        accounts.shutdown();
        if (catalogClosed.isEmpty() &&
            !QTest::qWaitFor([&] { return !catalogClosed.isEmpty(); }, 15000))
            return false;
        storage.shutdown();
        api.shutdown();
        QElapsedTimer elapsed;
        elapsed.start();
        while ((a.isEmpty() || b.isEmpty() || c.isEmpty() || d.isEmpty()) &&
               elapsed.elapsed() < 15000)
            QTest::qWait(5);
        return !a.isEmpty() && !b.isEmpty() && !c.isEmpty() && !d.isEmpty();
    }
};
bool writeDatabaseVersion(const QString &path, int version)
{
    const auto name = QUuid::createUuid().toString();
    bool ok = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        if (db.open()) {
            QSqlQuery query(db);
            ok = query.exec(QString("PRAGMA user_version=%1").arg(version));
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
    return ok;
}
bool ready(const QSignalSpy &events)
{
    for (const auto &event : events)
        if (event[0].toJsonObject().value("event") == "ready")
            return true;
    return false;
}
} // namespace
class StartupTest : public QObject
{
    Q_OBJECT
private slots:
    void playbackProgressSurvivesProcessRestart_data()
    {
        QTest::addColumn<bool>("paused");
        QTest::addColumn<bool>("autoplay");
        QTest::addColumn<QString>("checkpointMode");
        QTest::newRow("paused-manual-resume") << true << false << QString();
        QTest::newRow("playing-manual-resume") << false << false << QString();
        QTest::newRow("playing-autoplay") << false << true << QString();
        QTest::newRow("immediate-seek-quit") << false << false << QString("normal-immediate");
    }
    void playbackProgressSurvivesProcessRestart()
    {
        QFETCH(bool, paused);
        QFETCH(bool, autoplay);
        QFETCH(QString, checkpointMode);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("ECHO_PROGRESS_RESTART_DIRECTORY", directory.path());
        environment.insert("ECHO_PROGRESS_RESTART_PAUSED", paused ? "1" : "0");
        environment.insert("ECHO_PROGRESS_RESTART_AUTOPLAY", autoplay ? "1" : "0");
        environment.insert("ECHO_PROGRESS_CHECKPOINT_MODE", checkpointMode);
        for (const auto &phase : {QString("write"), QString("read")}) {
            environment.insert("ECHO_PROGRESS_RESTART_PHASE", phase);
            QProcess child;
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(), {"playbackProgressRestartChild"});
            QVERIFY(child.waitForStarted(5000));
            QVERIFY(child.waitForFinished(45000));
            const auto output = child.readAll();
            QVERIFY2(child.exitStatus() == QProcess::NormalExit, output.constData());
            QVERIFY2(child.exitCode() == 0, output.constData());
        }
    }
    void positionCheckpointsSurviveAbruptExit_data()
    {
        QTest::addColumn<QString>("mode");
        for (const auto &mode : {"seek-paused", "seek-playing", "seek-unloaded", "pause",
                                 "periodic", "disabled", "seek-then-stop"})
            QTest::newRow(mode) << QString(mode);
    }
    void positionCheckpointsSurviveAbruptExit()
    {
        QFETCH(QString, mode);
        QTemporaryDir directory;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("ECHO_PROGRESS_RESTART_DIRECTORY", directory.path());
        environment.insert("ECHO_PROGRESS_RESTART_PAUSED", mode == "seek-paused" ? "1" : "0");
        environment.insert("ECHO_PROGRESS_RESTART_AUTOPLAY", "0");
        environment.insert("ECHO_PROGRESS_CHECKPOINT_MODE", mode);
        for (const auto &phase : {QString("write"), QString("read")}) {
            environment.insert("ECHO_PROGRESS_RESTART_PHASE", phase);
            QProcess child;
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(), {"playbackProgressRestartChild"});
            QVERIFY(child.waitForStarted(5000));
            if (phase == "write") {
                QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(directory.filePath("checkpoint-ready")) ||
                                             child.state() == QProcess::NotRunning,
                                         20000);
                const auto output = child.readAll();
                QVERIFY2(QFile::exists(directory.filePath("checkpoint-ready")), output.constData());
                child.kill(); // No destructors or PlaybackService::shutdown in the writer.
                QVERIFY(child.waitForFinished(5000));
                QCOMPARE(child.exitStatus(), QProcess::CrashExit);
            } else {
                QVERIFY(child.waitForFinished(20000));
                const auto output = child.readAll();
                QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                         output.constData());
            }
        }
    }
    void playbackProgressRestartChild()
    {
        const auto directory = qEnvironmentVariable("ECHO_PROGRESS_RESTART_DIRECTORY");
        if (directory.isEmpty())
            QSKIP("Only run by the process restart regression");
        const bool write = qEnvironmentVariable("ECHO_PROGRESS_RESTART_PHASE") == "write";
        const auto checkpointMode = qEnvironmentVariable("ECHO_PROGRESS_CHECKPOINT_MODE");
        const bool autoplay = qEnvironmentVariableIntValue("ECHO_PROGRESS_RESTART_AUTOPLAY");
        const bool paused = qEnvironmentVariableIntValue("ECHO_PROGRESS_RESTART_PAUSED");
        if (write) {
            StorageService seed;
            QSignalSpy ready(&seed, &StorageService::accountsReady);
            seed.initialize(directory + "/music.sqlite");
            QTRY_COMPARE(ready.size(), 1);
            seed.saveAccount(1, {101, "Restart fixture", {}, "offline-startup-token", 1}, true);
            QTRY_COMPARE(ready.size(), 2);
        }
        Fixture f(true, "music.sqlite", directory);
        f.playback.setStartupHeld(true);
        f.playback.setVolume(0);
        f.playback.preferences()->setAutoNext(false);
        QTRY_VERIFY_WITH_TIMEOUT(f.playback.engineReady() &&
                                     PlaybackServiceTestAccess::queueRestored(f.playback),
                                 15000);
        qint64 expected = 0;
        if (!write) {
            QFile checkpoint(directory + "/expected-position");
            QVERIFY(checkpoint.open(QIODevice::ReadOnly));
            expected = checkpoint.readAll().toLongLong();
            QVERIFY(
                expected >=
                (checkpointMode == "disabled" || checkpointMode == "seek-then-stop" ? 0 : 7000));
            QVERIFY(f.playback.hasTrack());
            // The writer saves the raw position. Restoring rewinds once.
            expected = qMax<qint64>(0, qRound64(expected / 1000.) - 3) * 1000;
            QVERIFY(qAbs(f.playback.positionMs() - expected) < 1500);
            QVERIFY(!f.playback.playing());
        }
        const auto restoredPosition = f.playback.positionMs();
        qint64 positionOnEntry = -1;
        QObject entryObserver;
        connect(&f.startup, &StartupController::enteredMain, &entryObserver, [&] {
            positionOnEntry = f.playback.positionMs();
            f.playback.setStartupHeld(false);
        });
        f.startup.start();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QCOMPARE(f.api.currentAccountUserId(), quint64(101));
        QCOMPARE(positionOnEntry, restoredPosition);
        if (write) {
            f.playback.preferences()->setRememberProgress(true);
            f.playback.preferences()->setAutoPlayOnLaunch(autoplay);
            QFile wave(directory + "/silence.wav");
            QVERIFY(wave.open(QIODevice::WriteOnly));
            QDataStream stream(&wave);
            stream.setByteOrder(QDataStream::LittleEndian);
            constexpr quint32 bytes = 48000 * 30 * 4;
            stream.writeRawData("RIFF", 4);
            stream << quint32(36 + bytes);
            stream.writeRawData("WAVEfmt ", 8);
            stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
                   << quint16(4) << quint16(16);
            stream.writeRawData("data", 4);
            stream << bytes;
            stream.writeRawData(QByteArray(bytes, 0).constData(), int(bytes));
            wave.close();
            PlaybackTrack song;
            song.id = "restart-progress";
            song.title = "Restart progress";
            song.localPath = wave.fileName();
            song.durationMs = 30000;
            f.playback.playTracks({song}, 0, "Restart queue", "default");
            QTRY_VERIFY_WITH_TIMEOUT(f.playback.playing() && !f.playback.loading(), 15000);
            f.playback.seek(7000);
            QTRY_VERIFY_WITH_TIMEOUT(f.playback.positionMs() >= 7000, 5000);
            if (paused) {
                f.playback.pause();
                QTRY_VERIFY(!f.playback.playing());
            }
            if (checkpointMode == "normal-immediate") {
                PlaybackServiceTestAccess::holdEvents(f.playback);
                f.playback.seek(14000);
                f.playback.seek(16000);
                {
                    QFile checkpoint(directory + "/expected-position");
                    QVERIFY(checkpoint.open(QIODevice::WriteOnly));
                    checkpoint.write("16000");
                }
                // Neither a native acknowledgement nor the coalescing timer has run yet.
                QVERIFY(f.close());
                return;
            }
            if (!checkpointMode.isEmpty()) {
                QTest::qWait(1000); // Settle the initial queue save before testing scalar writes.
                const auto connectionName = QStringLiteral("checkpoint-probe-reader");
                qint64 checkpointPosition = -1;
                {
                    auto database = QSqlDatabase::addDatabase("QSQLITE", connectionName);
                    database.setDatabaseName(directory + "/playback.sqlite");
                    database.setConnectOptions("QSQLITE_OPEN_READONLY");
                    QVERIFY(database.open());
                    const auto savedPosition = [&database]() -> qint64 {
                        QSqlQuery query(database);
                        if (!query.exec(
                                "SELECT position_ms FROM playback_accounts WHERE account_id='0'") ||
                            !query.next())
                            return -1;
                        return query.value(0).toLongLong();
                    };
                    const auto before = savedPosition();
                    QVERIFY(before >= 7000);
                    if (checkpointMode == "periodic") {
                        QTRY_VERIFY_WITH_TIMEOUT(savedPosition() > before + 2000, 14000);
                    } else if (checkpointMode == "pause") {
                        QTRY_VERIFY(f.playback.positionMs() > before + 500);
                        f.playback.pause();
                        QTRY_VERIFY_WITH_TIMEOUT(savedPosition() > before + 500, 1500);
                    } else {
                        PlaybackServiceTestAccess::holdEvents(f.playback);
                        const bool unloaded = checkpointMode == "seek-unloaded";
                        if (unloaded)
                            f.playback.stop();
                        const auto confirmed = f.playback.positionMs();
                        f.playback.seek(14000);
                        f.playback.seek(16000);
                        if (unloaded) {
                            QCOMPARE(f.playback.positionMs(), 16000);
                        } else {
                            QCOMPARE(f.playback.positionMs(),
                                     confirmed); // Native clock stays honest.
                            // An older confirmation cannot replace the latest user intent.
                            PlaybackServiceTestAccess::deliverSeek(f.playback, 14000);
                        }
                        qint64 target = 16000;
                        if (checkpointMode == "disabled") {
                            f.playback.preferences()->setRememberProgress(false);
                            target = 0;
                        } else if (checkpointMode == "seek-then-stop") {
                            f.playback.stop();
                            target = 0;
                        }
                        QTRY_COMPARE_WITH_TIMEOUT(savedPosition(), target, 1500);
                    }
                    checkpointPosition = savedPosition();
                }
                QSqlDatabase::removeDatabase(connectionName);
                {
                    QFile checkpoint(directory + "/expected-position");
                    QVERIFY(checkpoint.open(QIODevice::WriteOnly));
                    checkpoint.write(QByteArray::number(checkpointPosition));
                }
                QFile ready(directory + "/checkpoint-ready");
                QVERIFY(ready.open(QIODevice::WriteOnly));
                ready.close();
                QTest::qWait(
                    30000); // Parent kills this process after seeing the committed checkpoint.
                QFAIL("Parent did not terminate the checkpoint writer");
            }
            QFile checkpoint(directory + "/expected-position");
            QVERIFY(checkpoint.open(QIODevice::WriteOnly));
            checkpoint.write(QByteArray::number(f.playback.positionMs()));
        } else {
            if (!autoplay) {
                QVERIFY(!f.playback.playing());
                QCOMPARE(f.playback.positionMs(), restoredPosition);
                f.playback.play();
            }
            QTRY_VERIFY_WITH_TIMEOUT(f.playback.playing() && !f.playback.loading() &&
                                         f.playback.positionMs() >= expected,
                                     15000);
            QVERIFY(f.playback.positionMs() < expected + 2000);
            // An explicit account switch after startup still retires its timeline.
            QVERIFY(f.api.setAccount(202, "offline-other-account"));
            QCOMPARE(f.playback.positionMs(), 0);
            QVERIFY(!f.playback.playing());
        }
        QVERIFY(f.close());
    }
    void realNativeAndSqlInitializationEntersOnce()
    {
        Fixture f;
        QSignalSpy entered(&f.startup, &StartupController::enteredMain);
        f.playback.setStartupHeld(true);
        f.startup.start();
        f.startup.start();
        f.startup.retry();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QCOMPARE(f.storage.state(), StorageService::State::Ready);
        QVERIFY(f.playback.engineReady());
        QCOMPARE(f.device.state(), DeviceRegistrationService::State::Ready);
        QCOMPARE(entered.size(), 1);
        f.startup.forceEnter();
        f.startup.retry();
        QCOMPARE(entered.size(), 1);
        QVERIFY(f.close());
        QVERIFY(f.startup.entered()); // Exit must never reconstruct the loading page.
    }
    void realSqlFailureRetriesOnTheSameOwner()
    {
        Fixture f(true, "blocked/music.sqlite");
        QTRY_VERIFY(f.playback.storageReady());
        QFile obstruction(f.directory.filePath("blocked"));
        QVERIFY(obstruction.open(QIODevice::WriteOnly));
        obstruction.close();
        f.startup.start();
        QTRY_VERIFY(f.startup.failed());
        QVERIFY(!f.startup.canForceEnter());
        f.startup.forceEnter();
        QVERIFY(!f.startup.entered());
        QCOMPARE(f.storage.state(), StorageService::State::Error);
        QVERIFY(obstruction.remove());
        f.startup.retry();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QVERIFY(f.close());
    }
    void failedOpenSqlConnectionIsRetiredBeforeRetry()
    {
        Fixture f(true, "music-retry.sqlite");
        QTRY_VERIFY(f.playback.storageReady());
        const auto path = f.directory.filePath("music-retry.sqlite");
        QVERIFY(writeDatabaseVersion(path, 999));
        f.startup.start();
        QTRY_VERIFY(f.startup.failed());
        QVERIFY(!f.startup.canForceEnter());
        QVERIFY(writeDatabaseVersion(path, 0));
        f.startup.retry();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QVERIFY(f.close());
    }
    void sharedDatabaseRecoveryEntersWithRestoredDataAndOneNotice()
    {
        QTemporaryDir directory;
        const auto musicPath = directory.filePath("music.sqlite");
        const auto playbackPath = directory.filePath("playback.sqlite");
        {
            DatabaseWorker music;
            QSignalSpy musicErrors(&music, &DatabaseWorker::failed);
            music.initialize(musicPath);
            music.recordSearch("before-upgrade");
            QVERIFY(musicErrors.isEmpty());
            music.close();
            PlaybackStorageWorker playback;
            QSignalSpy playbackErrors(&playback, &PlaybackStorageWorker::failed);
            playback.initialize(playbackPath);
            PlaybackTrack track;
            track.id = "42";
            track.hash = QString(32, 'a');
            track.title = "Saved before upgrade";
            playback.save(0, {{"default", "Before upgrade", {track}, 0, {}}}, "default");
            QVERIFY(playbackErrors.isEmpty());
            playback.close();
        }
        auto futureSchemas = QList<DatabaseSchema>{StorageService::schema(musicPath),
                                                   PlaybackRepository::schema(playbackPath)};
        for (auto &schema : futureSchemas)
            ++schema.version;
        DatabaseRecovery future(futureSchemas);
        QVERIFY(future.prepare().error.isEmpty());
        QVERIFY(writeDatabaseVersion(musicPath, futureSchemas[0].version));
        QVERIFY(writeDatabaseVersion(playbackPath, futureSchemas[1].version));
        Fixture f(true, "music.sqlite", directory.path());
        QStringList stages;
        connect(&f.startup, &StartupController::changed, this,
                [&] { stages.append(f.startup.statusMessage()); });
        QSignalSpy notices(&f.startup, &StartupController::recoveryNotice);
        f.startup.start();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QVERIFY(f.playback.storageReady());
        QCOMPARE(f.storage.searchHistory(), QStringList{"before-upgrade"});
        QCOMPARE(f.playback.queue()->rowCount(), 1);
        QCOMPARE(f.playback.title(), QString("Saved before upgrade"));
        QCOMPARE(notices.size(), 1);
        QVERIFY(notices.first()[0].toString().contains(QStringLiteral("已恢复至")));
        QVERIFY(!notices.first()[0].toString().contains(QStringLiteral("备份管理")));
        QVERIFY(stages.contains(QStringLiteral("正在备份本地数据...")));
        QVERIFY(stages.contains(QStringLiteral("正在恢复适用于当前版本的本地数据...")));
        QVERIFY(f.close());
        QVERIFY(!QFile::exists(directory.filePath(".database-snapshots/notice.json")));
    }
    void playbackStorageFailureBlocksEntryAndRetriesThroughRestart_data()
    {
        QTest::addColumn<bool>("futureVersion");
        QTest::newRow("newer-database") << true;
        QTest::newRow("invalid-database") << false;
    }
    void playbackStorageFailureBlocksEntryAndRetriesThroughRestart()
    {
        QFETCH(bool, futureVersion);
        QTemporaryDir directory;
        const auto path = directory.filePath("playback.sqlite");
        const int unsupportedVersion = PlaybackRepository::schema(path).version + 1;
        if (futureVersion)
            QVERIFY(writeDatabaseVersion(path, unsupportedVersion));
        else {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(QByteArray(512, 'x')), 512);
        }
        Fixture f(true, "music.sqlite", directory.path());
        QSignalSpy entered(&f.startup, &StartupController::enteredMain);
        QSignalSpy restarted(&f.startup, &StartupController::restartApplicationRequested);
        f.startup.start();
        QTRY_VERIFY(f.startup.failed());
        QVERIFY(!f.playback.storageReady());
        QVERIFY(!f.playback.storageInitializationError().isEmpty());
        QVERIFY(f.startup.statusMessage().contains(QStringLiteral("无法打开本地数据")));
        if (futureVersion) {
            QVERIFY(f.startup.statusMessage().contains(QStringLiteral("请使用新版应用")));
            QVERIFY(f.startup.statusMessage().contains(QStringLiteral("恢复升级前的数据备份")));
        }
        QVERIFY(!f.startup.canForceEnter());
        f.startup.forceEnter();
        QVERIFY(entered.isEmpty());
        f.startup.retry();
        QCOMPARE(restarted.size(), 1);
        QVERIFY(entered.isEmpty());
        // The existing relaunch owner reports failure back to the same page.
        f.startup.reportRestartFailure(QStringLiteral("无法重新启动应用"));
        QVERIFY(f.startup.failed());
        QCOMPARE(f.startup.statusMessage(), QStringLiteral("无法重新启动应用"));
        f.startup.retry();
        QCOMPARE(restarted.size(), 2);
        QVERIFY(f.close());
        if (futureVersion) {
            const auto name = QUuid::createUuid().toString();
            {
                auto database = QSqlDatabase::addDatabase("QSQLITE", name);
                database.setDatabaseName(path);
                QVERIFY(database.open());
                QSqlQuery query(database);
                QVERIFY(query.exec("PRAGMA user_version"));
                QVERIFY(query.next());
                QCOMPARE(query.value(0).toInt(), unsupportedVersion);
                QVERIFY(query.exec("SELECT count(*) FROM sqlite_master WHERE type='table'"));
                QVERIFY(query.next());
                QCOMPARE(query.value(0).toInt(), 0);
            }
            QSqlDatabase::removeDatabase(name);
        } else {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray(512, 'x'));
        }
    }
    void realAudioClaimFailureDestroysAndRecreatesTheEngine()
    {
        AudioEngine occupied;
        QSignalSpy events(&occupied, &AudioEngine::eventReceived);
        QTRY_VERIFY_WITH_TIMEOUT(ready(events), 15000);
        Fixture f;
        f.startup.start();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.failed(), 15000);
        QVERIFY(f.startup.canForceEnter());
        QVERIFY(!f.playback.engineReady());
        QVERIFY(!f.playback.engineInitializationError().isEmpty());
        QSignalSpy closed(&occupied, &AudioEngine::closed);
        occupied.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        f.startup.retry();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.entered(), 15000);
        QVERIFY(f.playback.engineReady());
        QVERIFY(f.playback.engineInitializationError().isEmpty());
        QVERIFY(f.close());
    }
    void realDeviceTransportFailureCanRetryOrContinue()
    {
        Fixture f(false);
        f.network.apply("fixed_servers", {}, "http://127.0.0.1:1", {}, {}, false, {}, 1, 1);
        QTRY_VERIFY(!f.network.busy());
        bool applied = false;
        f.network.afterPendingMediaWork([&] { applied = true; });
        QTRY_VERIFY(applied);
        QList<quint64> requests;
        bool retiredFailureIgnored = false;
        connect(&f.device, &DeviceRegistrationService::changed, this, [&] {
            if (f.device.state() == DeviceRegistrationService::State::Registering) {
                requests << DeviceRegistrationServiceTestAccess::request(f.device);
                if (requests.size() == 2) {
                    f.api.failed(requests[0], -1, {});
                    retiredFailureIgnored =
                        f.device.state() == DeviceRegistrationService::State::Registering &&
                        DeviceRegistrationServiceTestAccess::request(f.device) == requests[1];
                }
            }
        });
        f.startup.start();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.failed(), 15000);
        QCOMPARE(f.device.state(), DeviceRegistrationService::State::Error);
        QVERIFY(f.startup.canForceEnter());
        QCOMPARE(requests.size(), 1);
        f.startup.retry();
        QTRY_VERIFY_WITH_TIMEOUT(f.startup.failed(), 15000);
        QCOMPARE(requests.size(), 2);
        QVERIFY(requests[0] && requests[0] != requests[1]);
        QVERIFY(retiredFailureIgnored);
        // A late failure for the retired request cannot replace the active result.
        f.api.failed(requests[0], -1, {});
        QVERIFY(f.startup.canForceEnter());
        f.startup.forceEnter();
        QVERIFY(f.startup.entered());
        QCOMPARE(f.device.state(), DeviceRegistrationService::State::Error);
        QVERIFY(f.close());
    }
    void storedAccountWaitsForRegistrationAndRestoresBeforeNormalEntry()
    {
        for (const bool deviceFailure : {false, true}) {
            Fixture f(!deviceFailure);
            {
                StorageService seed;
                QSignalSpy initialized(&seed, &StorageService::initialized);
                QSignalSpy accounts(&seed, &StorageService::accountsReady);
                seed.initialize(f.directory.filePath("music.sqlite"));
                QTRY_COMPARE(initialized.size(), 1);
                seed.saveAccount(1, {42, "Saved", {}, "fixture-token", 1, {}, "fixture-refresh", 0},
                                 true);
                QTRY_COMPARE(accounts.size(), 2);
                QSignalSpy closed(&seed, &StorageService::closed);
                seed.shutdown();
                QTRY_COMPARE(closed.size(), 1);
            }
            f.network.apply("fixed_servers", {}, "http://127.0.0.1:1", {}, {}, false, {}, 1, 1);
            QTRY_VERIFY(!f.network.busy());
            bool applied = false;
            f.network.afterPendingMediaWork([&] { applied = true; });
            QTRY_VERIFY(applied);
            QSignalSpy adopted(&f.account, &AccountService::sessionAdopted);
            bool restoredAtEntry = false;
            connect(&f.startup, &StartupController::enteredMain, this,
                    [&] { restoredAtEntry = f.account.userId() == 42 && !f.accounts.busy(); });
            f.startup.start();
            if (deviceFailure) {
                QTRY_VERIFY(f.startup.failed());
                QCOMPARE(f.device.state(), DeviceRegistrationService::State::Error);
                QCOMPARE(f.accounts.count(), 1);
                QVERIFY(f.accounts.busy());
                QCOMPARE(f.account.userId(), quint64(0));
                QCOMPARE(adopted.size(), 0);
                f.startup.forceEnter();
            } else {
                QTRY_VERIFY(f.startup.entered());
                QVERIFY(restoredAtEntry);
            }
            QTRY_COMPARE(f.account.userId(), quint64(42));
            QTRY_VERIFY(!f.accounts.busy());
            QCOMPARE(adopted.size(), 1);
            QVERIFY(f.startup.entered());
            QVERIFY(f.close());
        }
    }
    void quitAndLateRepliesCannotEnter()
    {
        Fixture f;
        QSignalSpy entered(&f.startup, &StartupController::enteredMain);
        QSignalSpy quit(&f.startup, &StartupController::quitRequested);
        f.startup.start();
        f.startup.requestQuit();
        QCOMPARE(quit.size(), 1);
        QVERIFY(f.close());
        QTest::qWait(250);
        QCOMPARE(entered.size(), 0);
        QVERIFY(f.startup.closing());
    }
    void recoveryFailureNeverConstructsBusinessServices()
    {
        StartupController startup(QStringLiteral("restore transaction is blocked"));
        QSignalSpy retry(&startup, &StartupController::restartApplicationRequested);
        startup.start();
        QVERIFY(startup.failed());
        QVERIFY(!startup.canForceEnter());
        startup.retry();
        QCOMPARE(retry.size(), 1);
        QVERIFY(!startup.entered());
        startup.reportRestartFailure(QStringLiteral("helper launch failed"));
        QVERIFY(startup.failed());
        startup.retry();
        QCOMPARE(retry.size(), 2);
        startup.shutdown();
    }
};
QTEST_MAIN(StartupTest)
#include "StartupTest.moc"
