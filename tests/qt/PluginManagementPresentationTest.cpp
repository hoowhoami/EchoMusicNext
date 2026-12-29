#include "SettingsStore.h"
#include "ThemeStore.h"
#include "AccountService.h"
#include "PlaybackService.h"
#include "PluginManager.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiStructure.h"
#include "PluginRuntime.h"
#include "RouteController.h"
#include "ShellController.h"
#include "ShellSettings.h"
#include <QDir>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

using namespace EchoMusic;

namespace
{
QQuickItem *visual(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = visual(child, name))
            return found;
    return nullptr;
}
QRectF bounds(QQuickItem *item, QQuickItem *relativeTo)
{
    return item->mapRectToItem(relativeTo, item->boundingRect());
}
const QStringList actions{"pluginUiInspectorAction", "pluginInstallPackage", "pluginDataManagement",
                          "pluginGrantsAction",      "pluginOpenDirectory",  "pluginRefresh"};
struct Session
{
    QTemporaryDir directory;
    SettingsStore preferences{directory.filePath("settings.ini")};
    ThemeStore theme{preferences};
    QQmlEngine engine;
    std::unique_ptr<QObject> root;
    Session()
    {
        theme.setMotionEnabled(false);
        theme.attachToEngine(engine);
    }
};
struct ManagementSession : Session
{
    ApiClient api{DeviceIdentity::temporary()};
    AccountService account{api};
    PlaybackService playback{api, preferences, nullptr, directory.filePath("playback.sqlite")};
    RouteController router;
    ShellSettings settings{preferences};
    ShellController shell{preferences, router};
    PluginRuntime runtime{engine,
                          preferences,
                          {playback, theme, shell, router, account, api},
                          directory.filePath("plugins")};
    PluginManager manager{runtime, preferences};
    ~ManagementSession()
    {
        root.reset();
        QSignalSpy closed(&runtime, &PluginRuntime::closed);
        runtime.shutdown();
        const bool drained = QTest::qWaitFor([&] { return closed.count() == 1; }, 7000);
        playback.shutdown();
        api.shutdown();
        QVERIFY(drained);
    }
};
} // namespace

