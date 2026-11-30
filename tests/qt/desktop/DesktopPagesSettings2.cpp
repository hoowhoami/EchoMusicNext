#include "DesktopPagesTest.h"
#include "DesktopPagesTestFixture.h"
#include "EchoIconSource.h"

void DesktopPagesTest::playbackZoomShortcutsFollowSharedScale()
{
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.shell.resetZoom();
    QTest::keyClick(session.window, Qt::Key_Equal, Qt::ControlModifier);
    QTRY_COMPARE(session.shell.uiScale(), 1.05);
    auto *owner = session.root->findChild<QObject *>("playbackPageOwner");
    QVERIFY(owner);
    QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariant(QVariantMap{}))));
    QPointer<QObject> page = owner->property("item").value<QObject *>();
    QTRY_VERIFY(page && page->property("opened").toBool());
    auto *collapse = visual(session.window->contentItem(), "playbackCollapseAction");
    auto *cover = visual(session.window->contentItem(), "playbackPageCover");
    QVERIFY(collapse && cover);
#ifdef Q_OS_MACOS
    const auto nativeFrames = nativeWindowAppearance(session.window).value("buttonFrames");
#endif
    for (int step = 0; step < 4; ++step)
        QTest::keyClick(session.window, Qt::Key_Equal, Qt::ControlModifier);
    QTRY_COMPARE(session.shell.uiScale(), 1.25);
    QTRY_COMPARE(page->property("uiScale").toReal(), 1.25);
    QTRY_VERIFY(qAbs(page->property("width").toReal() * 1.25 - session.window->width()) < .01);
    QTRY_VERIFY(qAbs(page->property("height").toReal() * 1.25 - session.window->height()) < .01);
    QVERIFY(qAbs(collapse->mapRectToScene(collapse->boundingRect()).width() - 42.5) < .01);
    QVERIFY(qAbs(cover->mapRectToScene(cover->boundingRect()).width() - cover->width() * 1.25) <
            .01);
#ifdef Q_OS_MACOS
    QCOMPARE(nativeWindowAppearance(session.window).value("buttonFrames"), nativeFrames);
#endif
    QTest::keyClick(session.window, Qt::Key_Minus, Qt::ControlModifier);
    QTRY_COMPARE(session.shell.uiScale(), 1.2);
    QTest::keyClick(session.window, Qt::Key_0, Qt::ControlModifier);
    QTRY_COMPARE(session.shell.uiScale(), 1.);
    // A second app window must not change the main window's UI zoom.
    {
        QQuickWindow auxiliary;
        auxiliary.resize(300, 120);
        auxiliary.show();
        QVERIFY(Test::prepareNativeInput(&auxiliary));
        QTRY_VERIFY(!session.window->isActive());
        QTest::keyClick(&auxiliary, Qt::Key_Equal, Qt::ControlModifier);
        QCoreApplication::processEvents();
        QCOMPARE(session.shell.uiScale(), 1.);
    }
    QVERIFY(Test::prepareNativeInput(session.window));
    // prepareNativeInput is a no-op on offscreen, where the auxiliary window
    // still owns focusWindow; the app shortcuts need the main window active.
    session.window->requestActivate();
    QTRY_VERIFY(session.window->isActive());
    QTest::keyClick(session.window, Qt::Key_Equal, Qt::ControlModifier);
    QTRY_COMPARE(session.shell.uiScale(), 1.05);
    QVERIFY(QMetaObject::invokeMethod(page, "close"));
    QTRY_VERIFY(page.isNull());
    QCOMPARE(session.shell.uiScale(), 1.05);
    QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariant(QVariantMap{}))));
    page = owner->property("item").value<QObject *>();
    QTRY_VERIFY(page && page->property("opened").toBool());
    QCOMPARE(page->property("uiScale").toReal(), 1.05);
    QVERIFY(QMetaObject::invokeMethod(page, "close"));
    QTRY_VERIFY(page.isNull());
    for (const auto &warning : warnings)
        qWarning() << warning;
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::windowSettingsNeverHideWithoutNativeRecovery()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("window.ini"));
    WindowController controller(settings, false);
    QQuickWindow window;
    controller.attach(&window);
    window.show();
    QVERIFY(!controller.trayAvailable());
    controller.setStartMinimized(true);
    controller.applyStartupVisibility();
    QVERIFY(window.isVisible());
    QVERIFY(!controller.background());
    QVERIFY(!controller.systemError().isEmpty());
    controller.setAutoLaunch(true);
    QVERIFY(!controller.autoLaunch());
    QVERIFY(!controller.systemError().isEmpty());
    controller.setHideDockInBackground(true);
    controller.setHideMenuBarInBackground(true);
    settings.sync();
    WindowController reopened(settings, false);
    QVERIFY(reopened.startMinimized());
    QVERIFY(reopened.hideDockInBackground());
    QVERIFY(reopened.hideMenuBarInBackground());
    window.showMaximized();
    controller.showWindow();
    QCOMPARE(window.windowState(), Qt::WindowMaximized);
    // Direct native hide is not the tray/background flow (which stores its
    // state in the controller). Exercise normal hidden/minimized recovery.
    window.showNormal();
    QTRY_COMPARE(window.windowState(), Qt::WindowNoState);
    window.hide();
    controller.showWindow();
    QVERIFY(window.isVisible());
    QCOMPARE(window.windowState(), Qt::WindowNoState);
    window.showMinimized();
    controller.showWindow();
    QVERIFY(window.isVisible());
    QCOMPARE(window.windowState(), Qt::WindowNoState);
    QSignalSpy quit(&controller, &WindowController::quitRequested);
    controller.quit();
    QCOMPARE(quit.size(), 1);
    controller.shutdown();
    QVERIFY(!window.isVisible());
    window.show();
    controller.close();
    QVERIFY(!window.isVisible());
}

void DesktopPagesTest::startupEntryEscapesBothDesktopParsingLayers()
{
    const auto text =
        StartupIntegration::desktopEntry(QStringLiteral("/opt/My App/$name`\\\"%/music"));
    const QString expected = QString("Exec=\"/opt/My App/") + QString(2, '\\') + "$name" +
                             QString(2, '\\') + "`" + QString(6, '\\') + "\"%%/music\"";
    QVERIFY(text.contains(expected));
    QVERIFY(StartupIntegration::desktopEntry("/opt/a=b/music").isEmpty());
    QVERIFY(StartupIntegration::desktopEntry(QString()).isEmpty());
    StartupIntegration unavailable(false);
    QVERIFY(!unavailable.enabled());
    QVERIFY(!unavailable.setEnabled(true).isEmpty());
    QVERIFY(!unavailable.enabled());
}

