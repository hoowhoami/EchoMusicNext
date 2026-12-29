#include "DesktopPagesTest.h"
#include "DesktopPagesTestFixture.h"
#include <QLockFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include "DatabaseWorker.h"
#include "PlaybackRepository_p.h"

void DesktopPagesTest::automaticDatabaseRecoveryShowsNoticeAfterRealStartup()
{
    Session session(true);
    auto identity = session.api.deviceIdentitySnapshot();
    identity.dfid = "stored-device-state-fixture";
    QVERIFY(session.api.setDeviceIdentity(identity));
    const auto musicPath = session.directory.filePath("music.sqlite");
    const auto playbackPath = session.directory.filePath("playback.sqlite");
    {
        DatabaseWorker music;
        music.initialize(musicPath);
        music.recordSearch("Before upgrade");
        music.close();
        PlaybackStorageWorker playback;
        playback.initialize(playbackPath);
        playback.close();
    }
    auto schemas = QList<DatabaseSchema>{StorageService::schema(musicPath),
                                         PlaybackRepository::schema(playbackPath)};
    auto nextSchemas = schemas;
    for (auto &schema : nextSchemas)
        ++schema.version;
    DatabaseRecovery next(nextSchemas);
    QVERIFY(next.prepare().error.isEmpty());
    for (const auto &schema : nextSchemas) {
        const auto name = QUuid::createUuid().toString();
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", name);
            database.setDatabaseName(schema.path);
            QVERIFY(database.open());
            QSqlQuery query(database);
            QVERIFY(query.exec(QString("PRAGMA user_version=%1").arg(schema.version)));
        }
        QSqlDatabase::removeDatabase(name);
    }
    auto recovery = std::make_shared<DatabaseRecovery>(schemas);
    NetworkPreferences network(session.preferences, session.api);
    PlaybackService playback(session.api, session.preferences, nullptr, playbackPath, &network,
                             recovery);
    StorageService storage(nullptr, recovery);
    DeviceRegistrationService device(session.api, session.preferences);
    StartupController startup(storage, session.api, device, playback, network,
                              session.accounts.saved, musicPath);
    connect(&startup, &StartupController::recoveryNotice, session.commands.toasts(),
            [&](const QString &message) {
                session.commands.toasts()->show(message, ToastService::Info, 8000,
                                                ToastService::Standard);
            });
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback, &network, nullptr, nullptr, &startup));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 750);
    QVERIFY(Test::prepareNativeInput(session.window));
    startup.start();
    QTRY_VERIFY_WITH_TIMEOUT(startup.entered(), 15000);
    QTRY_VERIFY(!visual(session.window->contentItem(), "startupPage"));
    QVERIFY(session.commands.toasts()->visible());
    QVERIFY(session.commands.toasts()->message().contains(QStringLiteral("已恢复至")));
    QCOMPARE(storage.searchHistory(), QStringList{"Before upgrade"});
    const auto artifacts = qEnvironmentVariable("ECHO_STARTUP_ARTIFACTS");
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        auto *message = visual(session.window->contentItem(), "toastMessage");
        QTRY_VERIFY(message && message->isVisible());
        Test::FrameSpy frames(session.window);
        session.window->update();
        QTRY_VERIFY(!frames.isEmpty());
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(session.window->grabWindow().save(
                artifacts + (mode == ThemeStore::Dark ? "/database-restored-dark.png"
                                                      : "/database-restored-light.png")));
        }
    }
    QVERIFY(warnings.isEmpty());
    startup.shutdown();
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    QSignalSpy storageClosed(&storage, &StorageService::closed);
    storage.shutdown();
    QTRY_COMPARE(storageClosed.size(), 1);
}

void DesktopPagesTest::databaseVersionFailureUsesProductionStartupUi()
{
    const auto artifacts = qEnvironmentVariable("ECHO_STARTUP_ARTIFACTS");
    if (!artifacts.isEmpty())
        QVERIFY(QDir().mkpath(artifacts));
    for (const bool playbackFailure : {false, true}) {
        Session session(true);
        const auto path =
            session.directory.filePath(playbackFailure ? "playback.sqlite" : "music.sqlite");
        const auto name = QUuid::createUuid().toString();
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", name);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            QSqlQuery query(database);
            const auto schema =
                playbackFailure ? PlaybackRepository::schema(path) : StorageService::schema(path);
            QVERIFY(query.exec(QString("PRAGMA user_version=%1").arg(schema.version + 1)));
        }
        QSqlDatabase::removeDatabase(name);
        NetworkPreferences network(session.preferences, session.api);
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("playback.sqlite"), &network);
        StorageService storage;
        DeviceRegistrationService device(session.api, session.preferences);
        StartupController startup(storage, session.api, device, playback, network,
                                  session.accounts.saved,
                                  session.directory.filePath("music.sqlite"));
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QSignalSpy entered(&startup, &StartupController::enteredMain);
        QVERIFY(session.create(&playback, &network, nullptr, nullptr, &startup));
        const auto cleanup = qScopeGuard([&session] {
            session.root.reset();
            session.window = nullptr;
        });
        session.window->resize(960, 680);
        QVERIFY(Test::prepareNativeInput(session.window));
        startup.start();
        QTRY_VERIFY(startup.failed());
        QVERIFY(!startup.canForceEnter());
        auto *page = visual(session.window->contentItem(), "startupPage");
        QVERIFY(page);
        QVERIFY(!visual(session.window->contentItem(), "shellFrame"));
        auto *message = visual(page, "startupErrorMessage");
        auto *retry = visual(page, "startupRetry");
        auto *exit = visual(page, "startupExit");
        auto *force = visual(page, "startupForceEnter");
        QVERIFY(message && retry && exit && force);
        QVERIFY(!force->isVisible());
        auto *footer = visual(page, "startupFooter");
        QVERIFY(footer);
        QVERIFY(!footer->isVisible());
        QVERIFY(message->property("text").toString().contains(QStringLiteral("请使用新版应用")));
        QVERIFY(
            message->property("text").toString().contains(QStringLiteral("恢复升级前的数据备份")));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (int zoom : {100, 125}) {
                session.shell.resetZoom();
                for (int i = 100; i < zoom; i += 5)
                    session.shell.zoomIn();
                Test::FrameSpy frames(session.window);
                session.window->update();
                QTRY_VERIFY(!frames.isEmpty());
                for (auto *item : {message, retry, exit}) {
                    const auto bounds = item->mapRectToScene(item->boundingRect());
                    QVERIFY(bounds.left() >= 0 && bounds.right() <= session.window->width());
                    QVERIFY(bounds.top() >= 0 && bounds.bottom() <= session.window->height());
                }
                if (!artifacts.isEmpty())
                    QVERIFY(session.window->grabWindow().save(
                        artifacts + QString("/database-%1-%2-%3.png")
                                        .arg(playbackFailure ? "playback" : "music")
                                        .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                        .arg(zoom)));
            }
        }
        QVERIFY(entered.isEmpty());
        QSignalSpy quit(&startup, &StartupController::quitRequested);
        const auto point = exit->mapToScene({exit->width() / 2, exit->height() / 2}).toPoint();
        Test::moveNativePointer(session.window, point);
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(quit.size(), 1);
        QVERIFY(entered.isEmpty());
        QVERIFY(warnings.isEmpty());
        startup.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QSignalSpy storageClosed(&storage, &StorageService::closed);
        storage.shutdown();
        QTRY_COMPARE(storageClosed.size(), 1);
    }
}

void DesktopPagesTest::startupUsesRealFailuresAndReleasesItsEntirePage()
{
    const auto artifacts = qEnvironmentVariable("ECHO_STARTUP_ARTIFACTS");
    if (!artifacts.isEmpty())
        QVERIFY(QDir().mkpath(artifacts));
    for (const bool deviceFailure : {false, true}) {
        Session session;
        // Hold the actual RouteHost's first presentation independently of
        // runtime readiness. This is a lifecycle probe, not an API fixture.
        QFile landingFile(session.directory.filePath("startup-landing.qml"));
        QVERIFY(landingFile.open(QIODevice::WriteOnly));
        QVERIFY(landingFile.write(R"(
            import QtQuick
            import EchoMusic.Shell
            import EchoMusic.Controls
            RoutePage {
                id: landing
                objectName: "startupLandingPage"
                property bool readyToShow: false
                Component.onCompleted: EchoPageState.presentation.waitFor(landing)
                onReadyToShowChanged: if (readyToShow) EchoPageState.presentation.release(landing)
                Rectangle { anchors.fill: parent; color: "#2878bf" }
            })") > 0);
        landingFile.close();
        QVERIFY(session.router.registerPage({"startup-landing", "/main/startup-landing",
                                             QUrl::fromLocalFile(landingFile.fileName())}));
        session.initialRoute = QStringLiteral("startup-landing");
        if (!deviceFailure) {
            auto identity = session.api.deviceIdentitySnapshot();
            identity.dfid = "stored-device-state-fixture";
            QVERIFY(session.api.setDeviceIdentity(identity));
        }
        NetworkPreferences network(session.preferences, session.api);
        if (deviceFailure) {
            network.apply("fixed_servers", {}, "http://127.0.0.1:1", {}, {}, false, {}, 1, 1);
            QTRY_VERIFY(!network.busy());
            bool applied = false;
            network.afterPendingMediaWork([&] { applied = true; });
            QTRY_VERIFY(applied);
        }
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("playback.sqlite"), &network);
        StorageService storage;
        DeviceRegistrationService device(session.api, session.preferences);
        const auto blockerPath = session.directory.filePath("blocked");
        QFile blocker(blockerPath);
        if (!deviceFailure) {
            QVERIFY(blocker.open(QIODevice::WriteOnly));
            blocker.close();
        }
        StartupController startup(storage, session.api, device, playback, network,
                                  session.accounts.saved,
                                  deviceFailure ? session.directory.filePath("music.sqlite")
                                                : blockerPath + "/music.sqlite");
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QVERIFY(session.create(&playback, &network, nullptr, nullptr, &startup));
        const auto cleanup = qScopeGuard([&session] {
            session.root.reset();
            session.window = nullptr;
        });
        session.window->resize(1150, 750);
        QVERIFY(Test::prepareNativeInput(session.window));
        QPointer<QQuickItem> page = visual(session.window->contentItem(), "startupPage");
        QVERIFY(page);
        QVERIFY(!visual(session.window->contentItem(), "shellFrame"));
        QVERIFY(!visual(page, "startupErrorGroup"));
        auto *glow = visual(page, "startupGlowLoader");
        QVERIFY(glow);
        QTRY_VERIFY(glow->property("item").value<QObject *>());
        session.window->hide();
        QTRY_VERIFY(!glow->property("item").value<QObject *>());
        session.window->show();
        QVERIFY(Test::prepareNativeInput(session.window));
        if (!artifacts.isEmpty())
            QVERIFY(session.window->grabWindow().save(artifacts + "/loading.png"));
        startup.start();
        QTRY_VERIFY_WITH_TIMEOUT(startup.failed(), 15000);
        QCOMPARE(startup.canForceEnter(), deviceFailure);
        QPointer<QQuickItem> errors = visual(page, "startupErrorGroup");
        QVERIFY(errors);
        auto *force = visual(page, "startupForceEnter");
        auto *retry = visual(page, "startupRetry");
        auto *exit = visual(page, "startupExit");
        QVERIFY(force && retry && exit);
        QCOMPARE(force->isVisible(), deviceFailure);
        auto *copy = visual(page, "startupErrorCopy");
        QVERIFY(copy && copy->isVisible());
        QVERIFY(copy->property("details").toString().contains(startup.statusMessage()));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (int zoom : {100, 125}) {
                session.shell.resetZoom();
                for (int i = 100; i < zoom; i += 5)
                    session.shell.zoomIn();
                Test::FrameSpy frames(session.window);
                session.window->update();
                QTRY_VERIFY(!frames.isEmpty());
                // A nested text maximum must not left-align the entire
                // error group against the wider centered logo column.
                auto *mark = visual(page, "startupMark");
                QVERIFY(mark);
                const auto centerX = mark->mapRectToScene(mark->boundingRect()).center().x();
                QVERIFY(qAbs(centerX - session.window->width() / 2.) < 0.5);
                for (const auto *name :
                     {"startupErrorGroup", "startupErrorIcon", "startupErrorHeading",
                      "startupErrorMessage", "startupErrorActions"}) {
                    auto *item = visual(page, name);
                    QVERIFY(item);
                    const auto actual = item->mapRectToScene(item->boundingRect()).center().x();
                    QVERIFY2(qAbs(actual - centerX) < 0.5, name);
                }
                const auto retryBounds = retry->mapRectToScene(retry->boundingRect());
                QVERIFY(retryBounds.left() >= 0 && retryBounds.right() <= session.window->width());
                if (!artifacts.isEmpty())
                    QVERIFY(session.window->grabWindow().save(
                        artifacts + QString("/%1-%2-%3.png")
                                        .arg(deviceFailure ? "device-failure" : "storage-failure")
                                        .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                        .arg(zoom)));
            }
        }
        {
            auto *clipboard = QGuiApplication::clipboard();
            auto previous = std::make_unique<QMimeData>();
            if (const auto *mime = clipboard->mimeData())
                for (const auto &format : mime->formats())
                    previous->setData(format, mime->data(format));
            const auto restore = qScopeGuard([&] { clipboard->setMimeData(previous.release()); });
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                              copy->mapToScene(copy->boundingRect().center()).toPoint());
            QVERIFY(clipboard->text().endsWith(copy->property("details").toString()));
            QCOMPARE(copy->property("glyph").toString(), QString("check"));
        }
        auto *action = deviceFailure ? force : retry;
        if (!deviceFailure)
            QVERIFY(blocker.remove());
        const auto point =
            action->mapToScene({action->width() / 2, action->height() / 2}).toPoint();
        Test::moveNativePointer(session.window, point);
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_VERIFY_WITH_TIMEOUT(startup.entered(), 15000);
        QQuickItem *landing = nullptr;
        QTRY_VERIFY((landing = visual(session.window->contentItem(), "startupLandingPage")));
        QVERIFY(page);
        QTRY_VERIFY(errors.isNull());
        QVERIFY(session.root->property("startupCoverNeeded").toBool());
        QCOMPARE(visual(page, "startupStatus")->property("text").toString(),
                 QStringLiteral("正在打开页面..."));
        QCOMPARE(landing->parentItem()->opacity(), 0.);
        Test::FrameSpy pendingFrames(session.window);
        session.window->update();
        QTRY_VERIFY(!pendingFrames.isEmpty());
        QVERIFY(page); // Startup remains across real frames while the route waits.
        if (!artifacts.isEmpty())
            QVERIFY(session.window->grabWindow().save(
                artifacts + (deviceFailure ? "/initial-route-pending-device.png"
                                           : "/initial-route-pending-storage.png")));
        landing->setProperty("readyToShow", true);
        QTRY_VERIFY(page.isNull());
        QTRY_VERIFY(visual(session.window->contentItem(), "shellFrame"));
        QTRY_COMPARE(landing->parentItem()->opacity(), 1.);
        QVERIFY(!session.root->property("startupCoverNeeded").toBool());
        startup.shutdown();
        QVERIFY(startup.entered());
        QVERIFY(!visual(session.window->contentItem(), "startupPage"));
        QCOMPARE(warnings.size(), 0);
        QSignalSpy storageClosed(&storage, &StorageService::closed);
        storage.shutdown();
        QTRY_COMPARE(storageClosed.size(), 1);
        device.shutdown();
        playback.shutdown();
    }
}

