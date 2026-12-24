#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "PluginRuntimePlaybackFixture.h"
#include "WallpaperController.h"
#include "EchoPluginAppearance.h"
#include "EchoSelectModel.h"
#include "EchoPluginViewContext.h"
#include "AppearanceHost.h"
#include "SettingsKeys.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiPartRegistration.h"
#include "EchoPluginUiParts.h"
#include "EchoUiContribution.h"
#include <QWheelEvent>
#include <QPainter>
#include <QQmlIncubationController>
namespace
{
bool routeTransitioning(QQuickItem *page)
{
    const auto *entry = page->findChild<QObject *>("routeEntryAnimation");
    const auto *exit = page->findChild<QObject *>("routeExitAnimation");
    return (entry && entry->property("running").toBool()) ||
           (exit && exit->property("running").toBool()) ||
           page->property("waitingEnter").toBool() || page->property("waitingExit").toBool();
}
QByteArray appearanceVisual = R"(
import QtQuick
import EchoMusic.PluginSdk
import EchoMusic.Theme
Rectangle {
 id: visual
 required property EchoPluginContext plugin
 required property EchoPluginViewContext page
 required property AppearanceConfiguration configuration
 objectName: "actualAppearanceVisual"
 implicitHeight: 900
 property real creationWidth: -1
 Component.onCompleted: {
   creationWidth=width;
   if(!parent)throw new Error('presentation parent missing at completion');
   plugin.ui.styles.registerRule('appearance-test', {role:'never-matches'}, {opacity:0.8}, 2);
   plugin.setTimer('appearance-timer', 10, true, function() { plugin.ui.setState({presentationTicks:Number(plugin.ui.state.presentationTicks || 0)+1}); });
 }
 color: configuration.values.color || "#163544"
 EchoPluginLyricsView { width:parent.width; height:Math.max(0,parent.height-100); page: visual.page }
 EchoPluginPlaybackControls { anchors.bottom: progress.top; anchors.horizontalCenter: parent.horizontalCenter; page: visual.page }
 EchoPluginProgress { id: progress; anchors.bottom: parent.bottom; width: parent.width; page: visual.page }
})";
QString appearancePackage(Host &host, const QByteArray &body, const QString &id = "test.appearance",
                          bool windows = false)
{
    QJsonArray capabilities{"theme", "lyricsPage"};
    if (windows)
        capabilities.append("windows");
    const auto path =
        pluginPackage(host.temporary.path(), id, "export function activate(c) {" + body + "}",
                      {{"capabilities", capabilities}});
    write(path + "/Wrapper.qml", R"(
import QtQuick
import EchoMusic.PluginSdk
Item {
 required property EchoPluginContext plugin
 required property EchoUiPartRef part
 objectName: "appearanceCompositionWrapper"
 EchoUiHostContent { part: parent.part; anchors.fill: parent; anchors.margins: 8 }
}
)");
    write(path + "/Visual.qml", appearanceVisual);
    auto redirect = appearanceVisual;
    redirect.replace("Component.onCompleted: {",
                     "Component.onCompleted: { plugin.theme.useSkin('cover');");
    write(path + "/Redirect.qml", redirect);
    write(path + "/Bad.qml", "import QtQuick\nRectangle { invalid syntax }");
    write(path + "/Nested.qml", R"(
import QtQuick
import EchoMusic.PluginSdk
import EchoMusic.Theme
Item {
 required property EchoPluginContext plugin
 required property EchoPluginViewContext page
 required property AppearanceConfiguration configuration
 NestedFailure {}
})");
    write(path + "/NestedFailure.qml", R"(
import QtQuick
Item { Timer {interval:10;running:true;onTriggered: {throw new Error("nested runtime failure")}} }
)");
    return path;
}
QString installAppearance(Host &host, const QString &path, const QString &id = "test.appearance")
{
    host.runtime.importDirectory(path);
    QElapsedTimer elapsed;
    elapsed.start();
    QString installation;
    while (elapsed.elapsed() < 5000) {
        installation = host.runtime.installationForId(id);
        if (!host.runtime.loading() &&
            (installation.isEmpty() || host.runtime.state(installation) == PluginRuntime::Active ||
             host.runtime.state(installation) == PluginRuntime::Failed))
            break;
        QTest::qWait(1);
    }
    return installation;
}
QString installBackgroundSkins(Host &host)
{
    const auto source = package(host.temporary.path(), R"(
        export function activate(c) {
            const api = c.ui.lyricsPage;
            const register = (id, keepsHostBackground) => api.registerSkin({
                id, title: id, component:'Skin.qml', tools:'none', keepsHostBackground
            });
            if (register('invalid', 'false'))
                throw new Error('Accepted a non-boolean background flag');
            if (!register('shared', true) ||
                !register('own', false) ||
                !api.registerSkin({id:'legacy', title:'Legacy', component:'Skin.qml'}))
                throw new Error(api.errorMessage);
        }
    )",
                                {"ui.lyricsPage", "ui.lyricsPage.hostBackground"}, {"lyricsPage"});
    write(source + "/Skin.qml", R"(
        import QtQuick
        import EchoMusic.PluginSdk
        import EchoMusic.Theme
        Item {
            required property EchoPluginContext plugin
            required property EchoPluginViewContext page
            required property AppearanceConfiguration configuration
            Rectangle { anchors.centerIn: parent; width: 50; height: 50; color: "#22cc44" }
        }
    )");
    return installAppearance(host, source, "test.runtime");
}
QByteArray definitions = R"(
 const theme=c.theme.registerTheme({id:'ocean',title:'海洋',description:'Actual theme',lyricsIcons:['Flower','unknown-icon','Star'],
 light:{palette:{main:'#cee1ed',text:'#102030'},mini:{background:'#234567',text:'#ffffff'}},
 dark:{palette:{main:'#102030',text:'#e1f3ff'},mini:{background:'#234567',text:'#ffffff'}},
 miniComponent:'Visual.qml',settingsComponent:'Visual.qml',
 defaults:{color:'#163544',amount:1},resolve:state=>({palette:{accent:state.settings.color}}),validate:v=>v.amount>=0 && v.amount<=2});
 if(!theme)throw new Error(c.theme.errorMessage);
 const skin=c.ui.lyricsPage.registerSkin({id:'wide',title:'完整皮肤',component:'Visual.qml',settingsComponent:'Visual.qml',titlebar:'none',tools:'none',defaults:{color:'#801020'}});
 if(!skin)throw new Error(c.theme.errorMessage);
 c.ui.setState({prematurePatch:theme.configuration.patch({amount:2})});
 c.registerCommand('choose',()=>c.theme.useTheme('ocean'));
 c.registerCommand('skin',()=>c.ui.lyricsPage.useSkin('wide'));
)";
std::unique_ptr<QObject> productionWindow(Host &host, ShellSettings &settings)
{
    host.floating.showMini();
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Playback
import EchoMusic.Themes
import EchoMusic.Theme
ApplicationWindow {
 id: root; width: 1100; height: 820; visible: true
 required property PlaybackService playback
 required property FloatingPlayerController floating
 required property RouteController routes
 required property ShellSettings preferences
 Item {
  width: parent.width/root.preferences.uiScale; height: parent.height/root.preferences.uiScale
  scale: root.preferences.uiScale; transformOrigin: Item.TopLeft
  ThemeCenterPage { objectName: "productionThemeCenter"; anchors.fill: parent; router: root.routes; settings: root.preferences; context: root.routes.current }
 }
 PlaybackPage { id: playbackPage; playback: root.playback; uiScale: root.preferences.uiScale }
 MiniPlayerWindow { id: mini; objectName: "productionAppearanceMini"; playback: root.playback; service: root.floating }
 function openPlayback() { playbackPage.open(); }
})",
                      QUrl("qrc:/plugin-appearance-production.qml"));
    auto *object =
        component.createWithInitialProperties({{"playback", QVariant::fromValue(&host.playback)},
                                               {"floating", QVariant::fromValue(&host.floating)},
                                               {"routes", QVariant::fromValue(&host.router)},
                                               {"preferences", QVariant::fromValue(&settings)}});
    if (!object)
        qWarning().noquote() << component.errorString();
    return std::unique_ptr<QObject>(object);
}
} // namespace
void PluginRuntimeTest::builtLiquidGlassThemePackage()
{
    const auto source = qEnvironmentVariable("ECHO_GLASS_THEME_PACKAGE");
    if (source.isEmpty())
        QSKIP("Set ECHO_GLASS_THEME_PACKAGE to the built liquid-glass .echomod");
    Host host;
    host.shell.attachPlayback(host.playback);
    host.shell.attachTheme(host.theme);
    host.theme.setMotionEnabled(false);
    auto *catalog = host.theme.extensions();
    auto *group = catalog->themeGroup("default");
    QCOMPARE(group->count(), 3);
    const auto original = host.theme.shell();
    host.runtime.importDirectory(source);
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId("liquid-glass");
    QVERIFY(!installation.isEmpty());
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QCOMPARE(group->count(), 4);
    QCOMPARE(catalog->entries("theme").size(), 1);
    auto *entry = catalog->entries("theme").first();
    const auto key = entry->key;
    QCOMPARE(entry->installation, installation);
    QCOMPARE(entry->title, QString("液态玻璃"));
    QVERIFY(!host.theme.liquidGlass());
    QVERIFY(catalog->selectedTheme().isEmpty());
    auto root = productionWindow(host, host.shellSettings);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    window->setColor(original);
    const auto card = [&] { return visual(window->contentItem(), "themeCard-" + key); };
    QTRY_VERIFY(card());
    auto *thumbnail = visual(card(), "themeThumbnail");
    QVERIFY(thumbnail && thumbnail->property("glassTheme").toBool());
    auto *preview = visual(card(), "themeCardPreviewAction");
    QVERIFY(preview && preview->isVisible());
    auto *settings = visual(card(), "themeCardSettingsAction");
    QVERIFY(settings && settings->isVisible());
    QCOMPARE(entry->settingsSections(), host.theme.builtinSections("echo"));
    QVERIFY(QMetaObject::invokeMethod(preview, "click"));
    QTRY_VERIFY(host.theme.liquidGlass());
    QVERIFY(catalog->selectedTheme().isEmpty());
    catalog->cancelPreview();
    QVERIFY(!host.theme.liquidGlass());
    QTRY_VERIFY(card() && visual(card(), "themeCardSettingsAction"));
    QVERIFY(QMetaObject::invokeMethod(visual(card(), "themeCardSettingsAction"), "click"));
    QPointer<QObject> dialog;
    QTRY_VERIFY((dialog = root->findChild<QObject *>("appearanceSettingsDialog")) &&
                dialog->property("opened").toBool());
    auto *content = dialog->property("contentItem").value<QQuickItem *>();
    QVERIFY(content);
    QTRY_VERIFY(visual(content, "atmosphereSourceControl"));
    QVERIFY(visual(content, "backgroundShadeControl"));
    QVERIFY(visual(content, "skinTransparencyControl") && visual(content, "windowFrostControl") &&
            visual(content, "floatingFrostControl"));
    auto *mode = visual(content, "themeColorModeControl");
    QVERIFY(mode);
    auto *options = mode->property("optionModel").value<EchoSelectModel *>();
    QVERIFY(options);
    QCOMPARE(options->count(), 4);
    QVERIFY(options->optionForValue("default").isEmpty());
    QTRY_COMPARE(mode->property("currentText").toString(), "跟随软件设置");
    auto *config = entry->configuration();
    QVERIFY(
        config->patch({{"transparency", 24}, {"floatingFrosted", true}, {"backgroundShade", 42}}));
    QTRY_VERIFY(!config->busy());
    QCOMPARE(host.theme.transparency(), 0);
    QVERIFY(!host.theme.floatingFrosted());
    const auto capture = qEnvironmentVariable("ECHO_GLASS_THEME_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(capture + "/settings.png"));
    }
    auto *apply = visual(content, "applyExtensionTheme");
    QVERIFY(apply && QMetaObject::invokeMethod(apply, "click"));
    QTRY_VERIFY(dialog.isNull());
    QTRY_VERIFY(host.theme.liquidGlass());
    QCOMPARE(host.theme.transparency(), 24);
    QCOMPARE(host.theme.backgroundShade(), 42);
    QVERIFY(host.theme.floatingFrosted());
    QCOMPARE(host.theme.shell(), original);
    QCOMPARE(catalog->selectedTheme(), key);
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(Test::settleNativeItem(card()));
        QVERIFY(window->grabWindow().save(capture + "/selected.png"));
    }
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QTRY_VERIFY(!card());
    QCOMPARE(group->count(), 3);
    QVERIFY(group->data(group->index(0), Qt::UserRole + 5).toBool());
    QVERIFY(!host.theme.liquidGlass());
    QCOMPARE(catalog->selectedTheme(), key);
    QVERIFY(host.runtime.setEnabled(installation, true));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_VERIFY(host.theme.liquidGlass());
    QCOMPARE(host.theme.transparency(), 24);
    QCOMPARE(host.theme.backgroundShade(), 42);
    QVERIFY(host.theme.floatingFrosted());
    auto *restored = catalog->theme()->configuration();
    host.theme.setMode(ThemeStore::Dark);
    host.theme.adoptSystemScheme(Qt::ColorScheme::Light);
    QVERIFY(restored->patch({{"colorMode", "system"}}));
    QTRY_VERIFY(!restored->busy());
    QCOMPARE(host.theme.effectiveColorMode(), "system");
    QVERIFY(!host.theme.dark());
    QCOMPARE(host.theme.mode(), ThemeStore::Dark);
    QVERIFY(restored->reset());
    QTRY_VERIFY(!restored->busy());
    QCOMPARE(host.theme.backgroundShade(), 0);
    QVERIFY(host.theme.dark() && !host.theme.colorModeOverridden());
    QCOMPARE(host.theme.transparency(), 0);
    QVERIFY(!host.theme.floatingFrosted());
    QVERIFY(host.theme.liquidGlass());
    QCOMPARE(group->count(), 4);
    QVERIFY(host.runtime.uninstall(installation, false));
    QTRY_COMPARE(group->count(), 3);
    QTRY_VERIFY(catalog->selectedTheme().isEmpty());
    QVERIFY(!host.theme.liquidGlass());
    QVERIFY(!catalog->previewTheme(key));
    QVERIFY(!catalog->chooseTheme(key));
}