void DesktopPagesTest::sidebarLayoutPersistsAndKeepsGroupsAndOneShortcut()
{
    QTemporaryDir temp;
    EchoMusic::SettingsStore preferences(temp.filePath("preferences.ini"));
    ShellSettings shell(preferences);
    auto &layout = *shell.sidebarLayout();
    QAbstractItemModelTester tester(&layout,
                                    QAbstractItemModelTester::FailureReportingMode::QtTest);
    QAbstractItemModelTester cards(layout.shortcutModel(),
                                   QAbstractItemModelTester::FailureReportingMode::QtTest);
    QCOMPARE(layout.rowCount(), 3);
    QCOMPARE(layout.shortcutCatalog().size(), 11);
    bool hasArtistRecommendations = false;
    for (const auto &value : layout.shortcutCatalog()) {
        const auto entry = value.toMap();
        if (entry["key"] == "recommend")
            QCOMPARE(entry["route"].toString(), QString("recommend-songs"));
        if (entry["key"] == "artist-recommendations") {
            hasArtistRecommendations = true;
            QCOMPARE(entry["route"].toString(), QString("artist-recommendations"));
        }
    }
    QVERIFY(hasArtistRecommendations);
    QCOMPARE(layout.sections()[0].toMap()["title"].toString(), QStringLiteral("我的音乐"));
    QCOMPARE(layout.sections()[1].toMap()["title"].toString(), QStringLiteral("自建歌单"));
    QCOMPARE(layout.shortcuts().size(), 2);
    layout.toggleHidden("favorites");
    layout.toggleGroup("library");
    layout.toggleGroup("playlists-owned");
    layout.toggleGroup("playlists-collected");
    QVERIFY(!layout.menuVisible());
    QVERIFY(!layout.playlistAreaVisible());
    layout.moveBefore("history", "favorites");
    QCOMPARE(layout.data(layout.index(0), SidebarLayoutModel::Key).toString(), QString("history"));
    layout.moveBefore("home", "favorites"); // Card catalog is not a menu group.
    QCOMPARE(layout.rowCount(), 3);
    layout.moveShortcutBefore("explore", "home");
    QCOMPARE(layout.shortcuts()[0].toMap()["key"].toString(), QString("explore"));
    layout.toggleShortcut("home");
    layout.toggleShortcut("explore"); // Must retain one card.
    layout.toggleShortcut("invalid");
    QCOMPARE(layout.shortcuts().size(), 1);
    preferences.sync();
    EchoMusic::SettingsStore reread(temp.filePath("preferences.ini"));
    ShellSettings restored(reread);
    auto *loaded = restored.sidebarLayout();
    QCOMPARE(loaded->data(loaded->index(0), SidebarLayoutModel::Key).toString(),
             QString("history"));
    QVERIFY(loaded->data(loaded->index(1), SidebarLayoutModel::Hidden).toBool());
    QVERIFY(loaded->sections()[0].toMap()["hidden"].toBool());
    QVERIFY(loaded->sections()[1].toMap()["hidden"].toBool());
    QCOMPARE(loaded->shortcuts().size(), 1);
    QCOMPARE(loaded->shortcuts()[0].toMap()["key"].toString(), QString("explore"));
    loaded->restoreDefaults();
    QCOMPARE(loaded->shortcuts().size(), 1);
    QVERIFY(loaded->playlistAreaVisible());
    QVERIFY(loaded->menuVisible());
    QCOMPARE(loaded->data(loaded->index(0), SidebarLayoutModel::Key).toString(),
             QString("favorites"));
    loaded->restoreShortcuts();
    QCOMPARE(loaded->shortcuts().size(), 2);
    QVERIFY(!loaded->data(loaded->index(0), SidebarLayoutModel::Hidden).toBool());
}

void DesktopPagesTest::sidebarShortcutCollapseFrames_data()
{
    QTest::addColumn<int>("themeMode");
    QTest::addColumn<qreal>("scale");
    QTest::addColumn<int>("cardCount");
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const auto scale : {1., 1.25})
            for (const int count : {3, 4})
                QTest::newRow(qPrintable(QString("%1-%2-%3").arg(int(mode)).arg(scale).arg(count)))
                    << int(mode) << qreal(scale) << count;
}

void DesktopPagesTest::sidebarShortcutCollapseFrames()
{
    QFETCH(int, themeMode);
    QFETCH(qreal, scale);
    QFETCH(int, cardCount);
    Session session;
    for (const auto &entry :
         {qMakePair(QString("favorites"), QString("Favorites/FavoritesPage.qml")),
          qMakePair(QString("cloud"), QString("Cloud/CloudPage.qml")),
          qMakePair(QString("history"), QString("History/HistoryPage.qml"))})
        QVERIFY(session.router.registerPage(
            {entry.first, "/main/" + entry.first, QUrl("qrc:/qt/qml/EchoMusic/" + entry.second)}));
    session.theme.setMode(ThemeStore::Mode(themeMode));
    session.theme.setMotionEnabled(true);
    session.shell.setMotionEnabled(true);
    if (scale > 1.)
        for (int step = 0; step < 5; ++step)
            session.shell.zoomIn();
    auto *layout = session.shell.sidebarLayout();
    layout->toggleShortcut("personal-fm");
    if (cardCount == 4)
        layout->toggleShortcut("discover-flow");
    QVERIFY(session.create());
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 100);
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    // Width bindings are deferred: a hidden test window evaluates them only on
    // event-loop spins after a resize. WindowController clamps its restore to
    // the offscreen 800x600 screen, so without this settle the shell keeps the
    // attach-time viewport (640 at 1.25 zoom) and starts narrow regardless.
    auto *shellContent = session.root->findChild<QQuickItem *>("shellContent");
    QVERIFY(shellContent);
    QVERIFY2(QTest::qWaitFor(
                 [&] {
                     return qFuzzyCompare(shellContent->width(),
                                          session.window->width() / session.shell.uiScale());
                 },
                 2000),
             qPrintable(QString("viewport settle: shellW=%1 winW=%2 scale=%3")
                            .arg(shellContent->width())
                            .arg(session.window->width())
                            .arg(session.shell.uiScale())));
    const auto item = [&session](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    auto *scroll = item("sidebarPlaylistScroll");
    auto *content = item("sidebarContent");
    QVERIFY(scroll && content);
    QTRY_VERIFY(item("sidebarShortcut-home"));
    QPointer<QQuickItem> home, explore;
    QTRY_VERIFY((home = item("sidebarShortcut-home")) &&
                (explore = item("sidebarShortcut-explore")));
    QVERIFY(!session.window->grabWindow().isNull());
    for (int phase = 0; phase < 3; ++phase) {
        session.shell.toggleSidebar();
        QElapsedTimer elapsed;
        elapsed.start();
        int reversals = 0, intermediate = 0;
        while (elapsed.elapsed() < 340) {
            if (phase == 2 && reversals < 2 && elapsed.elapsed() >= 64 * (reversals + 1)) {
                session.shell.toggleSidebar();
                ++reversals;
            }
            QTest::qWait(10);
            QVERIFY(!session.window->grabWindow().isNull());
            // Native zero-height heading visibility changes can recycle the
            // viewport at an endpoint. Inspect current production rows.
            home = item("sidebarShortcut-home");
            explore = item("sidebarShortcut-explore");
            QVERIFY(home && explore);
            QCOMPARE(content->opacity(), 1.);
            const auto homeBox = home->mapRectToItem(scroll, home->boundingRect());
            const auto nextBox = explore->mapRectToItem(scroll, explore->boundingRect());
            QVERIFY(!homeBox.intersects(nextBox));
            QVERIFY(homeBox.left() >= 0 && homeBox.right() <= scroll->width() + .01);
            if (home->width() > 38 && home->width() < 198)
                ++intermediate;
        }
        QVERIFY(intermediate >= 2);
    }
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.shell.toggleSidebar();
    QTRY_VERIFY((home = item("sidebarShortcut-home")) && home->width() == 198.);
    session.window->hide();
    session.shell.toggleSidebar();
    session.window->show();
    QTRY_VERIFY((home = item("sidebarShortcut-home")) && home->width() == 38.);
}