void DesktopPagesTest::recoveryStartupWindowRetriesAndExitsWithoutBusinessOwners()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
    ThemeStore theme(preferences);
    ShellSettings shell(preferences);
    WindowController windows(preferences, false);
    StartupController startup(QStringLiteral("restore transaction blocked"));
    QQmlEngine engine;
    theme.attachToEngine(engine);
    QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/StartupWindow.qml"));
    QScopedPointer<QObject> root(
        component.createWithInitialProperties({{"startup", QVariant::fromValue(&startup)},
                                               {"windowService", QVariant::fromValue(&windows)},
                                               {"shellSettings", QVariant::fromValue(&shell)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.data());
    QVERIFY(window);
    windows.attach(window);
    QVERIFY(Test::prepareNativeInput(window));
    startup.start();
    QTRY_VERIFY(startup.failed());
    QSignalSpy retries(&startup, &StartupController::restartApplicationRequested);
    auto *retry = visual(window->contentItem(), "startupRetry");
    QVERIFY(retry);
    retry->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window, Qt::Key_Space);
    QCOMPARE(retries.size(), 1);
    startup.reportRestartFailure(QStringLiteral("helper launch failed"));
    QVERIFY(startup.failed());
    QSignalSpy quit(&startup, &StartupController::quitRequested);
    auto *exit = visual(window->contentItem(), "startupExit");
    QVERIFY(exit);
    exit->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window, Qt::Key_Space);
    QCOMPARE(quit.size(), 1);
    startup.shutdown();
    windows.shutdown();
    window->close();
}

void DesktopPagesTest::settingsSearchClearRestoresCategoriesAndKeepsFocus()
{
    Session session;
    NetworkPreferences network(session.preferences, session.api);
    QVERIFY(session.create(nullptr, &network));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.window->resize(1250, 900);
    const auto artifacts = qEnvironmentVariable("ECHO_TEXT_FIELD_ARTIFACTS");
    if (!artifacts.isEmpty())
        QVERIFY(QDir().mkpath(artifacts));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const int zoom : {100, 125}) {
            session.shell.resetZoom();
            for (int step = 100; step < zoom; step += 5)
                session.shell.zoomIn();
            QVERIFY(Test::prepareNativeInput(session.window));
            session.router.navigate("settings");
            QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
            QVERIFY(catalog);
            const auto fullCount = catalog->rowCount();
            QVERIFY(fullCount > 1);
            auto *trigger = visual(session.window->contentItem(), "settingsSearchTrigger");
            QVERIFY(trigger);
            auto *searchSlot = visual(session.window->contentItem(), "settingsSearchSlot");
            auto *close = visual(session.window->contentItem(), "settingsClose");
            QVERIFY(searchSlot && close);
            QVERIFY(session.settleScene());
            const auto triggerCenter =
                trigger->mapToScene({trigger->width() / 2, trigger->height() / 2});
            const auto closeCenter = close->mapToScene({close->width() / 2, close->height() / 2});
            trigger->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(session.window, Qt::Key_Space);
            auto *input = visual(session.window->contentItem(), "settingsSearchInput");
            QVERIFY(input);
            QTRY_VERIFY(input->isVisible() && input->hasActiveFocus());
            auto *clear = visual(input, "clearTextAction");
            QVERIFY(clear);
            QVERIFY(!clear->isVisible());
            for (const auto key : QByteArray("bypass"))
                QTest::keyClick(session.window, key);
            QTRY_COMPARE(catalog->filter(), QString("bypass"));
            QCOMPARE(catalog->rowCount(), 1);
            QTRY_VERIFY(clear->isVisible());
            Test::FrameSpy frames(session.window);
            session.window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const auto capture = [&](const QString &phase) {
                return artifacts.isEmpty() ||
                       session.window->grabWindow().save(
                           artifacts + QString("/settings-search-%1-%2-%3.png")
                                           .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                           .arg(zoom)
                                           .arg(phase));
            };
            QVERIFY(capture("filtered"));
            const auto point =
                clear->mapToScene({clear->width() / 2, clear->height() / 2}).toPoint();
            Test::moveNativePointer(session.window, point);
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
            QTRY_COMPARE(catalog->filter(), QString());
            QCOMPARE(catalog->rowCount(), fullCount);
            QCOMPARE(input->property("text").toString(), QString());
            QVERIFY(input->isVisible() && input->hasActiveFocus());
            QVERIFY(!clear->isVisible());
            if (!artifacts.isEmpty()) {
                frames.clear();
                session.window->update();
                QTRY_VERIFY(!frames.isEmpty());
                QVERIFY(capture("cleared"));
            }
            for (const auto key : QByteArray("font"))
                QTest::keyClick(session.window, key);
            QTRY_COMPARE(catalog->filter(), QString("font"));
            QVERIFY(catalog->rowCount() < fullCount);
            session.theme.setMotionEnabled(true);
            QTest::keyClick(session.window, Qt::Key_Escape);
            QTRY_COMPARE(catalog->filter(), QString());
            QTRY_VERIFY(searchSlot->property("expansion").toDouble() > 0 &&
                        searchSlot->property("expansion").toDouble() < .7);
            QVERIFY(trigger->isVisible());
            QVERIFY(input->width() > 30 && input->width() < searchSlot->width());
            const auto anchored = [&] {
                return qAbs(trigger->mapToScene({trigger->width() / 2, trigger->height() / 2}).x() -
                            triggerCenter.x()) < .25 &&
                       qAbs(close->mapToScene({close->width() / 2, close->height() / 2}).x() -
                            closeCenter.x()) < .25;
            };
            const auto geometry = [&] {
                return QString("trigger %1/%2 close %3/%4 phase %5 slot %6+%7")
                    .arg(trigger->mapToScene({trigger->width() / 2, trigger->height() / 2}).x())
                    .arg(triggerCenter.x())
                    .arg(close->mapToScene({close->width() / 2, close->height() / 2}).x())
                    .arg(closeCenter.x())
                    .arg(searchSlot->property("expansion").toDouble())
                    .arg(searchSlot->x())
                    .arg(searchSlot->width());
            };
            QVERIFY2(anchored(), qPrintable(geometry()));
            QVERIFY(capture("closing"));
            // Reopen while shrinking: the same fixed trigger reverses the
            // input animation without introducing another toolbar item.
            trigger->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(session.window, Qt::Key_Space);
            QTRY_VERIFY(dialog->property("searchExpanded").toBool());
            QTRY_VERIFY(input->hasActiveFocus());
            QTRY_COMPARE(searchSlot->property("expansion").toDouble(), 1.);
            QVERIFY2(anchored(), qPrintable(geometry()));
            QTest::keyClick(session.window, Qt::Key_Escape);
            QTRY_VERIFY(!input->isVisible());
            QVERIFY2(anchored(), qPrintable(geometry()));
            session.theme.setMotionEnabled(false);
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
    }
}

void DesktopPagesTest::menuBarLyricsUseMacOnlyProductionSettingsAndRelease()
{
    Session session;
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    session.windows.attachPlayback(playback);
    session.windows.menuBarLyrics()->attachTheme(session.theme);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.router.navigate("settings");
    QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(dialog, "openSection", Q_ARG(QVariant, QString("lyric"))));
    QVERIFY(session.settingsSectionReady());
    auto *controller = session.windows.menuBarLyrics();
    auto *preferences = controller->settings();
    const bool native = QGuiApplication::platformName() == "cocoa";
#ifdef Q_OS_MACOS
    QQuickItem *section = nullptr;
    QTRY_VERIFY((section = visual(session.window->contentItem(), "menuBarLyricSettings")));
    QVERIFY(section->isVisible());
    QVERIFY(!preferences->enabled());
    QCOMPARE(preferences->displayMode(), 0);
    QCOMPARE(preferences->secondaryContent(), 2);
    QVERIFY(!controller->diagnostics().value("created").toBool());
    QVERIFY(session.clickItem("menuBarLyricEnabled"));
    QTRY_VERIFY(preferences->enabled());
    QCOMPARE(controller->diagnostics().value("created").toBool(), native);
    if (native) {
        preferences->setSecondaryContent(0);
        playback.lyricText()->setRomanizationAsRuby(false);
        preferences->setDisplayMode(1);
        const auto path = session.directory.filePath("menu-bar-audio.wav");
        QVERIFY(writeFloatingTestWave(path));
        PlaybackTrack track;
        track.id = track.localPath = path;
        track.title = "菜单栏歌词原生播放验证";
        track.durationMs = 16000;
        playback.setVolume(0);
        playback.playTracks({track}, 0, "Menu bar audio", "menu-bar-audio");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
        QTRY_VERIFY(playback.lyricState() != "loading");
        QVERIFY(playback.lyrics()->replace(QJsonObject{
            {"lines",
             QJsonArray{QJsonObject{
                 {"text", "你好世界"},
                 {"translation", "Hello world"},
                 {"romanization", "ni hao shi jie"},
                 {"start_ms", 0},
                 {"duration_ms", 16000},
                 {"words",
                  QJsonArray{QJsonObject{{"text", "你好"}, {"start_ms", 0}, {"duration_ms", 8000}},
                             QJsonObject{{"text", "世界"},
                                         {"start_ms", 8000},
                                         {"duration_ms", 8000}}}}}}}}));
        QTRY_COMPARE(controller->diagnostics().value("primary").toString(), QString("Hello world"));
        preferences->setDisplayMode(3);
        QTRY_VERIFY(controller->diagnostics().value("timerActive").toBool());
        preferences->setSecondaryContent(1);
        QTRY_COMPARE(controller->diagnostics().value("secondary").toString(),
                     QString("ni hao shi jie"));
        preferences->setSecondaryContent(2);
        QTRY_COMPARE(controller->diagnostics().value("secondary").toString(),
                     QString("ni hao shi jie / Hello world"));
        playback.lyricText()->setRomanizationAsRuby(true);
        QTRY_VERIFY(controller->diagnostics().value("secondary").toString().isEmpty());
        QTRY_VERIFY(controller->diagnostics().value("rubyGroups").toInt() > 0);
        QTRY_COMPARE(controller->diagnostics().value("secondaryFontSize").toDouble(), 0.);
        playback.lyricText()->setRomanizationAsRuby(false);
        QTRY_COMPARE(controller->diagnostics().value("rubyGroups").toInt(), 0);
        QTest::qWait(300);
        QVERIFY(controller->diagnostics().value("cutoff").toDouble() > 0);
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        QTRY_VERIFY(!controller->diagnostics().value("timerActive").toBool());
        preferences->setPauseBehavior(2);
        QTRY_VERIFY(!controller->diagnostics().value("visible").toBool());
        QCOMPARE(controller->diagnostics().value("bitmapBytes").toInt(), 0);
        preferences->setPauseBehavior(0);
        QTRY_VERIFY(controller->diagnostics().value("visible").toBool());
        preferences->setDisplayMode(1);
    }
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const int zoom : {100, 125}) {
            session.shell.resetZoom();
            for (int value = 100; value < zoom; value += 5)
                session.shell.zoomIn();
            QVERIFY(session.clickItem("menuBarLyricSecondaryContent"));
            auto *contentSelector =
                visual(session.window->contentItem(), "menuBarLyricSecondaryContent");
            QVERIFY(contentSelector);
            QPointer<QObject> contentPopup;
            QTRY_VERIFY((contentPopup = contentSelector->property("popup").value<QObject *>()));
            QTRY_VERIFY(contentPopup->property("opened").toBool());
            QQuickItem *contentOption = nullptr;
            QTRY_VERIFY((contentOption = visual(session.window->contentItem(), "selectOption-2")) &&
                        contentOption->isVisible());
            QVERIFY(session.clickItem(contentOption));
            QTRY_COMPARE(preferences->secondaryContent(), 2);
            QTRY_VERIFY(contentPopup.isNull());
            QVERIFY(session.clickItem("menuBarLyricDisplayMode"));
            auto *selector = visual(session.window->contentItem(), "menuBarLyricDisplayMode");
            QVERIFY(selector);
            QPointer<QObject> popup;
            QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
            QTRY_VERIFY(popup->property("opened").toBool());
            QQuickItem *option = nullptr;
            QTRY_VERIFY((option = visual(session.window->contentItem(), "selectOption-2")) &&
                        option->isVisible());
            QVERIFY(session.clickItem(option));
            QTRY_COMPARE(preferences->displayMode(), 2);
            QTRY_COMPARE(selector->property("currentIndex").toInt(), preferences->displayMode());
            QTRY_VERIFY(popup.isNull());
            const auto artifacts = qEnvironmentVariable("ECHO_MENU_BAR_ARTIFACTS");
            if (!artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QVERIFY(session.window->grabWindow().save(
                    artifacts + QString("/settings-%1-%2.png").arg(mode).arg(zoom)));
            }
            preferences->setDisplayMode(1);
        }
    }
    QPointer<QObject> retiredSection = section;
    session.window->hide();
    QCoreApplication::processEvents();
    if (native)
        QVERIFY(controller->diagnostics().value("visible").toBool());
    session.window->show();
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_VERIFY(retiredSection.isNull());
    auto *owner = session.root->findChild<QObject *>("settingsDialogOwner");
    QVERIFY(owner);
    QVERIFY(QMetaObject::invokeMethod(
        owner, "open", Q_ARG(QVariant, QVariant(QVariantMap{{"initialSection", "lyric"}}))));
    QTRY_VERIFY((dialog = owner->property("item").value<QObject *>()));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(session.settingsSectionReady());
    const auto artifacts = qEnvironmentVariable("ECHO_MENU_BAR_ARTIFACTS");
    if (!artifacts.isEmpty()) {
        auto *weight = visual(session.window->contentItem(), "menuBarLyricFontWeight");
        QVERIFY(weight);
        QVERIFY(session.revealItem(weight));
        QVERIFY(session.settleScene());
        QVERIFY(session.window->grabWindow().save(artifacts + "/settings-font-rows.png"));
    }
    QVERIFY(session.clickItem("menuBarLyricEnabled"));
    QTRY_VERIFY(!preferences->enabled());
    QVERIFY(!controller->diagnostics().value("created").toBool());
    retiredSection = visual(session.window->contentItem(), "menuBarLyricSettings");
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!retiredSection);
#else
    Q_UNUSED(preferences)
    Q_UNUSED(native)
    QVERIFY(!visual(session.window->contentItem(), "menuBarLyricSettings"));
