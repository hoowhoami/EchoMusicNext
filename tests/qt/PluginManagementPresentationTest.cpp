#include "SettingsStore.h"
#include "ThemeStore.h"
#include "AccountService.h"
#include "PlaybackService.h"
#include "PluginManager.h"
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
#include <QScopeGuard>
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
    void completePageKeepsDividerAndFilters()
    {
        Session session;
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, session.preferences, nullptr,
                                 session.directory.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings settings(session.preferences);
        ShellController shell(session.preferences, router);
        PluginRuntime runtime(session.engine, session.preferences,
                              {playback, session.theme, shell, router, account, api},
                              session.directory.filePath("plugins"));
        PluginManager manager(runtime, session.preferences);
        const auto close = qScopeGuard([&] {
            session.root.reset();
            QSignalSpy closed(&runtime, &PluginRuntime::closed);
            runtime.shutdown();
            QVERIFY(QTest::qWaitFor([&] { return closed.count() == 1; }, 7000));
            playback.shutdown();
            api.shutdown();
        });
        runtime.start();
        QTRY_VERIFY(!runtime.loading());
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
                        {{"manager", QVariant::fromValue(&manager)},
                         {"router", QVariant::fromValue(&router)},
                         {"context", QVariant::fromValue(context)},
                         {"settings", QVariant::fromValue(&settings)},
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
