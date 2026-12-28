#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "PluginCardRowModel.h"
#include "PluginGridModel.h"
#include "../DelegateInstances.h"
#include <QImage>
#include <QFont>
#include <QAccessible>
#include "SessionDatabase.h"

void PluginRuntimeTest::safeModeSwitch()
{
    Host host;
    host.shell.attachPlayback(host.playback);
    host.shell.attachTheme(host.theme);
    connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
            host.runtime.permissions(), [&host](const QString &id, const QVariantMap &) {
                host.runtime.permissions()->decide(id, false);
            });
    // Opt in to profiling trusted packages without importing the original
    // profile, permissions, preferences or plugin data.
    auto ids = qEnvironmentVariable("ECHO_SAFE_MODE_PACKAGES").split(',', Qt::SkipEmptyParts);
    const bool profile = !ids.isEmpty();
    const auto base = qEnvironmentVariable("ECHO_UI_DISCOVERY_PACKAGES");
    if (profile)
        QVERIFY(!base.isEmpty());
    else
        for (int i = 0; i < 11; ++i)
            ids.append("switch-" + QString::number(i));
    for (const auto &id : ids) {
        QVERIFY(PluginPaths::validId(id));
        const auto path =
            profile ? base + "/" + id
                    : pluginPackage(host.temporary.path(), id, "export function activate(c){}");
        host.runtime.importDirectory(path);
        QTRY_VERIFY(!host.runtime.loading());
        QTRY_COMPARE(host.runtime.state(host.runtime.installationForId(id)), PluginRuntime::Active);
    }
    TaskCenterModel tasks;
    PluginManager manager(host.runtime, host.settings);
    manager.m_loaded = manager.m_catalogComplete = true;
    manager.attachTasks(tasks);
    const auto sourceId = manager.m_sources.first().toMap().value("id");
    for (const auto &id : ids)
        manager.m_entries.append(QVariantMap{{"key", id},
                                             {"id", id},
                                             {"sourceId", sourceId},
                                             {"name", id},
                                             {"version", "1.0.0"},
                                             {"compatible", true}});
    manager.rebuild();
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/plugins.qml"),
                              {"view"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management"));
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
Window { id:win; required property PluginManager manager; required property RouteController router
 required property ShellSettings settings; width:960; height:820; visible:true; color:Theme.main
 PluginManagementPage { anchors.fill:parent; manager:win.manager; router:win.router; context:win.router.current; settings:win.settings }
})",
                      QUrl());
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)},
         {"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    QPointer<QQuickItem> toggle = visual(window->contentItem(), "pluginSafeMode");
    QVERIFY(toggle);
    const auto cardName = "pluginCard-" + ids.last();
    QTRY_VERIFY(visual(window->contentItem(), cardName));
    QPointer<QQuickItem> card = visual(window->contentItem(), cardName);
    QSignalSpy rebuilds(&manager, &PluginManager::changed);
    QSignalSpy counts(&host.runtime, &PluginRuntime::countsChanged);
    QSignalSpy resets(manager.installed(), &QAbstractItemModel::modelReset);
    if (profile)
        QTest::qWait(120);
    for (int i = 0; i < (profile ? 8 : 2); ++i) {
        const bool enabled = i % 2 == 0;
        QTRY_VERIFY(toggle && toggle->isEnabled());
        const auto center = toggle->mapToScene(toggle->boundingRect().center()).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, center);
        QElapsedTimer timer;
        qint64 last = 0, worst = 0;
        auto tick = [&] {
            const auto now = timer.nsecsElapsed();
            worst = qMax(worst, now - last);
            last = now;
        };
        QTimer pulse;
        connect(&pulse, &QTimer::timeout, &pulse, tick);
        timer.start();
        if (profile)
            pulse.start(1);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, center);
        const auto click = timer.nsecsElapsed();
        tick();
        QCOMPARE(host.runtime.safeMode(), enabled);
        if (profile) {
            while (host.runtime.loading() && timer.elapsed() < 5000)
                QTest::qWait(1);
            tick();
            const auto settled = timer.nsecsElapsed();
            QTest::qWait(80);
            qInfo() << "SWITCH" << enabled << "click" << click / 1e6 << "settled" << settled / 1e6
                    << "max gap" << worst / 1e6 << "rebuilds" << rebuilds.count();
        }
        QTRY_VERIFY(!host.runtime.loading());
        QCOMPARE(rebuilds.count(), 0);
        QCOMPARE(counts.count(), 0);
        QCOMPARE(resets.count(), 0);
        QVERIFY(card && card == visual(window->contentItem(), cardName));
        QCOMPARE(card->property("record").toMap().value("active").toBool(), !enabled);
        for (const auto &id : ids) {
            const auto key = host.runtime.installationForId(id);
            QCOMPARE(host.runtime.state(key),
                     enabled ? PluginRuntime::Disabled : PluginRuntime::Active);
            QVERIFY(host.runtime.record(key).value("enabled").toBool());
        }
    }
    root.reset();
    manager.shutdown();
}

void PluginRuntimeTest::pluginCatalogRecyclingRetainsScrollGeometry_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<double>("scale");
    QTest::addColumn<bool>("dark");
    QTest::newRow("light-three-columns") << 1000 << 1. << false;
    QTest::newRow("dark-two-columns-scaled") << 1000 << 1.25 << true;
    QTest::newRow("light-one-column") << 620 << 1. << false;
    QTest::newRow("dark-one-column-scaled") << 760 << 1.25 << true;
}