void PluginRuntimeTest::builtDynamicThemePackage()
{
    const auto source = qEnvironmentVariable("ECHO_DYNAMIC_THEME_PACKAGE");
    if (source.isEmpty())
        QSKIP("Set ECHO_DYNAMIC_THEME_PACKAGE to the built dynamic-themes .echomod");
    Host host;
    host.shell.attachPlayback(host.playback);
    host.shell.attachTheme(host.theme);
    host.theme.setMotionEnabled(false);
    const auto sampleScale = qEnvironmentVariable("ECHO_DYNAMIC_THEME_SCALE").toDouble();
    for (int step = 0; step < 20 && sampleScale > host.shellSettings.uiScale() + .001; ++step)
        host.shellSettings.zoomIn();
    host.runtime.importDirectory(source);
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId("dynamic-themes");
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *catalog = host.theme.extensions();
    QCOMPARE(catalog->entries("theme").size(), 5);
    QVERIFY(catalog->entries("skin").isEmpty());
    QVERIFY(!catalog->theme());
    const auto originalSkin = catalog->selectedSkin();
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Themes
ApplicationWindow {
 id: root; width: 960; height: 540; visible: true
 required property RouteController routes
 required property ShellSettings preferences
 property bool galleryOpen: false
 property bool settingsOpen: false
 Item {
  width: parent.width/root.preferences.uiScale; height: parent.height/root.preferences.uiScale
  scale: root.preferences.uiScale; transformOrigin: Item.TopLeft
  ThemeBackground { anchors.fill: parent; opacity: 1-Theme.store.transparency/100 }
  ThemeCenterPage { anchors.fill: parent; visible: root.galleryOpen; router: root.routes; settings: root.preferences; context: root.routes.current }
  AppearanceHost { anchors.fill: parent; entry: Theme.store.extensions.theme; placement: "settings"; visible: root.settingsOpen }
 }
})",
                      QUrl("qrc:/dynamic-theme-production.qml"));
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"routes", QVariant::fromValue(&host.router)},
         {"preferences", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(Test::prepareNativeInput(window));
    const auto capture = qEnvironmentVariable("ECHO_DYNAMIC_THEME_CAPTURE_DIR");
    if (!capture.isEmpty())
        QDir().mkpath(capture);
    const auto select = [&](const QString &id) {
        return host.runtime.context(installation)->appearance()->useTheme(id);
    };
    for (const auto &id :
         QStringList{"autumn", "prism", "golden-ribbon", "willow", "ferris-wheel"}) {
        QVERIFY(select(id));
        QQuickItem *scene = nullptr;
        QTRY_VERIFY2((scene = visual(window->contentItem(), "dynamicThemeScene")),
                     qPrintable(id + ": " +
                                (catalog->find(installation + ":theme:" + id)
                                     ? catalog->find(installation + ":theme:" + id)->error
                                     : "missing entry")));
        QTRY_COMPARE(scene->property("kind").toString(), id);
        QVERIFY(catalog->theme()->error.isEmpty());
        QCOMPARE(catalog->selectedSkin(), originalSkin);
        auto *configuration = catalog->theme()->configuration();
        QStringList sections;
        for (const auto &section : catalog->theme()->settingsSections())
            sections.append(section.toMap().value("id").toString());
        QCOMPARE(sections, QStringList({"colorMode", "accent", "backgroundShade", "panelOpacity",
                                        "transparency", "windowFrost", "floatingFrost"}));
        const bool defaultDark = id != "willow" && id != "ferris-wheel";
        const int initialShade = defaultDark ? 0 : 30;
        QCOMPARE(configuration->defaults().value("backgroundShade").toInt(), initialShade);
        QCOMPARE(host.theme.backgroundShade(), initialShade);
        auto *shade = visual(window->contentItem(), "themeBackgroundShade");
        QVERIFY(shade);
        QTRY_COMPARE(shade->opacity(), initialShade / 100.0);
        if (!defaultDark) {
            QCOMPARE(shade->property("color").value<QColor>(), QColor(Qt::white));
            if (!capture.isEmpty()) {
                QTest::qWait(250);
                QVERIFY(window->grabWindow().save(capture + '/' + id + "-shade.png"));
                root->setProperty("galleryOpen", true);
                QTest::qWait(250);
                QVERIFY(window->grabWindow().save(capture + '/' + id + "-content.png"));
                root->setProperty("galleryOpen", false);
            }
        }
        QVERIFY(!configuration->patch({{"backgroundShade", 86}}));
        QVERIFY(configuration->patch({{"backgroundShade", 45}}));
        QTRY_COMPARE(host.theme.backgroundShade(), 45);
        QTRY_COMPARE(shade->opacity(), .45);
        const auto opposite = defaultDark ? ThemeStore::Light : ThemeStore::Dark;
        QCOMPARE(configuration->defaults().value("colorMode").toString(), "default");
        QCOMPARE(configuration->values().value("colorMode").toString(), "default");
        host.theme.setMode(opposite);
        QCOMPARE(host.theme.dark(), defaultDark);
        QCOMPARE(host.theme.mode(), opposite);
        QVERIFY(configuration->patch({{"colorMode", "inherit"}}));
        QTRY_VERIFY(!configuration->busy());
        QCOMPARE(host.theme.dark(), !defaultDark);
        QCOMPARE(host.theme.backgroundShade(), 45);
        QCOMPARE(shade->property("color").value<QColor>(),
                 QColor(defaultDark ? Qt::white : Qt::black));
        host.theme.setMode(ThemeStore::System);
        QVERIFY(!configuration->patch({{"speed", 0}}));
        QVERIFY(configuration->patch({{"speed", 1.5}}));
        QTRY_VERIFY(!configuration->busy());
        QTRY_COMPARE(scene->property("speed").toDouble(), 1.5);
        root->setProperty("settingsOpen", true);
        QTRY_VERIFY(visual(window->contentItem(), "dynamicThemeSettings"));
        root->setProperty("settingsOpen", false);
        QTRY_VERIFY(!visual(window->contentItem(), "dynamicThemeSettings"));
        // Let asynchronous artwork decode and the native scene graph compile.
        QTest::qWait(250);
        auto staticFrame = window->grabWindow();
        QVERIFY(!staticFrame.isNull());
        if (!capture.isEmpty())
            QVERIFY(staticFrame.save(capture + '/' + id + "-static.png"));
        QTest::qWait(70);
        QCOMPARE(window->grabWindow(), staticFrame);
        host.theme.setMotionEnabled(true);
        QTRY_VERIFY(scene->property("animated").toBool());
        QTest::qWait(250);
        const auto moving = window->grabWindow();
        const bool softwareEffect =
            window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software &&
            (id == "prism" || id == "golden-ribbon");
        if (!softwareEffect)
            QVERIFY(moving != staticFrame);
        if (!capture.isEmpty())
            QVERIFY(moving.save(capture + '/' + id + "-moving.png"));
        if (qEnvironmentVariableIsSet("ECHO_DYNAMIC_THEME_PROFILE")) {
            for (bool animate : {true, false}) {
                host.theme.setMotionEnabled(animate);
                QTest::qWait(100);
                QSignalSpy frames(window, &QQuickWindow::frameSwapped);
                const auto cpu = std::clock();
                QElapsedTimer wall;
                wall.start();
                QTest::qWait(1500);
                qInfo().noquote() << "Dynamic theme profile" << id << "animated=" << animate
                                  << "cpuMs=" << (std::clock() - cpu) * 1000.0 / CLOCKS_PER_SEC
                                  << "wallMs=" << wall.elapsed() << "frames=" << frames.count();
            }
            host.theme.setMotionEnabled(true);
        }
        QVERIFY(configuration->patch({{"enabled", false}}));
        QTRY_VERIFY(!configuration->busy());
        QTRY_VERIFY(!scene->property("animated").toBool());
        QTest::qWait(60);
        const auto disabledFrame = window->grabWindow();
        QTest::qWait(60);
        QCOMPARE(window->grabWindow(), disabledFrame);
        QVERIFY(configuration->reset());
        QTRY_VERIFY(!configuration->busy());
        QCOMPARE(configuration->values().value("colorMode").toString(), "default");
        QCOMPARE(host.theme.dark(), defaultDark);
        host.theme.setMotionEnabled(false);
        QCOMPARE(host.theme.backgroundShade(), initialShade);
        QPointer<QQuickItem> hiddenScene(scene);
        window->hide();
        QTRY_VERIFY(hiddenScene.isNull());
        window->show();
        QTRY_VERIFY(visual(window->contentItem(), "dynamicThemeScene"));
        QPointer<QQuickItem> transparentScene(visual(window->contentItem(), "dynamicThemeScene"));
        const QVariantMap invisible{{"material", QVariantMap{{"transparency", 100}}}};
        QVERIFY(
            host.theme.overrides().put("hide", {{"dark", invisible}, {"light", invisible}}, 0, {}));
        QTRY_VERIFY(transparentScene.isNull());
        host.theme.overrides().remove("hide");
        QTRY_VERIFY(visual(window->contentItem(), "dynamicThemeScene"));
        QPointer<QQuickItem> oldScene(visual(window->contentItem(), "dynamicThemeScene"));
        host.theme.selectEcho();
        QTRY_VERIFY(oldScene.isNull());
    }
    QVERIFY(select("prism"));
    root->setProperty("galleryOpen", true);
    QTRY_VERIFY(visual(window->contentItem(), "themeCatalog-dynamic"));
    QCOMPARE(catalog->themeGroup("dynamic")->count(), 5);
    const auto visualItems = [&] {
        QList<QQuickItem *> items{window->contentItem()};
        for (qsizetype i = 0; i < items.size(); ++i)
            items.append(items[i]->childItems());
        return items;
    };
    for (auto *item : visualItems())
        if (item->inherits("QQuickFlickable") && !item->inherits("QQuickItemView"))
            item->setProperty(
                "contentY", qMax(0.0, item->property("contentHeight").toDouble() - item->height()));
    QQuickItem *dynamicCard = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *item : visualItems())
            if (item->property("entryKey").toString() == installation + ":theme:autumn")
                dynamicCard = item;
        return dynamicCard != nullptr;
    })());
    QVERIFY(QMetaObject::invokeMethod(dynamicCard, "chosen"));
    QTRY_COMPARE(catalog->theme()->key, installation + ":theme:autumn");
    if (!capture.isEmpty()) {
        QTest::qWait(300);
        QVERIFY(window->grabWindow().save(capture + "/theme-center.png"));
    }
    // The real theme dialog owns the only reset action; the contribution owns fields.
    auto *themeConfiguration = catalog->theme()->configuration();
    auto *otherConfiguration = catalog->find(installation + ":theme:prism")->configuration();
    QVERIFY(themeConfiguration->patch({{"enabled", false},
                                       {"speed", 1.7},
                                       {"transparency", 25},
                                       {"windowFrosted", true},
                                       {"panelOpacity", 62}}));
    QVERIFY(otherConfiguration->patch({{"speed", 1.2}, {"transparency", 12}}));
    QTRY_VERIFY(!themeConfiguration->busy() && !otherConfiguration->busy());
    QCOMPARE(host.theme.transparency(), 25);
    QCOMPARE(host.theme.panelOpacity(), 62);
    QVERIFY(host.theme.windowFrosted());
    // Configuration notifications can rebuild the virtual catalog delegates.
    dynamicCard = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *item : visualItems())
            if (item->property("entryKey").toString() == installation + ":theme:autumn")
                dynamicCard = item;
        return dynamicCard != nullptr;
    })());
    QVERIFY(QMetaObject::invokeMethod(dynamicCard, "settingsRequested"));
    QPointer<QObject> dialog;
    QTRY_VERIFY((dialog = root->findChild<QObject *>("appearanceSettingsDialog")) &&
                dialog->property("opened").toBool());
    auto *dialogContent = dialog->property("contentItem").value<QQuickItem *>();
    QVERIFY(dialogContent);
    QQuickItem *form = nullptr;
    QTRY_VERIFY((form = visual(dialogContent, "dynamicThemeSettings")));
    QVERIFY(form->implicitHeight() < 100);
    auto *modeControl = visual(dialogContent, "themeColorModeControl");
    QVERIFY(modeControl && visual(dialogContent, "accentSourceControl"));
    QVERIFY(!visual(dialogContent, "atmosphereSourceControl"));
    QVERIFY(form->mapToScene({0, form->height()}).y() < modeControl->mapToScene({0, 0}).y());
    auto *formHost = visual(dialogContent, "appearanceSettingsHost");
    auto *heading = visual(dialogContent, "dialogHeading");
    auto *reset = visual(dialogContent, "appearanceSettingsReset");
    auto *speedLabel = visual(form, "dynamicThemeSpeedLabel");
    auto *speed = visual(form, "dynamicThemeSpeed");
    QVERIFY(formHost && heading && reset && speedLabel && speed);
    QTRY_VERIFY(qAbs(formHost->mapToScene({0, 0}).x() - heading->mapToScene({0, 0}).x()) < .6);
    QVERIFY(qAbs(formHost->mapToScene({formHost->width(), 0}).x() -
                 heading->mapToScene({heading->width(), 0}).x()) < .6);
    QVERIFY(qAbs(reset->mapToScene({reset->width(), 0}).x() -
                 heading->mapToScene({heading->width(), 0}).x()) < .6);
    QVERIFY(reset->width() < dialog->property("width").toReal() / 2);
    QCOMPARE(reset->height(), 36.);
    QVERIFY(qAbs(speedLabel->mapToScene(speedLabel->boundingRect().center()).y() -
                 speed->mapToScene(speed->boundingRect().center()).y()) < 1);
    int resets = 0;
    QList<QQuickItem *> formItems{dialogContent};
    for (qsizetype index = 0; index < formItems.size(); ++index) {
        auto *item = formItems[index];
        formItems.append(item->childItems());
        resets += item->isVisible() && item->property("text").toString() == QString("恢复默认") &&
                  item->metaObject()->indexOfSignal("clicked()") >= 0;
    }
    QCOMPARE(resets, 1);
    auto *viewport = dialog->property("bodyItem").value<QQuickItem *>();
    auto *lastSwitch = visual(dialogContent, "floatingFrostControl");
    QVERIFY(viewport && lastSwitch);
    const auto scrollEnd = [&] {
        return viewport->property("contentHeight").toReal() - viewport->height();
    };
    QTRY_VERIFY(scrollEnd() > 0);
    viewport->setProperty("contentY", scrollEnd());
    QTRY_VERIFY(lastSwitch->mapToItem(viewport, {0, lastSwitch->height()}).y() <=
                viewport->height() + 1);
    viewport->setProperty("contentY", 0);
    window->resize(960, 800);
    if (host.shellSettings.uiScale() == 1.)
        QTRY_VERIFY(scrollEnd() <= 1);
    // Drag a real host slider while the plugin form is mounted. Saving must not
    // dim unrelated controls, remount the settings, or reset the viewport.
    auto *shadeControl = visual(dialogContent, "backgroundShadeControl");
    QVERIFY(shadeControl);
    auto *slider = visual(shadeControl, "themeRangeSlider");
    // Scrolling the plugin completely out of view above may have released its items.
    QPointer<QQuickItem> enabledSwitch;
    QTRY_VERIFY((enabledSwitch = visual(dialogContent, "dynamicThemeEnabled")));
    QVERIFY(slider && enabledSwitch && enabledSwitch->isEnabled());
    QSignalSpy toggledAvailability(enabledSwitch, &QQuickItem::enabledChanged);
    QSignalSpy resetAvailability(reset, &QQuickItem::enabledChanged);
    QPointer<QQuickItem> frostSwitch = lastSwitch;
    QSignalSpy frostAvailability(frostSwitch, &QQuickItem::enabledChanged);
    QSignalSpy loaded(formHost, SIGNAL(loadedChanged()));
    QSignalSpy writes(themeConfiguration, &AppearanceConfiguration::busyChanged);
    viewport->setProperty("contentY", 0);
    QVERIFY(Test::settleNativeItem(slider));
    const auto position = [&](qreal fraction) {
        return slider->mapToScene({slider->width() * fraction, slider->height() / 2}).toPoint();
    };
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, position(.1));
    for (int i = 2; i <= 7; ++i)
        QTest::mouseMove(window, position(i / 10.0), 12);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, position(.7));
    QTRY_VERIFY(!themeConfiguration->busy());
    QVERIFY(writes.count() > 1);
    QVERIFY(host.theme.backgroundShade() > 40);
    QVERIFY(enabledSwitch && enabledSwitch == visual(dialogContent, "dynamicThemeEnabled"));
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(toggledAvailability.count(), 0);
    QCOMPARE(resetAvailability.count(), 0);
    QVERIFY(frostSwitch && frostSwitch == visual(dialogContent, "floatingFrostControl"));
    QCOMPARE(frostAvailability.count(), 0);
    QCOMPARE(viewport->property("contentY").toReal(), 0.);
    const auto originalMode = host.theme.mode();
    auto *options = modeControl->property("optionModel").value<EchoSelectModel *>();
    QVERIFY(options);
    QCOMPARE(options->count(), 5);
    QTRY_COMPARE(modeControl->property("currentText").toString(), "主题默认");
    QVERIFY(host.theme.dark());
    modeControl->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Home);
    QTRY_VERIFY(modeControl->property("popupActive").toBool());
    if (!capture.isEmpty()) {
        Test::FrameSpy frame(window);
        window->update();
        QVERIFY(!frame.isEmpty() || frame.wait(2000));
        QVERIFY(window->grabWindow().save(capture + "/autumn-modes.png"));
    }
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(!themeConfiguration->busy());
    QTRY_COMPARE(modeControl->property("currentText").toString(), "跟随软件设置");
    QCOMPARE(themeConfiguration->values().value("colorMode").toString(), "inherit");
    QCOMPARE(host.theme.mode(), originalMode);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        host.theme.setMode(mode);
        QCOMPARE(host.theme.dark(), mode == ThemeStore::Dark);
        Test::FrameSpy committed(window);
        window->update();
        QVERIFY(!committed.isEmpty() || committed.wait(2000));
        if (!capture.isEmpty()) {
            const auto frame = window->grabWindow();
            QVERIFY(frame.save(capture + QString("/theme-settings-layout-%1.png").arg(int(mode))));
            auto *background = dialog->property("background").value<QQuickItem *>();
            QVERIFY(background);
            const auto area = background->mapRectToScene(background->boundingRect());
            const auto dpr = frame.devicePixelRatio();
            QVERIFY(frame.copy(QRectF(area.topLeft() * dpr, area.size() * dpr).toAlignedRect())
                        .save(capture + QString("/theme-settings-dialog-%1.png").arg(int(mode))));
        }
    }
    host.theme.setMode(originalMode);
    const auto resetPoint = reset->mapToScene(reset->boundingRect().center()).toPoint();
    Test::moveNativePointer(window, resetPoint);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, resetPoint);
    QTRY_VERIFY(!themeConfiguration->busy());
    QTRY_COMPARE(themeConfiguration->values(), themeConfiguration->defaults());
    QTRY_COMPARE(modeControl->property("currentText").toString(), "主题默认");
    QVERIFY(host.theme.dark());
    QCOMPARE(host.theme.mode(), originalMode);
    QCOMPARE(host.theme.transparency(), 0);
    QVERIFY(!host.theme.windowFrosted());
    QCOMPARE(otherConfiguration->values().value("speed").toDouble(), 1.2);
    QCOMPARE(otherConfiguration->values().value("transparency").toInt(), 12);
    QVERIFY(otherConfiguration->reset());
    QTRY_VERIFY(!otherConfiguration->busy());
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(dialog.isNull());
    root->setProperty("galleryOpen", false);
    QVERIFY(select("prism"));
    QTRY_VERIFY(visual(window->contentItem(), "dynamicThemeScene"));
    const auto selected = catalog->selectedTheme();
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QTRY_VERIFY(!visual(window->contentItem(), "dynamicThemeScene"));
    QCOMPARE(catalog->selectedTheme(), selected);
    QVERIFY(!catalog->theme());
    QVERIFY(host.runtime.setEnabled(installation, true));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_VERIFY(visual(window->contentItem(), "dynamicThemeScene"));
    QCOMPARE(catalog->selectedSkin(), originalSkin);
    QVERIFY(catalog->theme()->error.isEmpty());
    QPointer<QQuickItem> minimizedScene(visual(window->contentItem(), "dynamicThemeScene"));
    window->showMinimized();
    QTRY_VERIFY(minimizedScene.isNull());
    window->hide();
}
void PluginRuntimeTest::appearanceInheritedSettings()
{
    Host host;
    host.shell.attachTheme(host.theme);
    host.theme.setMotionEnabled(false);
    host.theme.setMode(ThemeStore::Light);
    const auto installation = installAppearance(host, appearancePackage(host, R"(
        const add=def=>{if(!c.theme.registerTheme(def))throw Error(c.theme.errorMessage)};
        for(const props of [{extends:'custom'},{extends:'transparent'},{extends:'frosted'},{extends:'other:theme:a'},
            {settingsSections:['unknown']},{settingsSections:['accent','accent']},
            {settingsSections:[{id:'panelOpacity',max:101}]},{colorMode:'blue'},{defaultMode:'default'},
            {settingsSections:[{id:'backgroundShade',max:86}]},
            {settingsSections:['backgroundShade','backgroundShade']},
            {material:{transparency:'30'}},{dark:{accent:{color:'#00abcdef'}}},
            {light:{atmosphere:{strength:300}}}]){
            if(c.theme.registerTheme(Object.assign({id:'invalid',title:'Bad'},props)))throw Error('accepted invalid recipe');
        }
        add({id:'a',title:'Night',extends:'echo',colorMode:'dark',material:{windowFrosted:true},
            settingsSections:[{id:'transparency',min:15,max:80,default:45},'panelOpacity','accent','floatingFrost'],
            defaults:{panelOpacity:23,floatingFrosted:true},validate:s=>s.transparency!==44,
            dark:{palette:{main:'#252626'}}});
        add({id:'b',title:'Flip',extends:'echo',material:{transparency:35},resolve:s=>{
            if(s.hostMode!=='light'||typeof s.systemDark!=='boolean'||typeof s.supportsWindowFrost!=='boolean')throw Error('bad state');
            return {colorMode:s.dark?'light':'dark', material:{panelOpacity:s.supportsWindowFrost?66:(s.dark?77:33)},
            atmosphere:{enabled:true,height:63,strength:120},accent:{source:'theme',color:'#aabbcc'}};
        }});
        add({id:'c',title:'Solid',extends:'solid',defaults:{seedColor:'#4080aa'}});
        add({id:'d',title:'Echo',extends:'echo',defaultMode:'light'});
        add({id:'e',title:'Picker',defaultMode:'light',settingsSections:['colorMode','windowFrost'],settingsOrder:'hostFirst',settingsComponent:'Visual.qml'});
        add({id:'f',title:'Reverse',defaultMode:'system',settingsSections:['colorMode',{id:'backgroundShade',min:10,max:60,default:22}],settingsComponent:'Visual.qml'});
        add({id:'g',title:'Daylight',type:'dynamic',defaultMode:'light',settingsSections:[]});
    )"));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *api = host.runtime.context(installation)->appearance();
    auto *catalog = host.theme.extensions();
    const auto key = installation + ":theme:a";
    auto *entry = catalog->find(key);
    QVERIFY(entry);
    QCOMPARE(entry->settingsSections().size(), 5);
    auto *explicitShade = catalog->find(installation + ":theme:f");
    QVERIFY(explicitShade);
    QCOMPARE(explicitShade->settingsSections().size(), 2);
    QCOMPARE(explicitShade->configuration()->defaults().value("backgroundShade").toInt(), 22);
    QVERIFY(!explicitShade->configuration()->patch({{"backgroundShade", 9}}));
    QVERIFY(!explicitShade->configuration()->patch({{"backgroundShade", 61}}));
    auto *daylight = catalog->find(installation + ":theme:g");
    QVERIFY(daylight);
    QCOMPARE(daylight->settingsSections().size(), 1);
    QCOMPARE(daylight->configuration()->defaults().value("backgroundShade"), QVariant(0));
    auto *config = entry->configuration();
    QCOMPARE(config->values().value("transparency").toInt(), 45);
    QVERIFY(!config->patch({{"transparency", 14}}));
    QVERIFY(!config->patch({{"transparency", 44}}));
    QVERIFY(config->patch({{"transparency", 55}}));
    QTRY_VERIFY(!config->busy());
    QCOMPARE(host.theme.transparency(), 0);
    QSignalSpy changed(&host.theme, &ThemeStore::changed);
    QSignalSpy snapshots(api, &EchoPluginAppearance::changed);
    host.theme.setWindowFrostCapability(true, "test");
    QCOMPARE(changed.count(), 0);
    QCOMPARE(snapshots.count(), 1);
    QVERIFY(api->snapshot().value("supportsWindowFrost").toBool());
    QCOMPARE(api->snapshot().value("windowAppearanceError").toString(), "test");
    auto root = productionWindow(host, host.shellSettings);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    QQuickItem *card = nullptr;
    QTRY_VERIFY((card = visual(window->contentItem(), "themeCard-" + key)));
    auto *settings = visual(card, "themeCardSettingsAction");
    QVERIFY(settings && settings->isVisible());
    QVERIFY(QMetaObject::invokeMethod(settings, "click"));
    QQuickItem *control = nullptr;
    QTRY_VERIFY((control = visual(window->contentItem(), "skinTransparencyControl")));
    QVERIFY(!visual(window->contentItem(), "windowFrostControl"));
    QCOMPARE(control->property("minimum").toInt(), 15);
    QCOMPARE(control->property("maximum").toInt(), 80);
    QVERIFY(!visual(window->contentItem(), "themeColorModeControl"));
    auto *apply = visual(window->contentItem(), "applyExtensionTheme");
    QVERIFY(apply && QMetaObject::invokeMethod(apply, "click"));
    QTRY_VERIFY(host.theme.dark() && host.theme.windowFrosted() && host.theme.floatingFrosted());
    QCOMPARE(host.theme.mode(), ThemeStore::Light);
    QCOMPARE(host.theme.main(), QColor("#252626"));
    QCOMPARE(host.theme.panelOpacity(), 23);
    QCOMPARE(host.theme.transparency(), 55);
    for (const auto &id : {"e", "f"}) {
        QTRY_VERIFY(!root->findChild<QObject *>("appearanceSettingsDialog"));
        auto *mixed = visual(window->contentItem(), "themeCard-" + installation + ":theme:" + id);
        QVERIFY(mixed && QMetaObject::invokeMethod(mixed, "settingsRequested"));
        QQuickItem *form = nullptr, *mode = nullptr;
        QTRY_VERIFY((mode = visual(window->contentItem(), "themeColorModeControl")));
        QTRY_VERIFY((form = visual(window->contentItem(), "appearanceSettingsHost")) &&
                    form->property("loaded").toBool());
        QTRY_COMPARE(mode->mapToScene(QPointF()).y() < form->mapToScene(QPointF()).y(),
                     QString(id) == "e");
        auto *options = mode->property("optionModel").value<EchoSelectModel *>();
        QVERIFY(options);
        QCOMPARE(options->count(), QString(id) == "e" ? 5 : 4);
        QTRY_COMPARE(mode->property("currentText").toString(),
                     QString(id) == "e" ? "主题默认" : "跟随软件设置");
        QCOMPARE(options->optionAtSource(1).value("value").toString(),
                 QString(id) == "e" ? "default" : "system");
        if (QString(id) == "e") {
            auto *frost = visual(window->contentItem(), "windowFrostControl");
            QVERIFY(frost && frost->isEnabled());
            host.theme.setWindowFrostCapability(false, {});
            QTRY_VERIFY(!frost->isEnabled());
        }
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("appearanceSettingsDialog"),
                                          "close"));
    }
    QVERIFY(api->useTheme("b"));
    QVERIFY(host.theme.dark());
    QCOMPARE(host.theme.panelOpacity(), 77);
    const auto beforeCapability = changed.count();
    host.theme.setWindowFrostCapability(true, {});
    QCOMPARE(changed.count(), beforeCapability);
    QVERIFY(api->useTheme("d"));
    QVERIFY(api->useTheme("b"));
    QCOMPARE(host.theme.panelOpacity(), 66);
    QCOMPARE(host.theme.transparency(), 35);
    QCOMPARE(host.theme.accent(), QColor("#aabbcc"));
    QVERIFY(host.theme.coverAtmosphere());
    QCOMPARE(api->snapshot().value("atmosphereStrength").toInt(), 120);
    QCOMPARE(api->snapshot().value("effectiveColorMode").toString(), "dark");
    QVERIFY(api->useTheme("g"));
    QCOMPARE(host.theme.backgroundShade(), 0);
    auto *shadeSettings = daylight->configuration();
    QVERIFY(shadeSettings->patch({{"backgroundShade", 41}}));
    QTRY_COMPARE(host.theme.backgroundShade(), 41);
    QVERIFY(shadeSettings->reset());
    QTRY_COMPARE(host.theme.backgroundShade(), 0);
    QVERIFY(api->useTheme("c"));
    QCOMPARE(host.theme.accent(), QColor("#4080aa"));
    QVERIFY(api->useTheme("d"));
    QCOMPARE(host.theme.transparency(), 0);
    auto *echo = catalog->theme()->configuration();
    QCOMPARE(echo->values().value("colorMode").toString(), "default");
    QCOMPARE(echo->values().value("backgroundShade").toInt(), 0);
    QVERIFY(echo->patch({{"windowFrosted", true}, {"transparency", 21}}));
    QTRY_VERIFY(!echo->busy());
    QCOMPARE(host.theme.transparency(), 21);
    QVERIFY(host.theme.windowFrosted());
    QVERIFY(!host.theme.dark());
    QVERIFY(api->useTheme("solid"));
    QVERIFY(api->themes().at(1).toMap().value("selected").toBool());
    QCOMPARE(host.theme.transparency(), 0);
    QVERIFY(!host.theme.windowFrosted());
    QVERIFY(!api->useTheme("transparent"));
    QVERIFY(!api->useTheme("frosted"));
    QVERIFY(!api->useTheme("custom"));
    QVERIFY(api->useTheme("echo"));
    QVERIFY(api->useTheme("a"));
    auto *mixed = visual(window->contentItem(), "themeCard-" + installation + ":theme:e");
    QVERIFY(mixed && QMetaObject::invokeMethod(mixed, "settingsRequested"));
    QPointer<QObject> dialog = root->findChild<QObject *>("appearanceSettingsDialog");
    QTRY_VERIFY(dialog && dialog->property("opened").toBool());
    QPointer<QQuickItem> form = visual(window->contentItem(), "appearanceSettingsHost");
    QTRY_VERIFY(form && form->property("loaded").toBool());
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_VERIFY(!dialog && !form);
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QVERIFY(!host.theme.dark() && !host.theme.windowFrosted());
    QVERIFY(host.runtime.setEnabled(installation, true));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_COMPARE(host.theme.transparency(), 55);
    QVERIFY(catalog->theme()->configuration()->reset());
    QTRY_COMPARE(host.theme.transparency(), 45);
}
void PluginRuntimeTest::appearanceCatalogConfigurationAndRetirement()
{
    Host host;
    host.theme.setMotionEnabled(false);
    auto glassTheme = definitions;
    glassTheme.replace(
        "title:'海洋',",
        "title:'海洋',defaultMode:'dark',settingsSections:['colorMode'],material:{style:'"
        "liquidGlass',"
        "refraction:0.8,dispersion:0.17,blur:5,highlight:0.7,elasticity:0.4,thickness:14},");
    glassTheme.replace("dark:{palette:", "dark:{material:{blur:9},palette:");
    glassTheme.replace("resolve:state=>({palette:", "resolve:state=>({material:{"
                                                    "refraction:state.settings.amount/2},palette:");
    const auto installation = installAppearance(host, appearancePackage(host, glassTheme));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *catalog = host.theme.extensions();
    QCOMPARE(catalog->themes()->rowCount(), 4);
    const auto glass = scope->appearance()->themes().at(3).toMap();
    QCOMPARE(glass.value("type").toString(), "default");
    QVERIFY(!glass.value("builtin").toBool());
    QVERIFY(!glass.value("selected").toBool());
    const auto glassKey = glass.value("key").toString();
    QVERIFY(scope->appearance()->previewTheme(glassKey));
    QVERIFY(host.theme.liquidGlass());
    scope->appearance()->cancelPreview();
    QVERIFY(!host.theme.liquidGlass());
    QVERIFY(scope->appearance()->useTheme(glassKey));
    QVERIFY(scope->appearance()->themes().at(3).toMap().value("selected").toBool());
    QVERIFY(!scope->appearance()->themes().at(0).toMap().value("selected").toBool());
    QVERIFY(scope->appearance()->useTheme("echo"));
    QVERIFY(!host.theme.liquidGlass());
    QCOMPARE(catalog->skins()->rowCount(), 7);
    QVERIFY(catalog->theme() == nullptr);
    QVERIFY(catalog->skin() == nullptr);
    QVERIFY(scope->appearance()->snapshot().contains("themeMetadata"));
    QVERIFY(scope->appearance()->snapshot().value("themeMetadata").isNull());
    QVERIFY(!scope->ui()->state().value("prematurePatch").toBool());
    auto *theme = catalog->entries("theme").first();
    auto *config = theme->configuration();
    QVERIFY(config->active());
    QSignalSpy skinResets(catalog->skins(), &QAbstractItemModel::modelReset);
    QSignalSpy skinCount(catalog->skins(), &AppearanceListModel::countChanged);
    QSignalSpy selection(catalog->skins(), &QAbstractItemModel::dataChanged);
    const auto selectedRole = catalog->skins()->roleNames().key("selected");
    for (const auto &key : QStringList{"lyric", "portrait", "photoWall", "fullCover",
                                       catalog->entries("skin").first()->key, "cover"}) {
        selection.clear();
        QVERIFY(catalog->chooseSkin(key));
        QCOMPARE(selection.size(), 2);
        for (const auto &change : selection)
            QCOMPARE(change.at(2).value<QList<int>>(), QList<int>{selectedRole});
    }
    QCOMPARE(skinResets.size(), 0);
    QCOMPARE(skinCount.size(), 0);
    QVERIFY(!config->patch({{"amount", -1}}));
    QCOMPARE(config->values().value("amount").toInt(), 1);
    QSignalSpy catalogResets(catalog->themes(), &QAbstractItemModel::modelReset);
    QVERIFY(config->patch({{"amount", 1.5}, {"color", "#abcdef"}}));
    QVERIFY(!scope->appearance()->registerTheme(
        host.engine.evaluate("({id:'ocean',title:'replacement'})")));
    QCOMPARE(catalog->entries("theme").first(), theme);
    QTRY_VERIFY(!config->busy());
    QCOMPARE(catalogResets.count(), 0);
    QCOMPARE(config->values().value("amount").toDouble(), 1.5);
    QVERIFY(QFile::exists(scope->dataPath() + "/appearance/theme/ocean.json"));
    QVERIFY(scope->appearance()->useTheme("ocean"));
    QCOMPARE(catalogResets.size(), 0);
    const auto metadata = scope->appearance()->snapshot().value("themeMetadata").toMap();
    QCOMPARE(metadata.value("key").toString(), theme->key);
    QCOMPARE(metadata.value("title").toString(), QString("海洋"));
    QCOMPARE(metadata.value("description").toString(), QString("Actual theme"));
    QCOMPARE(metadata.value("lyricsIcons").toStringList(),
             QStringList({"Flower", "unknown-icon", "Star"}));
    QImage image(80, 80, QImage::Format_RGB32);
    image.fill(Qt::blue);
    const auto picture = host.temporary.filePath("preview.png");
    QVERIFY(image.save(picture));
    host.theme.importBackground(QUrl::fromLocalFile(picture));
    QTRY_VERIFY(host.theme.backgroundPreview());
    QVERIFY(scope->appearance()->snapshot().value("themeMetadata").isNull());
    host.theme.endBackgroundPreview();
    QCOMPARE(scope->appearance()->snapshot().value("themeMetadata").toMap(), metadata);
    // Names remain theme data; each renderer owns its supported icon vocabulary.
    // Reject malformed/unbounded contributions before they enter the catalog.
    for (const auto &icons : QStringList{"null", "'Star'", "[true]", "['']", "['   ']",
                                         "['a'.repeat(129)]", "Array(65).fill('Star')"}) {
        QVERIFY(!scope->appearance()->registerTheme(host.engine.evaluate(
            "({id:'invalid-icons',title:'Invalid',lyricsIcons:" + icons + "})")));
        QVERIFY(!catalog->find(installation + ":theme:invalid-icons"));
    }
    for (const auto &bad : QStringList{"null", "[]", "{style:'invalid'}", "{refraction:1.1}",
                                       "{blur:17}", "{highlight:true}", "{dispersion:'0.3'}",
                                       "{elasticity:-1}", "{thickness:65}", "{style:42}"})
        QVERIFY(!scope->appearance()->registerTheme(
            host.engine.evaluate("({id:'bad-material',title:'Invalid',material:" + bad + "})")));
    const auto material = [&] {
        return host.theme.extensionAppearance().value("material").toMap();
    };
    host.theme.setMode(ThemeStore::Light);
    QVERIFY(host.theme.liquidGlass());
    QCOMPARE(config->values().value("colorMode").toString(), "default");
    QVERIFY(host.theme.dark());
    QVERIFY(config->patch({{"colorMode", "inherit"}}));
    QTRY_VERIFY(!config->busy());
    QVERIFY(!host.theme.dark());
    QCOMPARE(material().value("refraction").toDouble(), .75);
    QCOMPARE(material().value("blur").toInt(), 5);
    QCOMPARE(material().value("elasticity").toDouble(), .4);
    // A theme-only contribution needs neither a graphics capability nor
    // access to the pixels being rendered by the native control.
    QQmlComponent buttons(&host.engine);
    buttons.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
 width: 310; height: 245; visible: true
 Rectangle { id: artwork; anchors.fill: parent; color: "white" }
 EchoGlassSurface {
     id: capture
     target: group; artwork: artwork; captureOnly: true
     radius: 0; tint: "transparent"
 }
 EchoGlassButton {
     id: group
     objectName: "glassGroup"
     backdrop: capture; buttonGroup: true
     x: 16; y: 190; width: 110; height: 36
 }
 EchoButton { objectName: "glassAction"; text: "播放"; width: 110; height: 36; x: 16; y: 20 }
 EchoIconButton { objectName: "glassIcon"; glyph: "play"; width: 32; height: 44; x: 150; y: 16 }
 EchoSoftButton { objectName: "glassSoft"; text: "更多"; width: 110; height: 36; x: 16; y: 76 }
 EchoSelect { objectName: "glassSelect"; model: ["列表"]; width: 130; height: 36; x: 150; y: 76 }
 EchoTextField { objectName: "glassInput"; width: 110; height: 36; x: 16; y: 132 }
 EchoSpinBox { objectName: "glassSpin"; width: 130; height: 36; x: 150; y: 132 }
})",
                    QUrl("qrc:/theme-material-controls.qml"));
    std::unique_ptr<QObject> controls(buttons.create());
    QVERIFY2(controls, qPrintable(buttons.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(controls.get());
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *group = visual(window->contentItem(), "glassGroup");
    QVERIFY(group);
    for (const auto &name :
         {"glassAction", "glassIcon", "glassSoft", "glassSelect", "glassInput", "glassSpin"}) {
        auto *action = visual(window->contentItem(), name);
        QVERIFY2(action, name);
        QVERIFY(!visual(action, "glassButtonLens"));
    }
    QTRY_VERIFY(visual(group, "glassButtonLens"));
    auto *lens = visual(group, "glassButtonLens");
    QVERIFY(lens->property("shellLens").toBool());
    QCOMPARE(lens->property("material").toMap().value("refraction").toDouble(), .75);
    QCOMPARE(lens->property("cornerRadius").toDouble(), group->height() / 2);
    QVERIFY(host.theme.overrides().put(
        "standard", {{"light", QVariantMap{{"material", QVariantMap{{"style", "standard"}}}}}}, 1,
        {}));
    QTRY_VERIFY(!visual(group, "glassButtonLens"));
    host.theme.overrides().remove("standard");
    QTRY_VERIFY(visual(group, "glassButtonLens"));
    QCOMPARE(host.theme.main(), QColor("#cee1ed"));
    host.theme.setMode(ThemeStore::Dark);
    QCOMPARE(host.theme.main(), QColor("#102030"));
    QCOMPARE(material().value("blur").toInt(), 9);
    QCOMPARE(material().value("thickness").toInt(), 14);
    const auto selected = catalog->selectedTheme();
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QVERIFY(catalog->theme() == nullptr);
    QCOMPARE(catalog->selectedTheme(), selected);
    QVERIFY(!host.theme.liquidGlass());
    QTRY_VERIFY(!visual(group, "glassButtonLens"));
    QVERIFY(host.theme.main() != QColor("#102030"));
    QVERIFY(host.runtime.setEnabled(installation, true));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_VERIFY(catalog->theme());
    QVERIFY(host.theme.liquidGlass());
    QCOMPARE(catalog->theme()->configuration()->values().value("amount").toDouble(), 1.5);
    QCOMPARE(catalog->theme()->configuration()->values().value("colorMode").toString(), "inherit");
    QCOMPARE(host.theme.main(), QColor("#102030"));
    // An accepted write must drain before the update snapshots private data.
    QVERIFY(catalog->theme()->configuration()->patch({{"amount", 1.75}}));
    QSignalSpy updateFinished(&host.runtime, &PluginRuntime::managementFinished);
    QVERIFY(host.runtime.installDirectory(
        appearancePackage(host, definitions + "throw new Error('appearance update rollback');")));
    QTRY_VERIFY(!updateFinished.isEmpty());
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_VERIFY(catalog->theme());
    QCOMPARE(catalog->theme()->configuration()->values().value("amount").toDouble(), 1.75);
    QVERIFY(catalog->previewTheme(catalog->theme()->key));
    QVERIFY(catalog->previewing());
    host.theme.selectSolid(QColor());
    QVERIFY(catalog->previewing());
    host.theme.setMode(ThemeStore::Light);
    QVERIFY(!host.theme.dark());
    auto *previewSettings = catalog->theme()->configuration();
    QVERIFY(previewSettings->patch({{"colorMode", "default"}}));
    QTRY_VERIFY(!previewSettings->busy());
    QVERIFY(host.theme.dark());
    QCOMPARE(host.theme.effectiveColorMode(), "dark");
    QCOMPARE(host.theme.mode(), ThemeStore::Light);
    host.theme.adoptSystemScheme(Qt::ColorScheme::Light);
    QVERIFY(host.theme.dark());
    QVERIFY(previewSettings->patch({{"colorMode", "system"}}));
    QTRY_VERIFY(!previewSettings->busy());
    QVERIFY(!host.theme.dark());
    host.theme.adoptSystemScheme(Qt::ColorScheme::Dark);
    QVERIFY(host.theme.dark());
    QVERIFY(previewSettings->patch({{"colorMode", "inherit"}}));
    QTRY_VERIFY(!previewSettings->busy());
    QVERIFY(!host.theme.dark() && !host.theme.colorModeOverridden());
    host.theme.setMode(ThemeStore::Dark);
    catalog->cancelPreview();
    QVERIFY(!catalog->previewing());
    host.theme.selectEcho();
    QVERIFY(catalog->selectedTheme().isEmpty());
}
void PluginRuntimeTest::appearanceProductionThemeSkinAndMini()
{
    Host host;
    host.theme.setMotionEnabled(false);
    ShellSettings settings(host.settings);
    const auto sampleScale = qEnvironmentVariable("ECHO_APPEARANCE_TEST_SCALE").toDouble();
    for (int step = 0; step < 20 && sampleScale > settings.uiScale() + .001; ++step)
        settings.zoomIn();
    const auto installation = installAppearance(host, appearancePackage(host, definitions));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto root = productionWindow(host, settings);
    QVERIFY(root);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(Test::prepareNativeInput(window));
    auto *catalog = host.theme.extensions();
    auto *theme = catalog->entries("theme").first();
    QQuickItem *themeView = nullptr;
    QTRY_VERIFY((themeView = visual(window->contentItem(), "themeCatalog")));
    QTRY_COMPARE(themeView->property("count").toInt(), 4);
    // Exercise the actual production card's chosen signal, not a mock catalog.
    QQuickItem *themeCard = nullptr;
    QTRY_VERIFY(([&] {
        for (auto item : themeView->childItems())
            for (auto card : item->childItems())
                if (card->property("entryKey").toString() == theme->key)
                    themeCard = card;
        return themeCard != nullptr;
    })());
    QVERIFY(QMetaObject::invokeMethod(themeCard, "chosen"));
    QTRY_COMPARE(catalog->theme(), theme);
    const auto captures = qEnvironmentVariable("ECHO_APPEARANCE_CAPTURE_DIR");
    if (!captures.isEmpty()) {
        QDir().mkpath(captures);
        QTest::qWait(160);
        QVERIFY(window->grabWindow().save(captures + "/theme-center.png"));
    }

    auto *mini = root->findChild<QQuickWindow *>("productionAppearanceMini");
    QVERIFY(mini);
    auto *miniHost = visual(mini->contentItem(), "pluginMiniThemeHost");
    QVERIFY(miniHost);
    QTRY_VERIFY(miniHost->property("loaded").toBool());
    QPointer<QQuickItem> miniVisual = visual(mini->contentItem(), "actualAppearanceVisual");
    QVERIFY(miniVisual);
    auto *parts = host.runtime.context(installation)->ui()->parts();
    auto *miniPart = parts->queryUnique(
        {{"key", "actualAppearanceVisual"}, {"owner", "test.appearance"}, {"surface", "mini"}});
    QVERIFY(miniPart && miniPart->registration()->target() == miniVisual);
    QVERIFY(miniPart->persistent());
    QVERIFY(miniVisual->property("creationWidth").toReal() > 0);
    QPointer<AppearanceConfiguration> configuration =
        miniVisual->property("configuration").value<AppearanceConfiguration *>();
    QVERIFY(configuration != theme->configuration());
    QCOMPARE(configuration->values(), theme->configuration()->values());
    QPointer<EchoPluginViewContext> view =
        miniVisual->property("page").value<EchoPluginViewContext *>();
    QVERIFY(view && view->active());
    auto *presentation = miniVisual->property("plugin").value<EchoPluginContext *>();
    QVERIFY(presentation && presentation != host.runtime.context(installation));
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    QVERIFY(registry);
    QTRY_COMPARE(registry->styleCount(), 1);
    QTRY_VERIFY(
        host.runtime.context(installation)->ui()->state().value("presentationTicks").toInt() > 1);
    mini->hide();
    QVERIFY(!view || !view->active());
    QVERIFY(!configuration || !configuration->patch({{"amount", 2}}));
    QCOMPARE(registry->styleCount(), 0);
    if (view) {
        auto *expired = view->command("volume", {{"value", 1}});
        QVERIFY(expired);
        QCOMPARE(expired->state(), EchoPluginOperation::Failed);
    }
    const auto stoppedTicks =
        host.runtime.context(installation)->ui()->state().value("presentationTicks");
    QTest::qWait(60);
    QCOMPARE(host.runtime.context(installation)->ui()->state().value("presentationTicks"),
             stoppedTicks);

    QTRY_VERIFY(miniVisual.isNull());
    mini->show();
    QTRY_VERIFY(miniHost->property("loaded").toBool());
    auto *beforeSession = visual(miniHost, "actualAppearanceVisual");
    QVERIFY(beforeSession);
    auto *oldScope = beforeSession->property("plugin").value<EchoPluginContext *>();
    QVERIFY(oldScope);
    QPointer<QObject> oldSessionVisual = beforeSession;
    QVERIFY(QMetaObject::invokeMethod(&host.api, "sessionChanged", Q_ARG(quint64, 1)));
    QVERIFY(!oldScope->active());
    QVERIFY(!oldScope->ui()->setState({{"stale", true}}));
    QTRY_VERIFY(oldSessionVisual.isNull());
    QTRY_VERIFY(miniHost->property("loaded").toBool());
    auto *miniCard = visual(mini->contentItem(), "miniPlayerCard");
    QVERIFY(miniCard);
    miniCard->setOpacity(0);
    QTRY_VERIFY(!miniHost->property("loaded").toBool());
    QCOMPARE(registry->styleCount(), 0);
    miniCard->setOpacity(1);
    QTRY_VERIFY(miniHost->property("loaded").toBool());
    miniCard->setX(-miniCard->width() * 2);
    QTRY_VERIFY(!miniHost->property("loaded").toBool());
    miniCard->setX(0);
    QTRY_VERIFY(miniHost->property("loaded").toBool());
    const auto showThemeSettings = [&] {
        QQuickItem *card = nullptr;
        auto *grid = visual(window->contentItem(), "themeCatalog");
        if (grid)
            for (auto *item : grid->childItems())
                for (auto *candidate : item->childItems())
                    if (candidate->property("entryKey").toString() == theme->key)
                        card = candidate;
        return card && QMetaObject::invokeMethod(card, "settingsRequested");
    };
    QVERIFY(showThemeSettings());
    QPointer<QObject> themeDialog;
    QTRY_VERIFY((themeDialog = root->findChild<QObject *>("appearanceSettingsDialog")));
    QQuickItem *themeForm = nullptr;
    QTRY_VERIFY((themeForm = visual(window->contentItem(), "appearanceSettingsHost")));
    QTRY_VERIFY(themeForm->property("loaded").toBool());
    auto *themeViewport = themeForm->parentItem();
    while (themeViewport && !themeViewport->property("contentY").isValid())
        themeViewport = themeViewport->parentItem();
    QVERIFY(themeViewport);
    QVERIFY(themeViewport->height() > 0);
    QTRY_VERIFY2(themeViewport->property("contentHeight").toReal() > themeViewport->height(),
                 qPrintable(QString("content=%1 viewport=%2 form=%3 implicit=%4 dialog=%5")
                                .arg(themeViewport->property("contentHeight").toReal())
                                .arg(themeViewport->height())
                                .arg(themeForm->height())
                                .arg(themeForm->implicitHeight())
                                .arg(themeDialog->property("height").toReal())));
    if (!captures.isEmpty())
        QVERIFY(window->grabWindow().save(captures + "/theme-settings.png"));
    QVERIFY(QMetaObject::invokeMethod(themeDialog, "close"));
    QTRY_VERIFY(themeDialog.isNull());
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
    auto *page = root->findChild<QObject *>("playbackPage");
    QVERIFY(page);
    QTRY_VERIFY(page->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(page, "openSkins"));
    QQuickItem *skinCatalog = nullptr;
    QTRY_VERIFY((skinCatalog = visual(window->contentItem(), "lyricSkinCatalog")));
    QTRY_COMPARE(skinCatalog->property("count").toInt(), 7);
    QQuickItem *pluginCard = nullptr;
    QTRY_VERIFY((pluginCard = visual(skinCatalog, "pluginLyricSkinCard")));
    auto *gear = visual(pluginCard, "lyricSkinCardSettings");
    QVERIFY(gear && gear->isVisible());
    const auto selectionBeforeEdit = catalog->selectedSkin();
    QVERIFY(QMetaObject::invokeMethod(gear, "clicked"));
    auto *editor = visual(window->contentItem(), "pluginSkinSettingsHost");
    QVERIFY(editor);
    QTRY_VERIFY(editor->property("loaded").toBool());
    QCOMPARE(editor->property("entry").value<AppearanceEntry *>(),
             catalog->entries("skin").first());
    QCOMPARE(catalog->selectedSkin(), selectionBeforeEdit);
    auto *back = visual(window->contentItem(), "lyricSkinSettingsBack");
    QVERIFY(back && QMetaObject::invokeMethod(back, "clicked"));
    QTRY_VERIFY(!editor->property("loaded").toBool());
    QVERIFY(skinCatalog->isVisible());
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope->appearance()->useSkin("wide"));
    auto *skinHost = visual(window->contentItem(), "pluginPlaybackSkinHost");
    QVERIFY(skinHost);
    QTRY_VERIFY(skinHost->property("loaded").toBool());
    auto *native = visual(window->contentItem(), "nativePlaybackContents");
    QVERIFY(native);
    QVERIFY(!native->isVisible());
    auto *chrome = visual(window->contentItem(), "playbackWindowChrome");
    QVERIFY(chrome);
    QVERIFY(!chrome->isVisible());
    auto *skinVisual = visual(skinHost, "actualAppearanceVisual");
    auto *skinPart = parts->queryUnique(
        {{"key", "actualAppearanceVisual"}, {"owner", "test.appearance"}, {"surface", "playback"}});
    QVERIFY(skinPart && skinPart->registration()->target() == skinVisual);
    QVERIFY(skinVisual);
    QVERIFY(skinVisual->mapRectToScene(skinVisual->boundingRect()).width() >= 1000);
    QVERIFY(skinVisual->mapRectToScene(skinVisual->boundingRect()).height() >= 700);
    if (!captures.isEmpty())
        QVERIFY(window->grabWindow().save(captures + "/playback-takeover.png"));

    QPointer<QQuickItem> originalSkin = skinVisual;
    auto *wrapper =
        scope->ui()->parts()->contribute("skin-wrapper", {{"role", "playback.page"}},
                                         {{"operation", "wrap"}, {"component", "Wrapper.qml"}});
    QVERIFY(wrapper);
    auto keepWrapper = host.engine.newQObject(wrapper);
    QTRY_VERIFY(visual(window->contentItem(), "appearanceCompositionWrapper"));
    QTRY_VERIFY(skinHost->property("loaded").toBool());
    QVERIFY(originalSkin);
    QCOMPARE(visual(skinHost, "actualAppearanceVisual"), originalSkin.data());
    wrapper->dispose();
    QTRY_VERIFY(!visual(window->contentItem(), "appearanceCompositionWrapper"));
    QTRY_VERIFY(skinHost->property("loaded").toBool());
    QVERIFY(originalSkin);
    QCOMPARE(visual(skinHost, "actualAppearanceVisual"), originalSkin.data());

    QCOMPARE(skinVisual->property("configuration").value<AppearanceConfiguration *>()->values(),
             catalog->skin()->configuration()->values());
    auto *selectedCard = visual(skinCatalog, "pluginLyricSkinCard");
    QVERIFY(selectedCard);
    QVERIFY(QMetaObject::invokeMethod(selectedCard, "chosen"));
    QQuickItem *settingsHost = nullptr;
    QTRY_VERIFY((settingsHost = visual(window->contentItem(), "pluginSkinSettingsHost")));
    QTRY_VERIFY(settingsHost->property("loaded").toBool());
    auto *formVisual = visual(settingsHost, "actualAppearanceVisual");
    QVERIFY(formVisual);
    auto *formConfig = formVisual->property("configuration").value<AppearanceConfiguration *>();
    QVERIFY(formConfig && formConfig->patch({{"color", "#336699"}}));
    QTRY_COMPARE(skinVisual->property("configuration")
                     .value<AppearanceConfiguration *>()
                     ->values()
                     .value("color")
                     .toString(),
                 QString("#336699"));
    QQuickItem *viewport = settingsHost->parentItem();
    while (viewport && !viewport->property("contentY").isValid())
        viewport = viewport->parentItem();
    QVERIFY(viewport);
    QVERIFY(viewport->property("contentHeight").toReal() > viewport->height());
    ulong stamp = 10000;
    const auto wheel = [&](QPoint delta, Qt::ScrollPhase phase) {
        const auto pos = viewport->mapToScene({viewport->width() * .2, viewport->height() * .5});
        QWheelEvent event(pos, window->mapToGlobal(pos.toPoint()), delta, delta * 2, Qt::NoButton,
                          Qt::NoModifier, phase, false);
        event.setTimestamp(stamp += 16);
        QCoreApplication::sendEvent(window, &event);
    };
    wheel({}, Qt::ScrollBegin);
    for (int i = 0; i < 40 && !viewport->property("atYEnd").toBool(); ++i) {
        wheel({0, -100}, Qt::ScrollUpdate);
        QTest::qWait(16);
    }
    wheel({}, Qt::ScrollEnd);
    QTRY_VERIFY(viewport->property("contentY").toReal() > 0);
    QTRY_VERIFY(viewport->property("atYEnd").toBool());
    if (!captures.isEmpty())
        QVERIFY(window->grabWindow().save(captures + "/skin-settings-scrolled.png"));

    QVERIFY(QMetaObject::invokeMethod(page, "close"));
    QTRY_VERIFY(!skinHost->property("loaded").toBool());
    QVERIFY(showThemeSettings());
    QTRY_VERIFY((themeDialog = root->findChild<QObject *>("appearanceSettingsDialog")));
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QTRY_VERIFY(!miniHost->property("loaded").toBool());
    QTRY_VERIFY(themeDialog.isNull());
}
void PluginRuntimeTest::appearanceSkinRestart()
{
    const auto profile = qEnvironmentVariable("ECHO_TEST_SKIN_PROFILE");
    if (!profile.isEmpty()) {
        auto host = std::make_unique<Host>(nullptr, false, nullptr, profile);
        const auto installation = installBackgroundSkins(*host);
        QVERIFY(!installation.isEmpty());
        QVERIFY(host->theme.extensions()->chooseSkin(installation + ":skin:shared"));
        QSignalSpy drained(&host->runtime, &PluginRuntime::closed);
        host.reset();
        QCOMPARE(drained.count(), 1);
        return;
    }

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QProcess firstRun;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("ECHO_TEST_SKIN_PROFILE", directory.path());
    firstRun.setProcessEnvironment(environment);
    firstRun.setProcessChannelMode(QProcess::MergedChannels);
    firstRun.start(QCoreApplication::applicationFilePath(), {"appearanceSkinRestart"});
    QVERIFY(firstRun.waitForFinished(20000));
    QCOMPARE(firstRun.exitStatus(), QProcess::NormalExit);
    QVERIFY2(firstRun.exitCode() == 0, firstRun.readAll().constData());

    Host host({}, false, nullptr, directory.path());
    const auto installation = host.runtime.installationForId("test.runtime");
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *catalog = host.theme.extensions();
    QCOMPARE(catalog->selectedSkin(), installation + ":skin:shared");
    QVERIFY(catalog->skin());
    host.theme.setMotionEnabled(false);
    auto root = productionWindow(host, host.shellSettings);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QMetaObject::invokeMethod(window, "openPlayback"));
    auto *skin = window->findChild<AppearanceHost *>("pluginPlaybackSkinHost");
    QVERIFY(skin);
    QTRY_VERIFY(skin->loaded());
    QCOMPARE(skin->entry(), catalog->skin());
    const auto frame = window->grabWindow();
    QVERIFY(!frame.isNull());
    QCOMPARE(frame.pixelColor(frame.rect().center()), QColor("#22cc44"));

    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QTRY_VERIFY(!skin->loaded());
    QCOMPARE(catalog->selectedSkin(), QString("cover"));
    QCOMPARE(host.settings.value(SettingsKeys::Appearance::ExtensionSkin).toString(), "cover");
}
void PluginRuntimeTest::appearanceSkinHostBackground()
{
    Host host;
    host.theme.setMotionEnabled(false);
    const auto installation = installBackgroundSkins(host);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *api = scope->appearance();
    auto *prefs = host.playback.lyricAppearance();
    prefs->setDynamicAlbumCover(false);
    prefs->setBackgroundStyle("soft");
    QImage art(256, 256, QImage::Format_RGB32);
    art.fill(QColor("#ff5522"));
    QPainter(&art).fillRect(0, 128, 256, 128, QColor("#2255ff"));
    const auto path = host.temporary.filePath("cover.png");
    QVERIFY(art.save(path));
    PlaybackTrack track;
    track.id = "skin-background";
    track.cover = QUrl::fromLocalFile(path).toString();
    PlaybackServiceTestAccess::favoriteTrack(host.playback, track);
    auto root = productionWindow(host, host.shellSettings);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
    auto *page = root->findChild<QObject *>("playbackPage");
    QVERIFY(page);
    auto *background = page->property("backgroundSurface").value<QQuickItem *>();
    auto *skin = page->findChild<AppearanceHost *>("pluginPlaybackSkinHost");
    auto *body = page->findChild<QQuickItem *>("nativePlaybackContents");
    auto *chrome = page->findChild<QQuickItem *>("playbackCollapseAction");
    QVERIFY(background && skin && body && chrome);
    QTRY_VERIFY(background->property("blurReady").toBool());
    QPointer<QQuickItem> surface = visual(background, "playbackBackgroundSurface");
    QVERIFY(surface);
    // blurReady precedes the queued filter passes. Take the reference only
    // after the prepared cover has replaced the material fallback.
    QTRY_VERIFY(surface && surface->property("currentArtwork").value<QObject *>());
    const bool gpu = window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;
    QImage frame;
    const auto captureReady = [&] {
        frame = window->grabWindow();
        if (frame.isNull())
            return false;
        const QColor pixel = frame.pixelColor(frame.width() / 5, frame.height() / 12);
        return !gpu || pixel.red() > pixel.blue();
    };
    QTRY_VERIFY(captureReady());
    const QPoint top(frame.width() / 5, frame.height() / 12);
    const QPoint bottom(top.x(), frame.height() * 3 / 4);
    QVERIFY(api->useSkin("shared"));
    QTRY_VERIFY(skin->loaded());
    QVERIFY(!body->isVisible());
    QVERIFY(!page->property("resourceActive").toBool());
    QVERIFY(chrome->isVisible());
    QVERIFY(background->isVisible() && background->property("resourceActive").toBool());
    QVERIFY(surface && surface->isVisible());
    QCOMPARE(visual(background, "playbackBackgroundSurface"), surface.data());
    const auto shared = window->grabWindow();
    QVERIFY(!shared.isNull());
    const auto captures = qEnvironmentVariable("ECHO_APPEARANCE_CAPTURE_DIR");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(frame.save(captures + "/native-background.png"));
        QVERIFY(shared.save(captures + "/skin-background.png"));
    }
    QCOMPARE(shared.pixelColor(shared.rect().center()), QColor("#22cc44"));
    if (gpu) {
        QCOMPARE(shared.pixelColor(top), frame.pixelColor(top));
        QVERIFY(shared.pixelColor(top).red() > shared.pixelColor(top).blue());
        QVERIFY(shared.pixelColor(bottom).blue() > shared.pixelColor(bottom).red());
    }
    host.theme.setMotionEnabled(true);
    const auto next = host.temporary.filePath("next.png");
    QVERIFY(art.flipped(Qt::Vertical).save(next));
    track.cover = QUrl::fromLocalFile(next).toString();
    PlaybackServiceTestAccess::favoriteTrack(host.playback, track);
    QTRY_VERIFY(surface && surface->property("transition").toReal() > 0);
    QTRY_VERIFY(surface && !surface->property("incomingArtwork").value<QObject *>());
    if (gpu)
        QTRY_VERIFY(window->grabWindow().pixelColor(top).blue() > shared.pixelColor(top).blue());
    prefs->setBackgroundStyle("flow");
    prefs->setFreezeOnPause(false);
    QTRY_VERIFY(background->property("phase").toReal() > 0);
    prefs->setFreezeOnPause(true);
    QVERIFY(!background->property("animating").toBool());
    host.theme.setWindowFrosted(true);
    QTRY_VERIFY(!surface);
    QCOMPARE(background->property("materialOpacity").toReal(), .55);
    host.theme.setWindowFrosted(false);
    host.theme.setTransparency(40);
    QCOMPARE(background->property("materialOpacity").toReal(), .6);
    for (const auto &id : {"own", "legacy"}) {
        QTRY_VERIFY(background->property("blurReady").toBool());
        QVERIFY(api->useSkin(id));
        QTRY_VERIFY(skin->loaded());
        QVERIFY(!body->isVisible());
        QVERIFY(!background->isVisible());
        QVERIFY(!background->property("blurActive").toBool());
        QVERIFY(api->useSkin("shared"));
        QTRY_VERIFY(skin->loaded());
        QVERIFY(background->isVisible());
    }
    QVERIFY(QMetaObject::invokeMethod(page, "close"));
    QTRY_VERIFY(background->opacity() > 0 && background->opacity() < 1);
    QCOMPARE(background->opacity(), skin->opacity());
    QCOMPARE(background->opacity(), chrome->opacity());
    QTRY_VERIFY(!skin->loaded());
    QTRY_VERIFY(!background->property("blurActive").toBool());
    host.theme.setMotionEnabled(false);
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
    QTRY_VERIFY(skin->loaded() && background->property("blurReady").toBool());
    surface = visual(background, "playbackBackgroundSurface");
    QVERIFY(surface);
    window->hide();
    QTRY_VERIFY(!skin->loaded() && !surface);
    window->show();
    QTRY_VERIFY(skin->loaded() && background->property("blurReady").toBool());
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_VERIFY(!skin->loaded() && body->isVisible());
    QVERIFY(background->isVisible());
}
void PluginRuntimeTest::appearanceWallpaperHostBackground()
{
    Host host;
    const auto installation = installBackgroundSkins(host);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    QVERIFY(scope->appearance()->useSkin("shared"));
    // Leave desktop mounting disabled. Exercise the real follow-mode window
    // with a local exposure signal and no change to the system wallpaper.
    WallpaperController controller(host.settings, false);
    QQmlComponent component(&host.engine, QUrl("qrc:/qt/qml/EchoMusic/Shell/LyricWallpaper.qml"));
    QScopedPointer<QObject> root(
        component.createWithInitialProperties({{"controller", QVariant::fromValue(&controller)},
                                               {"playback", QVariant::fromValue(&host.playback)},
                                               {"surfaceKey", "test"},
                                               {"fps", 30},
                                               {"width", 480},
                                               {"height", 320}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.data());
    QVERIFY(window);
    window->show();
    window->setProperty("exposed", true);
    auto *skin = window->findChild<AppearanceHost *>();
    QVERIFY(skin);
    QTRY_VERIFY(skin->loaded());
    auto *owner = window->findChild<QObject *>("wallpaperBackgroundOwner");
    QVERIFY(owner);
    QPointer<QObject> background = owner->property("item").value<QObject *>();
    QVERIFY(background && background->property("resourceActive").toBool());
    QVERIFY(background->property("externalClock").value<QObject *>());
    QVERIFY(scope->appearance()->useSkin("legacy"));
    QTRY_VERIFY(skin->loaded() && !background);
    QVERIFY(scope->appearance()->useSkin("shared"));
    QTRY_VERIFY(skin->loaded() && owner->property("item").value<QObject *>());
    controller.setOption("follow", 0);
    QTRY_VERIFY(!skin->loaded() && !owner->property("item").value<QObject *>());
}
void PluginRuntimeTest::appearanceNativeFallbackRetirement_data()
{
    QTest::addColumn<QString>("action");
    for (const auto &action : {QString("close"), QString("hide"), QString("minimize")})
        QTest::newRow(qPrintable(action)) << action;
}
void PluginRuntimeTest::appearanceNativeFallbackRetirement()
{
    QFETCH(QString, action);
    Host host;
    host.theme.setMotionEnabled(false);
    ShellSettings settings(host.settings);
    const auto installation = installAppearance(host, appearancePackage(host, definitions));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto root = productionWindow(host, settings);
    QVERIFY(root);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    QVERIFY(host.runtime.context(installation)->appearance()->useSkin("wide"));
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
    auto *page = root->findChild<QObject *>("playbackPage");
    QVERIFY(page);
    auto *skin = page->findChild<AppearanceHost *>("pluginPlaybackSkinHost");
    auto *native = page->findChild<QObject *>("coverPlaybackOwner");
    QVERIFY(skin && native);
    QTRY_VERIFY(skin->loaded());
    QTRY_VERIFY(!native->property("item").value<QObject *>());
    QSignalSpy warnings(&host.engine, &QQmlEngine::warnings);
    QSignalSpy fallbackCreations(native, SIGNAL(itemChanged()));
    for (int cycle = 0; cycle < 3; ++cycle) {
        fallbackCreations.clear();
        QQmlIncubationController held;
        auto *normal = host.engine.incubationController();
        host.engine.setIncubationController(&held);
        const auto restore = qScopeGuard([&] { host.engine.setIncubationController(normal); });
        if (action == "close")
            QVERIFY(QMetaObject::invokeMethod(page, "close"));
        else if (action == "hide")
            window->hide();
        else
            window->showMinimized();
        QTRY_VERIFY(!skin->loaded());
        QVERIFY2(!native->property("active").toBool(),
                 "A retiring plugin skin started the hidden native fallback");
        QVERIFY(!native->property("item").value<QObject *>());
        QCOMPARE(fallbackCreations.size(), 0);
        held.incubateFor(1);
        host.engine.setIncubationController(normal);
        if (action == "close")
            QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
        else
            window->showNormal();
        QTRY_VERIFY(skin->loaded());
        QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    }
    QCOMPARE(warnings.size(), 0);
}
void PluginRuntimeTest::appearanceErrorsAndActivationRollback()
{
    Host host;
    QSignalSpy teardownWarnings(&host.engine, &QQmlEngine::warnings);
    QSignalSpy failures(&host.runtime, &PluginRuntime::pluginFailed);
    const auto failed = installAppearance(
        host, appearancePackage(host, definitions + "throw new Error('activation rollback');"));
    QVERIFY(failed.isEmpty());
    QVERIFY(!failures.isEmpty());
    QVERIFY(failures.last()[1].toString().contains("activation rollback"));
    QCOMPARE(host.theme.extensions()->themes()->rowCount(), 3);
    QCOMPARE(host.theme.extensions()->skins()->rowCount(), 6);
    const auto second = installAppearance(host,
                                          appearancePackage(host, R"(
 if(c.theme.registerTheme({id:"invalid",title:"Invalid",defaults:{},validate:()=>{throw "bad configuration";}}))throw new Error("primitive throw accepted");
 c.theme.registerTheme({id:'good',title:'Good',miniComponent:'Visual.qml'});
 c.theme.registerSkin({id:'nested',title:'Nested',component:'Nested.qml'});
 c.theme.registerSkin({id:'redirect',title:'Redirect',component:'Redirect.qml'});
 const handle=c.theme.registerSkin({id:'broken',title:'Broken',component:'Bad.qml'});
 if(!handle)throw new Error(c.theme.errorMessage);
)",
                                                            "test.bad-skin"),
                                          "test.bad-skin");
    QCOMPARE(host.runtime.state(second), PluginRuntime::Active);
    ShellSettings settings(host.settings);
    auto root = productionWindow(host, settings);
    QVERIFY(root);
    auto *scope = host.runtime.context(second);
    QVERIFY(scope->appearance()->useSkin("broken"));
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openPlayback"));
    QTRY_COMPARE(host.theme.extensions()->selectedSkin(), QString("cover"));
    QCOMPARE(host.runtime.state(second), PluginRuntime::Active);
    QVERIFY(!host.theme.extensions()->entries("skin").first()->errorMessage().isEmpty());
    QVERIFY(scope->appearance()->useTheme("good"));
    QVERIFY(scope->appearance()->useSkin("nested"));
    QTRY_COMPARE(host.theme.extensions()->selectedSkin(), QString("cover"));
    QVERIFY(host.theme.extensions()
                ->find(second + ":skin:nested")
                ->errorMessage()
                .contains("nested runtime failure"));
    QVERIFY(host.theme.extensions()->theme());
    QVERIFY(host.theme.extensions()->theme()->errorMessage().isEmpty());
    QCOMPARE(host.runtime.state(second), PluginRuntime::Active);
    QVERIFY(scope->appearance()->useSkin("redirect"));
    QTRY_COMPARE(host.theme.extensions()->selectedSkin(), QString("cover"));
    QTest::qWait(20);
    for (const auto &arguments : teardownWarnings)
        for (const auto &warning : arguments.first().value<QList<QQmlError>>())
            QVERIFY2(!warning.description().contains("Cannot read property"),
                     qPrintable(warning.toString()));
    QVERIFY(host.theme.extensions()->find(second + ":skin:redirect")->errorMessage().isEmpty());
}
void PluginRuntimeTest::playbackPresentationAndFloatingSdk()
{
    Host host;
    connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
            host.runtime.permissions(), [&host](const QString &id, const QVariantMap &) {
                host.runtime.permissions()->decide(id, true);
            });
    const auto installation =
        installAppearance(host, appearancePackage(host, "", "test.appearance", true));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    auto *player = scope->player();
    auto *volume = player->control("volume", {{"value", 64.}});
    QTRY_COMPARE(volume->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.playback.volume(), 64.);
    auto *invalid = player->control("volume", {{"value", 151.}});
    QCOMPARE(invalid->state(), EchoPluginOperation::Failed);
    auto *mode = player->control("mode", {{"value", 2}});
    QTRY_COMPARE(mode->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.playback.playMode(), PlaybackService::Shuffle);
    QCOMPARE(player->snapshot().value("playMode").toInt(), 2);
    QVERIFY(player->lyricSnapshot().property("lines").isObject());
    QVERIFY(player->snapshot().contains("revision"));
    auto *windows = scope->windows();
    QVERIFY(windows->snapshot().value("available").toBool());
    auto *show = windows->command("desktop", "show");
    QTRY_COMPARE(show->state(), EchoPluginOperation::Succeeded);
    QVERIFY(host.floating.desktopEnabled());
    auto *hide = windows->command("desktop", "hide");
    QTRY_COMPARE(hide->state(), EchoPluginOperation::Succeeded);
    QVERIFY(!host.floating.desktopEnabled());
    const auto base = scope->font();
    const auto font = scope->fonts()->build({"follow"}, 27, 650, 1.2);
    QCOMPARE(font.families(), base.families());
    QCOMPARE(font.pixelSize(), 27);
    QCOMPARE(font.weight(), QFont::Weight(650));
    QObject owner;
    owner.setProperty("active", true);
    EchoPluginViewContext view(*scope, "mini", &owner);
    auto *pending = view.command("volume", {{"value", 70.}});
    owner.setProperty("active", false);
    QTRY_COMPARE(pending->state(), EchoPluginOperation::Canceled);
    QCOMPARE(host.playback.volume(), 64.);
}