void DesktopPagesTest::sidebarShortcutHoverDragAcrossThemesAndScales_data()
{
    QTest::addColumn<int>("themeMode");
    QTest::addColumn<qreal>("scale");
    QTest::newRow("light-100") << int(ThemeStore::Light) << qreal(1.);
    QTest::newRow("light-125") << int(ThemeStore::Light) << qreal(1.25);
    QTest::newRow("dark-100") << int(ThemeStore::Dark) << qreal(1.);
    QTest::newRow("dark-125") << int(ThemeStore::Dark) << qreal(1.25);
}

void DesktopPagesTest::sidebarShortcutHoverDragAcrossThemesAndScales()
{
    QFETCH(int, themeMode);
    QFETCH(qreal, scale);
    Session session;
    for (const auto &name : {"home", "explore"})
        QVERIFY(session.router.registerPage({QString::fromLatin1(name),
                                             "/main/" + QString::fromLatin1(name),
                                             QUrl("qrc:/qt/qml/EchoMusic/Shell/RoutePage.qml")}));
    session.theme.setMode(ThemeStore::Mode(themeMode));
    if (scale > 1.)
        for (int step = 0; step < 5; ++step)
            session.shell.zoomIn();
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(session.settleScene());
    auto *layout = session.shell.sidebarLayout();
    const auto item = [&session](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    const auto center = [](QQuickItem *target) {
        return target->mapToScene(QPointF(80, target->height() / 2)).toPoint();
    };
    auto *home = item("sidebarShortcut-home");
    QVERIFY(home);
    QPointer<QQuickItem> retained(home);
    QTRY_COMPARE(home->width(), 198.);
    QTest::mouseMove(session.window, home->mapToScene({40, 18}).toPoint());
    QTest::qWait(150);
    QVERIFY(!item("sidebarShortcutRemove-home"));
    QVERIFY(!item("sidebarShortcutAdd"));
    QVERIFY(!item("sidebarShortcutPointer-home"));
    QCOMPARE(visual(home, "sidebarShortcutLabel")->opacity(), 1.);
    QVERIFY(session.clickItem("sidebarGroupEdit-shortcuts"));
    QPointer<QObject> popup = session.root->findChild<QObject *>("sidebarLayoutPopup");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    const auto drag = [&](const QString &key, const QString &target) {
        auto *source = item("sidebarEditorItem-" + key);
        auto *destination = item("sidebarEditorItem-" + target);
        if (!source || !destination || !session.revealItem(source) ||
            !session.revealItem(destination))
            return false;
        const auto start = center(source), end = center(destination);
        QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(session.window, start + QPoint(0, 15), 20);
        QTest::mouseMove(session.window, end, 30);
        QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, end);
        return true;
    };
    QVERIFY(drag("home", "explore"));
    QTRY_COMPARE(layout->homeRoute(), QString("explore"));
    QCOMPARE(item("sidebarShortcut-home"), retained.data());
    QVERIFY(session.clickItem("sidebarVisibility-home"));
    QTRY_COMPARE(layout->shortcuts().size(), 1);
    QVERIFY(!item("sidebarVisibility-explore")->isEnabled());
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTRY_VERIFY(popup.isNull());
    QVERIFY(session.clickItem("sidebarLayoutTrigger"));
    popup = session.root->findChild<QObject *>("sidebarLayoutPopup");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    QVERIFY(
        session.clickItem(visual(popup->property("contentItem").value<QQuickItem *>(), "tab-1")));
    QVERIFY(drag("favorites", "history"));
    QTRY_COMPARE(layout->data(layout->index(0), SidebarLayoutModel::Key).toString(),
                 QString("cloud"));
    QVERIFY(session.clickItem("sidebarVisibility-favorites"));
    QTRY_VERIFY(layout->groupItems("library", true)->rowCount() == 1);
    session.preferences.sync();
    SettingsStore saved(session.directory.filePath("preferences.ini"));
    SidebarLayoutModel restored(saved, nullptr);
    QCOMPARE(restored.homeRoute(), QString("explore"));
    QCOMPARE(restored.data(restored.index(0), SidebarLayoutModel::Key).toString(),
             QString("cloud"));
    QVERIFY(restored.data(restored.index(2), SidebarLayoutModel::Hidden).toBool());
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTRY_VERIFY(popup.isNull());
    QObject provider;
    SidebarLayoutModel::PluginEntry contribution{
        "test:rail-shape", {{"title", "Plugin menu"}, {"glyph", "puzzle"}}, false, &provider};
    contribution.invoke = [] {};
    QVERIFY(layout->registerPluginEntry(contribution));
    session.router.navigate("explore");
    session.shell.toggleSidebar();
    QTRY_COMPARE(item("sidebarPlaylistScroll")->width(), 80.);
    QTRY_VERIFY(item("sidebarMenu-test:rail-shape"));
    auto *plugin = item("sidebarMenu-test:rail-shape");
    QTest::mouseMove(session.window, plugin->mapToScene({19, 22}).toPoint());
    QTRY_VERIFY(plugin->property("hovered").toBool());
    for (const auto &name :
         {"sidebarShortcut-explore", "sidebarMenu-cloud", "sidebarMenu-test:rail-shape"}) {
        auto *row = item(name);
        QVERIFY(row);
        auto *button = row->property("activation").isValid()
                           ? row->property("activation").value<QQuickItem *>()
                           : row;
        QVERIFY(button);
        auto *surface = button->property("background").value<QQuickItem *>();
        QVERIFY(surface);
        QCOMPARE(button->size(), QSizeF(38, 44));
        QTRY_COMPARE(surface->size(), QSizeF(38, 38));
        QCOMPARE(surface->position(), QPointF(0, 3));
        if (button->property("selected").toBool() || button == plugin)
            QVERIFY(surface->property("color").value<QColor>().alpha() > 0);
    }
    const auto captures = qEnvironmentVariable("ECHO_SIDEBAR_RAIL_CAPTURE_DIR");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(session.window->grabWindow().save(captures + "/" + QTest::currentDataTag() +
                                                  "-selected-hover.png"));
    }
}

void DesktopPagesTest::sidebarShortcutHoverDragAndFocus()
{
    Session session;
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(session.settleScene());
    auto *layout = session.shell.sidebarLayout();
    const auto item = [&session](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    QVERIFY(session.clickItem("sidebarGroupEdit-shortcuts"));
    QPointer<QObject> popup = session.root->findChild<QObject *>("sidebarLayoutPopup");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    auto *home = item("sidebarEditorItem-home");
    auto *reorder = item("sidebarMenuReorder-shortcuts");
    QVERIFY(home && reorder);
    const auto start = home->mapToScene({80, 16}).toPoint();
    const auto end = item("sidebarEditorItem-explore")->mapToScene({80, 16}).toPoint();
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(session.window, start + QPoint(0, 15), 20);
    QTest::mouseMove(session.window, end, 30);
    QTRY_VERIFY(reorder->property("dragging").toBool());
    QCOMPARE(layout->homeRoute(), QString("home"));
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, end);
    QTRY_VERIFY(popup.isNull());
    QCOMPARE(layout->homeRoute(), QString("home"));
    QVERIFY(session.clickItem("sidebarGroupEdit-shortcuts"));
    popup = session.root->findChild<QObject *>("sidebarLayoutPopup");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    QPointer<QQuickItem> content =
        visual(item("sidebarEditorItem-home"), "sidebarEditorEntryContent");
    QVERIFY(content);
    QVERIFY(session.settleScene());
    if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
        session.window->requestActivate();
    QTRY_VERIFY(session.window->isActive());
    content->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(content->hasActiveFocus());
    QTest::keyClick(session.window, Qt::Key_Down, Qt::AltModifier);
    QTRY_COMPARE(layout->homeRoute(), QString("explore"));
    QTRY_VERIFY(content && content->hasActiveFocus());
    auto *remove = item("sidebarVisibility-home");
    remove->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(layout->shortcuts().size(), 1);
    QQuickItem *survivor = nullptr;
    QTRY_VERIFY(item("sidebarEditorItem-explore"));
    QTRY_VERIFY(
        (survivor = visual(item("sidebarEditorItem-explore"), "sidebarEditorEntryContent")));
    QTRY_VERIFY(survivor->hasActiveFocus());
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTRY_VERIFY(popup.isNull());
}