void PluginRuntimeTest::pluginCatalogRecyclingRetainsScrollGeometry()
{
    QFETCH(int, width);
    QFETCH(double, scale);
    QFETCH(bool, dark);
    int requests = 0;
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                socket->setProperty("request",
                                    socket->property("request").toByteArray() + socket->readAll());
                if (socket->property("answered").toBool() ||
                    !socket->property("request").toByteArray().contains("\r\n\r\n"))
                    return;
                socket->setProperty("answered", true);
                ++requests;
                socket->write("HTTP/1.1 429 Too Many Requests\r\nContent-Length: 7\r\n"
                              "Connection: close\r\n\r\nlimited");
                socket->disconnectFromHost();
            });
        }
    });
    Host host;
    host.theme.setMotionEnabled(false);
    host.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    PluginManager manager(host.runtime, host.settings);
    manager.m_loaded = manager.m_catalogComplete = true;
    const auto sourceId = manager.m_sources.first().toMap().value("id");
    constexpr int catalogSize = 1000;
    for (int i = 0; i < catalogSize; ++i) {
        const auto id = "scroll-" + QString::number(i);
        manager.m_entries.append(QVariantMap{
            {"key", id},
            {"id", id},
            {"name", "插件 " + id},
            {"version", "1.0.0"},
            {"author", "作者"},
            {"compatible", true},
            {"sourceId", sourceId},
            {"description", "图标失败后继续滚动，异步创建和复用仍须保持滚动范围稳定。"},
            {"tags", i % 3 ? QStringList{"播放页", "歌词", "皮肤", "Folia"} : QStringList{}},
            {"iconUrl",
             QUrl(QString("http://127.0.0.1:%1/%2.svg").arg(server.serverPort()).arg(i))}});
    }
    manager.rebuild();
    host.router.registerPage({"plugin-management",
                              "/plugins",
                              QUrl("qrc:/plugins.qml"),
                              {"view"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    Test::DelegateInstances instances(
        [](const QString &name) { return name.startsWith("pluginCard-scroll-"); });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 property real uiScale: 1
 width: 1000; height: 620; visible: true; color: Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale
  scale: win.uiScale; transformOrigin: Item.TopLeft
  Loader {
   anchors.fill: parent; asynchronous: true
   sourceComponent: PluginManagementPage {
    manager: win.manager; router: win.router; context: win.router.current; settings: win.settings
   }
  }
 }
})",
                      QUrl("qrc:/plugin-scroll-failure-test.qml"));
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)},
         {"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)},
         {"width", width},
         {"uiScale", scale}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    instances.watch(window->contentItem());
    QVERIFY(Test::prepareNativeInput(window));
    QQuickItem *list = nullptr;
    QTRY_VERIFY((list = visual(window->contentItem(), "pluginCardList")));
    QTRY_VERIFY(visual(list, "pluginCard-scroll-0"));
    QTRY_VERIFY(list->height() > 0 && list->property("contentHeight").toDouble() > list->height());
    const auto initialCreated = instances.created();
    QVERIFY(initialCreated > 0);
    QVERIFY2(initialCreated < 40, "Initial construction enumerated the plugin catalog");
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
    QTRY_VERIFY(visual(list, "pluginCard-scroll-" + QString::number(catalogSize - 1)));
    auto *viewport = list->parentItem();
    while (viewport && !viewport->property("scrollView").isValid())
        viewport = viewport->parentItem();
    QVERIFY(viewport);
    auto *contentItem = list->property("contentItem").value<QQuickItem *>();
    QVERIFY(contentItem);
    const auto captures = qEnvironmentVariable("ECHO_PLUGIN_SCROLL_CAPTURES");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    Test::FrameSpy frames(window);
    int pooledSamples = 0, peakCards = 0;
    ulong stamp = 10000;
    const auto wheel = [&](QPoint delta, Qt::ScrollPhase phase) {
        const auto pos = list->mapToScene({list->width() * .2, list->height() * .5});
        QWheelEvent event(pos, window->mapToGlobal(pos.toPoint()), delta, delta * 2, Qt::NoButton,
                          Qt::NoModifier, phase, false);
        event.setTimestamp(stamp += 16);
        QCoreApplication::sendEvent(window, &event);
    };
    for (int step = 0; step < 60; ++step) {
        // Explicit jumps exercise row reuse; wheel input uses the production
        // scroll controller, including its originY-aware bounds and saved offset.
        if (step < 20) {
            const auto maximum =
                qMax(0., list->property("contentHeight").toDouble() - list->height());
            QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo",
                                              Q_ARG(double, maximum *((step * 7) % 17) / 16.)));
        } else {
            if (step == 20)
                wheel({}, Qt::ScrollBegin);
            wheel({0, step < 40 ? -250 : 250}, Qt::ScrollUpdate);
        }
        const auto key =
            manager.m_entries[step % manager.m_entries.size()].toMap().value("key").toString();
        manager.m_stats[key] =
            QVariantMap{{"installCount", step}, {"updateCount", 0}, {"score", 0}};
        manager.rebuild();
        window->update();
        QVERIFY(frames.wait());
        QList<QPair<qreal, qreal>> spans;
        int cards = 0;
        for (auto *row : contentItem->childItems()) {
            if (row->property("pooled").toBool()) {
                ++pooledSamples;
                // Pooled card resources retire without collapsing the row.
                QVERIFY2(row->height() > 0, "A pooled row collapsed to zero height");
                for (auto *projection : row->findChildren<PluginCardRowModel *>()) {
                    QVERIFY(projection->rowCount() > 0);
                    QVERIFY(projection->rowCount() <= projection->limit());
                }
                for (auto *image : row->findChildren<QQuickItem *>("pluginCardIcon"))
                    QVERIFY(!image->property("resourceActive").toBool());
                for (auto *lift : row->findChildren<QObject *>("pluginCardLift"))
                    QVERIFY(!lift->property("running").toBool());
                continue;
            }
            for (auto *projection : row->findChildren<PluginCardRowModel *>())
                cards += projection->rowCount();
            const auto top = row->mapToItem(list, QPointF{}).y();
            const auto begin = qMax(0., top), end = qMin(list->height(), top + row->height());
            if (begin < end)
                spans.append({begin, end});
        }
        peakCards = qMax(peakCards, cards);
        QVERIFY2(cards < 20, "The viewport instantiated too many plugin cards");
        std::sort(spans.begin(), spans.end());
        qreal covered = 0, end = 0;
        for (const auto &span : spans) {
            covered += qMax(0., span.second - qMax(end, span.first));
            end = qMax(end, span.second);
        }
        if (covered < list->height() * .25 && !captures.isEmpty())
            window->grabWindow().save(captures + "/blank-" + QTest::currentDataTag() + ".png");
        QVERIFY2(covered >= list->height() * .25, "The presented plugin viewport is mostly blank");
        if (step % 23 == 0)
            host.engine.collectGarbage();
    }
    wheel({}, Qt::ScrollEnd);
    QVERIFY(pooledSamples > 0);
    QTRY_VERIFY(requests > 3);
    if (!captures.isEmpty())
        QVERIFY(
            window->grabWindow().save(captures + "/scrolled-" + QTest::currentDataTag() + ".png"));
    QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
    QTRY_VERIFY(visual(list, "pluginCard-scroll-0"));
    qInfo() << "Recycled rows checked:" << pooledSamples << "peak live cards:" << peakCards;
    qInfo() << "Plugin virtualization: source=" << catalogSize
            << "initial-created=" << initialCreated << "total-created=" << instances.created()
            << "peak-instances-including-pool=" << instances.peakLive();
    QVERIFY(instances.peakLive() < 40);
    QVERIFY2(instances.created() < 80, "Recycling rebuilt the heavy card trees");
    root.reset();
    manager.shutdown();
}