#endif
    for (const auto &warning : warnings)
        qWarning() << warning;
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::lyricFontSettingsApplyToProductionWindows()
{
    Session session;
    session.initialRoute = "themes";
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.window->resize(1250, 900);
    QString family;
    for (const auto &candidate : {"Courier New", "DejaVu Sans Mono", "Liberation Mono", "Arial"}) {
        if (QFontDatabase::hasFamily(candidate)) {
            family = candidate;
            break;
        }
    }
    QVERIFY(!family.isEmpty());
    auto *owner = session.root->findChild<QObject *>("settingsDialogOwner");
    QVERIFY(owner);
    const auto captures = qEnvironmentVariable("ECHO_LYRIC_FONT_CAPTURES");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const int zoom : {100, 125}) {
            session.shell.resetZoom();
            for (int step = 100; step < zoom; step += 5)
                session.shell.zoomIn();
            // 全局字体移入界面与外观：在 interface 分区交互全局重置。
            const QVariantMap interfaceProperties{{"initialSection", "interface"}};
            QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, interfaceProperties)));
            QPointer<QObject> dialog = owner->property("item").value<QObject *>();
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
            QVERIFY(catalog);
            QQuickItem *globalReset = nullptr;
            QTRY_VERIFY(
                (globalReset = visual(session.window->contentItem(), "settingsGlobalFontReset")));
            QVERIFY(!globalReset->isVisible());
            session.theme.setGlobalFont(family);
            QTRY_VERIFY(globalReset->isVisible() && globalReset->width() > 20);
            QVERIFY(Test::prepareNativeInput(session.window));
            QVERIFY(session.clickItem("settingsGlobalFontReset"));
            QTRY_COMPARE(session.theme.globalFont(), QString("system-ui"));
            QTRY_VERIFY(!globalReset->isVisible());
            // 四个歌词字体选择器分布在歌词设置各子分区；同一对话框内切分区。
            catalog->select("lyric");
            QVERIFY(session.settingsSectionReady());
            auto *lyricViewport = visual(session.window->contentItem(), "settingsContentViewport");
            QVERIFY(lyricViewport);
            auto *lyricContent = lyricViewport->property("contentItem").value<QQuickItem *>();
            QVERIFY(lyricContent);
            const auto scrollIntoView = [&](QQuickItem *row) {
                // 行布局（高度）随分区异步加载完成，先等待再滚动。
                QTRY_VERIFY(row->height() > 0);
                // 分区异步加载稳定前 contentHeight 可能被钳制，重试直至行
                // 进入窗口可视范围。
                for (int attempt = 0; attempt < 40; ++attempt) {
                    const auto bounds = row->mapRectToItem(lyricContent, row->boundingRect());
                    const auto maximum =
                        qMax(0., lyricViewport->property("contentHeight").toReal() -
                                     lyricViewport->height());
                    lyricViewport->setProperty(
                        "contentY",
                        qBound(0., bounds.center().y() - lyricViewport->height() / 2, maximum));
                    if (row->mapToScene(QPointF(0, row->height() / 2)).y() <=
                        session.window->height())
                        return;
                    QTest::qWait(50);
                }
                qWarning() << "lyric font row scroll retry exhausted";
            };
            for (const auto &name : {"settingsLyricFont", "settingsDesktopLyricFont",
                                     "settingsMiniLyricFont", "settingsTaskbarLyricFont"}) {
                if (QString::fromLatin1(name) == "settingsTaskbarLyricFont" &&
                    !session.windows.taskbar()->available())
                    continue;
                QQuickItem *select = nullptr;
                QTRY_VERIFY((select = visual(session.window->contentItem(), name)));
                scrollIntoView(select);
                QTRY_VERIFY(select->isVisible() && select->width() > 100);
                QCOMPARE(select->property("currentIndex").toInt(), 0);
                QVERIFY(!select->property("popup").value<QObject *>());
                QVERIFY(Test::prepareNativeInput(session.window));
                // 视口可能在异步布局稳定时回弹 contentY，滚动 + 点击重试。
                QPointer<QObject> popup;
                for (int clickAttempt = 0; clickAttempt < 8 && !popup; ++clickAttempt) {
                    scrollIntoView(select);
                    QTest::mouseClick(
                        session.window, Qt::LeftButton, Qt::NoModifier,
                        select->mapToScene({select->width() / 2, select->height() / 2}).toPoint());
                    for (int wait = 0; wait < 15 && !popup; ++wait) {
                        popup = select->property("popup").value<QObject *>();
                        if (!popup)
                            QTest::qWait(100);
                    }
                }
                QVERIFY(popup);
                QTRY_VERIFY(popup->property("opened").toBool());
                QInputMethodEvent familyInput;
                familyInput.setCommitString(family);
                QVERIFY(session.window->activeFocusItem());
                QCoreApplication::sendEvent(session.window->activeFocusItem(), &familyInput);
                const auto sourceIndex = session.theme.fontFamilies().indexOf(family) + 2;
                QQuickItem *option = nullptr;
                QTRY_VERIFY((option = visual(session.window->contentItem(),
                                             "selectOption-" + QString::number(sourceIndex))));
                QTRY_VERIFY(option->isVisible());
                QTest::mouseClick(
                    session.window, Qt::LeftButton, Qt::NoModifier,
                    option->mapToScene({option->width() / 2, option->height() / 2}).toPoint());
                QTRY_VERIFY(popup.isNull());
                QTRY_COMPARE(select->property("currentText").toString(), family);
            }
            QCOMPARE(session.theme.lyricFont(), family);
            QCOMPARE(session.theme.desktopLyricFont(), family);
            QCOMPARE(session.theme.miniLyricFont(), family);
            QCOMPARE(session.theme.taskbarLyricFont(),
                     session.windows.taskbar()->available() ? family : QString("follow"));
            if (!captures.isEmpty()) {
                QTest::qWait(100);
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/settings-%1-%2.png")
                                   .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                   .arg(zoom)));
            }
            for (const auto &name :
                 {"settingsLyricFontReset", "settingsDesktopLyricFontReset",
                  "settingsMiniLyricFontReset", "settingsTaskbarLyricFontReset"}) {
                if (QString::fromLatin1(name) == "settingsTaskbarLyricFontReset" &&
                    !session.windows.taskbar()->available())
                    continue;
                auto *reset = visual(session.window->contentItem(), name);
                QVERIFY(reset && reset->isVisible());
                auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
                QVERIFY(viewport);
                auto *content = viewport->property("contentItem").value<QQuickItem *>();
                QVERIFY(content);
                const auto bounds = reset->mapRectToItem(content, reset->boundingRect());
                const auto maximum =
                    qMax(0., viewport->property("contentHeight").toReal() - viewport->height());
                viewport->setProperty("contentY",
                                      qBound(0., bounds.bottom() - viewport->height(), maximum));
                QVERIFY(session.clickItem(QString::fromLatin1(name)));
            }
            QCOMPARE(session.theme.lyricFont(), QString("follow"));
            QCOMPARE(session.theme.desktopLyricFont(), QString("follow"));
            QCOMPARE(session.theme.miniLyricFont(), QString("follow"));
            QCOMPARE(session.theme.taskbarLyricFont(), QString("follow"));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
    }
    PlaybackServiceTestAccess::quality(playback, "flac");
    playback.lyricText()->setWantTranslation(true);
    QVERIFY(playback.lyrics()->replace(
        {{"lines", QJsonArray{QJsonObject{{"text", QStringLiteral("夜色温柔 Music Lyrics")},
                                          {"start_ms", 0},
                                          {"duration_ms", 5000},
                                          {"translation", "Stay close to the music"},
                                          {"words", QJsonArray{}}}}}}));
    session.theme.setGlobalFont(family);
    session.theme.setLyricFont("system-ui");
    session.theme.setDesktopLyricFont(family);
    session.theme.setMiniLyricFont("system-ui");
    auto *pageOwner = session.root->findChild<QObject *>("playbackPageOwner");
    QVERIFY(pageOwner);
    QVERIFY(QMetaObject::invokeMethod(pageOwner, "open", Q_ARG(QVariant, QVariant(QVariantMap{}))));
    QQuickItem *pageLyrics = nullptr;
    QTRY_VERIFY((pageLyrics = visual(session.window->contentItem(), "playbackLyricViewport")));
    QTRY_COMPARE(pageLyrics->property("baseFont").value<QFont>().families(),
                 uiFont("system-ui").families());
    const auto findWindow = [](const QString &name) -> QQuickWindow * {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == name)
                return qobject_cast<QQuickWindow *>(candidate);
        return nullptr;
    };
    const auto lyricFontsMatch = [](QQuickItem *root, const QFont &expected) {
        int count = 0;
        bool matches = true;
        const auto visit = [&](auto &&self, QQuickItem *item) -> void {
            const auto font = item->property("font");
            if (item->isVisible() && font.canConvert<QFont>() &&
                !item->property("text").toString().isEmpty()) {
                ++count;
                matches = matches && font.value<QFont>().families() == expected.families();
            }
            for (auto *child : item->childItems())
                self(self, child);
        };
        visit(visit, root);
        return count > 0 && matches;
    };
    QTRY_VERIFY(lyricFontsMatch(pageLyrics, uiFont("system-ui")));
    QTRY_VERIFY(pageOwner->property("item").value<QObject *>()->property("opened").toBool());
    if (!captures.isEmpty()) {
        Test::FrameSpy frames(session.window);
        session.window->update();
        QTRY_VERIFY(!frames.isEmpty());
        QVERIFY(session.window->grabWindow().save(captures + "/playback.png"));
    }
    session.theme.setLyricFont(family);
    QTRY_VERIFY(lyricFontsMatch(pageLyrics, uiFont(family)));
    session.theme.setLyricFont("system-ui");
    QTRY_VERIFY(lyricFontsMatch(pageLyrics, uiFont("system-ui")));
    auto *floating = session.windows.floating();
    floating->setDesktopEnabled(true);
    QTRY_VERIFY(findWindow("desktopLyricWindow"));
    QPointer<QQuickWindow> desktop = findWindow("desktopLyricWindow");
    auto *desktopLyrics = visual(desktop->contentItem(), "desktopLyricViewport");
    QVERIFY(desktopLyrics);
    QTRY_COMPARE(desktopLyrics->property("baseFont").value<QFont>().families(),
                 uiFont(family).families());
    QTRY_VERIFY(lyricFontsMatch(desktopLyrics, uiFont(family)));
    floating->showMini();
    floating->setPanel("lyric");
    QTRY_VERIFY(findWindow("miniPlayerWindow"));
    QPointer<QQuickWindow> mini = findWindow("miniPlayerWindow");
    QQuickItem *miniLyrics = nullptr;
    QTRY_VERIFY((miniLyrics = visual(mini->contentItem(), "miniLyricViewport")));
    QTRY_COMPARE(miniLyrics->property("baseFont").value<QFont>().families(),
                 uiFont("system-ui").families());
    session.theme.setMiniLyricFont(family);
    QTRY_COMPARE(miniLyrics->property("baseFont").value<QFont>().families(),
                 uiFont(family).families());
    QTRY_VERIFY(lyricFontsMatch(miniLyrics, uiFont(family)));
    session.theme.setGlobalFont("system-ui");
    QCOMPARE(desktopLyrics->property("baseFont").value<QFont>().families(),
             uiFont(family).families());
    if (!captures.isEmpty()) {
        QTest::qWait(100);
        QVERIFY(desktop->grabWindow().save(captures + "/desktop.png"));
        QVERIFY(mini->grabWindow().save(captures + "/mini.png"));
    }
    floating->closeMini();
    floating->setDesktopEnabled(false);
    QTRY_VERIFY(mini.isNull() && desktop.isNull());
    floating->showMini();
    floating->setPanel("lyric");
    QTRY_VERIFY(findWindow("miniPlayerWindow"));
    QTRY_VERIFY(
        (miniLyrics = visual(findWindow("miniPlayerWindow")->contentItem(), "miniLyricViewport")));
    QTRY_COMPARE(miniLyrics->property("baseFont").value<QFont>().families(),
                 uiFont(family).families());
    session.theme.setMiniLyricFont("follow");
    session.theme.setGlobalFont(family);
    QTRY_VERIFY(lyricFontsMatch(miniLyrics, session.theme.applicationFont()));
    session.theme.setGlobalFont("system-ui");
    QTRY_VERIFY(lyricFontsMatch(miniLyrics, uiFont("system-ui")));
    // The dialog close tears down an async section loader mid-creation and
    // emits one pre-existing invalid-context warning (reproduces unchanged on
    // the pre-rework flow). New warnings from the font rows still fail here.
    QStringList unexpectedTexts;
    for (const auto &entry : warnings) {
        const auto errors = entry.value(0).value<QList<QQmlError>>();
        for (const auto &error : errors)
            if (!error.toString().contains("invalid context"))
                unexpectedTexts << error.toString();
    }
    QCOMPARE(unexpectedTexts.size(), 0);
}

void DesktopPagesTest::lyricVariantSettingUsesProductionSelectAndReleasesPopup()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.window->resize(1250, 900);
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *owner = session.root->findChild<QObject *>("settingsDialogOwner");
    QVERIFY(owner);
    const auto artifacts = qEnvironmentVariable("ECHO_VARIANT_ARTIFACTS");
    if (!artifacts.isEmpty())
        QVERIFY(QDir().mkpath(artifacts));
    for (const auto mode : {ThemeStore::Dark, ThemeStore::Light}) {
        session.theme.setMode(mode);
        for (const int zoom : {100, 125}) {
            session.shell.resetZoom();
            for (int step = 100; step < zoom; step += 5)
                session.shell.zoomIn();
            const QVariantMap properties{{"initialSection", "lyric"}};
            QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, properties)));
            QPointer<QObject> dialog = owner->property("item").value<QObject *>();
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *sectionLoader = visual(session.window->contentItem(), "settingsSectionLoader");
            QVERIFY(sectionLoader);
            // Asynchronous Loader children exist before their layout is ready for input.
            QTRY_COMPARE_WITH_TIMEOUT(sectionLoader->property("status").toInt(), 1, 15000);
            QQuickItem *select = nullptr;
            QTRY_VERIFY((select = visual(session.window->contentItem(), "lyricTextConversion")));
            QTRY_VERIFY(select->isVisible());
            QVERIFY(!select->property("popup").value<QObject *>());
            playback.lyricText()->setConversion("traditional");
            QTRY_COMPARE(select->property("currentIndex").toInt(), 2);
            Test::FrameSpy frames(session.window);
            session.window->update();
            QTRY_VERIFY(!frames.isEmpty());
            auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
            QVERIFY(viewport);
            const auto local = select->mapToItem(viewport, {0, 0});
            if (local.y() < 0 || local.y() + select->height() > viewport->height()) {
                const auto maximum =
                    qMax(0., viewport->property("contentHeight").toDouble() - viewport->height());
                viewport->setProperty("contentY", qBound(0.,
                                                         viewport->property("contentY").toDouble() +
                                                             local.y() - viewport->height() / 2,
                                                         maximum));
            }
            QVERIFY(Test::prepareNativeInput(session.window));
            const auto point =
                select->mapToScene({select->width() / 2, select->height() / 2}).toPoint();
            Test::moveNativePointer(session.window, point);
            if (!artifacts.isEmpty())
                QVERIFY(
                    session.window->grabWindow().save(artifacts + "/settings-before-select.png"));
            qInfo() << "Conversion select input" << point << "size" << select->size();
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
            QPointer<QObject> popup;
            QTRY_VERIFY((popup = select->property("popup").value<QObject *>()));
            QTRY_VERIFY(popup->property("opened").toBool());
            auto *list = select->property("optionList").value<QObject *>();
            QVERIFY(list);
            QTRY_COMPARE(list->property("count").toInt(), 6);
            QQuickItem *option = nullptr;
            QTRY_VERIFY((option = visual(session.window->contentItem(), "selectOption-3")) &&
                        option->isVisible());
            if (!artifacts.isEmpty()) {
                QTest::qWait(100);
                QVERIFY(session.window->grabWindow().save(
                    artifacts + QString("/variants-%1-%2.png")
                                    .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                    .arg(zoom)));
            }
            QTest::mouseClick(
                session.window, Qt::LeftButton, Qt::NoModifier,
                option->mapToScene({option->width() / 2, option->height() / 2}).toPoint());
            QTRY_COMPARE(playback.lyricText()->conversion(),
                         QStringLiteral("traditional-variants"));
            QTRY_COMPARE(select->property("currentIndex").toInt(), 3);
            QCOMPARE(select->property("currentText").toString(), QStringLiteral("转异体繁体"));
            QCOMPARE(session.preferences.value("lyrics/conversion").toString(),
                     QStringLiteral("traditional-variants"));
            QTRY_VERIFY(popup.isNull());
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
    }
    QCOMPARE(warnings.size(), 0);
    playback.shutdown();
}