void DesktopPagesTest::signedOutAccountPopoverAndOddShortcutWidths()
{
    Session session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *layout = session.shell.sidebarLayout();
    QPointer<QObject> panel;
    QVERIFY(!session.root->findChild<QObject *>("sidebarAccountPopover"));
    const auto item = [&session](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    const auto capture = qEnvironmentVariable("ECHO_SIDEBAR_COMPLETE_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    // All three grid cases use the production incremental shortcut model.
    for (const int count : {2, 1, 3}) {
        layout->restoreShortcuts();
        if (count == 1)
            layout->toggleShortcut("home");
        else if (count == 3)
            layout->toggleShortcut("free-listen");
        QTRY_COMPARE(layout->shortcuts().size(), count);
        for (const auto &entry : layout->shortcuts()) {
            QQuickItem *card = nullptr;
            QTRY_VERIFY((card = item("sidebarShortcut-" + entry.toMap()["key"].toString())));
            QTRY_COMPARE(card->width(), 198.0);
        }
        QVERIFY(!item("sidebarShortcutAdd"));
    }
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                session.shell.zoomIn();
            for (const bool saved : {false, true}) {
                StoredAccounts rows;
                if (saved)
                    rows.append({900001, "保存账号", {}, {}, 1});
                SavedAccountModelTestAccess::present(session.accounts.saved, rows, {});
                auto *trigger = item("sidebarAccountTrigger");
                QVERIFY(trigger);
                QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                                  trigger->mapToScene({14, 22}).toPoint());
                QTRY_VERIFY((panel = session.root->findChild<QObject *>("sidebarAccountPopover")));
                QTRY_VERIFY(panel->property("opened").toBool());
                auto *login = item("accountLoginAction");
                auto *switchAction = item("accountSignedOutSwitchAction");
                QVERIFY(login && switchAction);
                QCOMPARE(login->height(), 32.0);
                QCOMPARE(switchAction->height(), 32.0);
                QCOMPARE(switchAction->isVisible(), saved);
                auto *content = panel->property("contentItem").value<QQuickItem *>();
                QVERIFY(content);
                QVERIFY(content->width() >= login->width());
                if (!capture.isEmpty()) {
                    session.window->update();
                    QTest::qWait(100);
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/signed-out-%1-%2-%3.png")
                                      .arg(mode == ThemeStore::Light ? "light" : "dark")
                                      .arg(zoomed ? "scaled" : "normal")
                                      .arg(saved ? "saved" : "empty")));
                }
                QVERIFY(QMetaObject::invokeMethod(panel, "close"));
                QTRY_VERIFY(panel.isNull());
            }
        }
    }
    session.shell.resetZoom();
    auto *trigger = item("sidebarAccountTrigger");
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      trigger->mapToScene({14, 22}).toPoint());
    QTRY_VERIFY((panel = session.root->findChild<QObject *>("sidebarAccountPopover")));
    QTRY_VERIFY(panel->property("opened").toBool());
    auto *login = item("accountLoginAction");
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      login->mapToScene({login->width() / 2, 16}).toPoint());
    QTRY_VERIFY(session.accounts.controller.loginOpen());
    QTRY_VERIFY(panel.isNull());
    session.accounts.controller.closeLogin();
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::remainingSettingsProductionSections()
{
    Session session;
    session.shell.setMotionEnabled(false);
    LogService logging(session.directory.filePath("logs"), 2, false, &session.preferences);
    PlaybackService playback(session.api, session.preferences, nullptr,
                             session.directory.filePath("playback.sqlite"));
    NetworkPreferences network(session.preferences, session.api);
    ShortcutService shortcuts(session.preferences, false);
    AboutService about(session.preferences, network);
    RelaunchService relaunch({}, {}, false);
    PluginRuntime plugins(session.engine, session.preferences,
                          {playback, session.theme, session.commands, session.router,
                           session.accounts.account, session.api},
                          session.directory.filePath("plugins"), true);
    SettingsDataService data(session.preferences, plugins, relaunch, network,
                             session.directory.path(), about.version());
    QVERIFY(session.create(&playback, &network, &logging, &relaunch));
    session.root->setProperty("shortcutService", QVariant::fromValue(&shortcuts));
    session.root->setProperty("aboutService", QVariant::fromValue(&about));
    session.root->setProperty("settingsDataService", QVariant::fromValue(&data));
    shortcuts.attach(session.window);
    // Native Popup Escape handling requires an active platform window;
    // rendering alone also works while the test process is in background.
    QVERIFY(Test::prepareNativeInput(session.window));
    QStringList errors;
    connect(&session.engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &warnings) {
        for (const auto &warning : warnings)
            if (warning.url().toString().contains("/Settings/"))
                errors.append(warning.toString());
    });
    session.router.navigate("settings");
    const auto captures = qEnvironmentVariable("ECHO_SETTINGS_PAGES_ARTIFACTS");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    for (bool dark : {false, true}) {
        session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        for (int zoom : {100, 125}) {
            // 每次关闭会销毁完整弹层。重开后重新获取弹层、catalog 和 section loader，
            // 不要跨迭代保留这些对象的裸指针。
            QPointer<QObject> dialog = session.root->findChild<QObject *>("settingsDialog");
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
            QVERIFY(catalog);
            auto *loader = visual(session.window->contentItem(), "settingsSectionLoader");
            QVERIFY(loader);
            session.shell.resetZoom();
            if (zoom == 125)
                for (int i = 0; i < 5; ++i)
                    session.shell.zoomIn();
            int actionCount = 0;
            for (const auto *key :
                 {"interface", "window", "playback", "player", "spatialAudio", "lyric", "shortcuts",
                  "audioDevice", "cast", "plugins", "network", "experimental", "about"}) {
                catalog->select(key);
                if (loader->property("status").toInt() == 2) // Loader.Loading
                    QVERIFY2(!loader->isVisible(),
                             "Partially constructed settings must stay hidden");
                QTRY_COMPARE(loader->property("source").toUrl(), catalog->source());
                QTRY_COMPARE(loader->property("status").toInt(), 1); // Loader.Ready
                auto *section = loader->property("item").value<QQuickItem *>();
                QVERIFY(section);
                if (QString::fromLatin1(key) == "shortcuts") {
                    session.theme.setMotionEnabled(true);
                    session.window->update();
                    QTest::qWait(16);
                    auto *first = visual(section, "settingsShortcutLocal0");
                    auto *last = visual(section, "settingsShortcutLocal" +
                                                     QString::number(shortcuts.rowCount() - 1));
                    QVERIFY(first && last);
                    const auto firstBounds = first->mapRectToScene(first->boundingRect());
                    const auto lastBounds = last->mapRectToScene(last->boundingRect());
                    if (!captures.isEmpty())
                        QVERIFY(session.window->grabWindow().save(
                            captures + QString("/shortcut-first-frame-%1-%2.png")
                                           .arg(dark ? "dark" : "light")
                                           .arg(zoom)));
                    QTest::qWait(220);
                    QCOMPARE(first->mapRectToScene(first->boundingRect()), firstBounds);
                    QCOMPARE(last->mapRectToScene(last->boundingRect()), lastBounds);
                    QCOMPARE(section->opacity(), 1.0);
                    session.theme.setMotionEnabled(false);
                }
                QTest::qWait(50);
                // Walk real instantiated controls, including content below the
                // scroll viewport. Check allocated geometry after layout so a
                // row override/shrink cannot pass on implicit size alone.
                QList<QQuickItem *> pending{section};
                while (!pending.isEmpty()) {
                    auto *item = pending.takeLast();
                    pending.append(item->childItems());
                    if (item->property("heading").isValid() && item->property("glyph").isValid()) {
                        const auto glyph = item->property("glyph").toString();
                        QVERIFY2(!EchoIconSource::iconResourcePath(glyph).isEmpty(),
                                 qPrintable(item->property("heading").toString() + ": " + glyph));
                        if (item->isVisible()) {
                            auto *icon = visual(item, "settingsSectionIcon");
                            QVERIFY(icon);
                            QTRY_COMPARE(icon->property("status").toInt(), 1); // Image.Ready
                            if (!captures.isEmpty() && glyph == "device-desktop") {
                                QVERIFY(session.revealItem(icon));
                                QVERIFY(session.window->grabWindow().save(
                                    captures + QString("/desktop-heading-%1-%2.png")
                                                   .arg(dark ? "dark" : "light")
                                                   .arg(zoom)));
                            }
                        }
                    }
                    if (!item->isVisible())
                        continue;
                    bool action = false;
                    for (auto *meta = item->metaObject(); meta; meta = meta->superClass()) {
                        const QByteArray name(meta->className());
                        action |= name == "EchoSoftButton" || name.startsWith("EchoSoftButton_") ||
                                  name == "EchoButton" || name.startsWith("EchoButton_");
                    }
                    if (!action)
                        continue;
                    ++actionCount;
                    const auto context = QString("%1 / %2: %3px")
                                             .arg(key, item->property("text").toString())
                                             .arg(item->height());
                    QVERIFY2(qAbs(item->height() - 36) < .01, qPrintable(context));
                    const auto sceneHeight = item->mapRectToScene(item->boundingRect()).height();
                    QVERIFY2(qAbs(sceneHeight - 36 * session.shell.uiScale()) < .05,
                             qPrintable(context));
                }
                if (!captures.isEmpty()) {
                    const auto pixels = session.window->grabWindow();
                    QVERIFY(!pixels.isNull());
                    QVERIFY(pixels.save(
                        captures +
                        QString("/%1-%2-%3.png").arg(key).arg(dark ? "dark" : "light").arg(zoom)));
                }
            }
            QVERIFY(actionCount >= 25);
            auto *changelog = visual(session.window->contentItem(), "settingsChangelog");
            QVERIFY(changelog);
            QMetaObject::invokeMethod(changelog, "clicked");
            QPointer<QObject> changelogDialog =
                session.root->findChild<QObject *>("settingsChangelogDialog");
            QVERIFY(changelogDialog);
            QTRY_VERIFY(changelogDialog->property("opened").toBool());
            QVERIFY(visual(session.window->contentItem(), "settingsChangelogText"));
            if (!captures.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    captures +
                    QString("/changelog-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom)));
            QVERIFY(Test::prepareNativeInput(session.window));
            QTest::keyClick(session.window, Qt::Key_Escape);
            QTRY_VERIFY(!changelogDialog || !changelogDialog->property("visible").toBool());
            QVERIFY2(dialog->property("opened").toBool(),
                     "Closing changelog must preserve settings");
            auto *declaration = visual(session.window->contentItem(), "settingsDisclaimer");
            QVERIFY(declaration);
            QMetaObject::invokeMethod(declaration, "clicked");
            QObject *disclaimerDialog = nullptr;
            QTRY_VERIFY((disclaimerDialog =
                             session.root->findChild<QObject *>("settingsDisclaimerDialog")) &&
                        disclaimerDialog->property("opened").toBool());
            if (!captures.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    captures +
                    QString("/disclaimer-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom)));
            QVERIFY(Test::prepareNativeInput(session.window));
            QTest::keyClick(session.window, Qt::Key_Escape);
            QTRY_VERIFY([&] {
                const auto *disclaimer =
                    session.root->findChild<QObject *>("settingsDisclaimerDialog");
                return disclaimer == nullptr || !disclaimer->property("visible").toBool();
            }());
            QVERIFY2(dialog->property("opened").toBool(),
                     "Closing disclaimer must preserve settings");
            catalog->select("experimental");
            QVERIFY(session.settingsSectionReady());
            QTRY_VERIFY(visual(session.window->contentItem(), "settingsCreateBackup"));
            QMetaObject::invokeMethod(visual(session.window->contentItem(), "settingsCreateBackup"),
                                      "clicked");
            QObject *backupDialog = nullptr;
            QTRY_VERIFY(
                (backupDialog = session.root->findChild<QObject *>("settingsBackupExportDialog")) &&
                backupDialog->property("opened").toBool());
            if (!captures.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    captures +
                    QString("/backup-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom)));
            QVERIFY(Test::prepareNativeInput(session.window));
            QTest::keyClick(session.window, Qt::Key_Escape);
            QMetaObject::invokeMethod(dialog, "close");
            QTRY_VERIFY(!dialog || !dialog->property("visible").toBool());
            QVERIFY(session.commands.invokePlayerCommand(ShellController::Cast));
            QObject *castPopup = nullptr;
            QTRY_VERIFY((castPopup = session.root->findChild<QObject *>("playbackCastPopup")) &&
                        castPopup->property("opened").toBool());
            QVERIFY(playback.cast()->browsing());
            if (!captures.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    captures +
                    QString("/cast-popup-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom)));
            auto *castSettings = visual(session.window->contentItem(), "playbackCastSettings");
            QVERIFY(castSettings);
            QMetaObject::invokeMethod(castSettings, "clicked");
            // 弹层按需创建：settingsDialog 关闭后已释放，重新获取实例。
            QObject *reopened = nullptr;
            QTRY_VERIFY((reopened = session.root->findChild<QObject *>("settingsDialog")) &&
                        reopened->property("opened").toBool());
            auto *reopenedCatalog = reopened->property("catalog").value<SettingsCatalog *>();
            QVERIFY(reopenedCatalog);
            QTRY_COMPARE(reopenedCatalog->current(), QString("cast"));
            QTRY_VERIFY(visual(session.window->contentItem(), "settingsCastEnabled"));
            auto *reopenedLoader = visual(session.window->contentItem(), "settingsSectionLoader");
            QVERIFY(reopenedLoader);
            QTRY_COMPARE(reopenedLoader->property("status").toInt(), 1); // Loader.Ready
        }
    }
    QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
    about.shutdown();
    data.shutdown();
    shortcuts.shutdown();
    session.root.reset();
    session.window = nullptr;
    QSignalSpy pluginClosed(&plugins, &PluginRuntime::closed);
    plugins.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(pluginClosed.size(), 1, 15000);
    QSignalSpy playbackClosed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(playbackClosed.size(), 1, 15000);
}

void DesktopPagesTest::settingsFilterAndUnsupportedProviderNeverLoadStub()
{
    SettingsCatalog catalog;
    QAbstractItemModelTester tester(&catalog,
                                    QAbstractItemModelTester::FailureReportingMode::QtTest);
    QCOMPARE(catalog.rowCount(), 13);
    catalog.setFilter(" 字 体 ");
    QVERIFY(catalog.rowCount() > 0);
    QCOMPARE(catalog.current(), QString("interface"));
    catalog.setFilter("音效");
    QCOMPARE(catalog.rowCount(), 0);
    QVERIFY(catalog.source().isEmpty());
    catalog.select("spatialAudio");
    QVERIFY(catalog.source().isEmpty());
    // Check exact setting labels and aliases; generic proxy/log matches
    // do not cover the full settings search.
    for (const auto &keyword : {"proxyRules", "bypass", "代理密码", "播放器网络超时"}) {
        catalog.setFilter(QString::fromUtf8(keyword));
        QCOMPARE(catalog.rowCount(), 1);
        QCOMPARE(catalog.current(), QString("network"));
        QVERIFY(!catalog.source().isEmpty());
    }
    catalog.setFilter("在线插件源");
    QCOMPARE(catalog.rowCount(), 2); // Source lists this in plugins and network.
    QCOMPARE(catalog.current(), QString("plugins"));
    catalog.select("network");
    QCOMPARE(catalog.current(), QString("network"));
    for (const auto &keyword : {"API 响应体日志", "临时诊断日志", "诊断并重启"}) {
        catalog.setFilter(QString::fromUtf8(keyword));
        QCOMPARE(catalog.rowCount(), 1);
        QCOMPARE(catalog.current(), QString("experimental"));
    }
    catalog.setFilter("全屏按钮");
#ifdef Q_OS_MACOS
    QCOMPARE(catalog.rowCount(), 0);
#else
    QCOMPARE(catalog.current(), QString("interface"));
#endif
    catalog.setFilter("not-a-real-setting");
    QCOMPARE(catalog.rowCount(), 0);
    catalog.reset();
    QCOMPARE(catalog.current(), QString("interface"));
}

void DesktopPagesTest::globalFontUsesInstalledFamilyAndRestoresPreference()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore preferences(directory.filePath("font.ini"));
    ThemeStore theme(preferences);
    const auto family = QFontDatabase::families().value(0);
    QVERIFY(!family.isEmpty());
    QSignalSpy changed(&theme, &ThemeStore::fontChanged);
    theme.setGlobalFont(family);
    QCOMPARE(theme.globalFont(), family);
    QCOMPARE(theme.applicationFont().families().first(), family);
    QTRY_VERIFY(!changed.isEmpty());
    theme.setGlobalFont("no-such-installed-family");
    QCOMPARE(theme.globalFont(), family);
    preferences.sync();
    EchoMusic::SettingsStore reopened(directory.filePath("font.ini"));
    ThemeStore restored(reopened);
    QCOMPARE(restored.globalFont(), family);
    restored.setGlobalFont("system-ui");
}

void DesktopPagesTest::productionProfileSettingsAndSidebarOverlays()
{
    Session session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_VERIFY(visual(session.window->contentItem(), "profilePage"));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    const auto profile =
        AccountServiceTestAccess::profileRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, profile,
        R"({"id":900001,"nickname":"Qt 测试账号","avatar_url":"","biography":"正式个人中心组件的领域呈现测试","grade":5,"gender":1,"province":"上海","city":"上海","visitors":9,"registered_at_seconds":1700000000,"listening_minutes":14409,"friends":0,"follows":5,"fans":1})");
    const auto grade =
        AccountServiceTestAccess::gradeRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, grade,
        R"({"user_id":900001,"grade":5,"listening_seconds":864577,"current_points":17120,"next_grade_points":20000,"next_grade":6})");
    const auto membership =
        AccountServiceTestAccess::vipRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, membership,
        R"({"user_id":900001,"user_type_code":0,"vip_type_code":0,"products":[{"active":true,"business":"concept","product":"svip","expires_at":"2030-01-02T03:04:05"}]})");
    session.router.invalidateAccount();
    session.router.navigate("profile");
    QTRY_VERIFY(visual(session.window->contentItem(), "profileSwitchAccount"));
    QPointer<QQuickItem> profilePage;
    QTRY_VERIFY((profilePage = visual(session.window->contentItem(), "profilePage")) &&
                profilePage->property("pageActive").toBool());
    QVERIFY(!profilePage->findChild<QObject *>("profileEditorDialog"));
    QVERIFY(!profilePage->findChild<QObject *>("profileSocialDrawer"));
    QVERIFY(!profilePage->findChild<QObject *>("profileDeviceDialog"));
    QPointer<QObject> gradeDialog;
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                session.shell.zoomIn();
            QTRY_VERIFY(([&] {
                auto *owner = profilePage->findChild<QObject *>("profileGradeDialogOwner");
                return owner && owner->property("available").toBool();
            })());
            gradeDialog =
                session.openOwnedPopup("profileGradeDialogOwner", {{"currentSection", 1}});
            QVERIFY(gradeDialog);
            QTRY_VERIFY(gradeDialog->property("opened").toBool());
            QQuickItem *card = nullptr, *outline = nullptr, *planet = nullptr, *track = nullptr,
                       *refresh = nullptr, *close = nullptr;
            // The route and its nested popup can still be incubating when an
            // early named child first appears. Check the completed production
            // controls, rather than relying on that child's creation order.
            QTRY_VERIFY2(
                ([&] {
                    card = visual(session.window->contentItem(), "profileGradeCard");
                    outline = visual(session.window->contentItem(), "profileGradeCardOutline");
                    planet = visual(session.window->contentItem(), "profileGradePlanet");
                    track = visual(session.window->contentItem(), "profileGradeTrack");
                    refresh = visual(session.window->contentItem(), "profileGradeRefresh");
                    close = gradeDialog->property("closeButton").value<QQuickItem *>();
                    return card && outline && planet && track && refresh && close;
                })(),
                qPrintable(QString("card=%1 outline=%2 planet=%3 track=%4 refresh=%5 close=%6")
                               .arg(bool(card))
                               .arg(bool(outline))
                               .arg(bool(planet))
                               .arg(bool(track))
                               .arg(bool(refresh))
                               .arg(bool(close))));
            QTRY_VERIFY(card->height() >= 176);
            QCOMPARE(outline->size(), card->size());
            // The outline paints through the pixel-snapped frame now; assert
            // its solid stroke and themed translucent color instead of the
            // Rectangle border the frame replaced.
            QCOMPARE(outline->property("solid").toBool(), true);
            const auto border = outline->property("strokeColor").value<QColor>();
            QVERIFY(qAbs(border.alphaF() - 0.72) < 0.01);
            QTRY_COMPARE(track->height(), 5.0);
            const auto refreshBackground = refresh->property("background").value<QQuickItem *>();
            QVERIFY(refreshBackground);
            QCOMPARE(QQmlProperty(refreshBackground, "border.width").read().toReal(), 0.0);
            QCOMPARE(close->size(), QSizeF(32, 32));
            const auto scale = session.shell.uiScale();
            const auto edge = close->mapToScene(QPointF(close->width(), 0));
            QTRY_VERIFY(qAbs(edge.x() - (gradeDialog->property("x").toReal() +
                                         (gradeDialog->property("width").toReal() - 24) * scale)) <
                        1);
            QVERIFY(qAbs(edge.y() - (gradeDialog->property("y").toReal() +
                                     gradeDialog->property("topPadding").toReal() * scale)) < 1);
            QTRY_VERIFY(qAbs(planet->x() + planet->width() - planet->parentItem()->width()) < 1);
            const auto captureDir = qEnvironmentVariable("ECHO_DESKTOP_PAGES_CAPTURE_DIR");
            if (!captureDir.isEmpty()) {
                QVERIFY(QDir().mkpath(captureDir));
                QVERIFY(session.window->grabWindow().save(
                    captureDir + QString("/grade-%1-%2.png")
                                     .arg(mode == ThemeStore::Light ? "light" : "dark")
                                     .arg(zoomed ? "125" : "100")));
            }
            QVERIFY(Test::prepareNativeInput(session.window));
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                              close->mapToScene(QPointF(16, 16)).toPoint());
            QTRY_VERIFY(gradeDialog.isNull());
        }
    }
    session.shell.resetZoom();
    auto editor = session.openOwnedPopup("profileEditorDialogOwner");
    QVERIFY(editor);
    QTRY_VERIFY(editor->property("opened").toBool());
    QCOMPARE(editor->property("draftName").toString(), session.accounts.account.nickname());
    auto *birthday = visual(session.window->contentItem(), "profileEditBirthday");
    QVERIFY(birthday);
    QVERIFY(birthday->property("value").toString().isEmpty());
    QSignalSpy picked(birthday, SIGNAL(picked(QString)));
    auto *year = birthday->findChild<QQuickItem *>("dateYear");
    QVERIFY(year);
    year->forceActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(year, "editingFinished"));
    QCOMPARE(picked.size(), 0); // Focusing an empty birthday must not write today.
    const auto capture = qEnvironmentVariable("ECHO_DESKTOP_PAGES_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QDir().mkpath(capture);
        session.window->update();
        QTest::qWait(120);
        QVERIFY(session.window->grabWindow().save(capture + "/profile-editor.png"));
    }
    QVERIFY(QMetaObject::invokeMethod(editor, "close"));
    QTRY_VERIFY(editor.isNull());
    const auto friends = ProfileServiceTestAccess::socialRequest(session.profile, session.api, 0);
    ProfileServiceTestAccess::complete(session.profile, friends, socialRows(1000));
    auto social = session.openOwnedPopup("profileSocialDrawerOwner");
    QVERIFY(social);
    QTRY_VERIFY(social->property("opened").toBool());
    auto *socialHeader = visual(session.window->contentItem(), "profileSocialHeader");
    QVERIFY(socialHeader);
    QTRY_VERIFY(socialHeader->width() >= social->property("width").toReal());
    auto *socialClose = visual(session.window->contentItem(), "profileSocialClose");
    QVERIFY(socialClose);
    QTRY_VERIFY(qAbs(socialClose->mapToItem(socialHeader, QPointF(socialClose->width(), 0)).x() -
                     (socialHeader->width() - 24)) < 1);
    QPointer<QQuickItem> list = visual(session.window->contentItem(), "profileSocialList");
    QVERIFY(list);
    QTRY_VERIFY(visualCount(list, "profileSocialRow") > 0);
    QVERIFY(visualCount(list, "profileSocialRow") < 40);
    QCOMPARE(list->property("count").toInt(), 1000);
    QTRY_COMPARE(visualAll(list, "userIdentityBadge").size(), 3);
    auto *socialAvatar = visual(list, "socialAccountAvatar");
    QVERIFY(socialAvatar);
    QVERIFY(!socialAvatar->property("identityIcon").toUrl().isEmpty());
    if (!capture.isEmpty()) {
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(capture + "/profile-social-identities.png"));
    }
    list->setProperty("contentY", list->property("contentHeight").toReal() - list->height());
    QTest::qWait(60);
    QVERIFY(visualCount(list, "profileSocialRow") < 40);
    auto *reusedCard = visual(list, "profileSocialCard");
    QVERIFY(reusedCard);
    QCOMPARE(reusedCard->x(), 12.);
    QCOMPARE(reusedCard->width(), list->width() - 24.);
    // Retained/pooled delegates are allowed to keep display metadata. They
    // must not keep image work active or leak the first row into reused rows.
    int activeRows = 0;
    for (auto *row : visualAll(list, "profileSocialRow")) {
        auto *reusedAvatar = visual(row, "socialAccountAvatar");
        QVERIFY(reusedAvatar);
        auto *mark = reusedAvatar->findChild<QQuickItem *>("avatarIdentityMark");
        QVERIFY(mark);
        if (row->property("resourceActive").toBool()) {
            ++activeRows;
            QVERIFY(reusedAvatar->property("identityIcon").toUrl().isEmpty());
            QCOMPARE(visualAll(row, "userIdentityBadge").size(), 0);
        } else {
            QTRY_VERIFY(mark->property("source").toUrl().isEmpty());
        }
    }
    QVERIFY(activeRows > 0);
    if (!capture.isEmpty()) {
        // Earlier grade captures finish in dark mode. Explicitly select
        // light here so the two social captures cover distinct palettes.
        session.theme.setMode(ThemeStore::Light);
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(capture + "/profile-social.png"));
        session.theme.setMode(ThemeStore::Dark);
        QTest::qWait(120);
        QVERIFY(session.window->grabWindow().save(capture + "/profile-social-dark.png"));
        session.theme.setMode(ThemeStore::Light);
    }
    QVERIFY(QMetaObject::invokeMethod(social, "close"));
    QTRY_VERIFY(social.isNull());
    QTRY_VERIFY(list.isNull());
    auto devices = session.openOwnedPopup("profileDeviceDialogOwner");
    QVERIFY(devices);
    const auto deviceRead = ProfileServiceTestAccess::deviceRequest(session.profile, session.api);
    ProfileServiceTestAccess::complete(
        session.profile, deviceRead,
        R"([{"id":"domain-local","model":"设备 A","platform":"Android","location":"中国,上海","login_type":6,"active_at_seconds":1700000000,"new_at_seconds":1700000000,"current":true},{"id":"domain-other","model":"设备 B","platform":"Android","location":"中国,北京","login_type":1,"active_at_seconds":1690000000,"new_at_seconds":1680000000,"current":false}])");
    QTRY_VERIFY(devices->property("opened").toBool());
    QTRY_COMPARE(visualCount(session.window->contentItem(), "profileDeviceRow"), 2);
    auto *deviceList = visual(session.window->contentItem(), "profileDeviceList");
    QVERIFY(deviceList);
    QTRY_VERIFY(deviceList->height() >= 160);
    if (!capture.isEmpty()) {
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(capture + "/profile-devices.png"));
    }
    QVERIFY(QMetaObject::invokeMethod(devices, "close"));
    QTRY_VERIFY(devices.isNull());
    auto preferences = session.openOwnedPopup("listeningPreferencesDialogOwner");
    QVERIFY(preferences);
    auto &preferenceService = *session.profile.preferences();
    const auto prefRead = ListeningPreferencesTestAccess::read(preferenceService, session.api);
    ListeningPreferencesTestAccess::complete(preferenceService, prefRead, preferencesDomain());
    preferenceService.setStrength("L1", 20);
    QTRY_VERIFY(preferences->property("opened").toBool());
    QCOMPARE(preferences->property("width").toReal(), 640.);
    auto *preferenceScroll = visual(session.window->contentItem(), "listeningPreferencesScroll");
    QVERIFY(preferenceScroll);
    QTRY_VERIFY(preferenceScroll->height() > 350);
    auto *strength = visual(session.window->contentItem(), "preferenceStrengthL1");
    QVERIFY(strength);
    QVERIFY(strength->width() > 150);
    QVERIFY(strength->isEnabled());
    QPointer<QQuickItem> heldStrength(strength);
    preferenceService.setStrength("L1", 40);
    QTest::qWait(20);
    QVERIFY(heldStrength);
    QCOMPARE(visual(session.window->contentItem(), "preferenceStrengthL1"), strength);
    const auto first =
        strength->mapToScene(QPointF(strength->width() * 0.25, strength->height() / 2)).toPoint();
    const auto second =
        strength->mapToScene(QPointF(strength->width() * 0.75, strength->height() / 2)).toPoint();
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, first);
    QTest::mouseMove(session.window, second, 20);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, second);
    QVERIFY(heldStrength);
    if (!capture.isEmpty()) {
        QTest::qWait(100);
        QVERIFY(session.window->grabWindow().save(capture + "/listening-preferences.png"));
        session.theme.setMode(ThemeStore::Dark);
        QTest::qWait(120);
        QVERIFY(session.window->grabWindow().save(capture + "/listening-preferences-dark.png"));
        // Exercise the bounded option grid in both palettes. Widths select
        // five, three and two columns without resizing the application.
        preferences->setProperty("moreExpanded", true);
        preferenceService.toggleLanguage("19");
        preferenceService.toggleLanguage("22");
        preferenceService.toggleStyle("2");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const auto width : {640., 520., 400.}) {
                preferences->setProperty("width", width);
                for (int tab = 0; tab < 2; ++tab) {
                    preferences->setProperty("moreTab", tab);
                    QTest::qWait(100);
                    preferenceScroll->setProperty(
                        "contentY", preferenceScroll->property("contentHeight").toReal() -
                                        preferenceScroll->height());
                    QTest::qWait(150);
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/preference-options-%1-%2-%3.png")
                                      .arg(tab == 0 ? "languages" : "styles")
                                      .arg(mode == ThemeStore::Light ? "light" : "dark")
                                      .arg(width)));
                }
            }
        }
        preferenceService.toggleLanguage("19");
        preferenceService.toggleLanguage("22");
        preferenceService.toggleStyle("2");
        preferences->setProperty("width", 640.);
        preferences->setProperty("moreExpanded", false);
        preferences->setProperty("moreTab", 0);
        preferenceScroll->setProperty("contentY", 0.);
        session.theme.setMode(ThemeStore::Light);
    }
    QVERIFY(strength->property("value").toDouble() > 65);
    // The managed dismissal waits for a real outside press whose dimmer hit
    // the guard rechecks after the press; offscreen delivers the press without
    // that hit, so drive the same attemptClose flow directly there.
    if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
        QVERIFY(QMetaObject::invokeMethod(preferences, "attemptClose"));
    else
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    QPointer<QObject> discard;
    QTRY_VERIFY((discard = preferences->findChild<QObject *>("listeningDiscardConfirm")));
    QTRY_VERIFY(discard->property("opened").toBool());
    QVERIFY(preferences->property("visible").toBool());
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_VERIFY(discard->property("activeFocus").toBool());
    QTest::keyClick(session.window, Qt::Key_Escape);
    QTRY_VERIFY(discard.isNull());
    preferenceService.discard();
    QVERIFY(QMetaObject::invokeMethod(preferences, "attemptClose"));
    QTRY_VERIFY(preferences.isNull());
    session.router.navigate("settings");
    QPointer<QObject> dialog;
    QTRY_VERIFY((dialog = session.root->findChild<QObject *>("settingsDialog")));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    QTRY_VERIFY(visual(session.window->contentItem(), "settingsDefaultSearch"));
    const auto parent = dialog->property("parent").value<QQuickItem *>();
    QVERIFY(parent);
    QCOMPARE(dialog->property("width").toReal(),
             qMin(820.0, parent->width() - (parent->width() <= 640 ? 16 : 48)));
    QCOMPARE(dialog->property("height").toReal(),
             qMin(620.0, parent->height() - (parent->width() <= 640 ? 32 : 96)));
    catalog->select("interface");
    QTRY_VERIFY(visual(session.window->contentItem(), "settingsGlobalFont"));
    // Search recommendations now belong to the same interface section.
    QTRY_VERIFY(visual(session.window->contentItem(), "settingsDefaultSearch"));
    catalog->select("experimental");
    catalog->setFilter("no-such-option");
    QTRY_VERIFY(!visual(session.window->contentItem(), "settingsGlobalFont"));
    QTRY_VERIFY(!visual(session.window->contentItem(), "settingsDefaultSearch"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    session.router.navigate("settings");
    QTRY_VERIFY((dialog = session.root->findChild<QObject *>("settingsDialog")));
    QTRY_VERIFY(dialog->property("opened").toBool());
    catalog = dialog->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    QTRY_COMPARE(catalog->current(), QString("interface"));
    QTRY_VERIFY(visual(session.window->contentItem(), "settingsDefaultSearch"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    auto layout = session.openOwnedPopup("sidebarLayoutPopupOwner");
    QVERIFY(layout);
    QTRY_VERIFY(layout->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(layout, "close"));
    QTRY_VERIFY(layout.isNull());
    session.theme.setMode(ThemeStore::Dark);
    const auto directory = qEnvironmentVariable("ECHO_DESKTOP_PAGES_CAPTURE_DIR");
    if (!directory.isEmpty()) {
        QDir().mkpath(directory);
        session.window->resize(1150, 800);
        session.window->update();
        QTest::qWait(200);
        QVERIFY(session.window->grabWindow().save(directory + "/profile-dark.png"));
        // Cached route pages are visually parented by RouteHost, while the
        // QObject owner belongs to the route loader rather than Main.qml.
        auto *profilePage = visual(session.window->contentItem(), "profilePage");
        QVERIFY(profilePage);
        gradeDialog = session.openOwnedPopup("profileGradeDialogOwner", {{"currentSection", 1}});
        QVERIFY(gradeDialog);
        QTRY_VERIFY(gradeDialog->property("opened").toBool());
        auto *planet = visual(session.window->contentItem(), "profileGradePlanet");
        QVERIFY(planet);
        // The hero uses space-between; SVG intrinsic dimensions must not
        // leave the illustration beside the level label.
        QTRY_VERIFY(qAbs(planet->x() + planet->width() - planet->parentItem()->width()) < 1);
        QTest::qWait(100);
        QVERIFY(session.window->grabWindow().save(directory + "/grade-dark.png"));
        QVERIFY(QMetaObject::invokeMethod(gradeDialog, "close"));
        QTRY_VERIFY(gradeDialog.isNull());
        session.router.navigate("settings");
        QTRY_VERIFY((dialog = session.root->findChild<QObject *>("settingsDialog")));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(visual(session.window->contentItem(), "settingsDefaultSearch"));
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(directory + "/settings-dark.png"));
        session.theme.setMode(ThemeStore::Light);
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(directory + "/settings-light.png"));
    }
    QCOMPARE(warnings.size(), 0);
}