void PluginRuntimeTest::pluginCardStateChangesPreserveDelegateAndScroll()
{
    Host host;
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    PluginManager manager(host.runtime, host.settings);
    manager.m_loaded = true;
    manager.m_catalogComplete = true;
    const auto sourceId = manager.m_sources.first().toMap().value("id");
    QImage artwork(44, 44, QImage::Format_ARGB32_Premultiplied);
    artwork.fill(QColor("#087f6b"));
    const auto artworkPath = host.temporary.path() + "/card.png";
    QVERIFY(artwork.save(artworkPath));
    for (int i = 0; i < 40; ++i) {
        const auto id = "card-" + QString::number(i);
        manager.m_entries.append(QVariantMap{{"key", id},
                                             {"id", id},
                                             {"name", "插件 " + id},
                                             {"version", "1.0.0"},
                                             {"author", "作者"},
                                             {"compatible", true},
                                             {"sourceId", sourceId},
                                             {"description", "真实卡片的状态更新不应重建界面。"},
                                             {"iconUrl", QUrl::fromLocalFile(artworkPath)}});
    }
    manager.rebuild();
    PluginCardRowModel projection;
    projection.setSource(manager.catalog());
    projection.setLimit(2);
    QAbstractItemModelTester modelTest(&projection,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
    QCOMPARE(projection.rowCount(), 2);
    projection.setGridRow(1);
    QSignalSpy rowResets(&projection, &QAbstractItemModel::modelReset);
    for (const int columns : {3, 4, 2, 1, 2}) {
        projection.setLimit(columns);
        QCOMPARE(projection.rowCount(), columns);
        for (int column = 0; column < columns; ++column)
            QCOMPARE(projection.data(projection.index(column), Qt::UserRole + 1),
                     manager.catalog()->data(manager.catalog()->index(columns + column),
                                             Qt::UserRole + 1));
    }
    QCOMPARE(rowResets.count(), 0);
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view", "highlightPluginId"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
Window { id:win; required property PluginManager manager; required property RouteController router
 required property ShellSettings settings; width:760; height:820; visible:true; color:Theme.main
 PluginManagementPage { anchors.fill:parent; manager:win.manager; router:win.router; context:win.router.current; settings:win.settings }
})",
                      QUrl());
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)},
         {"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-card-0"));
    QPointer<QQuickItem> card = visual(window->contentItem(), "pluginCard-card-0");
    QPointer<QQuickItem> neighbor = visual(window->contentItem(), "pluginCard-card-1");
    QPointer<QQuickItem> icon = visual(card, "pluginCardIcon");
    QTRY_COMPARE(icon->property("status").toInt(), 1);
    QSignalSpy imageState(icon, SIGNAL(statusChanged()));
    QVERIFY(imageState.isValid());
    auto *grid = window->findChild<PluginGridModel *>();
    QVERIFY(grid);
    QAbstractItemModelTester gridTest(grid, QAbstractItemModelTester::FailureReportingMode::QtTest);
    QSignalSpy gridResets(grid, &QAbstractItemModel::modelReset);
    for (const int width : {975, 976, 1020, 975, 760}) {
        window->resize(width, 820);
        const int columns = width >= 976 ? 3 : 2;
        QTRY_COMPARE(grid->columns(), columns);
        QTRY_COMPARE(grid->rowCount(), (40 + columns - 1) / columns);
        QTRY_VERIFY(([&] {
            auto *third = visual(window->contentItem(), "pluginCard-card-2");
            return card && third && (third->mapToItem(card, QPointF{}).y() == 0) == (columns == 3);
        })());
        QVERIFY(card && neighbor && icon);
        QCOMPARE(visual(window->contentItem(), "pluginCard-card-0"), card.data());
        QCOMPARE(visual(window->contentItem(), "pluginCard-card-1"), neighbor.data());
    }
    QCOMPARE(gridResets.count(), 0);
    QCOMPARE(imageState.count(), 0);
    const qreal height = card->height();
    auto entry = manager.m_entries[0].toMap();
    entry["compatible"] = false;
    entry["error"] = "此插件仅支持 Windows，当前平台为 macOS";
    manager.m_entries[0] = entry;
    manager.rebuild();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY2(card, "A record-only update destroyed the card delegate");
    QCOMPARE(visual(window->contentItem(), "pluginCard-card-0"), card.data());
    QVERIFY(neighbor && icon);
    QCOMPARE(visual(card, "pluginCardIcon"), icon.data());
    QCOMPARE(imageState.count(), 0);
    // Quick delegates have visual parents which need not follow the Window's
    // QObject ownership tree. Inspect each visual owner, including pooled rows.
    QSet<PluginCardRowModel *> sceneModels;
    std::function<void(QQuickItem *)> collectModels = [&](QQuickItem *item) {
        for (auto *model : item->findChildren<PluginCardRowModel *>())
            sceneModels.insert(model);
        for (auto *child : item->childItems())
            collectModels(child);
    };
    collectModels(window->contentItem());
    QVERIFY(!sceneModels.isEmpty() && sceneModels.size() < 20);
    QPointer<PluginCardRowModel> ownedProjection = *sceneModels.begin();
    QVERIFY(ownedProjection);
    QTRY_COMPARE(card->height(), height);
    auto *list = visual(window->contentItem(), "pluginCardList");
    QVERIFY(list);
    QVERIFY(list->setProperty("contentY", 900.));
    QTest::qWait(50);
    QPointer<QQuickItem> reading;
    int readingIndex = -1;
    for (int i = 0; i < 40; ++i) {
        auto *candidate = visual(list, "pluginCard-card-" + QString::number(i));
        if (!candidate)
            continue;
        const auto position = candidate->mapToItem(list, QPointF{});
        if (position.y() > 0 && position.y() < list->height() - 80) {
            reading = candidate;
            readingIndex = i;
            break;
        }
    }
    QVERIFY(reading);
    const qreal position = list->property("contentY").toReal(), readingHeight = reading->height();
    const auto scene = reading->mapToScene({});
    for (int revision = 0; revision < 20; ++revision) {
        auto changed = manager.m_entries[readingIndex].toMap();
        changed["compatible"] = revision % 2 == 0;
        changed["error"] = revision % 2 ? "缺少所需能力，请使用提供该能力的主程序后再启用。" : "";
        changed["stats"] =
            QVariantMap{{"installCount", revision}, {"updateCount", revision}, {"score", revision}};
        manager.m_entries[readingIndex] = changed;
        manager.rebuild();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::qWait(5);
        QVERIFY(reading);
        QCOMPARE(reading->height(), readingHeight);
        QCOMPARE(reading->mapToScene({}), scene);
        QCOMPARE(list->property("contentY").toReal(), position);
    }
    // Installed cards offer a useful management action, including a local
    // installation which can also be explicitly replaced by this marketplace source.
    QVERIFY(list->setProperty("contentY", 0.));
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), "card-0", "export function activate(){}")));
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("card-0")),
                 PluginRuntime::Active);
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-card-0"));
    auto *manage =
        visual(visual(window->contentItem(), "pluginCard-card-0"), "pluginMarketplaceInstall");
    QVERIFY(manage && manage->isEnabled());
    QCOMPARE(manage->property("text").toString(), "管理");
    QVERIFY(QMetaObject::invokeMethod(manage, "clicked"));
    QTRY_COMPARE(host.router.current()->query().value("view").toString(), "installed");
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-card-0"));
    auto *page = visual(window->contentItem(), "pluginManagementPage");
    QVERIFY(page);
    QTRY_COMPARE(page->property("highlightedPluginId").toString(), "card-0");
    auto *installed = visual(window->contentItem(), "pluginCard-card-0");
    QVERIFY(installed->property("highlighted").toBool());
    QVERIFY(visual(installed, "pluginCardLocateRing")->isVisible());
    const auto installedHeight = installed->height();
    QTRY_VERIFY_WITH_TIMEOUT(!installed->property("highlighted").toBool(), 5000);
    QCOMPARE(installed->height(), installedHeight);
    QVERIFY(!visual(installed, "pluginCardLocateRing")->isVisible());

    // Share navigation uses the same route target and feedback, even when
    // the target starts outside the virtualized viewport.
    host.router.replaceQuery({{"view", "marketplace"}, {"highlightPluginId", "card-39"}});
    QTRY_COMPARE(page->property("highlightedPluginId").toString(), "card-39");
    QTRY_VERIFY(visual(list, "pluginCard-card-39"));
    auto *last = visual(list, "pluginCard-card-39");
    QVERIFY(last->property("highlighted").toBool());
    QTRY_VERIFY(last->mapToItem(list, QPointF{}).y() < list->height());
    QVERIFY(last->mapToItem(list, QPointF{0, last->height()}).y() > 0);
    const auto locatedPosition = list->property("contentY");
    manager.rebuild();
    QTest::qWait(50);
    QCOMPARE(list->property("contentY"), locatedPosition);
    // Feedback is keyed by identity rather than a reused row or delegate.
    host.router.replaceQuery({{"view", "marketplace"}, {"highlightPluginId", "card-0"}});
    QTRY_COMPARE(page->property("highlightedPluginId").toString(), "card-0");
    QTRY_VERIFY(visual(list, "pluginCard-card-0"));
    QVERIFY(visual(list, "pluginCard-card-0")->property("highlighted").toBool());
    if (auto *old = visual(list, "pluginCard-card-39"))
        QVERIFY(!old->property("highlighted").toBool());
    auto *timer = window->findChild<QObject *>("pluginLocateHighlightTimer");
    QVERIFY(timer && timer->property("running").toBool());
    window->hide();
    QTRY_VERIFY(page->property("highlightedPluginId").toString().isEmpty());
    QVERIFY(!timer->property("running").toBool());
    window->show();
    QTest::qWait(50);
    QVERIFY(page->property("highlightedPluginId").toString().isEmpty());
    // A catalog arriving after route creation must still consume the target
    // exactly once, without a retry timer or repeated scroll on refresh.
    host.router.replaceQuery({{"view", "marketplace"}, {"highlightPluginId", "arriving"}});
    QTRY_COMPARE(page->property("revealPluginId").toString(), "arriving");
    manager.m_entries.append(QVariantMap{{"id", "arriving"},
                                         {"key", "arriving"},
                                         {"name", "稍后到达"},
                                         {"sourceId", sourceId},
                                         {"compatible", true}});
    manager.rebuild();
    QTRY_COMPARE(page->property("highlightedPluginId").toString(), "arriving");
    QTRY_VERIFY(visual(list, "pluginCard-arriving"));
    QVERIFY(visual(list, "pluginCard-arriving")->property("highlighted").toBool());
    host.router.replaceQuery({{"view", "installed"}});
    QTRY_VERIFY(page->property("highlightedPluginId").toString().isEmpty());
    QVERIFY(!timer->property("running").toBool());
    root.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!reading);
    QVERIFY(!ownedProjection);
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    manager.shutdown();
}