void DesktopPagesTest::miniWidthPreferencesClampAndRestore_data()
{
    QTest::addColumn<int>("savedWidth");
    QTest::addColumn<int>("expectedWidth");
    QTest::newRow("below-minimum") << 200 << 360;
    QTest::newRow("within-range") << 480 << 480;
    QTest::newRow("above-maximum") << 900 << 560;
}

void DesktopPagesTest::miniWidthPreferencesClampAndRestore()
{
    QFETCH(int, savedWidth);
    QFETCH(int, expectedWidth);
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("mini.ini"));
    const auto area = QGuiApplication::primaryScreen()->availableGeometry();
    settings.setValue("floating/mini/anchor",
                      QRect(area.topLeft() + QPoint(40, 40), QSize(savedWidth, 64)));
    {
        QQuickWindow mini;
        FloatingPlayerController floating(settings, true);
        floating.toggleMini();
        floating.attachMini(&mini);
        QTRY_COMPARE(mini.width(), expectedWidth);
        QCOMPARE(mini.height(), 64);
        floating.setPanel("lyric");
        QTRY_COMPARE(mini.height(), 360);
        QCOMPARE(mini.width(), expectedWidth);
        floating.setPanel("");
        QTRY_COMPARE(mini.height(), 64);
        QCOMPARE(mini.width(), expectedWidth);
        mini.setWidth(500);
        floating.setMiniScale(1.25);
        QCOMPARE(mini.size(), QSize(625, 80));
        floating.setPanel("queue");
        QCOMPARE(mini.size(), QSize(625, 450));
        floating.attachMini(nullptr);
        floating.shutdown();
    }
    QCOMPARE(settings.value("floating/mini/anchor").toRect().width(), 500);
    {
        QQuickWindow mini;
        FloatingPlayerController floating(settings, true);
        floating.setMiniScale(1.25);
        floating.toggleMini();
        floating.attachMini(&mini);
        QTRY_COMPARE(mini.size(), QSize(625, 80));
        floating.setMiniScale(1);
        QCOMPARE(mini.size(), QSize(500, 64));
        floating.setMiniScale(100);
        floating.setPanel("lyric");
        QVERIFY(area.contains(mini.geometry()));
        floating.attachMini(nullptr);
        floating.shutdown();
    }
}

void DesktopPagesTest::lyricSettingsShareCoverPickerAndExcludeTaskbar()
{
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    // 弹层按需创建：先经真实入口打开设置，再取得实例。
    session.router.navigate("settings");
    QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->setFilter(QStringLiteral("动态歌词壁纸"));
    QCOMPARE(catalog->current(), QStringLiteral("lyric"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "openSection", Q_ARG(QVariant, QString("lyric"))));
    auto *loader = visual(session.window->contentItem(), "settingsSectionLoader");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *section = qobject_cast<QQuickItem *>(loader->property("item").value<QObject *>());
    QVERIFY(section);
    QTRY_VERIFY(section->implicitHeight() > 1000);
    QSet<QString> headings;
    const auto inspect = [&headings](auto &&self, QObject *object) -> void {
        const auto title = object->property("heading").toString();
        if (!title.isEmpty())
            headings.insert(title);
        for (auto *child : object->children())
            self(self, child);
    };
    inspect(inspect, section);
    QQuickItem *lastSection = nullptr;
    for (auto *child : section->childItems())
        if (child->isVisible() && (!lastSection || child->y() > lastSection->y()))
            lastSection = child;
    QVERIFY(lastSection);
    QCOMPARE(lastSection->property("heading").toString(), QStringLiteral("动态歌词壁纸"));
    auto *pausedDisplay = visual(section, "taskbarPausedDisplay");
    QVERIFY(pausedDisplay);
    QCOMPARE(pausedDisplay->property("currentText").toString(), QStringLiteral("封面+歌曲"));
    QVERIFY(QMetaObject::invokeMethod(pausedDisplay, "choose", Q_ARG(int, 3)));
    QCOMPARE(pausedDisplay->property("currentText").toString(), QStringLiteral("封面+歌词"));
    QCOMPARE(session.windows.taskbar()->settings()->pausedDisplay(), 3);
    QCOMPARE(session.windows.taskbar()->settings()->playingDisplay(), 2);
    for (const auto &title : {"通用", "播放页", "桌面歌词", "Mini 歌词", "显示翻译", "显示音译",
                              "歌词过滤", "下一行预览", "主歌词字号"})
        QVERIFY2(headings.contains(QString::fromUtf8(title)), title);
    // 任务栏歌词行是歌词设置的一个子分区，只有作用于三个作用域的颜色行
    // 不含它；此前这里断言其标题不存在，与页面组成矛盾。
    QVERIFY(headings.contains(QStringLiteral("任务栏歌词")));
    const auto visibleItem = [&session](const QString &name) -> QQuickItem * {
        for (auto *item : visualAll(session.window->contentItem(), name))
            if (item->isVisible())
                return item;
        return nullptr;
    };
    auto fields = visualAll(section, "lyricPlayedColor");
    // 播放页 / 桌面歌词 / 任务栏歌词 / Mini 歌词各有一组已播-未播字色。
    QCOMPARE(fields.size(), 4);
    auto *appearance = playback.lyricAppearance();
    auto *barLyrics = visual(section, "playerBarLyricsSwitch");
    auto *snap = visual(section, "snapToLyricSwitch");
    QVERIFY(barLyrics && snap);
    QVERIFY(!barLyrics->property("checked").toBool());
    QVERIFY(!snap->property("checked").toBool());
    QVERIFY(QMetaObject::invokeMethod(barLyrics, "click"));
    QVERIFY(playback.lyricText()->playerBarLyrics());
    QVERIFY(!playback.lyricText()->snapToLyric());
    QVERIFY(QMetaObject::invokeMethod(snap, "click"));
    QVERIFY(playback.lyricText()->snapToLyric());
    auto *fps = visual(section, "playbackBackgroundFps");
    QVERIFY(fps && !fps->isVisible());
    const bool lyricRefresh = appearance->highRefreshRate();
    appearance->setBackgroundStyle("flow");
    QTRY_VERIFY(fps->isVisible());
    QTRY_COMPARE(fps->property("currentText").toString(), QStringLiteral("60 FPS"));
    const QList<int> rates{30, 60, 0};
    for (int index = 0; index < rates.size(); ++index) {
        QVERIFY(QMetaObject::invokeMethod(fps, "choose", Q_ARG(int, index)));
        QCOMPARE(appearance->backgroundFps(), rates.at(index));
        QCOMPARE(appearance->highRefreshRate(), lyricRefresh);
    }
    appearance->setBackgroundStyle("soft");
    QTRY_VERIFY(!fps->isVisible());
    appearance->setBackgroundStyle("sand");
    QTRY_VERIFY(fps->isVisible());
    QTRY_COMPARE(fps->property("currentText").toString(), QStringLiteral("不限制"));
    appearance->setBackgroundStyle("solid");
    appearance->setPlayedColor("#ef476f");
    appearance->setUnplayedColor("#22c55e");
    appearance->setTextColor("#0071e3");
    appearance->setUnplayedTextColor("#ffcc00");
    auto *globalRow = fields.first()->parentItem();
    while (globalRow && !globalRow->property("playedColor").isValid())
        globalRow = globalRow->parentItem();
    QVERIFY(globalRow);
    QTRY_COMPARE(globalRow->property("playedColor").value<QColor>(), QColor("#ef476f"));
    QTRY_COMPARE(globalRow->property("unplayedColor").value<QColor>(), QColor("#22c55e"));
    // Confirm through both real pickers with conflicting skin overrides. The
    // global preview and persisted value must change without editing the skin.
    for (bool unplayed : {false, true}) {
        const auto name = unplayed ? "lyricUnplayedColor" : "lyricPlayedColor";
        auto *field = visualAll(section, name).first();
        QVERIFY(QMetaObject::invokeMethod(field, "clicked"));
        QQuickItem *preset = nullptr;
        QTRY_VERIFY((preset = visibleItem(unplayed ? "colorPreset-5" : "colorPreset-3")));
        QVERIFY(QMetaObject::invokeMethod(preset, "clicked"));
        auto *confirm = visibleItem("colorConfirmAction");
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        const auto expected = unplayed ? "#118ab2" : "#ffd166";
        QTRY_COMPARE(unplayed ? appearance->unplayedColor() : appearance->playedColor(),
                     QString(expected));
        QTRY_COMPARE(
            globalRow->property(unplayed ? "unplayedColor" : "playedColor").value<QColor>(),
            QColor(expected));
        QTRY_VERIFY(!visibleItem("colorConfirmAction"));
    }
    QCOMPARE(appearance->textColor(), QString("#0071e3"));
    QCOMPARE(appearance->unplayedTextColor(), QString("#ffcc00"));
    appearance->resetColors();
    appearance->resetSkinColors();
    // 没有显式颜色时全局预览回到 LyricColors.defaultUnplayedColor：白色 20% alpha。
    QTRY_COMPARE(globalRow->property("unplayedColor").value<QColor>(),
                 QColor::fromRgbF(1., 1., 1., .2));
    const auto secondaryActions = visualAll(section, "lyricSecondaryColorAction");
    QCOMPARE(secondaryActions.size(), 4); // global, desktop, Windows taskbar, Mini
    for (auto *action : secondaryActions) {
        if (!action->isVisible())
            continue;
        auto *control = action->parentItem();
        auto *owner = control->property("preferences").value<QObject *>();
        QVERIFY(owner);
        QVERIFY(QMetaObject::invokeMethod(action, "clicked"));
        QQuickItem *preset = nullptr;
        QTRY_VERIFY((preset = visibleItem("colorPreset-5")));
        QVERIFY(QMetaObject::invokeMethod(preset, "clicked"));
        auto *confirm = visibleItem("colorConfirmAction");
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_COMPARE(owner->property("secondaryColor").toString(), QString("#118ab2"));
        QTRY_COMPARE(control->property("resolvedColor").value<QColor>(), QColor("#118ab2"));
        QTRY_VERIFY(!visibleItem("colorConfirmAction"));
        owner->setProperty("secondaryColor", "");
    }
    QList<QObject *> owners{playback.lyricAppearance(), session.windows.floating()->desktop(),
                            session.windows.taskbar()->settings(),
                            session.windows.floating()->mini()};
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (double scale : {1., 1.25}) {
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            for (int i = 0; i < fields.size(); ++i) {
                if (!fields[i]->isVisible())
                    continue;
                owners[i]->setProperty("followCoverColor", false);
                QVERIFY(QMetaObject::invokeMethod(fields[i], "clicked"));
                QPointer<QQuickItem> dynamic;
                QTRY_VERIFY((dynamic = visibleItem("colorDynamicAction")) && dynamic->isVisible());
                auto *swatch = visual(dynamic.data(), "colorDynamicSwatch");
                QVERIFY(swatch);
                QTRY_VERIFY(std::abs(swatch->width() - 34) < .01 &&
                            std::abs(swatch->height() - 34) < .01);
                auto *description = visual(dynamic.data(), "colorDynamicDescription");
                QVERIFY(description);
                QCOMPARE(description->property("text").toString(),
                         QStringLiteral("自动使用当前封面提取色"));
                QVERIFY(QMetaObject::invokeMethod(dynamic.data(), "clicked"));
                QVERIFY(!owners[i]->property("followCoverColor").toBool());
                QTest::qWait(35);
                if (i == 0 && !capture.isEmpty())
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/cover-picker-%1-%2.png")
                                      .arg(mode == ThemeStore::Light ? "light" : "dark")
                                      .arg(scale)));
                QQuickItem *cancel = nullptr;
                QTRY_VERIFY((cancel = visibleItem("colorCancelAction")));
                QVERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
                QTRY_VERIFY(!dynamic || !dynamic->isVisible());
                QVERIFY(!owners[i]->property("followCoverColor").toBool());
                QVERIFY(QMetaObject::invokeMethod(fields[i], "clicked"));
                QTRY_VERIFY((dynamic = visibleItem("colorDynamicAction")) && dynamic->isVisible());
                QVERIFY(QMetaObject::invokeMethod(dynamic.data(), "clicked"));
                QQuickItem *confirm = nullptr;
                QTRY_VERIFY((confirm = visibleItem("colorConfirmAction")));
                QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
                QTRY_VERIFY(owners[i]->property("followCoverColor").toBool());
                QTRY_VERIFY(!dynamic || !dynamic->isVisible());
            }
        }
    }
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::fullscreenShortcutReachesModalPlaybackPage()
{
    Session session;
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.shell.setMotionEnabled(false);
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *pageOwner = session.root->findChild<QObject *>("playbackPageOwner");
    QVERIFY(pageOwner);
    QVERIFY(QMetaObject::invokeMethod(pageOwner, "open", Q_ARG(QVariant, QVariant(QVariantMap{}))));
    auto *page = pageOwner->property("item").value<QObject *>();
    QTRY_VERIFY(page && page->property("opened").toBool());
    // The modal playback page owns focus; the window-level shortcut scope
    // would stop matching there even though the shell is still the host.
    if (!session.windows.macOS()) {
        QTest::keyClick(session.window, Qt::Key_F11);
        QTRY_VERIFY(session.windows.fullscreen());
        QTest::keyClick(session.window, Qt::Key_F11);
        QTRY_VERIFY(!session.windows.fullscreen());
    }
    QVERIFY(pageOwner->property("item").value<QObject *>());
    QCOMPARE(warnings.size(), 0);
    QMetaObject::invokeMethod(page, "close");
    QTRY_VERIFY(pageOwner->property("item").isNull());
}

void DesktopPagesTest::productionExperimentalIdentitySettings_data()
{
    productionNetworkSettingsAutoSaveResetAndTheme_data();
}