class PluginManagementPresentationTest : public QObject
{
    Q_OBJECT
private slots:
    void loadingMatchesSharedChrome_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("marketplace");
        QTest::addColumn<int>("pageWidth");
        QTest::addColumn<double>("zoom");
        for (const bool dark : {false, true})
            for (const bool market : {false, true})
                for (const int width : {1200, 800, 420})
                    for (const double zoom : {1., 1.25})
                        QTest::newRow(qPrintable(QString("%1-%2-%3-%4")
                                                     .arg(dark ? "dark" : "light")
                                                     .arg(market ? "market" : "installed")
                                                     .arg(width)
                                                     .arg(zoom)))
                            << dark << market << width << zoom;
    }
    void loadingMatchesSharedChrome()
    {
        QFETCH(bool, dark);
        QFETCH(bool, marketplace);
        QFETCH(int, pageWidth);
        QFETCH(double, zoom);
        Session session;
        session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Plugins
import EchoMusic.Theme
Window {
    id: window
    property int pageWidth: 1200
    property real zoom: 1
    property bool marketplace: false
    width: (pageWidth * 2 + 20) * zoom
    height: 800 * zoom
    visible: true
    color: Theme.main
    Item {
        width: window.width / window.zoom
        height: window.height / window.zoom
        scale: window.zoom
        transformOrigin: Item.TopLeft
        PluginManagementLoading {
            objectName: "loading"
            width: window.pageWidth; height: 800
            directory: "/plugins"
            routeQuery: ({view: window.marketplace ? "marketplace" : "installed"})
        }
        PluginManagementHeader {
            objectName: "reference"
            x: window.pageWidth + 20; width: window.pageWidth
            directory: "/plugins"
            marketplace: window.marketplace
            safeMode: false
        }
    }
})",
                          QUrl("qrc:/plugin-management-presentation.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        session.root.reset(component.createWithInitialProperties(
            {{"pageWidth", pageWidth}, {"zoom", zoom}, {"marketplace", marketplace}}));
        QVERIFY2(session.root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(session.root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *loading = visual(window->contentItem(), "loading");
        auto *header = visual(loading, "pluginManagementHeader");
        auto *reference = visual(window->contentItem(), "reference");
        QVERIFY(header && reference);
        QTRY_VERIFY(header->height() > 100);
        auto names = actions;
        names << "pluginHeaderIcon" << "pluginDirectory" << "pluginHeaderActions"
              << "pluginViewTabs" << "pluginSafeModeSurface" << "pluginHeaderDivider";
        for (const auto &name : names) {
            auto *pending = visual(header, name);
            auto *ready = visual(reference, name);
            QVERIFY2(pending && ready, qPrintable(name));
            QTRY_COMPARE(bounds(pending, header), bounds(ready, reference));
            QVERIFY2(pending->isVisible(), qPrintable(name));
        }
        for (const auto &name : actions) {
            auto *button = visual(header, name);
            QCOMPARE(button->size(), QSizeF(36, 36));
            QVERIFY(!button->isEnabled());
            auto *image = visual(button, "iconImage");
            QVERIFY2(image, qPrintable(name));
            QTRY_COMPARE(image->property("status").toInt(), 1); // Image.Ready
        }
        auto *divider = visual(header, "pluginHeaderDivider");
        QCOMPARE(bounds(divider, header).left(), 24.);
        QCOMPARE(divider->width(), pageWidth - 48.);
        auto *search = visual(loading, "pluginMarketplaceSearch");
        QCOMPARE(search != nullptr, marketplace);
        if (search) {
            QVERIFY(!search->isEnabled());
            QVERIFY(visual(loading, "pluginMarketplaceSource"));
            QVERIFY(visual(loading, "pluginSourceManage"));
        }
        auto *heading = visual(loading, "pluginCatalogHeading");
        auto *card = visual(loading, "pluginSkeletonCard-0");
        QVERIFY(heading && card);
        QTRY_COMPARE(bounds(card, loading).left(), 24.);
        QCOMPARE(bounds(card, loading).top(), bounds(heading, loading).bottom() + 14);
        if (!marketplace)
            QCOMPARE(bounds(heading, loading).top(), header->height() + 20);
        QVERIFY(visual(header, "pluginSafeModePlaceholder"));
        QVERIFY(!visual(header, "pluginSafeMode"));
        QVERIFY(visual(reference, "pluginSafeMode"));
        QVERIFY2(warnings.isEmpty(),
                 warnings.isEmpty()
                     ? ""
                     : qPrintable(qvariant_cast<QList<QQmlError>>(warnings.first().first())
                                      .first()
                                      .toString()));
        const auto captures = qEnvironmentVariable("ECHO_PLUGIN_LOADING_CAPTURES");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            window->requestUpdate();
            QTest::qWait(25);
            QVERIFY(window->grabWindow().save(captures + '/' + QTest::currentDataTag() + ".png"));
        }
    }
    void safeModeToolTip()
    {
        Session session;
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Plugins
Window {
    visible: true
    width: 800
    height: 240
    PluginManagementHeader { width: parent.width; safeMode: false }
})",
                          QUrl("qrc:/plugin-safe-mode-tooltip.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        session.root.reset(component.create());
        auto *window = qobject_cast<QQuickWindow *>(session.root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *header = visual(window->contentItem(), "pluginManagementHeader");
        QVERIFY(header);
        auto *surface = visual(header, "pluginSafeModeSurface");
        auto *toggle = visual(header, "pluginSafeMode");
        auto *tip = header->findChild<QObject *>("pluginSafeModeToolTip");
        QVERIFY(surface && toggle && tip);
        QSignalSpy edits(header, SIGNAL(safeModeEdited(bool)));
        const auto label = surface->mapToScene({40, surface->height() / 2}).toPoint();
        const auto knob = toggle->mapToScene(toggle->boundingRect().center()).toPoint();
        QTest::mouseMove(window, label);
        QVERIFY(!tip->property("popup").value<QObject *>());
        QTRY_VERIFY(tip->property("visible").toBool());
        QPointer<QObject> popup = tip->property("popup").value<QObject *>();
        QVERIFY(popup);
        QCOMPARE(popup->property("text").toString(), "开启后暂停所有插件，关闭后按原设置恢复。");
        QTest::mouseMove(window, {2, 2});
        QTRY_VERIFY(!popup);
        QTest::mouseMove(window, knob);
        QTRY_VERIFY(tip->property("visible").toBool());
        QCOMPARE(edits.count(), 0);
        QTest::mouseClick(window, Qt::LeftButton, {}, knob);
        QTRY_VERIFY(!tip->property("popup").value<QObject *>());
        QCOMPARE(edits.count(), 1);
        QVERIFY(edits.first().first().toBool());
    }
    void sharedHeaderPreservesCommands()
    {
        Session session;
        QQmlComponent component(&session.engine);
        component.setData(
            "import EchoMusic.Plugins\nPluginManagementHeader { width: 1000; safeMode: false }",
            QUrl("qrc:/plugin-management-commands.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        session.root.reset(component.create());
        QVERIFY2(session.root, qPrintable(component.errorString()));
        auto *header = qobject_cast<QQuickItem *>(session.root.get());
        const QList<const char *> commandSignals{
            SIGNAL(inspectRequested()), SIGNAL(installRequested()),   SIGNAL(dataRequested()),
            SIGNAL(grantsRequested()),  SIGNAL(directoryRequested()), SIGNAL(refreshRequested())};
        for (qsizetype i = 0; i < actions.size(); ++i) {
            QSignalSpy requested(header, commandSignals[i]);
            auto *button = visual(header, actions[i]);
            QVERIFY(button && button->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
            QCOMPARE(requested.count(), 1);
        }
        header->setProperty("busy", true);
        QVERIFY(!visual(header, "pluginInstallPackage")->isEnabled());
        QVERIFY(!visual(header, "pluginRefresh")->isEnabled());
        QVERIFY(!visual(header, "pluginSafeMode")->isEnabled());
        QVERIFY(visual(header, "pluginUiInspectorAction")->isEnabled());
        header->setProperty("busy", false);
        header->setProperty("runtimeLoading", true);
        QVERIFY(!visual(header, "pluginInstallPackage")->isEnabled());
        QVERIFY(!visual(header, "pluginSafeMode")->isEnabled());
        header->setProperty("runtimeLoading", false);
        header->setProperty("catalogLoading", true);
        QVERIFY(visual(header, "pluginInstallPackage")->isEnabled());
        QVERIFY(!visual(header, "pluginRefresh")->isEnabled());
        header->setProperty("interactive", false);
        for (const auto &name : actions)
            QVERIFY(!visual(header, name)->isEnabled());
        // Resolve the production page, including its new signal handlers.
        QQmlComponent page(&session.engine,
                           QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"));
        QVERIFY2(page.isReady(), qPrintable(page.errorString()));
    }
    void inspector()
    {
        Session session;
        session.theme.setMode(ThemeStore::Light);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Plugins
import EchoMusic.Theme
ApplicationWindow {
    id: win
    width: 1100; height: 760; visible: true; color: Theme.main
    property real zoom: 1
    PluginManagementHeader {
        width: parent.width; safeMode: false
        onInspectRequested: owner.open()
    }
    readonly property var inspector: owner.item
    EchoPopupLoader {
        id: owner
        hostItem: win.contentItem
        sourceComponent: Component { PluginUiInspectorDialog { uiScale: win.zoom } }
    }
    Item { objectName: "testBranch" }
})",
                          QUrl("qrc:/plugin-inspector.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        session.root.reset(component.create());
        QVERIFY2(session.root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(session.root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *root = window->contentItem();
        auto *branch = visual(root, "testBranch");
        QVERIFY(branch);
        for (int i = 0; i < qMax(1000, qEnvironmentVariableIntValue("ECHO_INSPECTOR_NODES")); ++i)
            (new QQuickItem(branch))->setObjectName(QString("testTarget%1").arg(i));
        auto click = [window](QQuickItem *item, double fraction = 0.5) {
            QVERIFY(item && item->isVisible());
            QTest::mouseClick(
                window, Qt::LeftButton, {},
                item->mapToScene(QPointF(item->width() * fraction, item->height() / 2)).toPoint());
        };
        QTest::qWait(30);
        for (int pass = 0; pass < 2; ++pass) {
            QVERIFY(!visual(root, "uiInspectorNodes"));
            QElapsedTimer timer;
            timer.start();
            click(visual(root, "pluginUiInspectorAction"));
            QVERIFY(QTest::qWaitFor([&] {
                auto *v = visual(root, "uiInspectorNodes");
                return v && v->property("count").toInt() > 0;
            }));
            QPointer<QQuickItem> list = visual(root, "uiInspectorNodes");
            const int count = list->property("count").toInt();
            qInfo() << "open ms" << timer.restart() << "rows" << count;
            QTest::qWait(60);
            auto capture = [&](const QString &tag) {
                const auto dir = qEnvironmentVariable("ECHO_INSPECTOR_CAPTURES");
                if (!dir.isEmpty())
                    QVERIFY(window->grabWindow().save(dir + "/" + tag + QString::number(pass) +
                                                      ".png"));
            };
            capture("open");
            auto *registry = EchoUiPartRegistry::forEngine(session.engine);
            auto *structure = registry->findChild<EchoUiStructure *>();
            auto *toggle = visual(root, "uiInspectorEnabled");
            QVERIFY(structure && toggle);
            const auto passes = structure->discoveryPassCount();
            const auto parts = registry->partCount();
            QSignalSpy changes(registry, &EchoUiPartRegistry::preferencesChanged);
            for (int i = 0; i < 8; ++i) {
                timer.restart();
                click(toggle);
                const auto handler = timer.nsecsElapsed();
                structure->synchronize();
                qInfo() << "toggle" << registry->enabled() << "handler_us" << handler / 1000
                        << "sync_us" << timer.nsecsElapsed() / 1000 << "parts" << parts << "scans"
                        << structure->discoveryPassCount() - passes;
                QCOMPARE(registry->enabled(), i % 2 == 1);
                QCOMPARE(toggle->property("checked").toBool(), registry->enabled());
                QCOMPARE(changes.count(), i + 1);
                QTest::qWait(20);
                QCOMPARE(registry->query({{"key", "testTarget999"}}).size(), 1);
            }
            QCOMPARE(structure->discoveryPassCount(), passes);
            QVERIFY(count > 0 && count < 1000);
            QVERIFY(!visual(root, "uiInspectorContract"));
            auto *scope = visual(root, "uiInspectorScope");
            click(scope, 0.75);
            QTRY_VERIFY(list->property("count").toInt() >= 1000);
            auto *model = list->property("model").value<QAbstractItemModel *>();
            QVERIFY(model);
            QSignalSpy resets(model, &QAbstractItemModel::modelReset);
            const auto roles = model->roleNames();
            const auto keyRole = roles.key("nodeKey");
            const auto labelRole = roles.key("nodeLabel");
            const auto header = model->match(model->index(0, 0), keyRole, "pluginInstallPackage", 1,
                                             Qt::MatchExactly);
            QCOMPARE(header.size(), 1);
            QCOMPARE(model->data(header.first(), labelRole).toString(), QString("安装插件"));
            QVERIFY(
                model->match(model->index(0, 0), keyRole, "uiInspectorSearch", 1, Qt::MatchExactly)
                    .isEmpty());
            QTest::qWait(30);
            timer.restart();
            click(list);
            QCoreApplication::processEvents();
            qInfo() << "select ms" << timer.restart();
            QTest::qWait(100);
            QTRY_VERIFY(visual(root, "uiInspectorHost"));
            QVERIFY(!visual(root, "uiInspectorContract"));
            capture("selected");
            for (int i = 0; i < 3; ++i) {
                const auto before = list->property("count").toInt();
                timer.restart();
                (new QQuickItem(branch))
                    ->setObjectName(QString("freshTarget%1-%2").arg(pass).arg(i));
                QVERIFY(QTest::qWaitFor([&] { return list->property("count").toInt() > before; }));
                qInfo() << "insert ms" << timer.elapsed();
            }
            QCOMPARE(resets.count(), 0);
            QPointer<QObject> popup = window->property("inspector").value<QObject *>();
            QVERIFY(popup);
            auto *search = visual(root, "uiInspectorSearch");
            click(search);
            for (const char key : QByteArray("testtarget999"))
                QTest::keyClick(window, key);
            QTRY_COMPARE(model->rowCount(), 1);
            QTRY_VERIFY(!visual(root, "uiInspectorHost"));
            QTest::keyClick(window, Qt::Key_9);
            QTRY_COMPARE(model->rowCount(), 0);
            click(visual(search, "clearTextAction"));
            QTRY_VERIFY(model->rowCount() >= 1000);
            QTest::qWait(30);
            click(list);
            QTRY_VERIFY(visual(root, "uiInspectorDetailsTabs"));
            click(visual(root, "uiInspectorDetailsTabs"), 0.75);
            QPointer<QQuickItem> raw = visual(root, "uiInspectorContract");
            QVERIFY(raw);
            const auto data =
                QJsonDocument::fromJson(raw->property("text").toString().toUtf8()).object();
            QVERIFY(data.contains("uniqueSelector"));
            QVERIFY(data.contains("capabilities"));
            QVERIFY(data.contains("contributions"));
            QTest::qWait(25);
            capture("raw");
            click(visual(root, "uiInspectorDetailsTabs"), 0.25);
            QTRY_VERIFY(!raw);
            click(visual(root, "uiInspectorPick"));
            QVERIFY(!popup->property("modal").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(popup && popup->property("modal").toBool());
            click(scope, 0.25);
            QTRY_COMPARE(model->rowCount(), count);
            click(visual(root, "uiInspectorPick"));
            click(visual(root, "pluginInstallPackage"));
            QTRY_VERIFY(popup && popup->property("modal").toBool());
            QTRY_VERIFY(!popup->property("selectedId").toString().isEmpty());
            QTRY_VERIFY(visual(root, "uiInspectorHost"));
            QTest::qWait(30);
            QCOMPARE(scope->property("currentIndex").toInt(), 0);
            QCOMPARE(model->property("selected").toMap().value("key").toString(),
                     QString("pluginInstallPackage"));
            capture("picked");
            if (pass == 1) {
                session.theme.setMode(ThemeStore::Dark);
                window->setProperty("zoom", 1.25);
                window->resize(560, 700);
                QTRY_VERIFY(visual(root, "uiInspectorBack")->isVisible());
                QTest::qWait(50);
                capture("compact");
                QVERIFY(!list->isVisible());
                click(visual(root, "uiInspectorBack"));
                QTRY_VERIFY(list->isVisible());
                QTest::qWait(50);
                capture("narrow");
            }
            click(visual(root, "dialogCloseButton"));
            QTRY_VERIFY(!list && !popup);
        }
        QVERIFY(warnings.isEmpty());
    }
    void cardHoverFollowsCorners()
    {
        ManagementSession session;
        session.runtime.start();
        QTRY_VERIFY(!session.runtime.loading());
        session.theme.setMotionEnabled(true);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Plugins
Window {
    id: win
    required property PluginManager manager
    visible: true
    width: 640; height: 460
    PluginCard {
        objectName: "card"
        x: 24; y: 24; width: 440; height: 304
        transformOrigin: Item.TopLeft
        manager: win.manager
        record: ({id: "corner-test", name: "Corner test", version: "1.0.0",
                  enabled: true, compatible: true, active: true})
    }
})",
                          QUrl("qrc:/plugin-card-hover.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        session.root.reset(component.createWithInitialProperties(
            {{"manager", QVariant::fromValue(&session.manager)}}));
        auto *window = qobject_cast<QQuickWindow *>(session.root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *card = visual(window->contentItem(), "card");
        QVERIFY(card);
        auto *ring = visual(card, "pluginCardLocateRing");
        auto *lift = card->findChild<QObject *>("pluginCardLift");
        QVERIFY(ring && lift);
        QSignalSpy transitions(lift, SIGNAL(runningChanged(bool)));
        QVERIFY(transitions.isValid());
        const QPoint outside(2, 2);
        for (bool market : {false, true}) {
            card->setProperty("marketplace", market);
            session.theme.setMode(market ? ThemeStore::Dark : ThemeStore::Light);
            for (qreal scale : {1., 1.25}) {
                card->setScale(scale);
                card->setProperty("highlighted", market);
                QTest::mouseMove(window, outside);
                const auto origin = card->mapToScene(QPointF());
                const auto original = ring->mapToScene(QPointF());
                const auto move = [&](qreal x, qreal y) {
                    QTest::mouseMove(window, (origin + QPointF(x, y) * scale).toPoint());
                };
                const auto w = card->width(), h = card->height();
                transitions.clear();
                for (auto point :
                     {QPointF(1, 1), QPointF(w - 1, 1), QPointF(1, h - 1), QPointF(w - 1, h - 1)}) {
                    QVERIFY(!card->contains(point));
                    move(point.x(), point.y());
                    QCOMPARE(transitions.size(), 0);
                    QCOMPARE(ring->mapToScene(QPointF()), original);
                }
                // The arc is not a rectangular inset. The adjacent part of the
                // rounded corner and the last pixel of a straight edge must lift.
                move(4, 4);
                QTRY_COMPARE(ring->mapToScene(QPointF()), original - QPointF(0, scale));
                move(w / 2, h - 1);
                QTest::qWait(250);
                QCOMPARE(transitions.size(), 2);
                move(w - 1, h - 1);
                QTRY_COMPARE(ring->mapToScene(QPointF()), original);
                QTRY_COMPARE(transitions.size(), 4);
            }
        }
    }
    void completePageKeepsDividerAndFilters()
    {
        ManagementSession session;
        session.runtime.start();
        QTRY_VERIFY(!session.runtime.loading());
        auto &router = session.router;
        QVERIFY(router.registerPage({"plugin-management",
                                     "/plugins",
                                     QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                                     {"view"},
                                     true,
                                     false}));
        QVERIFY(router.registerPage({"other", "/other", QUrl("qrc:/other.qml"), {}, false, false}));
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
Window {
    id: window
    required property PluginManager manager
    required property RouteController router
    required property RouteContext context
    required property ShellSettings settings
    property bool marketplace: false
    property int pageWidth: 1200
    width: pageWidth * 2 + 20; height: 800
    visible: true; color: Theme.main
    PluginManagementLoading {
        objectName: "loading"
        width: window.pageWidth; height: parent.height
        directory: window.manager.runtime.directory
        routeQuery: ({view: window.marketplace ? "marketplace" : "installed"})
    }
    PluginManagementPage {
        x: window.pageWidth + 20; width: window.pageWidth; height: parent.height
        manager: window.manager; router: window.router
        context: window.context; settings: window.settings
    }
})",
                          QUrl("qrc:/plugin-management-complete-page.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        for (const bool dark : {false, true})
            for (const bool marketplace : {false, true})
                for (const int pageWidth : {1200, 420}) {
                    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    QVERIFY(router.navigate("plugin-management",
                                            {{"view", marketplace ? "marketplace" : "installed"}}));
                    auto *context = router.current();
                    // Keep business activation withdrawn: verify the full production
                    // tree without starting a remote marketplace request.
                    QVERIFY(router.navigate("other"));
                    session.root.reset(component.createWithInitialProperties(
                        {{"manager", QVariant::fromValue(&session.manager)},
                         {"router", QVariant::fromValue(&router)},
                         {"context", QVariant::fromValue(context)},
                         {"settings", QVariant::fromValue(&session.settings)},
                         {"marketplace", marketplace},
                         {"pageWidth", pageWidth}}));
                    QVERIFY2(session.root, qPrintable(component.errorString()));
                    auto *window = qobject_cast<QQuickWindow *>(session.root.get());
                    QVERIFY(QTest::qWaitForWindowExposed(window));
                    auto *loading = visual(window->contentItem(), "loading");
                    auto *page = visual(window->contentItem(), "pluginManagementPage");
                    auto *pendingHeader = visual(loading, "pluginManagementHeader");
                    auto *readyHeader = visual(page, "pluginManagementHeader");
                    QVERIFY(pendingHeader && readyHeader);
                    for (auto *header : {pendingHeader, readyHeader}) {
                        auto *online = visual(header, "tabCount-1");
                        QVERIFY(online && !online->isVisible());
                        QVERIFY(online->property("displayText").toString().isEmpty());
                    }
                    auto *installed = visual(readyHeader, "tabCount-0");
                    QVERIFY(installed && installed->isVisible());
                    QCOMPARE(installed->property("displayText").toString(), QString("0"));
                    QTRY_COMPARE(bounds(pendingHeader, loading), bounds(readyHeader, page));
                    for (const auto &name : actions) {
                        QTRY_COMPARE(bounds(visual(loading, name), loading),
                                     bounds(visual(page, name), page));
                    }
                    QTRY_COMPARE(bounds(visual(loading, "pluginHeaderDivider"), loading),
                                 bounds(visual(page, "pluginHeaderDivider"), page));
                    if (marketplace) {
                        for (const auto &name :
                             {"pluginMarketplaceSearch", "pluginMarketplaceSource",
                              "pluginSourceManage", "pluginCatalogHeading"}) {
                            QTRY_COMPARE(bounds(visual(loading, name), loading),
                                         bounds(visual(page, name), page));
                        }
                    }
                    if (!marketplace && pageWidth == 1200) {
                        auto *action = visual(page, "pluginUiInspectorAction");
                        QTest::mouseClick(
                            window, Qt::LeftButton, {},
                            action->mapToScene(action->boundingRect().center()).toPoint());
                        QTRY_VERIFY(visual(window->contentItem(), "uiInspectorNodes"));
                        QPointer<QQuickItem> nodes =
                            visual(window->contentItem(), "uiInspectorNodes");
                        QTRY_VERIFY(nodes->property("count").toInt() > 0);
                        QVERIFY(QMetaObject::invokeMethod(page, "closeDialogs"));
                        QTRY_VERIFY(!nodes);
                    }
                    QVERIFY2(warnings.isEmpty(), "Complete production page emitted a QML warning");
                    const auto captures = qEnvironmentVariable("ECHO_PLUGIN_LOADING_CAPTURES");
                    if (!captures.isEmpty()) {
                        window->requestUpdate();
                        QTest::qWait(25);
                        QVERIFY(window->grabWindow().save(
                            captures + QString("/complete-%1-%2-%3.png")
                                           .arg(dark ? "dark" : "light")
                                           .arg(marketplace ? "market" : "installed")
                                           .arg(pageWidth)));
                    }
                    session.root.reset();
                }
    }
};

int main(int argc, char **argv)
{
    QGuiApplication application(argc, argv);
    QQuickStyle::setStyle("Basic");
    PluginManagementPresentationTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "PluginManagementPresentationTest.moc"