void PluginRuntimeTest::appearancePreviewCatalogAndFloatingIsolation()
{
    Host host;
    const auto path = appearancePackage(host, definitions);
    const auto installation = installAppearance(host, path);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *api = scope->appearance();
    auto *catalog = host.theme.extensions();
    QVERIFY(api->useTheme("ocean"));
    const auto themeKey = catalog->selectedTheme();
    QVERIFY(api->themes().size() >= 2);
    QCOMPARE(api->skins().size(), 7);
    QVERIFY(api->previewTheme("ocean"));
    auto owner = std::make_unique<QObject>();
    auto *child = scope->createPresentation(owner.get(), "preview-test");
    QVERIFY(child);
    QVERIFY(child->appearance()->previewTheme(themeKey));
    api->cancelPreview();
    QVERIFY(catalog->previewing());
    child->appearance()->cancelPreview();
    QVERIFY(!catalog->previewing());
    QVERIFY(catalog->previewTheme(themeKey));
    api->cancelPreview();
    QVERIFY(catalog->previewing());
    catalog->cancelPreview();
    auto disposable = std::make_unique<QObject>();
    auto *transient = scope->createPresentation(disposable.get(), "preview-disposal");
    QVERIFY(transient->appearance()->previewTheme(themeKey));
    disposable.reset();
    QTRY_VERIFY(!catalog->previewing());
    QVERIFY(api->useSkin("fullCover"));
    QCOMPARE(catalog->selectedSkin(), "fullCover");
    QVERIFY(api->useSkin("lyric"));
    QCOMPARE(catalog->selectedSkin(), "lyric");
    QVERIFY(api->useSkin("portrait"));
    QCOMPARE(catalog->selectedSkin(), "portrait");
    const auto elevated = host.theme.elevated();
    QVERIFY(host.theme.overrides().put(
        "isolation",
        {{"light", QVariantMap{{"floating", QVariantMap{{"background", "#122334"}}},
                               {"mini", QVariantMap{{"background", "#abc123"}}}}},
         {"dark", QVariantMap{{"floating", QVariantMap{{"background", "#122334"}}},
                              {"mini", QVariantMap{{"background", "#abc123"}}}}}},
        0, {}));
    QCOMPARE(host.theme.elevated(), elevated);
    QCOMPARE(host.theme.floatingBackground(), QColor("#122334"));
    QCOMPARE(api->snapshot().value("mini").toMap().value("background").value<QColor>(),
             QColor("#abc123"));
    host.theme.overrides().remove("isolation");
    QCOMPARE(host.theme.floatingBackground(), elevated);
    host.engine.globalObject().setProperty("themeApi", host.engine.newQObject(api));
    auto observer = host.engine.evaluate(
        "var themeSnapshots=[]; themeApi.onSnapshot('audit', s=>themeSnapshots.push(s));");
    QVERIFY(!observer.isError());
    QTRY_COMPARE(host.engine.evaluate("themeSnapshots.length").toInt(), 1);
    QVERIFY(api->useTheme("echo"));
    QTRY_VERIFY(host.engine.evaluate("themeSnapshots.length").toInt() > 1);
    QCOMPARE(host.theme.themeKey(), "echo");
    QCOMPARE(catalog->selectedTheme(), "");
    QVERIFY(api->previewTheme("ocean"));
    QVERIFY(QMetaObject::invokeMethod(&host.api, "sessionChanged", Q_ARG(quint64, 1)));
    QTRY_VERIFY(!catalog->previewing());
    QTRY_VERIFY(
        host.engine
            .evaluate(
                "themeSnapshots.length && !themeSnapshots[themeSnapshots.length-1].previewing")
            .toBool());
    const auto count = host.engine.evaluate("themeSnapshots.length").toInt();
    host.theme.setMode(ThemeStore::Dark);
    QTRY_VERIFY(host.engine.evaluate("themeSnapshots.length").toInt() > count);
    owner.reset();
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    const auto stopped = host.engine.evaluate("themeSnapshots.length").toInt();
    host.theme.setMode(ThemeStore::Light);
    QTest::qWait(20);
    QCOMPARE(host.engine.evaluate("themeSnapshots.length").toInt(), stopped);
    QQuickWindow window;
    for (int i = 0; i < 32; ++i) {
        auto *surface = new AppearanceHost(window.contentItem());
        QCOMPARE(surface->window(), &window);
        delete surface;
    }
    QVERIFY(window.contentItem()->childItems().isEmpty());
}