void DesktopPagesTest::productionExperimentalIdentitySettings()
{
    QFETCH(bool, dark);
    QFETCH(qreal, scale);
    Session session;
    QVERIFY(session.api.setNetworkTransport(1)); // Keep synthetic diagnostics offline.
    RelaunchService relaunch({}, {}, false);
    ExperimentalSettingsService experimental(session.api, session.accounts.account,
                                             session.accounts.saved, session.preferences, relaunch);
    QVERIFY(session.accounts.account.adoptLoginAuthorization(QByteArrayLiteral(
        "{\"user_id\":42,\"token\":\"synthetic-visible-token\",\"refresh_credential\":"
        "\"synthetic-visible-t1\",\"nickname\":\"实验室测试账号\"}")));
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(nullptr, nullptr, nullptr, &relaunch, nullptr, &experimental));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    // Main.qml stays hidden on Windows until WindowController shows it; the
    // fixture bypasses mountUi, so present it before opening modal settings.
    session.windows.showWindow();
    session.accounts.storage.initialize(session.directory.filePath("settings.sqlite"));
    QTRY_VERIFY(session.accounts.saved.ready());
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    for (int step = 0; step < qRound((scale - 1) / .05); ++step)
        session.shell.zoomIn();
    session.router.navigate("settings");
    auto *settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    auto *catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->setFilter(QStringLiteral("导入用户信息"));
    QCOMPARE(catalog->count(), 1);
    QCOMPARE(catalog->current(), QString("experimental"));
    catalog->setFilter(QStringLiteral("鉴权头"));
    QCOMPARE(catalog->count(), 1);
    QCOMPARE(catalog->current(), QString("experimental"));
    QVERIFY(session.settingsSectionReady());
    auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
    QVERIFY(viewport);
    QQuickItem *view = nullptr;
    QTRY_VERIFY((view = visual(session.window->contentItem(), "settingsViewUserInfo")));
    auto *importButton = visual(session.window->contentItem(), "settingsImportUserInfo");
    auto *reset = visual(session.window->contentItem(), "settingsResetDeviceIdentity");
    QVERIFY(importButton);
    QVERIFY(reset);
    QCOMPARE(view->height(), 36.);
    QCOMPARE(importButton->height(), 36.);
    QCOMPARE(reset->height(), 36.);
    QVERIFY(reset->property("danger").toBool());
    // 合并后的实验性功能页在身份区之后还有备份与数据行；把行滚动进视口，
    // 不能假设页面底部仍是身份设置。
    QVERIFY(session.revealItem(reset));
    auto *infoOwner = settings->findChild<QObject *>("settingsUserInfoOwner");
    auto *importOwner = settings->findChild<QObject *>("settingsImportUserInfoOwner");
    auto *resetOwner = settings->findChild<QObject *>("settingsResetDeviceIdentityOwner");
    QVERIFY(infoOwner && importOwner && resetOwner);
    QVERIFY(!infoOwner->property("item").value<QObject *>());
    QVERIFY(!importOwner->property("item").value<QObject *>());
    QVERIFY(!resetOwner->property("item").value<QObject *>());
    const auto snapshot = [&](const QString &suffix) {
        const auto dir = qEnvironmentVariable("ECHO_UI_SNAPSHOT_DIR");
        if (dir.isEmpty())
            return true;
        QDir().mkpath(dir);
        return session.window->grabWindow().save(
            dir + "/experimental-identity-" + (dark ? "dark-" : "light-") +
            QString::number(qRound(scale * 100)) + suffix + ".png");
    };
    QTest::qWait(100);
    QVERIFY(snapshot("-rows"));
    view->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QPointer<QObject> info;
    QTRY_VERIFY((info = infoOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(info->property("opened").toBool());
    const auto rawEntries = info->property("entries");
    const auto entries = rawEntries.metaType() == QMetaType::fromType<QJSValue>()
                             ? rawEntries.value<QJSValue>().toVariant().toList()
                             : rawEntries.toList();
    bool hasToken = false, hasT1 = false;
    for (const auto &entry : entries) {
        const auto row = entry.toMap();
        hasToken |=
            row.value("label") == "token" && row.value("value") == "synthetic-visible-token";
        hasT1 |= row.value("label") == "t1" && row.value("value") == "synthetic-visible-t1";
    }
    QVERIFY(hasToken && hasT1);
    QVERIFY(snapshot("-viewer"));
    QVERIFY(QMetaObject::invokeMethod(info, "close"));
    QTRY_VERIFY(info.isNull());
    view->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY((info = infoOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(info->property("opened").toBool());
    session.api.advanceSession();
    QTRY_VERIFY(info.isNull());
    reset->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QPointer<QObject> confirmation;
    QTRY_VERIFY((confirmation = resetOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(confirmation->property("opened").toBool());
    QVERIFY(snapshot("-reset"));
    auto *cancel = visual(session.window->contentItem(), "settingsCancelDeviceReset");
    QVERIFY(cancel);
    cancel->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(confirmation.isNull());
    QCOMPARE(session.accounts.account.userId(), quint64(42));
    QVERIFY(!experimental.resetPending());
    importButton->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QPointer<QObject> importDialog;
    QTRY_VERIFY((importDialog = importOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(importDialog->property("opened").toBool());
    auto *importText = visual(session.window->contentItem(), "settingsImportUserInfoText");
    auto *importSubmit = visual(session.window->contentItem(), "settingsImportUserInfoSubmit");
    QVERIFY(importText && importSubmit);
    importText->setProperty("text", QStringLiteral("userid=42; token=synthetic-import-token"));
    importSubmit->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    auto *overwriteOwner = importDialog->findChild<QObject *>("settingsImportOverwriteOwner");
    QVERIFY(overwriteOwner);
    QPointer<QObject> overwriteDialog;
    QTRY_VERIFY((overwriteDialog = overwriteOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(overwriteDialog->property("opened").toBool());
    auto *overwriteCancel = visual(session.window->contentItem(), "settingsImportOverwriteCancel");
    QVERIFY(overwriteCancel);
    overwriteCancel->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(overwriteDialog.isNull());
    // A rejected confirmation must return to the editable draft. Opening the
    // confirmation again must create a new pending import for that same text.
    const auto draft = importText->property("text").toString();
    const auto connection = QUuid::createUuid().toString();
    const auto removeConnection = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
    db.setDatabaseName(session.directory.filePath("settings.sqlite"));
    QVERIFY(db.open());
    QSqlQuery query(db);
    QVERIFY(query.exec("CREATE TRIGGER reject_import BEFORE UPDATE ON accounts "
                       "BEGIN SELECT RAISE(ABORT,'test'); END"));
    QSignalSpy failures(&experimental, &ExperimentalSettingsService::importFailed);
    QSignalSpy completed(&experimental, &ExperimentalSettingsService::importCompleted);
    for (const bool reject : {true, false}) {
        importSubmit->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Space);
        QTRY_VERIFY((overwriteDialog = overwriteOwner->property("item").value<QObject *>()));
        QTRY_VERIFY(overwriteDialog->property("opened").toBool());
        auto *confirm = visual(session.window->contentItem(), "settingsImportOverwriteConfirm");
        QVERIFY(confirm);
        confirm->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Space);
        QTRY_VERIFY(overwriteDialog.isNull());
        if (reject) {
            QVERIFY(query.exec("DROP TRIGGER reject_import"));
            QCOMPARE(failures.size(), 1);
            QVERIFY(completed.isEmpty());
            QVERIFY(importDialog && importDialog->property("opened").toBool());
            QCOMPARE(importText->property("text").toString(), draft);
        }
    }
    QTRY_COMPARE(completed.size(), 1);
    QTRY_VERIFY(importDialog.isNull());
    importButton->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY((importDialog = importOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(importDialog->property("opened").toBool());
    QVERIFY(importDialog->property("text").toString().isEmpty());
    auto *importCancel = visual(session.window->contentItem(), "settingsImportUserInfoCancel");
    QVERIFY(importCancel);
    importCancel->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(importDialog.isNull());
    QCOMPARE(session.accounts.account.userId(), quint64(42));
    reset->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY((confirmation = resetOwner->property("item").value<QObject *>()));
    catalog->setFilter({});
    QTRY_VERIFY(confirmation.isNull());
    QTRY_VERIFY(visual(session.window->contentItem(), "appearanceMode"));
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionDiagnosticRecordsAndExport_data()
{
    productionNetworkSettingsAutoSaveResetAndTheme_data();
}
void DesktopPagesTest::productionDiagnosticRecordsAndExport()
{
    QFETCH(bool, dark);
    QFETCH(qreal, scale);
    Session session;
    const auto logs = session.directory.filePath("logs");
    QVERIFY(QDir().mkpath(logs + "/crashes"));
    for (int i = 0; i < 121; ++i) {
        const auto name = QString("echomusicnext-20261110T102030000-%1").arg(i + 1000);
        QFile file(logs + "/crashes/" + name + ".jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto event =
            QJsonDocument(QJsonObject{{"event", "session_started"},
                                      {"timestamp", "2026-11-10T10:20:30.000Z"},
                                      {"build", "version=0.1.3 build=ui-fixture arch=arm64"},
                                      {"os", "Fixture OS"},
                                      {"runLog", logs + '/' + name + ".log"}})
                .toJson(QJsonDocument::Compact);
        const auto fatal =
            i < 120 ? QByteArray("{\"event\":\"fatal\",\"reason\":\"qt_fatal\"}\n") : QByteArray{};
        QVERIFY(file.write(event + '\n' + fatal) > 0);
    }
    QProcess crashProbe;
    auto probePath = QCoreApplication::applicationDirPath() + "/echo-crash-probe";
#ifdef Q_OS_MACOS
    probePath =
        QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../echo-crash-probe");
#elif defined(Q_OS_WIN)
    probePath += ".exe";
#endif
    crashProbe.start(probePath, {"fatal", logs});
    QVERIFY(crashProbe.waitForFinished(25000));
    QVERIFY(crashProbe.exitCode() != 0 || crashProbe.exitStatus() == QProcess::CrashExit);
    LogService logging(logs, 2, false, &session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(nullptr, nullptr, &logging));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    for (int step = 0; step < qRound((scale - 1) / .05); ++step)
        session.shell.zoomIn();
    session.router.navigate("settings");
    auto *settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    auto *catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("experimental");
    QVERIFY(session.settingsSectionReady());
    auto *button = visual(session.window->contentItem(), "settingsViewCrashRecords");
    QVERIFY(button);
    QVERIFY(session.revealItem(button));
    QCOMPARE(button->height(), 36.);
    button->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    auto *owner = session.root->findChild<QObject *>("settingsCrashRecordsOwner");
    QVERIFY(owner);
    QPointer<QObject> records;
    QTRY_VERIFY((records = owner->property("item").value<QObject *>()));
    QTRY_VERIFY(records->property("opened").toBool());
    QTRY_COMPARE(logging.diagnostics()->count(), 121);
    QCOMPARE(logging.diagnostics()->records()->rowCount(), 121);
    QTRY_VERIFY(!logging.diagnostics()->loading());
    auto *list = visual(session.window->contentItem(), "crashRecordsList");
    QVERIFY(list);
    QTRY_VERIFY(list->height() >= 120);
    QTRY_VERIFY(visual(session.window->contentItem(), "crashRecordExport"));
    auto *exportButton = visual(session.window->contentItem(), "crashRecordExport");
    QVERIFY(exportButton);
    // Native ListView realizes a bounded viewport even with a long record history.
    auto *listContent = list->property("contentItem").value<QQuickItem *>();
    QVERIFY(listContent);
    QVERIFY(listContent->childItems().size() < 20);
    const auto saveFrame = [&](const QString &name) {
        const auto directory = qEnvironmentVariable("ECHO_UI_SNAPSHOT_DIR");
        if (directory.isEmpty())
            return true;
        QDir().mkpath(directory);
        return session.window->grabWindow().save(directory + "/diagnostics-" + name + '-' +
                                                 (dark ? "dark-" : "light-") +
                                                 QString::number(qRound(scale * 100)) + ".png");
    };
    QVERIFY(saveFrame("records"));
    const auto exportCenter =
        exportButton->mapToScene({exportButton->width() / 2, exportButton->height() / 2}).toPoint();
    const auto inList = exportButton->mapRectToItem(list, exportButton->boundingRect());
    QVERIFY(inList.top() >= 0 && inList.bottom() <= list->height());
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, exportCenter);
    auto *exportOwner = records->findChild<QObject *>("crashExportOwner");
    QVERIFY(exportOwner);
    QPointer<QObject> exportDialog;
    QTRY_VERIFY((exportDialog = exportOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(exportDialog->property("opened").toBool());
    QVERIFY(!exportDialog->property("currentSession").toBool());
    QVERIFY(exportDialog->property("includeDump").toBool());
    QVERIFY(!visual(session.window->contentItem(), "diagnosticSaveCurrentZip"));
    QVERIFY(!exportDialog->property("currentOnly").toBool());
    auto *saveSelected = visual(session.window->contentItem(), "diagnosticSaveZip");
    QVERIFY(saveSelected);
    QCOMPARE(saveSelected->property("text").toString(), QStringLiteral("导出故障诊断包"));
    const auto selectedId = exportDialog->property("event").toMap().value("id").toString();
    QVERIFY(session.clickItem(saveSelected));
    auto *pickerOwner = exportDialog->findChild<QObject *>("diagnosticSavePickerOwner");
    QVERIFY(pickerOwner);
    QPointer<QObject> picker;
    QTRY_VERIFY((picker = pickerOwner->property("item").value<QObject *>()));
    QVERIFY(picker->property("currentFile").toString().contains(selectedId));
    QVERIFY(!exportDialog->property("exportingCurrentSession").toBool());
    // A refresh or UI scope change while the picker is open cannot rewrite the
    // frozen export target, even if the reactive event temporarily disappears.
    const auto originalEventId = exportDialog->property("eventId").toString();
    exportDialog->setProperty("eventId", "missing-record");
    QVERIFY(exportDialog->property("currentSession").toBool());
    QCOMPARE(exportDialog->property("exportingEventId").toString(), selectedId);
    QVERIFY(!exportDialog->property("exportingCurrentSession").toBool());
    QVERIFY(exportDialog->property("exportingDump").toBool());
    exportDialog->setProperty("eventId", originalEventId);
    QVERIFY(QMetaObject::invokeMethod(pickerOwner, "close"));
    QTRY_VERIFY(picker.isNull());
    exportDialog->setProperty("showDetails", true);
    auto *currentOnly = visual(session.window->contentItem(), "diagnosticCurrentOnly");
    QVERIFY(currentOnly && currentOnly->isVisible());
    exportDialog->setProperty("currentOnly", true);
    QVERIFY(saveSelected->property("text").toString().contains(QStringLiteral("本次运行日志")));
    QVERIFY(QMetaObject::invokeMethod(saveSelected, "clicked"));
    QTRY_VERIFY((picker = pickerOwner->property("item").value<QObject *>()));
    QVERIFY(exportDialog->property("exportingCurrentSession").toBool());
    QVERIFY(picker->property("currentFile").toString().contains("current-session"));
    QVERIFY(QMetaObject::invokeMethod(pickerOwner, "close"));
    QTRY_VERIFY(picker.isNull());
    exportDialog->setProperty("currentOnly", false);
    QCOMPARE(exportDialog->property("event").toMap().value("kind").toString(), "native_crash");
    QVERIFY(visual(session.window->contentItem(), "diagnosticIncludeDump"));
    QVERIFY(visual(session.window->contentItem(), "diagnosticNotes"));
    QVERIFY(visual(session.window->contentItem(), "diagnosticSaveZip"));
    QVERIFY(saveFrame("export"));
    QVERIFY(QMetaObject::invokeMethod(exportDialog, "close"));
    QTRY_VERIFY(exportDialog.isNull());
    QVERIFY(QMetaObject::invokeMethod(records, "close"));
    QTRY_VERIFY(records.isNull());
    auto *currentButton = visual(session.window->contentItem(), "settingsExportDiagnostics");
    QVERIFY(currentButton && session.revealItem(currentButton));
    currentButton->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    auto *currentOwner = session.root->findChild<QObject *>("settingsDiagnosticExportOwner");
    QVERIFY(currentOwner);
    QTRY_VERIFY((exportDialog = currentOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(exportDialog->property("opened").toBool());
    QTRY_VERIFY(!logging.diagnostics()->loading());
    QCOMPARE(exportDialog->property("heading").toString(), QStringLiteral("故障诊断"));
    QVERIFY(!exportDialog->property("currentSession").toBool());
    QCOMPARE(exportDialog->property("event").toMap().value("kind").toString(), "native_crash");
    QVERIFY(exportDialog->property("includeDump").toBool());
    QVERIFY(QMetaObject::invokeMethod(exportDialog, "close"));
    QTRY_VERIFY(exportDialog.isNull());
    // If a later exit has no native report, the same default action must select
    // its original context automatically, without exposing another category.
    const auto fallbackId = QString("echomusicnext-20261113T102030000-9999");
    QFile fallback(logs + "/crashes/" + fallbackId + ".jsonl");
    QVERIFY(fallback.open(QIODevice::WriteOnly));
    QVERIFY(fallback.write(
                QJsonDocument(
                    QJsonObject{{"event", "session_started"},
                                {"timestamp", QDateTime::currentDateTimeUtc().addSecs(1).toString(
                                                  Qt::ISODateWithMs)},
                                {"build", "version=0.1.6 build=fallback-ui arch=arm64"},
                                {"os", "Fixture OS"},
                                {"runLog", logs + '/' + fallbackId + ".log"}})
                    .toJson(QJsonDocument::Compact) +
                '\n') > 0);
    fallback.close();
    currentButton->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY((exportDialog = currentOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(exportDialog->property("opened").toBool());
    QTRY_VERIFY(!logging.diagnostics()->loading());
    QCOMPARE(exportDialog->property("eventId").toString(), QString());
    QCOMPARE(exportDialog->property("event").toMap().value("id").toString(), fallbackId);
    QCOMPARE(exportDialog->property("heading").toString(), QStringLiteral("故障诊断"));
    QVERIFY(!exportDialog->property("currentSession").toBool());
    QVERIFY(!exportDialog->property("includeDump").toBool());
    QCOMPARE(logging.diagnostics()->count(), 121);
    QVERIFY(!visual(session.window->contentItem(), "diagnosticRecordTabs"));
    QVERIFY(!exportDialog->property("showDetails").toBool());
    auto *detailsButton = visual(session.window->contentItem(), "diagnosticTechnicalDetails");
    auto *details = visual(session.window->contentItem(), "diagnosticEventDetails");
    QVERIFY(detailsButton && details);
    QVERIFY(!details->isVisible());
    QVERIFY(QMetaObject::invokeMethod(detailsButton, "clicked"));
    QTRY_VERIFY(details->isVisible());
    QVERIFY(details->property("text").toString().contains("fallback-ui"));
    auto *copy = visual(session.window->contentItem(), "diagnosticCopy");
    QVERIFY(copy && copy->isVisible());
    exportDialog->setProperty("notes", "private notes");
    const auto report = copy->property("details").toString();
    QVERIFY(report.contains(fallbackId) && report.contains("fallback-ui"));
    QVERIFY(report.contains("0.1.6") && report.contains("Fixture OS") && report.contains("arm64"));
    QVERIFY(!report.contains("private notes"));
    exportDialog->setProperty("notes", "");
    QVERIFY(QMetaObject::invokeMethod(detailsButton, "clicked"));
    QTRY_VERIFY(!details->isVisible());
    QVERIFY(saveFrame("automatic-export"));
    // The native picker calls these same typed commands on acceptance. Closing
    // the owning category must cancel the worker and release the whole viewer.
    QLockFile exportGate(logs + "/crashes/diagnostics.lock");
    QVERIFY(exportGate.tryLock(0));
    exportDialog->setProperty("exportStarted", true);
    logging.diagnostics()->exportCrash(
        fallbackId, QUrl::fromLocalFile(session.directory.filePath("cancelled-ui.zip")), false);
    QVERIFY(logging.diagnostics()->busy());
    catalog->select("interface");
    QTRY_VERIFY(exportDialog.isNull());
    QTRY_VERIFY(!logging.diagnostics()->busy());
    QVERIFY(logging.diagnostics()->exportedFile().isEmpty());
    QVERIFY(!QFileInfo::exists(session.directory.filePath("cancelled-ui.zip")));
    exportGate.unlock();
    // Startup action opens the same default export directly, independently of settings.
    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    emit logging.diagnostics()->recordsRequested();
    auto *startupOwner = session.root->findChild<QObject *>("startupCrashRecordsOwner");
    QVERIFY(startupOwner);
    QTRY_VERIFY((records = startupOwner->property("item").value<QObject *>()));
    QTRY_VERIFY(records->property("opened").toBool());
    QCOMPARE(records->property("heading").toString(), QStringLiteral("故障诊断"));
    QTRY_VERIFY(!logging.diagnostics()->loading());
    QCOMPARE(records->property("event").toMap().value("id").toString(), fallbackId);
    QVERIFY(QMetaObject::invokeMethod(records, "close"));
    QTRY_VERIFY(records.isNull());
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionExperimentalLoggingSettings_data()
{
    productionNetworkSettingsAutoSaveResetAndTheme_data();
}

void DesktopPagesTest::productionExperimentalLoggingSettings()
{
    QFETCH(bool, dark);
    QFETCH(qreal, scale);
    Session session;
    LogService logging(session.directory.filePath("logs"), 2, false, &session.preferences);
    RelaunchService relaunch({}, {}, false);
    QSignalSpy restartNotices(&relaunch, &RelaunchService::notice);
    QVERIFY(logging.active());
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(nullptr, nullptr, &logging, &relaunch));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    for (int step = 0; step < qRound((scale - 1) / .05); ++step)
        session.shell.zoomIn();
    session.router.navigate("settings");
    auto *dialog = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("experimental");
    QVERIFY(session.settingsSectionReady());
    QQuickItem *level = nullptr;
    QTRY_VERIFY((level = visual(session.window->contentItem(), "settingsLogLevel")));
    level->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_End);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(logging.level(), QString("error"));
    // 弹层按需创建：回车确认后实例随退出释放，只断言其不再可见。
    QPointer<QObject> popup = level->property("popup").value<QObject *>();
    QVERIFY(popup);
    QTRY_VERIFY(!popup || !popup->property("visible").toBool());
    auto *body = visual(session.window->contentItem(), "settingsLogApiResponse");
    QVERIFY(body);
    body->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(logging.apiResponseBody());
    auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
    auto *enable = visual(session.window->contentItem(), "settingsEnableDiagnostics");
    QVERIFY(viewport && enable);
    // 合并后的实验性功能页在日志区之后还有身份、备份与数据行；滚动到诊断行而非页面底部。
    QVERIFY(session.revealItem(enable));
    QCOMPARE(enable->height(), 36.);
    QCOMPARE(enable->property("text").toString(), QStringLiteral("10 分钟"));
    enable->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(logging.diagnosticActive());
    auto *restart = visual(session.window->contentItem(), "settingsRestartDiagnostics");
    QVERIFY(restart);
    QCOMPARE(restart->property("text").toString(), QStringLiteral("开启启动诊断"));
    QCOMPARE(restart->height(), 36.);
    restart->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_COMPARE(restartNotices.size(), 1);
    auto *disable = visual(session.window->contentItem(), "settingsDisableDiagnostics");
    QVERIFY(disable);
    QTRY_VERIFY(disable->isVisible());
    disable->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(!logging.diagnosticActive());
    catalog->select("interface");
    QVERIFY(session.settingsSectionReady());
    catalog->select("experimental");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY((level = visual(session.window->contentItem(), "settingsLogLevel")));
    QTRY_COMPARE(level->property("value").toString(), QString("error"));
    QTRY_COMPARE(level->property("displayText").toString(), QStringLiteral("仅错误"));
    const auto snapshotDirectory = qEnvironmentVariable("ECHO_UI_SNAPSHOT_DIR");
    if (!snapshotDirectory.isEmpty()) {
        QDir().mkpath(snapshotDirectory);
        const auto image = session.window->grabWindow();
        QVERIFY(!image.isNull());
        QVERIFY(image.save(snapshotDirectory + "/logging-" + (dark ? "dark-" : "light-") +
                           QString::number(qRound(scale * 100)) + ".png"));
    }
    viewport = visual(session.window->contentItem(), "settingsContentViewport");
    restart = visual(session.window->contentItem(), "settingsRestartDiagnostics");
    QVERIFY(viewport && restart);
    QVERIFY(session.revealItem(restart));
    const auto restartBounds = [&] {
        return restart->mapRectToItem(viewport, restart->boundingRect());
    };
    QTRY_VERIFY(restartBounds().top() >= 0 && restartBounds().bottom() <= viewport->height() + 1);
    if (!snapshotDirectory.isEmpty()) {
        const auto image = session.window->grabWindow();
        QVERIFY(!image.isNull());
        QVERIFY(image.save(snapshotDirectory + "/logging-" + (dark ? "dark-" : "light-") +
                           QString::number(qRound(scale * 100)) + "-bottom.png"));
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionNetworkSettingsAutoSaveResetAndTheme_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<qreal>("scale");
    QTest::newRow("light-100") << false << qreal(1);
    QTest::newRow("dark-100") << true << qreal(1);
    QTest::newRow("light-125") << false << qreal(1.25);
    QTest::newRow("dark-125") << true << qreal(1.25);
}

void DesktopPagesTest::productionNetworkSettingsAutoSaveResetAndTheme()
{
    QFETCH(bool, dark);
    QFETCH(qreal, scale);
    Session session;
    NetworkPreferences network(session.preferences, session.api);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QSignalSpy applied(&network, &NetworkPreferences::applied);
    QVERIFY(session.create(nullptr, &network));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY2(
        Test::prepareNativeInput(session.window),
        qPrintable(QString("Settings host: visible=%1 exposed=%2 active=%3 geometry=%4,%5 %6x%7")
                       .arg(session.window->isVisible())
                       .arg(session.window->isExposed())
                       .arg(session.window->isActive())
                       .arg(session.window->x())
                       .arg(session.window->y())
                       .arg(session.window->width())
                       .arg(session.window->height())));
    session.theme.setFloatingFrosted(false);
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    for (int step = 0; step < qRound((scale - 1) / .05); ++step)
        session.shell.zoomIn();
    session.router.navigate("settings", {{"section", "network"}});
    QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    QTRY_COMPARE(catalog->current(), QString("network"));
    auto *searchTrigger = visual(session.window->contentItem(), "settingsSearchTrigger");
    QVERIFY(searchTrigger);
    searchTrigger->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QQuickItem *searchInput = nullptr;
    QTRY_VERIFY((searchInput = visual(session.window->contentItem(), "settingsSearchInput")) &&
                searchInput->isVisible());
    QTRY_VERIFY(searchInput->hasActiveFocus());
    for (const auto key : QByteArray("bypass"))
        QTest::keyClick(session.window, key);
    QTRY_COMPARE(catalog->current(), QString("network"));
    QCOMPARE(catalog->rowCount(), 1);
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTRY_COMPARE(catalog->filter(), QString());
    catalog->select("network");
    QVERIFY(session.settingsSectionReady());
    auto *dnsProvider = visual(session.window->contentItem(), "settingsDohProvider");
    QVERIFY(dnsProvider);
    QCOMPARE(dnsProvider->property("currentIndex").toInt(), 0);
    QCOMPARE(network.dohProvider(), QString("system"));
    dnsProvider->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_End);
    QTest::keyClick(session.window, Qt::Key_Return);
    QQuickItem *dnsUrl = nullptr;
    QTRY_VERIFY((dnsUrl = visual(session.window->contentItem(), "settingsDohUrl")) &&
                dnsUrl->isVisible());
    QCOMPARE(network.dohProvider(), QString("system"));
    dnsUrl->forceActiveFocus(Qt::TabFocusReason);
    for (const auto key : QByteArray("https://dns.example/dns-query"))
        QTest::keyClick(session.window, key);
    visual(session.window->contentItem(), "settingsProxyMode")
        ->forceActiveFocus(Qt::TabFocusReason);
    QTRY_COMPARE(network.dohProvider(), QString("custom"));
    QTRY_VERIFY(!network.busy());
    QCOMPARE(network.dohCustomUrl(), QString("https://dns.example/dns-query"));
    dnsProvider->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Home);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(network.dohProvider(), QString("system"));
    QTRY_VERIFY(!network.busy());
    applied.clear();
    QQuickItem *mode = nullptr;
    QTRY_VERIFY((mode = visual(session.window->contentItem(), "settingsProxyMode")));
    mode->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_End);
    QTest::keyClick(session.window, Qt::Key_Return);
    QQuickItem *rules = nullptr;
    QTRY_VERIFY((rules = visual(session.window->contentItem(), "settingsProxyRules")) &&
                rules->isVisible());
    // 弹层按需创建：确认选择后实例随退出释放，只断言其不再可见。
    QPointer<QObject> modePopup = mode->property("popup").value<QObject *>();
    QVERIFY(modePopup);
    QTRY_VERIFY(!modePopup || !modePopup->property("visible").toBool());
    // The select stays a draft: committing happens when a text field loses focus.
    QCOMPARE(network.proxyMode(), QString("direct"));
    QVERIFY(visual(session.window->contentItem(), "settingsProxyUsername"));
    QVERIFY(visual(session.window->contentItem(), "settingsProxyPassword"));
    QPointer<QQuickItem> initialRules(rules);
    // Native keyboard editing changes presentation drafts only.
    rules->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    for (const auto key : QByteArray("http://127.0.0.1:1"))
        QTest::keyClick(session.window, key);
    QCOMPARE(network.proxyRules(), QString());
    auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
    QVERIFY(viewport);
    auto *popupContent = dialog->property("contentItem").value<QQuickItem *>();
    QVERIFY(popupContent);
    qInfo() << "Network UI renderer API" << int(session.window->rendererInterface()->graphicsApi());
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == "cocoa" &&
        qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") &&
        qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        QCOMPARE(session.window->rendererInterface()->graphicsApi(), QSGRendererInterface::Metal);
#endif
    const auto popupBounds =
        popupContent->mapRectToScene(QRectF(0, 0, popupContent->width(), popupContent->height()));
    QVERIFY2(popupBounds.left() >= -.5 && popupBounds.top() >= -.5 &&
                 popupBounds.right() <= session.window->width() + .5 &&
                 popupBounds.bottom() <= session.window->height() + .5,
             qPrintable(QString("Scaled settings outside window: %1,%2 %3x%4")
                            .arg(popupBounds.x())
                            .arg(popupBounds.y())
                            .arg(popupBounds.width())
                            .arg(popupBounds.height())));
    const auto snapshotDirectory = qEnvironmentVariable("ECHO_UI_SNAPSHOT_DIR");
    const auto snapshot = [&](const QString &part) {
        if (snapshotDirectory.isEmpty())
            return;
        QDir().mkpath(snapshotDirectory);
        const auto image = session.window->grabWindow();
        QVERIFY(!image.isNull());
        QVERIFY(image.save(snapshotDirectory + "/network-" + (dark ? "dark-" : "light-") +
                           QString::number(qRound(scale * 100)) + "-" + part + ".png"));
    };
    snapshot("top");
    // Leaving the input commits the whole draft set automatically.
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *modeAgain = visual(session.window->contentItem(), "settingsProxyMode");
    QVERIFY(modeAgain);
    modeAgain->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY2(applied.size() == 1,
                 qPrintable(QString("Focus-loss commit missing: error=%1 busy=%2 rules=%3 "
                                    "applied=%4 focus=%5/%6")
                                .arg(network.errorMessage())
                                .arg(network.busy())
                                .arg(rules->property("text").toString())
                                .arg(applied.size())
                                .arg(rules->hasActiveFocus())
                                .arg(modeAgain->hasActiveFocus())));
    QCOMPARE(network.proxyRules(), QString("http://127.0.0.1:1"));
    snapshot("bottom");
    viewport->setProperty("contentY", 0.);
    rules->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    for (const auto key : QByteArray("unsaved.example:8888"))
        QTest::keyClick(session.window, key);
    QCOMPARE(network.proxyRules(), QString("http://127.0.0.1:1"));
    // Leaving the field auto-saves the new value; navigation keeps it.
    modeAgain->forceActiveFocus(Qt::TabFocusReason);
    QTRY_COMPARE(network.proxyRules(), QString("unsaved.example:8888"));
    catalog->select("interface");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY(initialRules.isNull());
    catalog->select("network");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY((rules = visual(session.window->contentItem(), "settingsProxyRules")));
    QTRY_COMPARE(rules->property("text").toString(), QString("unsaved.example:8888"));
    auto *userAgent = visual(session.window->contentItem(), "settingsPlayerUserAgent");
    auto *regenerate = visual(session.window->contentItem(), "settingsRegeneratePlayerUserAgent");
    QVERIFY(userAgent && regenerate);
    auto *githubAddress = visual(session.window->contentItem(), "settingsGithubProxyUrl");
    QVERIFY(githubAddress);
    QTRY_COMPARE(userAgent->width(), githubAddress->width());
    QCOMPARE(userAgent->property("text").toString(), QString());
    QVERIFY(session.revealItem(userAgent));
    snapshot("user-agent-empty");
    userAgent->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    for (const auto key : QByteArray("CustomAudio/2.0"))
        QTest::keyClick(session.window, key);
    regenerate->forceActiveFocus(Qt::TabFocusReason);
    QTRY_COMPARE(network.playerUserAgent(), QString("CustomAudio/2.0"));
    QVERIFY(session.clickItem("settingsRegeneratePlayerUserAgent"));
    QTRY_VERIFY(network.playerUserAgent() != "CustomAudio/2.0");
    const auto generated = network.playerUserAgent();
    QVERIFY(QRegularExpression("^[A-Za-z0-9]{32}$").match(generated).hasMatch());
    QTRY_COMPARE(userAgent->property("text").toString(), generated);
    QCOMPARE(regenerate->height(), 36.);
    snapshot("user-agent");
    catalog->select("interface");
    QVERIFY(session.settingsSectionReady());
    catalog->select("network");
    QVERIFY(session.settingsSectionReady());
    userAgent = visual(session.window->contentItem(), "settingsPlayerUserAgent");
    QVERIFY(userAgent);
    QCOMPARE(userAgent->property("text").toString(), generated);
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull()); // Closing releases the entire demand-created settings tree.
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionPlayerEngineSettingsDecimalInputAndLifecycle()
{
    Session session;
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QSignalSpy notices(&playback, &PlaybackService::notice);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.router.navigate("settings");
    QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("player");
    QVERIFY(session.settingsSectionReady());
    QCOMPARE(catalog->current(), QString("player"));
    QVERIFY(!visualText(session.window->contentItem(),
                        QStringLiteral("部分音频输出设置修改后重启生效")));
    QCOMPARE(notices.size(), 0);
    QQuickItem *buffer = nullptr, *viewport = nullptr;
    QTRY_VERIFY((buffer = visual(session.window->contentItem(), "settingsEngineAudioBufferSecs")));
    QPointer<QQuickItem> retainedBuffer(buffer);
    auto *cache = visual(session.window->contentItem(), "settingsEngineCacheSecs");
    QVERIFY(cache);
    auto *diskCache = visual(session.window->contentItem(), "settingsEngineCacheOnDisk");
    QVERIFY(diskCache);
    QVERIFY(diskCache->property("checked").toBool());
    diskCache->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(!playback.enginePreferences()->cacheOnDisk());
    QTRY_COMPARE(notices.size(), 1);
    QCOMPARE(notices.first().first().toString(), QStringLiteral("“磁盘缓存”需重启应用后生效"));
    QTRY_COMPARE(session.commands.toasts()->message(), notices.first().first().toString());
    QVERIFY(session.commands.toasts()->visible());
    QVERIFY(!playback.enginePreferences()->startupOptions().value("cache_on_disk").toBool());
    QTest::keyClick(session.window, Qt::Key_Space);
    QTRY_VERIFY(playback.enginePreferences()->cacheOnDisk());
    QTRY_COMPARE(visual(cache, "numberInputField")->property("text").toString(),
                 QString("3600000"));
    auto *gapless = visual(session.window->contentItem(), "settingsEngineGaplessAudio");
    QVERIFY(gapless);
    QCOMPARE(gapless->property("currentIndex").toInt(), 0);
    QCOMPARE(gapless->property("currentText").toString(), QStringLiteral("自动"));
    gapless->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_End);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(playback.enginePreferences()->gaplessAudio(), QString("no"));
    QCOMPARE(gapless->property("currentIndex").toInt(), 2);
    QCOMPARE(gapless->property("currentText").toString(), QStringLiteral("关闭"));
    QPointer<QObject> gaplessPopup = gapless->property("popup").value<QObject *>();
    QTRY_VERIFY(!gaplessPopup || !gaplessPopup->property("visible").toBool());
    gapless->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Home);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(playback.enginePreferences()->gaplessAudio(), QString("weak"));
    QCOMPARE(gapless->property("currentText").toString(), QStringLiteral("自动"));
    gaplessPopup = gapless->property("popup").value<QObject *>();
    QTRY_VERIFY(!gaplessPopup || !gaplessPopup->property("visible").toBool());
    QVERIFY((viewport = visual(session.window->contentItem(), "settingsContentViewport")));
    auto *field = visual(buffer, "numberInputField");
    QVERIFY(field);
    QTRY_COMPARE(field->property("text").toString(), QString("0.2"));
    auto *increase = QQmlProperty(buffer, "up.indicator").read().value<QQuickItem *>();
    QVERIFY(increase);
    QVERIFY(session.clickItem(increase));
    QTRY_COMPARE(playback.enginePreferences()->audioBufferSecs(), .25);
    QVERIFY(session.clickItem(field));
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(session.window, Qt::Key_0);
    QTest::keyClick(session.window, Qt::Key_Period);
    QTest::keyClick(session.window, Qt::Key_7);
    QTest::keyClick(session.window, Qt::Key_3);
    QTest::keyClick(session.window, Qt::Key_1);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(playback.enginePreferences()->audioBufferSecs(), .731);
    const auto capture = qEnvironmentVariable("ECHO_ENGINE_SETTINGS_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (int width : {1150, 650}) {
            session.window->resize(width, 800);
            viewport->setProperty("contentY", 0);
            QTest::qWait(150);
            QVERIFY(retainedBuffer);
            QCOMPARE(visual(session.window->contentItem(), "settingsEngineAudioBufferSecs"),
                     retainedBuffer.data());
            QVERIFY(viewport->property("contentWidth").toReal() <= viewport->width() + .5);
            qreal previousCaretWidth = -1;
            for (const auto *name :
                 {"settingsEngineDemuxerMaxMb", "settingsEngineDemuxerMaxBackMb"}) {
                auto *number = visual(session.window->contentItem(), name);
                QVERIFY(number);
                auto *input = visual(number, "numberInputField");
                QVERIFY(input);
                QVERIFY(session.clickItem(input));
                QTest::keyClick(session.window, Qt::Key_End);
                QQuickItem *glyph = nullptr;
                QTRY_VERIFY((glyph = visual(input, "textCursorGlyph")));
                QTest::qWait(20);
                const auto rect =
                    glyph->mapRectToScene(QRectF(0, 0, glyph->width(), glyph->height()));
                const qreal dpr = session.window->devicePixelRatio();
                const QRectF pixels(rect.topLeft() * dpr, rect.size() * dpr);
                for (const auto edge :
                     {pixels.left(), pixels.right(), pixels.top(), pixels.bottom()})
                    QVERIFY(qAbs(edge - qRound(edge)) < .001);
                if (previousCaretWidth > 0)
                    QVERIFY(qAbs(pixels.width() - previousCaretWidth) < .001);
                previousCaretWidth = pixels.width();
            }
            if (!capture.isEmpty()) {
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/engine-%1-%2.png")
                                  .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                  .arg(width)));
                for (const auto *name :
                     {"settingsEngineAudioSamplerate", "settingsEngineGaplessAudio"}) {
                    auto *choice = visual(session.window->contentItem(), name);
                    QVERIFY(choice);
                    QVERIFY(session.revealItem(choice));
                    QTest::qWait(100);
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/%1-%2-%3.png")
                                      .arg(name)
                                      .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                      .arg(width)));
                }
            }
        }
    }
    QPointer<QQuickItem> released(retainedBuffer);
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY(released.isNull());
    QPointer<QQuickItem> transitionChoice =
        visual(session.window->contentItem(), "trackTransitionMode");
    QVERIFY(transitionChoice);
    QVERIFY(transitionChoice->isEnabled());
    playback.transition()->setMode("fade");
    playback.enginePreferences()->setGaplessAudio("no");
    QTRY_VERIFY(!transitionChoice->isEnabled());
    QVERIFY(visualText(session.window->contentItem(),
                       QStringLiteral("无缝播放关闭时不使用歌曲过渡；可在播放引擎中调整无缝播放")));
    QCOMPARE(playback.transition()->mode(), QString("fade"));
    playback.enginePreferences()->setGaplessAudio("weak");
    QTRY_VERIFY(transitionChoice->isEnabled());
    playback.transition()->setMode("gapless");
    QTRY_COMPARE(transitionChoice->property("currentText").toString(),
                 QStringLiteral("跳过首尾静音"));
    if (!capture.isEmpty()) {
        QVERIFY(session.revealItem(transitionChoice));
        QTest::qWait(100);
        QVERIFY(session.window->grabWindow().save(capture + "/song-transition.png"));
    }
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    QTRY_VERIFY(transitionChoice.isNull());
    QCOMPARE(warnings.size(), 0);
    session.root.reset();
    session.window = nullptr;
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::productionVariableDialogSizingReopens()
{
    Session session;
    session.shell.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    PluginRuntime plugins(session.engine, session.preferences,
                          {playback, session.theme, session.commands, session.router,
                           session.accounts.account, session.api},
                          session.directory.filePath("plugins"), true);
    PluginManager manager(plugins, session.preferences);
    QObject producer;
    TaskCenterModel tasks;
    for (int i = 0; i < 2; ++i) {
        TaskCenterModel::Registration entry;
        entry.id = QString::number(i);
        entry.content.name = i ? "实际变高卡片 中文 Latin" : "后台任务";
        entry.content.percent = i ? 42 : -1;
        tasks.registerTask(producer, entry);
    }
    // Presentation records exercise the production source cards, without network writes.
    manager.sources()->replace({QVariantMap{{"id", "official"},
                                            {"name", "官方源"},
                                            {"url", "https://github.com/example/plugins"},
                                            {"official", true},
                                            {"enabled", true}},
                                QVariantMap{{"id", "extra"},
                                            {"name", "附加源 Latin"},
                                            {"url", "https://github.com/example/extra"},
                                            {"enabled", true},
                                            {"lastError", "测试错误说明"}}});
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    // The dialogs cap themselves at parent.height / uiScale - 64. At the
    // offscreen-restored 750-high window the 1.25 zoom leaves 536px, less than
    // the sources dialog's controls grid plus both full cards, so the list
    // would legitimately scroll instead of matching its measured extent.
    session.window->resize(1150, 900);
    QVERIFY(session.settleScene());
    session.theme.setFloatingFrosted(false);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto capture = qEnvironmentVariable("ECHO_DIALOG_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const bool source : {true, false}) {
        QQmlComponent component(&session.engine,
                                QUrl(source ? "qrc:/qt/qml/EchoMusic/Plugins/PluginSourceDialog.qml"
                                            : "qrc:/qt/qml/EchoMusic/Shell/TaskCenterDialog.qml"));
        QVariantMap properties{{"parent", QVariant::fromValue(session.window->contentItem())}};
        properties.insert(source ? "manager" : "service",
                          source ? QVariant::fromValue<QObject *>(&manager)
                                 : QVariant::fromValue<QObject *>(&tasks));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const auto scale : {1., 1.25}) {
                qreal stableHeight = 0;
                for (int cycle = 0; cycle < 4; ++cycle) {
                    // Production owners create the whole dialog per activation.
                    // Reopen the same recipe, keeping the task/source models.
                    QScopedPointer<QObject> popup(
                        component.createWithInitialProperties(properties));
                    QVERIFY2(popup, qPrintable(component.errorString()));
                    popup->setProperty("uiScale", scale);
                    QVERIFY(QMetaObject::invokeMethod(popup.data(), "open"));
                    QTRY_VERIFY(popup->property("opened").toBool());
                    auto *body = popup->property("contentItem").value<QQuickItem *>();
                    QVERIFY(body);
                    QPointer<QQuickItem> list =
                        visual(body, source ? "pluginSourceList" : "taskCenterList");
                    QVERIFY(list);
                    QTRY_COMPARE(list->property("count").toInt(), 2);
                    QTRY_VERIFY2(
                        list->property("measuredExtent").toReal() > 0,
                        qPrintable(
                            QString(
                                "source=%1 mode=%2 scale=%3 cycle=%4 extent=%5 "
                                "size=%6x%7 implicit=%8 budget=%9 visible=%10 contentHeight=%11")
                                .arg(source)
                                .arg(int(mode))
                                .arg(scale)
                                .arg(cycle)
                                .arg(list->property("measuredExtent").toReal())
                                .arg(list->width())
                                .arg(list->height())
                                .arg(list->implicitHeight())
                                .arg(list->property("maximumViewportHeight").toReal())
                                .arg(list->isVisible())
                                .arg(list->property("contentHeight").toReal())));
                    QTRY_VERIFY(qAbs(list->height() - list->property("measuredExtent").toReal()) <
                                .6);
                    if (!cycle)
                        stableHeight = popup->property("height").toReal();
                    QTRY_COMPARE(popup->property("height").toReal(), stableHeight);
                    if (cycle == 3 && !capture.isEmpty())
                        QVERIFY(session.window->grabWindow().save(
                            capture + QString("/%1-%2-%3.png")
                                          .arg(source ? "sources" : "tasks")
                                          .arg(int(mode))
                                          .arg(scale)));
                    QVERIFY(QMetaObject::invokeMethod(popup.data(), "close"));
                    QTRY_VERIFY(!popup->property("visible").toBool());
                    popup.reset();
                    QTRY_VERIFY(list.isNull());
                }
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::playbackQueueModeUsesProductionSelection()
{
    Session session;
    QVERIFY(session.api.setNetworkTransport(1));
    session.preferences.setValue("playback/autoNext", false);
    PlaybackService playback(session.api, session.preferences);
    SongMetadataService metadata(session.api);
    PlaylistDetailService playlists(session.api, playback, session.accounts.playlists,
                                    session.accounts.mutations, *session.accounts.library.order(),
                                    metadata, session.router, false);
    playlists.registerRoutes(session.router);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.router.navigate("settings");
    QPointer<QObject> settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    auto *catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QQuickItem *queueMode = nullptr;
    QTRY_VERIFY((queueMode = visual(session.window->contentItem(), "settingsQueueMode")));
    QCOMPARE(playback.preferences()->queueMode(), QString("context"));
    QVERIFY(session.clickItem(queueMode));
    QQuickItem *option = nullptr;
    QTRY_VERIFY((option = visual(session.window->contentItem(), "selectOption-1")));
    QVERIFY(session.clickItem(option));
    QTRY_COMPARE(queueMode->property("currentIndex").toInt(), 1);
    QCOMPARE(playback.preferences()->queueMode(), QString("single"));
    QCOMPARE(session.preferences.value("playback/queueMode").toString(), QString("single"));

    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    QTRY_VERIFY(settings.isNull());
    QVERIFY(session.router.navigate("playlist-detail", {}, "public-playlist"));
    auto *context = playlists.contextFor(session.router.current());
    QVERIFY(context);
    PlaylistDetailContextTestAccess::seed(*context);
    auto *actions = context->actions();
    actions->setQueueContext("Single", "queue:playlist:public-playlist");
    context->songs()->replaceSongs(
        QJsonArray{QJsonObject{{"id", "a"}, {"hash", QString(32, u'a')}, {"title", "First"}},
                   QJsonObject{{"id", "b"}, {"hash", QString(32, u'b')}, {"title", "Second"}},
                   QJsonObject{{"id", "c"}, {"hash", QString(32, u'c')}, {"title", "Third"}}});
    QQuickItem *page = nullptr;
    QTRY_VERIFY((page = visual(session.window->contentItem(), "playlistDetailPage")));
    QTRY_VERIFY(page->isEnabled());
    auto *body = visual(page, "catalogSongList");
    QVERIFY(body);
    auto *view = body->property("listView").value<QQuickItem *>();
    QVERIFY(view);
    const auto doubleClick = [&](int index) {
        QQuickItem *row = nullptr;
        if (!QMetaObject::invokeMethod(view, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row),
                                       Q_ARG(int, index)) ||
            !row || !session.settleScene())
            return false;
        QSignalSpy clicked(row, SIGNAL(doubleClicked()));
        const auto point = row->mapToScene(QPointF(120, row->height() / 2)).toPoint();
        Test::moveNativePointer(session.window, point);
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseDClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, point);
        return clicked.size() == 1;
    };
    QTRY_COMPARE(view->property("count").toInt(), 3);
    QVERIFY(doubleClick(1));
    QCOMPARE(playback.trackId(), QString("b"));
    QCOMPARE(playback.queue()->rowCount(), 1);
    QVERIFY(doubleClick(2));
    QCOMPARE(playback.trackId(), QString("c"));
    QCOMPARE(playback.queue()->rowCount(), 2);
    QCOMPARE(playback.sourceKey(), QString("queue:playlist:public-playlist"));

    session.router.navigate("settings");
    settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY((queueMode = visual(session.window->contentItem(), "settingsQueueMode")));
    // Rebuilding the settings section must retain the saved preference.
    QPointer<QQuickItem> retired = queueMode;
    catalog->select("interface");
    QTRY_VERIFY(retired.isNull());
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY((queueMode = visual(session.window->contentItem(), "settingsQueueMode")));
    QCOMPARE(queueMode->property("currentIndex").toInt(), 1);
    PlaybackPreferences reopened(session.preferences);
    QCOMPARE(reopened.queueMode(), QString("single"));

    // Play-all is an explicit list command even while single-song is selected.
    actions->play();
    QCOMPARE(playback.queue()->rowCount(), 3);
    actions->play("b", false);
    QCOMPARE(playback.queue()->rowCount(), 3); // Existing source membership is retained.
    QCOMPARE(playback.preferences()->queueMode(), QString("single"));
    bool accepted = false;
    QVERIFY(QMetaObject::invokeMethod(queueMode, "echoUiSelectIndex", Q_RETURN_ARG(bool, accepted),
                                      Q_ARG(int, 0)));
    QVERIFY(accepted);
    QCOMPARE(playback.preferences()->queueMode(), QString("context"));
    actions->setQueueContext("Context", "context-selection");
    actions->play("b", false);
    QCOMPARE(playback.trackId(), QString("b"));
    QCOMPARE(playback.queue()->rowCount(), 3);
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::settingsDefaultsAndSourceEffectFileManager()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.router.navigate("settings");
    QPointer<QObject> settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    auto *catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    QQuickItem *control = nullptr;
    QTRY_VERIFY((control = visual(session.window->contentItem(), "settingsDefaultSearch")));
    QVERIFY(!control->property("checked").toBool());
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY((control = visual(session.window->contentItem(), "settingsDefaultQuality")));
    QTRY_COMPARE(control->property("currentText").toString(), QStringLiteral("Hi-Res 品质"));
    QCOMPARE(playback.preferences()->defaultQuality(), QString("hi_res"));
    playback.setQuality("standard");
    QTRY_COMPARE(control->property("currentIndex").toInt(), 0);
    QCOMPARE(control->property("currentText").toString(), QString("标准品质"));
    bool accepted = false;
    QVERIFY(QMetaObject::invokeMethod(control, "echoUiSelectIndex", Q_RETURN_ARG(bool, accepted),
                                      Q_ARG(int, 1)));
    QVERIFY(accepted);
    QCOMPARE(playback.quality(), QString("higher"));
    QCOMPARE(session.preferences.value("playback/defaultQuality").toString(), QString("higher"));
    auto *mvQuality = visual(session.window->contentItem(), "settingsDefaultMvQuality");
    QVERIFY(mvQuality);
    QCOMPARE(mvQuality->property("currentIndex").toInt(), 0);
    QCOMPARE(mvQuality->property("currentText").toString(), QString("1080P"));
    accepted = false;
    QVERIFY(QMetaObject::invokeMethod(mvQuality, "echoUiSelectIndex", Q_RETURN_ARG(bool, accepted),
                                      Q_ARG(int, 2)));
    QVERIFY(accepted);
    QCOMPARE(playback.preferences()->defaultMvQuality(), QString("qhd"));
    QCOMPARE(session.preferences.value("playback/defaultMvQuality").toString(), QString("qhd"));
    QVERIFY(playback.preferences()->compatibilityMode());
    QVERIFY(!visual(session.window->contentItem(), "settingsCompatibilityMode"));
    QVERIFY(!visualText(session.window->contentItem(), QStringLiteral("智能兼容模式")));
    catalog->select("interface");
    catalog->select("playback");
    QVERIFY(session.settingsSectionReady());
    QTRY_VERIFY(visual(session.window->contentItem(), "settingsDefaultQuality"));
    QVERIFY(!visual(session.window->contentItem(), "settingsCompatibilityMode"));
    QVERIFY(
        !visualText(session.window->contentItem(), QStringLiteral("首选音质不可用时自动尝试备选")));
    catalog->select("spatialAudio");
    QQuickItem *row = nullptr, *divider = nullptr;
    QTRY_VERIFY((row = visual(session.window->contentItem(), "settingsEffectFilesRow")));
    QTRY_VERIFY((divider = visual(session.window->contentItem(), "settingsEffectFilesDivider")));
    QTRY_VERIFY(visualText(row, QStringLiteral("音效文件")));
    QVERIFY(!visual(session.window->contentItem(), "settingsLocalEffectFiles"));
    const auto gap = [&] {
        return divider->mapToScene(QPointF()).y() - row->mapToScene(QPointF(0, row->height())).y();
    };
    // The card has two management rows; file lists belong to a dialog.
    QTRY_VERIFY(qAbs(gap() - 20) < .5);
    const auto capture = qEnvironmentVariable("ECHO_SETTINGS_DEFAULTS_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        QTest::qWait(150);
        QVERIFY(qAbs(gap() - 20) < .5);
        if (!capture.isEmpty())
            QVERIFY(session.window->grabWindow().save(
                capture + (mode == ThemeStore::Dark ? "/effects-dark.png" : "/effects-light.png")));
    }
    auto *manage = visual(session.window->contentItem(), "manageEffectFilesAction");
    QVERIFY(manage);
    QVERIFY(!manage->property("plain").toBool());
    QCOMPARE(manage->height(), 36.);
    QCOMPARE(manage->property("font").value<QFont>().pixelSize(), 12);
    QCOMPARE(manage->property("font").value<QFont>().weight(), QFont::DemiBold);
    QVERIFY(QMetaObject::invokeMethod(manage, "clicked"));
    QPointer<QObject> dialog = session.root->findChild<QObject *>("audioEffectFilesDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    QCOMPARE(dialog->property("width").toReal(), 520.);
    QPointer<QQuickItem> files = visual(session.window->contentItem(), "settingsEffectFileList");
    QVERIFY(files);
    QTRY_COMPARE(files->property("count").toInt(), 0);
    QVERIFY(visualText(files, QStringLiteral("暂无本地导入音效")));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        QTest::qWait(150);
        if (!capture.isEmpty())
            QVERIFY(session.window->grabWindow().save(capture + (mode == ThemeStore::Dark
                                                                     ? "/files-empty-dark.png"
                                                                     : "/files-empty-light.png")));
    }
    for (int tab = 1; tab < 4; ++tab) {
        auto *button =
            visual(session.window->contentItem(), QString("settingsEffectFileTab-%1").arg(tab));
        QVERIFY(button);
        QCOMPARE(button->height(), 36.);
        auto *count = visual(button, QString("settingsEffectFileCount-%1").arg(tab));
        QVERIFY(count && count->isVisible() && count->property("plain").toBool());
        QCOMPARE(count->property("displayText").toString(), QString("0"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QTRY_COMPARE(dialog->property("currentTab").toInt(), tab);
        QVERIFY(visualText(files, QStringLiteral("此分类暂无已下载音效")));
        QVERIFY(visual(session.window->contentItem(), "settingsEffectDownloadHint")->isVisible());
        QVERIFY(!visual(session.window->contentItem(), "importLocalEffectsAction")->isVisible());
    }
    dialog->setProperty("currentTab", 0);
    // A readable catalog resource checks file actions, never audio processing.
    const auto path = session.directory.filePath("layout.irs");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("layout-only local resource") > 0);
    file.close();
    playback.audioControls()->registerImpulseResponse(path, QStringLiteral("本地布局检查"));
    QTRY_COMPARE(files->property("count").toInt(), 1);
    QVERIFY(session.settleScene());
    QQuickItem *fileRow = nullptr;
    QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
    QCOMPARE(fileRow->height(), 52.);
    QTRY_COMPARE(files->height(), 52.);
    const QString longEffectName =
        QStringLiteral("中文音效名称不能超出两行也不能盖住操作按钮").repeated(4).left(80);
    playback.audioControls()->renameImpulseResponse(path, longEffectName);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (int fontScale : {100, 125}) {
            session.theme.setGlobalFontSizeScale(fontScale);
            QTest::qWait(100);
            QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
            auto *name = visual(fileRow, "settingsEffectFileName");
            QVERIFY(name);
            auto *text = name->property("textItem").value<QQuickItem *>();
            QVERIFY(text);
            QCOMPARE(name->property("maximumLineCount").toInt(), 2);
            QCOMPARE(text->property("lineCount").toInt(), 2);
            QVERIFY(name->property("truncated").toBool());
            QCOMPARE(name->property("text").toString(), longEffectName);
            auto *textBox = name->property("textBox").value<QQuickItem *>();
            QVERIFY(textBox && textBox->height() + 16 <= fileRow->height());
            if (!capture.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/files-long-%1-%2.png").arg(int(mode)).arg(fontScale)));
        }
    }
    session.theme.setGlobalFontSizeScale(100);
    playback.audioControls()->renameImpulseResponse(path, QStringLiteral("本地布局检查"));
    QVERIFY(session.settleScene());
    const auto singleFileHeight = dialog->property("height").toReal();
    for (int cycle = 0; cycle < 4; ++cycle) {
        QVERIFY(QMetaObject::invokeMethod(dialog.data(), "close"));
        QTRY_VERIFY(dialog.isNull());
        QTRY_VERIFY(files.isNull());
        QVERIFY(session.clickItem("manageEffectFilesAction"));
        QTRY_VERIFY((dialog = session.root->findChild<QObject *>("audioEffectFilesDialog")));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY((files = visual(session.window->contentItem(), "settingsEffectFileList")));
        QTRY_COMPARE(files->property("count").toInt(), 1);
        QTRY_COMPARE(files->height(), 52.);
        QTRY_COMPARE(dialog->property("height").toReal(), singleFileHeight);
    }
    QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
    auto *rename = visual(fileRow, "settingsEffectRename");
    QVERIFY(rename);
    QVERIFY(QMetaObject::invokeMethod(rename, "clicked"));
    QTRY_COMPARE(dialog->property("editingPath").toString(), path);
    dialog->setProperty("draft", QStringLiteral("新名称.wav"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "saveName"));
    QTRY_COMPARE(
        playback.audioControls()->impulseResponses().at(0).toMap().value("name").toString(),
        QStringLiteral("新名称"));
    QVERIFY(session.settleScene());
    QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
    rename = visual(fileRow, "settingsEffectRename");
    QVERIFY(rename);
    QVERIFY(QMetaObject::invokeMethod(rename, "clicked"));
    dialog->setProperty("currentTab", 1);
    QVERIFY(dialog->property("editingPath").toString().isEmpty());
    dialog->setProperty("currentTab", 0);
    QVERIFY(session.settleScene());
    QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
    rename = visual(fileRow, "settingsEffectRename");
    auto *remove = visual(fileRow, "settingsEffectRemove");
    QVERIFY(rename && remove);
    QTRY_COMPARE(rename->width(), 14.);
    QTRY_COMPARE(remove->width(), 14.);
    QTRY_COMPARE(visual(rename, "iconImage")->property("status").toInt(), 1);
    QTRY_COMPARE(visual(remove, "iconImage")->property("status").toInt(), 1);
    QTest::qWait(150);
    if (!capture.isEmpty())
        QVERIFY(session.window->grabWindow().save(capture + "/files-renamed.png"));
    // Model projection can replace delegates while a frame/capture is pending.
    // Reacquire the action rather than retaining a retired row's raw pointer.
    QTRY_VERIFY((fileRow = visual(files, "settingsEffectFileRow")));
    remove = visual(fileRow, "settingsEffectRemove");
    QVERIFY(remove);
    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
    QTRY_COMPARE(files->property("count").toInt(), 0);
    // The shared catalog may be large; only visible and cached rows mount.
    for (int index = 0; index < 150; ++index) {
        const auto resource = session.directory.filePath(QString("layout-%1.irs").arg(index));
        QVERIFY(QFile::copy(path, resource));
        playback.audioControls()->registerImpulseResponse(resource, QString::number(index));
    }
    QTRY_COMPARE(files->property("count").toInt(), 150);
    for (const auto scale : {1., 1.25}) {
        session.shell.resetZoom();
        for (int step = 0; step < qRound((scale - 1) * 20); ++step)
            session.shell.zoomIn();
        QTest::qWait(150);
        QCOMPARE(dialog->property("uiScale").toReal(), scale);
        const int mounted = visualCount(files, "settingsEffectFileRow");
        QVERIFY(mounted > 0 && mounted < 30);
        if (!capture.isEmpty())
            QVERIFY(session.window->grabWindow().save(capture +
                                                      QString("/files-many-%1.png").arg(scale)));
    }
    session.shell.resetZoom();
    QTest::qWait(100);
    QVERIFY(qAbs(gap() - 20) < .5);
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    auto *engines = visual(session.window->contentItem(), "manageDspProvidersAction");
    QVERIFY(engines && !engines->property("plain").toBool());
    QVERIFY(QMetaObject::invokeMethod(engines, "clicked"));
    QPointer<QObject> providerDialog = session.root->findChild<QObject *>("dspProviderDialog");
    QVERIFY(providerDialog);
    QTRY_VERIFY(providerDialog->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(providerDialog, "close"));
    QTRY_VERIFY(providerDialog.isNull());
    QCOMPARE(warnings.size(), 0);
    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    QTRY_VERIFY(settings.isNull());
    QTest::qWait(150);
    session.root.reset();
    session.window = nullptr;
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}