void PluginRuntimeTest::pluginCardPresentationStates()
{
    Host host;
    // This matrix verifies final states, independent of palette/hover transitions.
    host.theme.setMotionEnabled(false);
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    PluginManager manager(host.runtime, host.settings);
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Plugins
import EchoMusic.Theme
Window { id:win; required property PluginManager manager; property var record:({}); property bool market:true
 property real uiScale:1; width:620; height:620; visible:true; color:Theme.main
 Item { width:win.width/win.uiScale; height:win.height/win.uiScale; scale:win.uiScale; transformOrigin:Item.TopLeft
 PluginCard {objectName:'stateCard'; x:20;y:20;width:parent.width-40; manager:win.manager; record:win.record;marketplace:win.market} }
})",
                      QUrl());
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    auto *card = visual(window->contentItem(), "stateCard");
    struct State
    {
        QString name;
        bool market;
        QVariantMap fields;
        QString label, action;
        bool enabled;
    };
    const QList<State> states{
        {"available", true, {}, "", "安装", true},
        {"platform",
         true,
         {{"compatible", false},
          {"platformIncompatible", true},
          {"error", "此插件仅支持 Windows，当前平台为 macOS"}},
         "平台不支持",
         "不兼容",
         false},
        {"version",
         true,
         {{"compatible", false},
          {"error",
           "缺少所需的绘图能力，请安装提供该能力的主程序后再使用。插件配置和已有数据不会受影响。"}},
         "不可用",
         "不兼容",
         false},
        {"installed", true, {{"installed", true}}, "已安装", "管理", true},
        {"installed-incompatible",
         true,
         {{"installed", true}, {"compatible", false}, {"error", "新版本不支持当前平台"}},
         "不可用",
         "管理",
         true},
        {"update",
         true,
         {{"installed", true}, {"updateAvailable", true}, {"installedVersion", "0.9.0"}},
         "有更新",
         "更新",
         true},
        {"reinstall",
         true,
         {{"installed", true}, {"reinstallAvailable", true}},
         "需重新安装",
         "重新安装",
         true},
        {"unsupported-arch",
         true,
         {{"compatible", false},
          {"platformIncompatible", true},
          {"architectureIncompatible", true}},
         "架构不支持",
         "不兼容",
         false},
        {"host-version",
         true,
         {{"compatible", false}, {"versionIncompatible", true}},
         "版本不兼容",
         "不兼容",
         false},
        {"local-reinstall",
         false,
         {{"compatible", false}, {"needsReinstall", true}},
         "需重新安装",
         "",
         true},
        {"universal", true, {{"platformLabel", ""}}, "", "安装", true},
        {"installing", true, {{"busy", true}}, "安装中", "安装", false},
        {"stale", true, {{"stale", true}, {"refreshError", "network"}}, "来源离线", "安装", true},
        {"active", false, {{"active", true}}, "运行中", "", true},
        {"disabled", false, {{"enabled", false}}, "已停用", "", true},
        {"safe-mode", false, {{"safeMode", true}}, "未加载", "", true},
        {"history",
         false,
         {{"active", true}, {"failure", QVariantMap{{"message", "上次回调失败"}}}},
         "运行中",
         "",
         true},
        {"blocked",
         false,
         {{"dependencyBlocked", true}, {"error", "需要启用依赖插件 audio-library"}},
         "待依赖",
         "",
         true},
        {"failed",
         false,
         {{"error", "插件初始化失败：无法解析频谱配置"},
          {"failure", QVariantMap{{"message", "插件初始化失败：无法解析频谱配置"}}}},
         "运行异常",
         "",
         true},
        {"local-platform",
         false,
         {{"compatible", false},
          {"platformIncompatible", true},
          {"error", "此插件仅支持 Windows，当前平台为 macOS"}},
         "平台不支持",
         "",
         true}};
    const auto captures = qEnvironmentVariable("ECHO_PLUGIN_CARD_UX_CAPTURES");
    if (!captures.isEmpty())
        QDir().mkpath(captures);
    for (const int fontScale : {100, 125}) {
        host.theme.setGlobalFontSizeScale(fontScale);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            for (const auto scale : {1., 1.25}) {
                window->setWidth(scale == 1. ? 620 : 420);
                window->setProperty("uiScale", scale);
                QMap<bool, qreal> heights;
                for (const auto &state : states) {
                    QVariantMap record{{"id", "state-preview"},
                                       {"name", "频谱可视化"},
                                       {"author", "hoowhoami"},
                                       {"version", "1.0.0"},
                                       {"enabled", true},
                                       {"compatible", true},
                                       {"sourceName", state.market ? "官方插件源" : "本地安装"},
                                       {"description", "在播放栏、Mini 和歌词页中显示实时频谱。"},
                                       {"tags", QStringList{"频谱", "可视化"}},
                                       {"platformLabel", "Windows"}};
                    for (auto it = state.fields.begin(); it != state.fields.end(); ++it)
                        record[it.key()] = it.value();
                    QVERIFY(host.runtime.setSafeMode(record.value("safeMode").toBool()));
                    window->setProperty("market", state.market);
                    window->setProperty("record", record);
                    QTest::qWait(25);
                    if (QGuiApplication::platformName() != "offscreen") {
                        // Native resize/layout polish can outlive a fixed wait
                        // under build load. Inspect a committed frame.
                        QSignalSpy frame(window, &QQuickWindow::frameSwapped);
                        window->update();
                        QVERIFY(frame.wait(2000));
                    }
                    auto *status = visual(card, "pluginCardStatus");
                    QCOMPARE(status->property("text").toString(), state.label);
                    QCOMPARE(status->isVisible(), !state.label.isEmpty());
                    auto *button = visual(card, "pluginMarketplaceInstall");
                    QCOMPARE(button->isVisible(), state.market);
                    if (state.market) {
                        QCOMPARE(button->property("text").toString(), state.action);
                        QCOMPARE(button->isEnabled(), state.enabled);
                    }
                    auto *reason = visual(card, "pluginCardWarning");
                    auto *platform = visual(card, "pluginCardPlatforms");
                    QCOMPARE(platform->isVisible(),
                             !reason->isVisible() && state.name != "universal");
                    if (!heights.contains(state.market))
                        heights[state.market] = card->height();
                    QCOMPARE(card->height(), heights[state.market]);
                    auto *actions = visual(card, "pluginCardActions");
                    for (auto *child : actions->findChildren<QQuickItem *>())
                        if (child->isVisible() && child->inherits("QQuickAbstractButton")) {
                            const auto rect = child->mapRectToItem(card, child->boundingRect());
                            if (rect.left() < 0 || rect.right() > card->width()) {
                                qInfo()
                                    << "card action overflow" << state.name << mode << scale
                                    << fontScale << card->width() << child->objectName() << rect;
                                if (!captures.isEmpty())
                                    window->grabWindow().save(captures + "/overflow.png");
                            }
                            QVERIFY2(rect.left() >= 0 && rect.right() <= card->width(),
                                     qPrintable(state.name));
                        }
                    if (!captures.isEmpty())
                        QVERIFY(window->grabWindow().save(captures + "/" + state.name + "-" +
                                                          QString::number(int(mode)) + "-" +
                                                          QString::number(scale) + "-font" +
                                                          QString::number(fontScale) + ".png"));
                    if (state.name == "platform" || state.name == "active") {
                        const auto background = card->property("color");
                        const auto opacity = card->opacity();
                        const auto normalHeight = card->height();
                        card->setProperty("highlighted", true);
                        QTest::qWait(25);
                        QVERIFY(visual(card, "pluginCardLocateRing")->isVisible());
                        QCOMPARE(card->property("color"), background);
                        QCOMPARE(card->opacity(), opacity);
                        QCOMPARE(card->height(), normalHeight);
                        if (!captures.isEmpty())
                            QVERIFY(window->grabWindow().save(
                                captures + "/located-" + state.name + "-" +
                                QString::number(int(mode)) + "-" + QString::number(scale) +
                                "-font" + QString::number(fontScale) + ".png"));
                        card->setProperty("highlighted", false);
                    }
                }
            }
        }
    }
    host.theme.setGlobalFontSizeScale(100);
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    manager.shutdown();
}