void PluginRuntimeTest::appearanceMaterialsAndRouteLifecycle()
{
    Host host;
    host.theme.setFloatingFrosted(true);
    const QVariantMap visuals{
        {"floating", QVariantMap{{"background", "#122334"}}},
        {"surface", QVariantMap{{"floating", .5}, {"dialog", .25}}},
        {"material",
         QVariantMap{{"floatingFrosted", false}, {"blurSigma", 12}, {"backdropFillOpacity", .6}}},
        {"pageTransition", QVariantMap{{"appear", false},
                                       {"durationMs", 400},
                                       {"easing", QVariantList{.2, 0, .2, 1}},
                                       {"enterY", 24},
                                       {"enterScale", .96},
                                       {"enterOpacity", 0}}}};
    QString error;
    QVERIFY2(EchoPluginAppearance::validateVisuals(visuals, error), qPrintable(error));
    QVERIFY(!EchoPluginAppearance::validateVisuals({{"material", QVariantMap{{"blurSigma", -1}}}},
                                                   error));
    QVERIFY(!EchoPluginAppearance::validateVisuals(
        {{"pageTransition", QVariantMap{{"easing", QVariantList{2, 0, .2, 1}}}}}, error));
    QVERIFY(host.theme.overrides().put("material", {{"light", visuals}, {"dark", visuals}}, 0, {}));
    QVERIFY(!host.theme.floatingFrosted());
    write(host.temporary.path() + "/Route.qml", R"(import QtQuick
import EchoMusic.Shell
Item {
 required property RouteContext context; required property RouteController router; required property ShellSettings settings
 objectName: context.name
 Rectangle { y: 110; width: parent.width; height: parent.height - y; color: context.name === "material-one" ? "steelblue" : "coral" }
}
)");
    const auto route = QUrl::fromLocalFile(host.temporary.path() + "/Route.qml");
    host.router.registerPage({"material-one", "/material-one", route, {}, true, false, false, {}});
    host.router.registerPage({"material-two", "/material-two", route, {}, true, false, false, {}});
    QVERIFY(host.router.navigate("material-one"));
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell
Window {
 id: root
 required property RouteController router
 required property ShellSettings settings
 width: 400; height: 240; visible: true; color: "transparent"
 RouteHost { objectName: "routeHost"; anchors.fill: parent; router: root.router; settings: root.settings }
 EchoFloatingSurface { objectName: "materialPanel"; width: 100; height: 100; radius: 0; dialogShadow: true; shadowEnabled: false }
})",
                      QUrl("qrc:/material-validation.qml"));
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *panel = window->findChild<QQuickItem *>("materialPanel");
    QVERIFY(panel);
    QCOMPARE(panel->property("blurSigma").toDouble(), 12.);
    QCOMPARE(panel->property("backdropFillOpacity").toDouble(), .6);
    QCOMPARE(panel->property("frostedEnabled").toBool(), false);
    QCOMPARE(panel->property("paintedColor").value<QColor>().red(), 18);
    QVERIFY(qAbs(panel->property("paintedColor").value<QColor>().alphaF() - .25) < .001);
    QTRY_VERIFY(visual(window->contentItem(), "material-one"));
    auto *page = visual(window->contentItem(), "material-one");
    QCOMPARE(page->parentItem()->opacity(), 1.);
    auto *routeHost = window->findChild<QQuickItem *>("routeHost");
    QVERIFY(routeHost->property("presentationLive").toBool());
    if (qEnvironmentVariableIsSet("ECHO_TEST_NATIVE_GPU")) {
        QTest::qWait(60);
        const auto pixels = window->grabWindow();
        QVERIFY(!pixels.isNull());
        const auto pixel = pixels.pixelColor(qRound(50 * window->effectiveDevicePixelRatio()),
                                             qRound(50 * window->effectiveDevicePixelRatio()));
        QVERIFY(qAbs(pixel.alpha() - 64) <= 1);
    }
    QPointer<QQuickItem> first(page);
    QVERIFY(host.router.navigate("material-two"));
    QTRY_VERIFY(visual(window->contentItem(), "material-two"));
    auto *customEntry = visual(window->contentItem(), "material-two")->parentItem();
    QVERIFY(routeTransitioning(customEntry));
    QVERIFY(customEntry->opacity() < 1.); // appear=false only suppresses the initial page.
    QVERIFY(customEntry->mapToItem(routeHost, QPointF()).y() > 0);
    QVERIFY(first); // The short exit transition still owns its visual item.
    QVERIFY(host.router.navigate("material-one"));
    QTRY_COMPARE(visual(window->contentItem(), "material-one"), first.data());
    QTest::qWait(450);
    QVERIFY(first); // A canceled exit must not unload a rapidly reactivated page.
    QVERIFY(host.router.navigate("material-two"));
    QTRY_VERIFY(visual(window->contentItem(), "material-two"));
    QTRY_VERIFY_WITH_TIMEOUT(first.isNull(), 1200);
    QCOMPARE(host.router.mountedCount(), 2);
    QPointer<QQuickItem> outgoing(visual(window->contentItem(), "material-two"));
    QVERIFY(host.router.navigate("material-one"));
    QTRY_VERIFY(visual(window->contentItem(), "material-one"));
    window->hide();
    QTRY_VERIFY(outgoing.isNull());
    QVERIFY(!routeHost->property("presentationLive").toBool());
    auto *second = visual(window->contentItem(), "material-one");
    QCOMPARE(second->parentItem()->opacity(), 1.);
    host.theme.setFloatingFrosted(false);
    host.theme.overrides().remove("material");
    QVERIFY(!host.theme.floatingFrosted());
    QCOMPARE(panel->property("blurSigma").toDouble(), 24.);
    QCOMPARE(panel->property("paintedColor").value<QColor>().alpha(), 255);
    // Revoking a plugin recipe restores entry-only default fading.
    window->show();
    QPointer<QQuickItem> defaultOutgoing(second);
    QVERIFY(host.router.navigate("material-two"));
    QTRY_VERIFY(visual(window->contentItem(), "material-two"));
    auto *defaultEntry = visual(window->contentItem(), "material-two")->parentItem();
    QVERIFY(defaultEntry->property("animateRoute").toBool());
    QVERIFY(!defaultEntry->property("customizedRoute").toBool());
    QCOMPARE(defaultEntry->property("durationMs").toInt(), 220);
    QVERIFY(routeTransitioning(defaultEntry));
    QVERIFY(defaultEntry->opacity() < 1.);
    QVERIFY(defaultEntry->isEnabled());
    QVERIFY(!defaultEntry->property("waitingEnter").toBool());
    QVERIFY(!defaultEntry->property("waitingExit").toBool());
    QTRY_VERIFY(defaultOutgoing.isNull());
    const auto captures = qEnvironmentVariable("ECHO_MOTION_ARTIFACT_DIR");
    if (!captures.isEmpty()) {
        QDir().mkpath(captures);
        QTest::qWait(35);
        QVERIFY(window->grabWindow().save(captures + "/route-default-enter.png"));
    }
    host.theme.setMotionEnabled(false);
    QCOMPARE(defaultEntry->opacity(), 1.);
    QTRY_VERIFY(!routeTransitioning(defaultEntry));
    if (!captures.isEmpty())
        QVERIFY(window->grabWindow().save(captures + "/route-default-after.png"));
    QVERIFY(host.router.navigate("material-one"));
    QTRY_VERIFY(visual(window->contentItem(), "material-one"));
    QCOMPARE(visual(window->contentItem(), "material-one")->parentItem()->opacity(), 1.);
    host.theme.setMotionEnabled(true);
    const auto setMode = [&](const QString &mode) {
        const QVariantMap transition{{"mode", mode},      {"durationMs", 240}, {"enterOpacity", 0},
                                     {"leaveOpacity", 0}, {"enterX", 32},      {"leaveX", -16}};
        const QVariantMap variant{{"pageTransition", transition}};
        QVERIFY(host.theme.overrides().put("motion-mode", {{"light", variant}, {"dark", variant}},
                                           0, {}));
    };
    setMode("out-in");
    QVERIFY(host.router.navigate("material-two"));
    QTRY_VERIFY(visual(window->contentItem(), "material-two"));
    auto *modeEntry = visual(window->contentItem(), "material-two")->parentItem();
    QVERIFY(modeEntry->property("waitingEnter").toBool());
    QTRY_VERIFY(!routeTransitioning(modeEntry));
    setMode("in-out");
    QPointer<QQuickItem> held(visual(window->contentItem(), "material-two"));
    QVERIFY(host.router.navigate("material-one"));
    QTRY_VERIFY(visual(window->contentItem(), "material-one"));
    QVERIFY(held && held->parentItem()->property("waitingExit").toBool());
    QTRY_VERIFY(held.isNull());
    // A canceled incoming page cannot strand an in-out outgoing visual.
    QVERIFY(host.router.navigate("material-two"));
    QVERIFY(host.router.navigate("material-one"));
    QVERIFY(host.router.navigate("material-two"));
    QTRY_VERIFY(visual(window->contentItem(), "material-two"));
    auto *finalEntry = visual(window->contentItem(), "material-two")->parentItem();
    QTRY_VERIFY(!routeTransitioning(finalEntry));
    QTRY_VERIFY(!visual(window->contentItem(), "material-one"));
}