void PluginRuntimeTest::pluginChangelogBeforeAndAfterUpdate()
{
    const QVariantMap source{{"id", "github:test/catalog"},
                             {"repository", "test/catalog"},
                             {"enabled", true},
                             {"url", "https://github.com/test/catalog"},
                             {"name", "Test catalog"}};
    const QVariantMap origin{
        {"kind", "marketplace"}, {"id", "github:test/catalog"}, {"repository", "test/author"}};
    Host host;
    host.theme.setMotionEnabled(false);
    const auto initial = pluginPackage(
        host.temporary.path(), "test.changelog", "export function activate(c){}",
        {{"name", "更新测试"}, {"version", "1.0.0"}, {"changelog", "1.0.0\n- 初始版本"}});
    QVERIFY(host.runtime.installDirectory(initial, origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId("test.changelog");
    QCOMPARE(host.runtime.record(installation).value("changelog").toString(),
             QString("1.0.0\n- 初始版本"));
    const auto updated = pluginPackage(
        host.temporary.path() + "/update", "test.changelog", "export function activate(c){}",
        {{"name", "更新测试"}, {"version", "2.0.0"}, {"changelog", "2.0.0\n- 新增歌词候选"}});
    QTemporaryDir cache;
    SessionDatabase database(cache.filePath("records"));
    JsonRecordStore store(database);
    PluginManager manager(host.runtime, host.settings);
    manager.attachRecordStore(store);
    manager.m_sources = {source};
    manager.m_loaded = manager.m_catalogComplete = true;
    manager.m_entries = {
        QVariantMap{{"key", "github:test/catalog:test.changelog"},
                    {"sourceId", "github:test/catalog"},
                    {"sourceName", "Test catalog"},
                    {"repository", "test/author"},
                    {"id", "test.changelog"},
                    {"name", "更新测试"},
                    {"version", "2.0.0"},
                    {"changelog", "untrusted top-level value"},
                    {"manifest", PluginPackage::inspectDirectory(updated).manifest},
                    {"compatible", true}}};
    manager.rebuild();
    const auto key = QStringLiteral("github:test/catalog:test.changelog");
    QVERIFY(!manager.entry(key).contains("changelog"));
    QTRY_VERIFY(store.persisted(manager.m_manifests.value(key).snapshot));
    QVERIFY(
        host.router.registerPage({"plugin-management",
                                  "/plugins",
                                  QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                                  {"view"},
                                  true,
                                  false,
                                  false,
                                  {}}));
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    QSignalSpy warnings(&host.engine, &QQmlEngine::warnings);
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
Window { id:win; required property PluginManager manager; required property RouteController router
 required property ShellSettings settings; width:820; height:760; visible:true; color:Theme.main
 PluginManagementPage { anchors.fill:parent; manager:win.manager; router:win.router; context:win.router.current; settings:win.settings }
})",
                      QUrl("qrc:/plugin-changelog-test.qml"));
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)},
         {"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    QVERIFY(Test::prepareNativeInput(window));
    QQuickItem *card = nullptr;
    QTRY_VERIFY((card = visual(window->contentItem(), "pluginCard-test.changelog")));
    auto *link = visual(card, "pluginCardChangelog");
    QVERIFY(link && link->isVisible());
    QCOMPARE(link->property("text").toString(), QString("v1.0.0 → v2.0.0"));
    QVERIFY(link->property("font").value<QFont>().underline());
    const auto click = [&](QQuickItem *target) {
        QTest::mouseClick(window, Qt::LeftButton, {},
                          target->mapToScene(target->boundingRect().center()).toPoint());
    };
    click(link);
    QObject *dialog = nullptr;
    QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginChangelogDialog")));
    QCOMPARE(dialog->property("heading").toString(), QString("更新公告"));
    QCOMPARE(dialog->property("description").toString(), QString("更新测试 · v1.0.0 → v2.0.0"));
    QTRY_VERIFY(!dialog->property("loading").toBool());
    QCOMPARE(dialog->property("descriptionTextFormat").toInt(), int(Qt::PlainText));
    QCOMPARE(dialog->property("descriptionLineLimit").toInt(), 2);
    QCOMPARE(dialog->property("descriptionElide").toInt(), int(Qt::ElideRight));
    auto *notes = dialog->findChild<QObject *>("pluginChangelogText");
    QVERIFY(notes);
    QCOMPARE(notes->property("text").toString(), QString("2.0.0\n- 新增歌词候选"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!root->findChild<QObject *>("pluginChangelogDialog"));

    QVERIFY(host.runtime.installDirectory(updated, origin));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("2.0.0"));
    QCOMPARE(host.runtime.record(installation).value("changelog").toString(),
             QString("2.0.0\n- 新增歌词候选"));
    manager.rebuild();
    host.router.replaceQuery({{"view", "installed"}});
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.changelog"));
    card = visual(window->contentItem(), "pluginCard-test.changelog");
    link = visual(card, "pluginCardChangelog");
    QVERIFY(link && link->isVisible());
    QCOMPARE(link->property("text").toString(), QString("v2.0.0"));
    QVERIFY(link->property("font").value<QFont>().underline());
    QVERIFY(link->activeFocusOnTab());
    link->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(link->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginChangelogDialog")));
    QCOMPARE(dialog->property("heading").toString(), QString("更新日志"));
    QCOMPARE(dialog->property("description").toString(), QString("更新测试 · v2.0.0"));
    notes = dialog->findChild<QObject *>("pluginChangelogText");
    QVERIFY(notes);
    QCOMPARE(notes->property("text").toString(), QString("2.0.0\n- 新增歌词候选"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!root->findChild<QObject *>("pluginChangelogDialog"));

    const auto empty = pluginPackage(host.temporary.path() + "/empty", "test.empty",
                                     "export function activate(c){}",
                                     {{"name", "空状态测试"}, {"version", "1.0.0"}});
    QVERIFY(host.runtime.installDirectory(empty, origin));
    QTRY_VERIFY(!host.runtime.loading());
    auto emptyManifest = PluginPackage::inspectDirectory(empty).manifest;
    emptyManifest["version"] = "2.0.0";
    manager.m_entries.append(QVariantMap{{"key", "github:test/catalog:test.empty"},
                                         {"sourceId", "github:test/catalog"},
                                         {"sourceName", "Test catalog"},
                                         {"repository", "test/author"},
                                         {"id", "test.empty"},
                                         {"manifest", emptyManifest},
                                         {"changelog", "do not display this value"},
                                         {"name", "空状态测试"},
                                         {"version", "2.0.0"},
                                         {"compatible", true}});
    manager.rebuild();
    host.router.replaceQuery({{"view", "marketplace"}});
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.empty"));
    card = visual(window->contentItem(), "pluginCard-test.empty");
    link = visual(card, "pluginCardChangelog");
    QVERIFY(link && link->isVisible());
    QCOMPARE(link->property("text").toString(), QString("v1.0.0 → v2.0.0"));
    click(link);
    QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginChangelogDialog")));
    QCOMPARE(dialog->property("heading").toString(), QString("更新公告"));
    QCOMPARE(dialog->property("description").toString(), QString("空状态测试 · v1.0.0 → v2.0.0"));
    QTRY_VERIFY(!dialog->property("loading").toBool());
    auto *emptyLabel = dialog->findChild<QObject *>("pluginChangelogEmpty");
    QVERIFY(emptyLabel && emptyLabel->property("visible").toBool());
    QCOMPARE(emptyLabel->property("text").toString(), QString("该版本暂无更新公告"));
    notes = dialog->findChild<QObject *>("pluginChangelogText");
    QVERIFY(notes && !notes->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!root->findChild<QObject *>("pluginChangelogDialog"));

    host.router.replaceQuery({{"view", "installed"}});
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.empty"));
    card = visual(window->contentItem(), "pluginCard-test.empty");
    link = visual(card, "pluginCardChangelog");
    QVERIFY(link && link->isVisible());
    QCOMPARE(link->property("text").toString(), QString("v1.0.0"));
    auto *accessible = QAccessible::queryAccessibleInterface(link);
    QVERIFY(accessible);
    QCOMPARE(accessible->role(), QAccessible::Link);
    auto *actions = accessible->actionInterface();
    QVERIFY(actions);
    actions->doAction(QAccessibleActionInterface::pressAction());
    QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginChangelogDialog")));
    QCOMPARE(dialog->property("heading").toString(), QString("更新日志"));
    QCOMPARE(dialog->property("description").toString(), QString("空状态测试 · v1.0.0"));
    emptyLabel = dialog->findChild<QObject *>("pluginChangelogEmpty");
    QVERIFY(emptyLabel && emptyLabel->property("visible").toBool());
    QCOMPARE(emptyLabel->property("text").toString(), QString("该版本暂无更新日志"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!root->findChild<QObject *>("pluginChangelogDialog"));
    // Invalid or mismatched publications cannot fall back to an unverified
    // display field, even after the source has been compacted into SQLite.
    QSignalSpy replies(&manager, &PluginManager::changelogReady);
    QObject request;
    manager.requestChangelog(key, "test.changelog", "3.0.0", &request);
    QTRY_COMPARE(replies.size(), 1);
    QVERIFY(replies.last().at(1).toString().isEmpty());
    QVERIFY(!replies.last().at(2).toString().isEmpty());
    emptyManifest["changelog"] = QString(8193, 'x');
    auto invalid = manager.m_entries.last().toMap();
    invalid["manifest"] = emptyManifest;
    invalid["changelog"] = "unverified";
    manager.m_entries.last() = invalid;
    manager.rebuild();
    manager.requestChangelog(invalid.value("key").toString(), "test.empty", "2.0.0", &request);
    QTRY_COMPARE(replies.size(), 2);
    QVERIFY(replies.last().at(1).toString().isEmpty());
    QVERIFY(!replies.last().at(2).toString().isEmpty());
    QVERIFY2(warnings.isEmpty(), "Changelog UI emitted a QML warning");
}

void PluginRuntimeTest::taskProgressPreservesExpandedDialogGeometry()
{
    Host host;
    host.theme.setMotionEnabled(false);
    auto *tasks = host.shell.tasks();
    QObject owner;
    TaskCenterModel::Registration registration;
    registration.id = "plugin-progress";
    registration.status = TaskCenterModel::Running;
    auto &content = registration.content;
    content.name = "插件更新";
    content.icon = "puzzle";
    content.percent = 0;
    content.statusLabel = "更新中 0/4";
    for (int i = 0; i < 4; ++i)
        content.items.append(
            {QString::number(i), "插件 " + QString::number(i), "1.0.1 → 1.0.2", {}, "更新中…", {}});
    const auto handle = tasks->registerTask(owner, registration);
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Theme
ApplicationWindow {
 id: win
 required property TaskCenterModel tasks
 property real uiScale: 1
 width: 1000; height: 940; visible: true; color: Theme.main
 EchoPopupLoader {
  hostItem: win.contentItem
  sourceComponent: TaskCenterDialog { objectName: "progressDialog"; service: win.tasks; uiScale: win.uiScale }
  Component.onCompleted: open()
 }
})",
                      QUrl("qrc:/task-progress-geometry.qml"));
    for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        host.theme.setMode(mode);
        for (double scale : {1., 1.25}) {
            std::unique_ptr<QObject> root(component.createWithInitialProperties(
                {{"tasks", QVariant::fromValue(tasks)}, {"uiScale", scale}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *window = qobject_cast<QQuickWindow *>(root.get());
            QVERIFY(window && QTest::qWaitForWindowExposed(window));
            QPointer<QObject> dialog;
            QTRY_VERIFY((dialog = root->findChild<QObject *>("progressDialog")));
            Test::FrameSpy frames(window);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *details =
                tasks->index(0).data(TaskCenterModel::DetailsRole).value<TaskDetailsModel *>();
            QVERIFY(details);
            details->setExpanded(true);
            QPointer<QQuickItem> view;
            QTRY_VERIFY((view = visual(window->contentItem(), "taskCenterDetails")));
            QTRY_COMPARE(view->property("count").toInt(), 4);
            QTRY_VERIFY(view && view->property("measuredExtent").toReal() >= 0);
            QTRY_COMPARE(view->height(), view->implicitHeight());
            auto *taskList = visual(window->contentItem(), "taskCenterList");
            QVERIFY(taskList);
            QTRY_VERIFY(taskList->property("measuredExtent").toReal() >= 0);
            window->update();
            QVERIFY(frames.wait());
            QPointer<QQuickItem> row = visual(view, "taskCenterDetailRow");
            QVERIFY(row);
            const qreal height = dialog->property("height").toReal();
            const qreal viewHeight = view->height();
            QSignalSpy heightChanges(dialog, SIGNAL(heightChanged()));
            QSignalSpy detailHeightChanges(view, &QQuickItem::heightChanged);
            QSignalSpy resets(details, &QAbstractItemModel::modelReset);
            for (int step = 0; step < 24; ++step) {
                content.percent = step * 100. / 23;
                content.statusLabel = QString("更新中 %1/4").arg(step % 5);
                content.items[step % 4].statusLabel = step % 2 ? "已更新" : "更新中…";
                QVERIFY(tasks->update(handle, content));
                window->update();
                QVERIFY(frames.wait());
                QVERIFY2(row, "Progress publication destroyed an existing detail delegate");
                QCOMPARE(resets.count(), 0);
                QCOMPARE(dialog->property("height").toReal(), height);
                QCOMPARE(view->height(), viewHeight);
            }
            QCOMPARE(heightChanges.count(), 0);
            QCOMPARE(detailHeightChanges.count(), 0);
            const auto captures = qEnvironmentVariable("ECHO_TASK_PROGRESS_CAPTURES");
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                QVERIFY(window->grabWindow().save(
                    captures + QString("/progress-%1-%2.png").arg(int(mode)).arg(scale)));
            }
            QVERIFY(!visual(view, "taskDetailErrorCopy"));
            content.error = "部分更新失败";
            content.items[0].error = "连接超时";
            QVERIFY(tasks->update(handle, content));
            QTRY_VERIFY(visual(taskList, "taskErrorCopy"));
            QTRY_VERIFY(visual(view, "taskDetailErrorCopy"));
            QVERIFY(visual(taskList, "taskErrorCopy")
                        ->property("details")
                        .toString()
                        .contains(content.error));
            const auto itemReport =
                visual(view, "taskDetailErrorCopy")->property("details").toString();
            QVERIFY(itemReport.contains("插件 0") && itemReport.contains("连接超时"));
            content.error.clear();
            content.items[0].error.clear();
            QVERIFY(tasks->update(handle, content));
            QTRY_VERIFY(!visual(view, "taskDetailErrorCopy"));
            QTRY_VERIFY(!visual(taskList, "taskErrorCopy"));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog);
            root.reset();
        }
    }
}
