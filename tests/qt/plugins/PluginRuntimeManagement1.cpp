#include <QApplication>
#include <QTimer>
#include <QClipboard>
#include <QMimeData>
#include <QSysInfo>
#include <QScopeGuard>
#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "PluginNetworkFailure.h"

void PluginRuntimeTest::marketplaceNetworkFailureClassification_data()
{
    QTest::addColumn<int>("networkError");
    QTest::addColumn<int>("status");
    QTest::addColumn<bool>("rateLimited");
    QTest::addColumn<bool>("offline");
    QTest::addColumn<QString>("category");
    const auto row = [](const char *name, QNetworkReply::NetworkError error, int status,
                        const QString &category, bool rate = false, bool offline = false) {
        QTest::newRow(name) << int(error) << status << rate << offline << category;
    };
    row("dns", QNetworkReply::HostNotFoundError, 0, "dns");
    row("timeout", QNetworkReply::TimeoutError, 0, "timeout");
    row("proxy-timeout", QNetworkReply::ProxyTimeoutError, 0, "proxy");
    row("proxy-auth", QNetworkReply::NoError, 407, "proxy");
    row("tls", QNetworkReply::SslHandshakeFailedError, 0, "tls");
    row("refused", QNetworkReply::ConnectionRefusedError, 0, "refused");
    row("reset", QNetworkReply::RemoteHostClosedError, 0, "reset");
    row("offline", QNetworkReply::UnknownNetworkError, 0, "offline", false, true);
    row("429", QNetworkReply::UnknownContentError, 429, "rate-limit");
    row("403-is-not-proof-of-rate-limit", QNetworkReply::ContentAccessDenied, 403, "forbidden");
    row("403-with-rate-limit-header", QNetworkReply::ContentAccessDenied, 403, "rate-limit", true);
    row("missing-index", QNetworkReply::ContentNotFoundError, 404, "not-found");
    row("service-error", QNetworkReply::UnknownServerError, 503, "http");
    row("received-http-despite-offline-hint", QNetworkReply::UnknownServerError, 503, "http", false,
        true);
    row("unknown", QNetworkReply::UnknownNetworkError, 0, "unknown");
}
void PluginRuntimeTest::marketplaceNetworkFailureClassification()
{
    QFETCH(int, networkError);
    QFETCH(int, status);
    QFETCH(bool, rateLimited);
    QFETCH(bool, offline);
    QFETCH(QString, category);
    const QUrl url("https://github.com/owner/repo/echo-plugins.json?ref=main&cache=123#view");
    const auto detail = PluginNetworkFailure::classify(
        QNetworkReply::NetworkError(networkError), status, url,
        "fixture error at " + url.toString(), false, rateLimited, offline);
    QCOMPARE(detail.value("category").toString(), category);
    if (category == "dns") {
        const auto ech = PluginNetworkFailure::echConfig("DoH 查询超时", url);
        QCOMPARE(ech.value("category").toString(), "ech-config");
        QVERIFY(ech.value("title").toString().contains("ECH"));
        QCOMPARE(ech.value("message").toString(), "DoH 查询超时");
    }
    QCOMPARE(detail.value("httpStatus").toInt(), status);
    QCOMPARE(detail.value("url").toString(), url.toString());
    QVERIFY(detail.value("message").toString().contains(url.toString()));
    QVERIFY(!detail.value("hint").toString().isEmpty());
    if (!status)
        QVERIFY(!detail.value("title").toString().contains("HTTP 0"));
    const QUrl credentials(
        "https://alice:fixture-password@proxy.invalid/index?ref=main&access_token=fixture-secret");
    const auto hidden =
        PluginNetworkFailure::classify(QNetworkReply::ProxyAuthenticationRequiredError, 407,
                                       credentials, "Error at " + credentials.toString());
    for (const auto &field : {"url", "message"}) {
        const auto value = hidden.value(field).toString();
        QVERIFY(!value.contains("fixture-password") && !value.contains("fixture-secret"));
        QVERIFY(value.contains("ref=main"));
    }
}
static auto preserveClipboard(QClipboard *clipboard)
{
    auto previous = std::make_unique<QMimeData>();
    if (const auto *mime = clipboard->mimeData())
        for (const auto &format : mime->formats())
            previous->setData(format, mime->data(format));
    return qScopeGuard([clipboard, previous = std::move(previous)]() mutable {
        clipboard->setMimeData(previous.release());
    });
}
void PluginRuntimeTest::marketplaceNetworkFailureDetailsUi()
{
    Host host;
    auto *clipboard = QGuiApplication::clipboard();
    const auto restore = preserveClipboard(clipboard);
    QSignalSpy settingsRequested(&host.router, &RouteController::settingsRequested);
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    auto source = manager.m_sources.first().toMap();
    const auto failure = PluginNetworkFailure::classify(
        QNetworkReply::TimeoutError, 0,
        QUrl("https://raw.githubusercontent.com/owner/repo/main/echo-plugins.json?ref=main"),
        "fixture timeout");
    source["lastError"] = failure.value("title");
    source["lastErrorDetail"] = failure;
    auto second = source;
    second["id"] = "github:second/source";
    second["name"] = "第二插件源";
    second["enabled"] = false;
    manager.m_sources = {source, second};
    manager.m_loaded = true;
    manager.rebuild();
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view", "highlightPluginId"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    ShellSettings settings(host.settings);
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 width: 1000; height: 800; visible: true; color: Theme.main
 Item {
  width: win.width / win.settings.uiScale; height: win.height / win.settings.uiScale
  scale: win.settings.uiScale; transformOrigin: Item.TopLeft
  PluginManagementPage { anchors.fill: parent; manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
 }
})",
                      QUrl("qrc:/plugin-network-error-test.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    const auto secondRow = "pluginSourceFailure-" + second.value("id").toString();
    auto *row = visual(window->contentItem(), secondRow);
    QVERIFY(row && !row->isVisible());
    second["enabled"] = true;
    manager.m_sources[1] = second;
    manager.rebuild();
    QTRY_VERIFY((row = visual(window->contentItem(), secondRow)) && row->isVisible());
    const auto show = [&](const QString &name) {
        auto *action = visual(window->contentItem(), name);
        return action && QMetaObject::invokeMethod(action, "clicked");
    };
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (bool zoom : {false, true}) {
            host.theme.setMode(mode);
            settings.resetZoom();
            if (zoom)
                for (int i = 0; i < 5; ++i)
                    settings.zoomIn();
            QVERIFY(show("pluginSourceErrorDetailsAction"));
            QObject *dialog = nullptr;
            QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginNetworkErrorDialog")));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QVERIFY(host.engine.newQObject(dialog)
                        .property("metadata")
                        .property(7)
                        .toString()
                        .contains("ref=main"));
            QVERIFY(dialog->property("rawDetails").toString().contains("fixture timeout"));
            QVERIFY(show("pluginNetworkErrorCopy"));
            const auto report = clipboard->text();
            QVERIFY(report.contains(QSysInfo::prettyProductName()));
            QVERIFY(report.contains("错误类型：") && report.contains("请求地址：https://"));
            QVERIFY(report.contains("可能的原因\n") && report.contains("ref=main"));
            QVERIFY(
                report.endsWith("\n原始错误信息\n" + dialog->property("rawDetails").toString()));
            const auto requests = settingsRequested.size();
            QVERIFY(show("pluginNetworkOpenSettings"));
            QCOMPARE(settingsRequested.size(), requests + 1);
            QCOMPARE(settingsRequested.last()[0].toString(), QString("network"));
            QCOMPARE(host.router.current()->name(), QString("plugin-management"));
            QTRY_VERIFY(!root->findChild<QObject *>("pluginNetworkErrorDialog"));
            QVERIFY(show("pluginSourceManage"));
            QObject *sources = nullptr;
            QTRY_VERIFY((sources = root->findChild<QObject *>("pluginSourceDialog")));
            QTRY_VERIFY(sources->property("opened").toBool());
            QVERIFY(show("pluginSourceNetworkDetailsAction"));
            QTRY_VERIFY((dialog = root->findChild<QObject *>("pluginNetworkErrorDialog")));
            QTRY_VERIFY(dialog->property("opened").toBool());
            const auto captures = qEnvironmentVariable("ECHO_PLUGIN_IMPROVEMENT_CAPTURES");
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                QTest::qWait(60);
                QVERIFY(window->grabWindow().save(
                    captures +
                    QString("/network-%1-%2.png")
                        .arg(mode == ThemeStore::Dark ? "dark" : "light", zoom ? "125" : "100")));
            }
            QVERIFY(show("pluginNetworkOpenSettings"));
            QCOMPARE(settingsRequested.size(), requests + 2);
            QCOMPARE(settingsRequested.last()[0].toString(), QString("network"));
            QTRY_VERIFY(!root->findChild<QObject *>("pluginNetworkErrorDialog"));
            QVERIFY(sources->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(sources, "close"));
            QTRY_VERIFY(!root->findChild<QObject *>("pluginSourceDialog"));
        }
    manager.shutdown();
}

void PluginRuntimeTest::sharedPluginVersionWarnings_data()
{
    QTest::addColumn<QString>("sharedVersion");
    QTest::addColumn<bool>("compatible");
    QTest::newRow("same") << QString("1.0.0") << true;
    QTest::newRow("source-newer") << QString("0.9.0") << true;
    QTest::newRow("source-older") << QString("2.0.0") << true;
    QTest::newRow("incompatible") << QString("1.0.0") << false;
    QTest::newRow("version-warning-first") << QString("2.0.0") << false;
}

void PluginRuntimeTest::sharedPluginVersionWarnings()
{
    QFETCH(QString, sharedVersion);
    QFETCH(bool, compatible);
    Host host;
    PluginManager manager(host.runtime, host.settings);
    const auto source = manager.m_sources.first().toMap();
    manager.m_entries = {QVariantMap{{"id", "test.share"},
                                     {"path", "plugins/share"},
                                     {"sourceId", source.value("id")},
                                     {"version", "1.0.0"},
                                     {"compatible", compatible},
                                     {"error", "缺少所需能力"}}};
    manager.m_shareTarget = {{"id", "test.share"},
                             {"path", "plugins/share"},
                             {"sourceId", source.value("id")},
                             {"version", sharedVersion}};
    manager.resolveShared();
    QCOMPARE(manager.shareState(), "ready");
    QVERIFY(manager.shareError().isEmpty());
    QCOMPARE(manager.shareRecord().value("sharedVersion").toString(), sharedVersion);
    const auto expected =
        sharedVersion != "1.0.0"
            ? QString("分享时版本为 v%1，当前插件源提供 v1.0.0。").arg(sharedVersion)
        : compatible ? QString()
                     : QString("缺少所需能力");
    QCOMPARE(manager.shareRecord().value("shareWarning").toString(), expected);
    if (!compatible)
        QVERIFY(!manager.installShared());
}

void PluginRuntimeTest::sharedPluginPagePresentationAndRedirect()
{
    Host host;
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    manager.m_loaded = true;
    manager.m_catalogComplete = true;
    const auto source = manager.m_sources.first().toMap();
    QImage artwork(64, 64, QImage::Format_RGB32);
    artwork.fill(QColor("#cf4084"));
    const auto iconPath = host.temporary.path() + "/icon.png";
    QVERIFY(artwork.save(iconPath));
    QVariantMap entry{{"id", "test.share"},
                      {"key", "share"},
                      {"path", "plugins/share"},
                      {"sourceId", source.value("id")},
                      {"sourceName", "EchoMusicNext 插件源"},
                      {"sourceUrl", source.value("url")},
                      {"name", "分享插件"},
                      {"description", "展示插件图标与完整描述。这里保留插件源提供的说明，长内容"
                                      "会自然换行，并可随页面滚动。"},
                      {"iconUrl", QUrl::fromLocalFile(iconPath)},
                      {"version", "1.0.0"},
                      {"compatible", true}};
    manager.m_entries = {entry};
    manager.m_shareTarget = {{"id", "test.share"},
                             {"path", "plugins/share"},
                             {"sourceId", source.value("id")},
                             {"sourceUrl", source.value("url")},
                             {"version", "2.0.0"}};
    manager.resolveShared();
    host.router.registerPage(
        {"plugin-share-resolve", "/plugins/share", QUrl("qrc:/share.qml"), {}, false, false});
    host.router.registerPage({"plugin-management",
                              "/plugins",
                              QUrl("qrc:/plugins.qml"),
                              {"view", "highlightPluginId"},
                              true,
                              false});
    QVERIFY(host.router.navigate("plugin-share-resolve"));
    ShellSettings settings(host.settings);
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 property real uiScale: settings.uiScale
 width: 1000; height: 900; visible: true; color: Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale
  scale: win.uiScale; transformOrigin: Item.TopLeft
  Loader {
   anchors.fill: parent
   active: win.router.current !== null && (win.router.current.name === "plugin-share-resolve" || win.router.current.name === "plugin-management")
   sourceComponent: win.router.current && win.router.current.name === "plugin-management" ? management : share
   Component { id: share
    PluginShareResolvePage { manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
   }
   Component { id: management
    PluginManagementPage { manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
   }
  }
 }
})",
                      QUrl("qrc:/plugin-share-page-test.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    auto *description = visual(window->contentItem(), "pluginShareDescription");
    QVERIFY(description);
    QCOMPARE(description->property("text").toString(), entry.value("description").toString());
    auto *warning = visual(window->contentItem(), "pluginShareWarningContent");
    QVERIFY(warning);
    QCOMPARE(warning->property("text").toString(), "分享时版本为 v2.0.0，当前插件源提供 v1.0.0。");
    auto *icon = visual(window->contentItem(), "pluginShareIcon");
    QVERIFY(icon);
    QTRY_COMPARE(icon->property("status").toInt(), 1); // Image.Ready
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_SHARE_OUTPUT");
    if (!output.isEmpty())
        QDir().mkpath(output);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const auto scale : {1.0, 1.25})
            for (const int width : {1000, 480}) {
                host.theme.setMode(mode);
                settings.resetZoom();
                if (scale > 1)
                    for (int step = 0; step < 5; ++step)
                        settings.zoomIn();
                QCOMPARE(settings.uiScale(), scale);
                window->setWidth(width);
                QTest::qWait(100);
                const auto image = window->grabWindow();
                QVERIFY(!image.isNull());
                // Prove the real masked media rendered, not just Image.Ready.
                const auto point = icon->mapToScene({28, 28}) * image.devicePixelRatio();
                // The offscreen software backend omits MultiEffect media;
                // native runs must verify these real pixels for acceptance.
                if (QGuiApplication::platformName() != "offscreen")
                    QCOMPARE(image.pixelColor(qRound(point.x()), qRound(point.y())),
                             QColor("#cf4084"));
                auto *panel = visual(window->contentItem(), "pluginSharePanel");
                QVERIFY(panel && panel->width() > 0);
                QVERIFY(panel->mapToScene({0, 0}).x() >= 0);
                if (!output.isEmpty())
                    QVERIFY(image.save(
                        output +
                        QString("/share-%1-%2-%3.png").arg(int(mode)).arg(scale).arg(width)));
                if (width == 480) {
                    auto *viewport = visual(window->contentItem(), "pluginShareViewport");
                    QVERIFY(viewport);
                    viewport->setProperty("contentY", viewport->property("contentHeight").toReal() -
                                                          viewport->height());
                    QTest::qWait(50);
                    auto *action = visual(window->contentItem(), "pluginShareInstall");
                    QVERIFY(action);
                    const auto bottom = action->mapToScene({0, action->height()});
                    QVERIFY(bottom.y() <= window->height());
                    if (!output.isEmpty())
                        QVERIFY(window->grabWindow().save(
                            output + QString("/share-bottom-%1-%2.png").arg(int(mode)).arg(scale)));
                    viewport->setProperty("contentY", 0);
                }
            }
    auto *copyError = visual(window->contentItem(), "pluginShareErrorCopy");
    QVERIFY(copyError && !copyError->isVisible());
    manager.m_entries.clear();
    manager.resolveShared();
    QCOMPARE(manager.shareState(), "failed");
    QTRY_VERIFY(copyError->isVisible());
    QVERIFY(copyError->property("details").toString().contains("test.share"));
    QVERIFY(copyError->property("details").toString().contains("插件源中未找到分享的插件"));
    entry["iconUrl"] = "";
    entry["description"] = "";
    entry["name"] = " alpha";
    manager.m_entries = {entry};
    manager.resolveShared();
    QCOMPARE(description->property("text").toString(), "暂无描述");
    auto *fallback = visual(window->contentItem(), "pluginShareIconFallback");
    QTRY_VERIFY(fallback && fallback->isVisible());
    QCOMPARE(fallback->property("text").toString(), "A");
    entry["name"] = "";
    entry["compatible"] = false;
    entry["error"] = "缺少所需能力";
    manager.m_shareTarget["version"] = "1.0.0";
    manager.m_entries = {entry};
    manager.resolveShared();
    QCOMPARE(fallback->property("text").toString(), "E");
    auto *install = visual(window->contentItem(), "pluginShareInstall");
    QVERIFY(install && !install->isEnabled());
    QCOMPARE(warning->property("text").toString(), "缺少所需能力");
    // A complete installed fixture determines the installed branch, including
    // its source-owned version/update decision.
    const auto packagePath =
        pluginPackage(host.temporary.path(), "test.share", "export function activate() {} ");
    entry["repository"] = "test/share";
    QVERIFY(
        host.runtime.installDirectory(packagePath, {{"kind", "marketplace"},
                                                    {"id", source.value("id")},
                                                    {"repository", entry.value("repository")}}));
    QTRY_VERIFY(!host.runtime.installationForId("test.share").isEmpty());
    entry["compatible"] = true;
    entry["error"] = "";
    manager.m_entries = {entry};
    manager.resolveShared();
    QCOMPARE(manager.shareState(), "installed");
    auto *timer = window->findChild<QObject *>("pluginShareInstalledRedirect");
    QVERIFY(timer);
    QTRY_VERIFY(timer->property("running").toBool());
    window->hide();
    QTRY_VERIFY(!timer->property("running").toBool());
    QTest::qWait(750);
    QCOMPARE(host.router.current()->name(), "plugin-share-resolve");
    window->show();
    QTRY_VERIFY(timer->property("running").toBool());
    // A new share cancels an installed redirect even if the old wait is
    // nearly complete. Catalog resolution restarts only for its new result.
    QTest::qWait(400);
    emit manager.shareOpened();
    manager.m_shareTarget["version"] = "9.0.0";
    manager.m_shareTarget["id"] = "test.missing";
    manager.resolveShared();
    QTest::qWait(400);
    QCOMPARE(host.router.current()->name(), "plugin-share-resolve");
    manager.m_shareTarget["id"] = "test.share";
    manager.resolveShared();
    QTRY_VERIFY(timer->property("running").toBool());
    QPointer<QObject> oldPage = visual(window->contentItem(), "pluginShareResolvePage");
    QVERIFY(host.router.navigate("search"));
    QTRY_VERIFY(!oldPage);
    QTest::qWait(750);
    QCOMPARE(host.router.current()->name(), "search");
    QVERIFY(host.router.navigate("plugin-share-resolve"));
    QTest::qWait(300);
    QCOMPARE(host.router.current()->name(), "plugin-share-resolve");
    QTRY_COMPARE(host.router.current()->name(), "plugin-management");
    QCOMPARE(host.router.current()->query().value("view").toString(), "marketplace");
    QCOMPARE(manager.search(), "test.share");
    QCOMPARE(manager.sourceFilter(), source.value("id").toString());
    QCOMPARE(host.router.current()->query().value("highlightPluginId").toString(), "test.share");
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.share"));
    QTRY_VERIFY(
        visual(window->contentItem(), "pluginCard-test.share")->property("highlighted").toBool());
    host.router.back();
    QCOMPARE(host.router.current()->name(), "search"); // replace removes intermediate page
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void PluginRuntimeTest::catalogInstallationSourceIsNotCompatibility_data()
{
    QTest::addColumn<QString>("originKind");
    QTest::addColumn<bool>("matchingSource");
    QTest::addColumn<bool>("matchingPublisher");
    QTest::newRow("local") << QString("local") << false << false;
    QTest::newRow("other-publisher") << QString("marketplace") << false << false;
    QTest::newRow("same-marketplace") << QString("marketplace") << true << true;
    QTest::newRow("other-index-same-publisher") << QString("marketplace") << false << true;
}

void PluginRuntimeTest::catalogInstallationSourceIsNotCompatibility()
{
    QFETCH(QString, originKind);
    QFETCH(bool, matchingSource);
    QFETCH(bool, matchingPublisher);
    Host host;
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    const auto officialSource =
        manager.sources()->data(manager.sources()->index(0), Qt::UserRole + 1).toMap();
    const auto sourceId = officialSource.value("id").toString();
    const QVariantMap origin{{"kind", originKind},
                             {"id", matchingSource ? sourceId : "other-source"},
                             {"name", "Installed source"},
                             {"repository", matchingPublisher ? "test/author" : "other/author"}};
    const auto source = pluginPackage(
        host.temporary.path(), "test.catalog-origin",
        "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
        "return awaitOperation(c.io.writeValue('kept',41)); }");
    QVERIFY(host.runtime.installDirectory(source, origin));
    QTRY_VERIFY(!host.runtime.installationForId("test.catalog-origin").isEmpty());
    const auto installation = host.runtime.installationForId("test.catalog-origin");
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_VERIFY(!host.runtime.loading());
    const auto generation = host.runtime.context(installation)->activationGeneration();
    QVariantMap entry{{"key", "catalog-origin"},
                      {"id", "test.catalog-origin"},
                      {"name", "频谱可视化"},
                      {"repository", "test/author"},
                      {"version", "2.0.0"},
                      {"compatible", true},
                      {"sourceId", sourceId},
                      {"sourceUrl", officialSource.value("url")},
                      {"sourceName", officialSource.value("name")},
                      {"path", "plugins/catalog-origin"}};
    manager.m_entries = {entry};
    manager.m_loaded = true;
    manager.rebuild();
    auto record = manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    QVERIFY(record.value("compatible").toBool());
    QVERIFY(record.value("installed").toBool());
    QVERIFY(record.value("error").toString().isEmpty());
    QCOMPARE(record.value("updateAvailable").toBool(), matchingPublisher);
    QCOMPARE(record.value("installLabel").toString(),
             matchingPublisher ? QString("更新") : QString("已安装"));
    QCOMPARE(manager.updateCount(), matchingPublisher ? 1 : 0);
    manager.m_shareTarget = {{"sourceId", sourceId},
                             {"id", entry.value("id")},
                             {"path", entry.value("path")},
                             {"version", "2.0.0"}};
    manager.resolveShared();
    QCOMPARE(manager.shareState(), QString("ready"));
    QCOMPARE(manager.shareRecord().value("updateAvailable").toBool(), matchingPublisher);
    if (!matchingPublisher) {
        manager.updateAll();
        QVERIFY(!manager.busy());
        QVERIFY(manager.m_updateQueue.isEmpty());
        QCOMPARE(host.runtime.context(installation)->activationGeneration(), generation);
        QCOMPARE(host.runtime.record(installation).value("origin").toMap(), origin);
        auto *kept = host.runtime.context(installation)->io()->readValue("kept");
        const auto guard = host.engine.newQObject(kept);
        QTRY_VERIFY(kept->finished());
        QCOMPARE(kept->result().toInt(), 41);
    }
    if (originKind != "local")
        return;
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view", "highlightPluginId"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    ShellSettings settings(host.settings);
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 property real uiScale: 1
 width: 500; height: 900; visible: true; color: Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale
  scale: win.uiScale; transformOrigin: Item.TopLeft
  PluginManagementPage { anchors.fill: parent; manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
 }
})",
                      QUrl("qrc:/plugin-origin-test.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_ORIGIN_OUTPUT");
    if (!output.isEmpty())
        QDir().mkpath(output);
    const QStringList messages{
        "", "缺少 audio.spectrum 能力",
        "缺少所需的 audio.spectrum "
        "能力，请使用提供该能力的主程序版本后再启用插件。当前界面设置与插件私有数据仍保留。"};
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const auto scale : {1.0, 1.25})
            for (int scenario = 0; scenario < messages.size(); ++scenario) {
                host.theme.setMode(mode);
                window->setProperty("uiScale", scale);
                entry["compatible"] = scenario == 0;
                entry["error"] = messages[scenario];
                manager.m_entries = {entry};
                manager.rebuild();
                QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.catalog-origin"));
                auto *card = visual(window->contentItem(), "pluginCard-test.catalog-origin");
                auto *button = visual(card, "pluginMarketplaceInstall");
                QVERIFY(button);
                QCOMPARE(button->property("text").toString(), QString("管理"));
                auto *buttonLabel = visual(button, "buttonLabel");
                QVERIFY(buttonLabel);
                QTRY_VERIFY(!buttonLabel->property("truncated").toBool());
                auto *warning = visual(card, "pluginCardWarning");
                QVERIFY(warning);
                QCOMPARE(warning->isVisible(), scenario != 0);
                QTest::qWait(100);
                if (scenario != 0) {
                    auto *content = visual(warning, "pluginCardWarningContent");
                    auto *icon = visual(content, "buttonGlyph");
                    auto *label = visual(content, "buttonLabel");
                    QVERIFY(icon && label);
                    QTRY_COMPARE(icon->property("status").toInt(), 1);
                    auto *text =
                        qobject_cast<QQuickItem *>(label->property("textItem").value<QObject *>());
                    QVERIFY(text);
                    QCOMPARE(content->property("text").toString(), messages[scenario]);
                    if (scenario == 2)
                        QVERIFY(content->property("truncated").toBool());
                    QCOMPARE(text->property("lineCount").toInt(), 1);
                    const auto image = window->grabWindow();
                    const qreal dpr = qreal(image.width()) / window->width();
                    const auto pixel =
                        warning->mapToScene({warning->width() - 4, warning->height() / 2}) * dpr;
                    const auto background = image.pixelColor(qRound(pixel.x()), qRound(pixel.y()));
                    const auto foreground = content->property("color").value<QColor>();
                    const qreal opacity = card->opacity();
                    const auto paint = QColor::fromRgbF(
                        foreground.redF() * opacity + background.redF() * (1 - opacity),
                        foreground.greenF() * opacity + background.greenF() * (1 - opacity),
                        foreground.blueF() * opacity + background.blueF() * (1 - opacity));
                    const auto iconArea = icon->mapRectToScene(icon->boundingRect());
                    const auto lineArea = text->mapRectToScene(
                        {0, 0, text->width(), label->property("lineHeight").toReal()});
                    // Measure coverage relative to this translucent card's background.
                    // A thin software-rasterized SVG can have no nearly opaque pixels
                    // along its bottom stroke, unlike a native 2x capture. Include
                    // antialiasing at >=20% coverage for both the icon and text.
                    const auto inkBounds = [&](const QRectF &area) -> std::optional<QRect> {
                        const QPointF origin = area.topLeft() * dpr;
                        const auto pixels = QRectF(origin, area.size() * dpr)
                                                .toAlignedRect()
                                                .intersected(image.rect());
                        const double red = paint.red() - background.red();
                        const double green = paint.green() - background.green();
                        const double blue = paint.blue() - background.blue();
                        const double norm = red * red + green * green + blue * blue;
                        QRect bounds;
                        for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                            for (int x = pixels.left(); x <= pixels.right(); ++x) {
                                const auto color = image.pixelColor(x, y);
                                const double coverage =
                                    ((color.red() - background.red()) * red +
                                     (color.green() - background.green()) * green +
                                     (color.blue() - background.blue()) * blue) /
                                    norm;
                                if (coverage >= .2)
                                    bounds = bounds.united(QRect(x, y, 1, 1));
                            }
                        return bounds.isEmpty() ? std::nullopt : std::optional<QRect>(bounds);
                    };
                    const auto iconInk = inkBounds(iconArea);
                    const auto textInk = inkBounds(lineArea);
                    QVERIFY(iconInk && textInk);
                    const qreal delta = qAbs((iconInk->top() + iconInk->bottom()) / 2.0 -
                                             (textInk->top() + textInk->bottom()) / 2.0);
                    qInfo() << "Warning ink" << int(mode) << scale << scenario << *iconInk
                            << *textInk << "icon box center"
                            << icon->mapToScene({0, icon->height() / 2}).y() * dpr
                            << "text metric center"
                            << label->mapToScene(
                                        {0, label->property("firstLineInkCenter").toReal()})
                                       .y() *
                                   dpr;
                    if (!output.isEmpty())
                        image.save(output + QString("/warning-probe-%1-%2-%3.png")
                                                .arg(int(mode))
                                                .arg(scale)
                                                .arg(scenario));
                    QVERIFY2(
                        delta <= 1,
                        qPrintable(
                            QString("first-line rendered ink differs %1 physical px").arg(delta)));
                }
                if (!output.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        output +
                        QString("/catalog-%1-%2-%3.png").arg(int(mode)).arg(scale).arg(scenario)));
            }
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void PluginRuntimeTest::rootDirectoryDiscoveryUpdatesAndRemovesOwnedInput()
{
    const QByteArray entry =
        "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
        "c.registerCommand('read', function() { return "
        "awaitOperation(c.io.readValue('value')); }); "
        "return awaitOperation(c.io.readValue('value')).then(function(v) { if (!v) return "
        "awaitOperation(c.io.writeValue('value', {version:1})); }); }";
    Host host([&](const QString &root) {
        package(root, entry, {"lifecycle", "storage", "commands"});
        write(PluginPaths(root).images() + "/test.runtime/abandoned/entry.mjs", "stale image");
    });
    QCOMPARE(host.runtime.rowCount(), 1);
    const auto root = host.runtime.directory();
    const auto source = root + "/test.runtime";
    QVERIFY(!QDir(PluginPaths(root).images() + "/test.runtime/abandoned").exists());
    const auto installation = host.installation();
    QCOMPARE(
        host.runtime.record(installation).value("origin").toMap().value("directory").toString(),
        QFileInfo(source).canonicalFilePath());
    QVERIFY(host.runtime.context(installation)
                ->package()
                .root.startsWith(QFileInfo(PluginPaths(root).images()).canonicalFilePath() + '/'));
    QVERIFY(!QDir(root + "/local").exists());
    const auto data = PluginPaths(root).data("test.runtime");
    QVERIFY(QFileInfo(data + "/values.sqlite").isFile());
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    QFile manifestFile(source + "/manifest.json");
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    manifestFile.close();
    manifest["version"] = "2.0.0";
    write(source + "/manifest.json", QJsonDocument(manifest).toJson());
    write(source + "/entry.mjs",
          "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
          "return awaitOperation(c.io.writeValue('value', {version:2})).then(function() { "
          "throw new Error('root update fails'); }); }");
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(finished.count(), 1);
    QVERIFY(!finished[0][1].toBool());
    QCOMPARE(host.installation(), installation);
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("1.0.0"));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *read = host.runtime.executeCommand(installation, "read");
    QVERIFY(read);
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(read->result().toMap().value("version").toInt(), 1);
    QVERIFY(QDir(PluginPaths(root).transactions("test.runtime"))
                .entryList(QDir::Dirs | QDir::NoDotAndDotDot)
                .isEmpty());
    QVERIFY(host.runtime.uninstall(installation, false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.rowCount(), 0);
    QVERIFY(!QDir(source).exists());
    QVERIFY(QDir(data).exists());
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.rowCount(), 0);
    // Reinstall creates a fresh authorization identity and restores retained data.
    // Complete removal deletes the current code and private store.
    package(root, entry, {"lifecycle", "storage", "commands"});
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    const auto reinstalled = host.installation();
    QVERIFY(reinstalled != installation);
    QVERIFY(host.runtime.uninstall(reinstalled, true));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(!QDir(source).exists());
    QVERIFY(!QDir(data).exists());
}

void PluginRuntimeTest::rootDiscoverySkipsStoresAndContinuesPastInvalidInput()
{
    Host host;
    const auto root = host.runtime.directory();
    const auto source = package(root, "export function activate(c) {}");
    QFile manifestFile(source + "/manifest.json");
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    manifestFile.close();
    write(root + "/aaa-invalid/manifest.json", "{}");
    for (const auto &reserved : QStringList{".data", ".state", ".transactions"}) {
        manifest["id"] = "test." + reserved;
        write(root + '/' + reserved + "/manifest.json", QJsonDocument(manifest).toJson());
        write(root + '/' + reserved + "/entry.mjs",
              "export function activate(c) { throw 'internal store executed'; }");
        QVERIFY(!host.runtime.installDirectory(root + '/' + reserved));
    }
    manifest["id"] = "test.second";
    write(root + "/second/manifest.json", QJsonDocument(manifest).toJson());
    write(root + "/second/entry.mjs", "export function activate(c) {}");
    PluginManager manager(host.runtime, host.settings);
    QSignalSpy notices(&manager, &PluginManager::notice);
    QSignalSpy summaries(&host.runtime, &PluginRuntime::notice);
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(notices.count(), 1);
    QVERIFY(notices.first().at(1).toBool());
    QCOMPARE(summaries.count(), 0);
    QCOMPARE(host.runtime.rowCount(), 2);
    QVERIFY(!host.runtime.installationForId("test.runtime").isEmpty());
    QVERIFY(!host.runtime.installationForId("test.second").isEmpty());
    QCOMPARE(finished.count(), 3);
    QVERIFY(!finished[0][1].toBool());
    QVERIFY(finished[1][1].toBool());
    QVERIFY(finished[2][1].toBool());
    QVERIFY(!QDir(root + "/local").exists());
}

void PluginRuntimeTest::refreshReloadsAllInstalledPluginsAndPreservesDisabledState()
{
    Host host;
    auto source = package(host.temporary.path() + "/first", "export function activate(c) {}");
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_VERIFY(!host.runtime.loading());
    const auto first = host.runtime.installationForId("test.runtime");
    source = package(host.temporary.path() + "/second", "export function activate(c) {}");
    QFile manifestFile(source + "/manifest.json");
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    manifestFile.close();
    manifest["id"] = "test.second";
    write(source + "/manifest.json", QJsonDocument(manifest).toJson());
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_VERIFY(!host.runtime.loading());
    const auto second = host.runtime.installationForId("test.second");
    const auto firstGeneration = host.runtime.context(first)->activationGeneration().toULongLong();
    const auto secondGeneration =
        host.runtime.context(second)->activationGeneration().toULongLong();
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.context(first)->activationGeneration().toULongLong() > firstGeneration);
    QVERIFY(host.runtime.context(second)->activationGeneration().toULongLong() > secondGeneration);
    QVERIFY(host.runtime.setEnabled(first, false));
    QTRY_VERIFY(!host.runtime.loading());
    host.runtime.refresh();
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.state(first), PluginRuntime::Disabled);
    QVERIFY(!host.runtime.context(first));
    QVERIFY(!host.runtime.record(first).value("enabled").toBool());
    QCOMPARE(host.runtime.state(second), PluginRuntime::Active);
    QVERIFY(QDir(source).exists()); // External development inputs remain user-owned.
}

void PluginRuntimeTest::installedRefreshKeepsMarketplaceAndReportsOnce()
{
    Host host;
    for (int i = 0; i < 8; ++i) {
        const auto id = "refresh-" + QString::number(i);
        QVERIFY(host.runtime.installDirectory(
            pluginPackage(host.temporary.path(), id, "export function activate(c){}")));
        QTRY_VERIFY(!host.runtime.loading());
    }
    PluginManager manager(host.runtime, host.settings);
    manager.m_loaded = manager.m_catalogComplete = true;
    const auto source = manager.m_sources.first().toMap().value("id");
    manager.m_entries = {QVariantMap{{"key", "online"},
                                     {"sourceId", source},
                                     {"id", "online"},
                                     {"name", "Online"},
                                     {"version", "1.0.0"},
                                     {"compatible", true}}};
    manager.rebuild();
    QVERIFY(
        host.router.registerPage({"plugin-management",
                                  "/main/settings/plugins",
                                  QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                                  {"view", "highlightPluginId"},
                                  true,
                                  false,
                                  false,
                                  {{"manager", QVariant::fromValue(&manager)}},
                                  false,
                                  QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementLoading.qml"),
                                  {{"directory", host.runtime.directory()}}}));
    QVERIFY(host.router.navigate("plugin-management"));
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Shell
import EchoMusic.Plugins
Window {
 id: win
 required property RouteController router
 required property ShellSettings settings
 width: 1000; height: 750; visible: true
 RouteHost { anchors.fill: parent; router: win.router; settings: win.settings }
})",
                      QUrl("qrc:/refresh-test.qml"));
    std::unique_ptr<QObject> scene(component.createWithInitialProperties(
        {{"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(scene, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(scene.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    auto *root = window->contentItem();
    QTRY_VERIFY(visual(root, "pluginCard-refresh-7"));
    QTRY_VERIFY(!visual(root, "routeLoadingSurface"));
    const auto click = [&](QQuickItem *button) {
        QVERIFY(button && button->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          button->mapToScene(button->boundingRect().center()).toPoint());
    };
    QSignalSpy completed(&host.runtime, &PluginRuntime::managementFinished);
    QSignalSpy notices(&host.runtime, &PluginRuntime::notice);
    QSignalSpy toasts(&manager, &PluginManager::notice);
    auto *tabs = visual(root, "pluginViewTabs");
    QVERIFY(tabs);
    click(visual(tabs, "tab-1"));
    QTRY_VERIFY(visual(root, "pluginCard-online"));
    QCOMPARE(tabs->property("shownIndex").toInt(), 1);

    // A second open command for the current page carries no tab selection.
    // Exercise it after the click, with no refresh or network activity.
    QSignalSpy activated(&host.router, &RouteController::pageActivated);
    QVERIFY(host.router.navigate("plugin-management"));
    QCOMPARE(tabs->property("shownIndex").toInt(), 1);
    QCOMPARE(activated.count(), 0);
    QCOMPARE(host.router.current()->query().value("view").toString(), "marketplace");
    click(visual(tabs, "tab-0"));
    QTRY_VERIFY(visual(root, "pluginCard-refresh-7"));
    QCOMPARE(tabs->property("shownIndex").toInt(), 0);

    click(visual(root, "pluginRefresh"));
    QVERIFY(host.runtime.loading());
    click(visual(tabs, "tab-1"));
    QCOMPARE(host.router.current()->query().value("view").toString(), "marketplace");
    QSignalSpy queryChanges(host.router.current(), &RouteContext::queryChanged);
    QTRY_VERIFY(!host.runtime.loading());
    QTRY_VERIFY(visual(root, "pluginCard-online"));
    QCOMPARE(host.router.current()->query().value("view").toString(), "marketplace");
    QCOMPARE(queryChanges.count(), 0);
    QCOMPARE(tabs->property("currentIndex").toInt(), 1);
    QCOMPARE(completed.count(), 8);
    QCOMPARE(notices.count(), 1);
    QCOMPARE(notices.first().first().toString(), "插件已刷新");
    QCOMPARE(toasts.count(), 0);
    scene.reset();
    QVERIFY(host.runtime.uninstall(host.runtime.installationForId("refresh-0"), false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(toasts.count(), 1);
    QCOMPARE(toasts.first().first().toString(), "插件已卸载");
    manager.shutdown();
}

void PluginRuntimeTest::directoryActionOpensTheDisplayedRoot()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    DirectoryCapture capture;
    QDesktopServices::setUrlHandler("file", &capture, "open");
    QVERIFY(manager.openDirectory());
    QCOMPARE(capture.opened, QUrl::fromLocalFile(host.runtime.directory()));
    QVERIFY(QDir(host.runtime.directory()).exists());
    QVERIFY(!QDir(host.runtime.directory() + "/local").exists());
}

void PluginRuntimeTest::managementUpdateRollsBackPackageAndPrivateData()
{
    Host host;
    const auto source =
        package(host.temporary.path(),
                "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
                "c.registerCommand('read', function() { return "
                "awaitOperation(c.io.readValue('value')); }); return "
                "awaitOperation(c.io.readValue('value')).then(function(v) { if (!v) return "
                "awaitOperation(c.io.writeValue('value', {version:1})); }); }",
                {"lifecycle", "storage", "commands"});
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(finished[0][1].toBool());
    const auto installation = host.installation();
    const auto firstGeneration = host.runtime.context(installation)->activationGeneration();
    QFile file(source + "/manifest.json");
    QVERIFY(file.open(QIODevice::ReadOnly));
    auto manifest = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    manifest["version"] = "2.0.0";
    write(source + "/manifest.json", QJsonDocument(manifest).toJson());
    write(source + "/entry.mjs",
          "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
          "return awaitOperation(c.io.writeValue('value', {version:2})).then(function(){ throw "
          "new Error('new version fails'); }); }");
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_COMPARE(finished.count(), 2);
    QVERIFY(!finished[1][1].toBool());
    QVERIFY(finished[1][2].toString().contains("new version fails"));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QCOMPARE(host.runtime.record(installation).value("version").toString(), "1.0.0");
    QVERIFY(host.runtime.context(installation)->activationGeneration() != firstGeneration);
    auto *read = host.runtime.executeCommand(installation, "read");
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(read->result().toMap().value("version").toInt(), 1);
    QVERIFY(!host.settings.value("plugins/rollback/" + installation).toBool());
    QVERIFY(QDir(PluginPaths(host.runtime.directory()).transactions("test.runtime"))
                .entryList(QDir::Dirs | QDir::NoDotAndDotDot)
                .isEmpty());
    QVERIFY(host.runtime.setSafeMode(true));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QVERIFY(host.runtime.record(installation).value("enabled").toBool());
    QVERIFY(host.runtime.setSafeMode(false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QVERIFY(host.runtime.uninstall(installation, false));
    QTRY_COMPARE(finished.count(), 3);
    QCOMPARE(host.runtime.rowCount(), 0);
    QVERIFY(QFileInfo(PluginPaths(host.runtime.directory()).data("test.runtime") + "/values.sqlite")
                .isFile());
    // Reinstall retains the private-data identity, and explicit removal clears it.
    manifest["version"] = "1.0.0";
    write(source + "/manifest.json", QJsonDocument(manifest).toJson());
    write(source + "/entry.mjs", "export function activate(c) {}");
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_COMPARE(finished.count(), 4);
    const auto reinstalled = host.installation();
    QVERIFY(reinstalled != installation);
    QVERIFY(host.runtime.uninstall(reinstalled, true));
    QTRY_COMPARE(finished.count(), 5);
    QVERIFY(!QDir(PluginPaths(host.runtime.directory()).data("test.runtime")).exists());
    QVERIFY(QDir(source).exists()); // Uninstall never removes an external author workspace.
}

void PluginRuntimeTest::manualReplacementPreservesDataAndRollsBack()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    const QVariantMap published{{"kind", "marketplace"}, {"repository", "test/original"}};
    const auto source =
        package(host.temporary.path(),
                "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
                "return awaitOperation(c.io.writeValue('kept',41)); }");
    QVERIFY(host.runtime.installDirectory(source, published));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.installation();
    const auto before = host.runtime.record(installation);
    const auto generation = host.runtime.context(installation)->activationGeneration();
    // Same-version replacement is a valid manual install. It cannot change the
    // old scope or data until the user confirms the new source.
    write(source + "/entry.mjs", "export function activate(c) {}");
    QVERIFY(!host.runtime.installDirectory(source));
    QVERIFY(manager.installLocal(QUrl::fromLocalFile(source)));
    QVERIFY(!manager.replacementRequest().isEmpty());
    auto request = manager.replacementRequest().value("requestId").toString();
    manager.decideReplacement("stale-request", true);
    QVERIFY(manager.busy());
    QCOMPARE(host.runtime.context(installation)->activationGeneration(), generation);
    manager.decideReplacement(request, false);
    QVERIFY(!manager.busy());
    QCOMPARE(host.runtime.record(installation).value("origin"), before.value("origin"));
    QVERIFY(manager.installLocal(QUrl::fromLocalFile(source)));
    request = manager.replacementRequest().value("requestId").toString();
    QVERIFY(host.runtime.installDirectory(source, published));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(!manager.replacementRequest().isEmpty());
    manager.decideReplacement(request, true);
    QVERIFY(!manager.busy());
    QCOMPARE(host.runtime.record(installation).value("origin"), before.value("origin"));
    QVERIFY(manager.installLocal(QUrl::fromLocalFile(source)));
    request = manager.replacementRequest().value("requestId").toString();
    manager.decideReplacement(request, true);
    manager.decideReplacement(request, true); // A double click cannot repeat consent.
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    QCOMPARE(host.installation(), installation);
    QCOMPARE(host.runtime.record(installation).value("installedAt"), before.value("installedAt"));
    QCOMPARE(host.runtime.record(installation).value("origin").toMap().value("kind").toString(),
             QString("local"));
    auto *read = host.runtime.context(installation)->io()->readValue("kept");
    auto guard = host.engine.newQObject(read);
    QTRY_VERIFY(read->finished());
    QCOMPARE(read->result().toInt(), 41);
    // Manifest binding during confirmation must keep external developer input
    // live for the existing reload action.
    const auto liveGeneration = host.runtime.context(installation)->activationGeneration();
    write(source + "/entry.mjs", "export function activate(c) { c.ui.setState({reloaded:true}); }");
    QVERIFY(host.runtime.reload(installation));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.context(installation)->activationGeneration() != liveGeneration);
    QVERIFY(host.runtime.context(installation)->ui()->state().value("reloaded").toBool());
    // A different repository may also be manually installed, including a lower
    // version. A failed activation must restore both origin and managed data.
    const auto next = pluginPackage(
        host.temporary.path(), "test.runtime",
        "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) { "
        "return awaitOperation(c.io.writeValue('kept',99)).then(function(){throw new "
        "Error('replacement failed');});}",
        {{"version", "0.9.0"}});
    const QVariantMap other{{"kind", "marketplace"}, {"repository", "test/other"}};
    manager.m_busy = true;
    manager.m_pendingPluginId = "test.runtime";
    manager.installPrepared(next, other, PluginPackage::inspectDirectory(next).manifest);
    QVERIFY(!manager.replacementRequest().isEmpty());
    manager.decideReplacement(manager.replacementRequest().value("requestId").toString(), true);
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("1.0.0"));
    QCOMPARE(host.runtime.record(installation).value("origin").toMap().value("kind").toString(),
             QString("local"));
    read = host.runtime.context(installation)->io()->readValue("kept");
    guard = host.engine.newQObject(read);
    QTRY_VERIFY(read->finished());
    QCOMPARE(read->result().toInt(), 41);
    write(next + "/entry.mjs", "export function activate(c) {}");
    manager.m_busy = true;
    manager.m_pendingPluginId = "test.runtime";
    manager.installPrepared(next, other, PluginPackage::inspectDirectory(next).manifest);
    manager.decideReplacement(manager.replacementRequest().value("requestId").toString(), true);
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("0.9.0"));
    QCOMPARE(host.runtime.record(installation).value("origin").toMap(), other);
    // The same-origin case does not ask again, and retains disabled preference.
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_VERIFY(!host.runtime.loading());
    manager.m_busy = true;
    manager.m_pendingPluginId = "test.runtime";
    manager.installPrepared(next, other, PluginPackage::inspectDirectory(next).manifest);
    QVERIFY(manager.replacementRequest().isEmpty());
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    QVERIFY(!host.runtime.record(installation).value("enabled").toBool());
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
}

void PluginRuntimeTest::manualReplacementBatchCancellation()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    QSignalSpy notices(&manager, &PluginManager::notice);
    const auto archive = QFINDTESTDATA("../fixtures/plugins/marketplace/archive.echomod");
    const auto initial = host.temporary.path() + "/initial";
    QVERIFY(PluginPackage::extractArchive(archive, initial).isEmpty());
    const QVariantMap origin{{"kind", "marketplace"}, {"repository", "test/original"}};
    QVERIFY(host.runtime.installDirectory(initial, origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId("org.test.catalog");
    const auto another =
        pluginPackage(host.temporary.path(), "test.another", "export function activate(){}");
    QVERIFY(
        manager.installLocalBatch({QUrl::fromLocalFile(archive), QUrl::fromLocalFile(another)}));
    QTRY_VERIFY(!manager.replacementRequest().isEmpty());
    const auto stage = manager.m_staging->path();
    manager.decideReplacement(manager.replacementRequest().value("requestId").toString(), false);
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    QVERIFY(!QDir(stage).exists());
    QCOMPARE(host.runtime.record(installation).value("origin").toMap(), origin);
    QVERIFY(!host.runtime.installationForId("test.another").isEmpty());
    QVERIFY(!notices.last()[1].toBool());
    QVERIFY(notices.last()[0].toString().contains("已跳过取消"));
    QVERIFY(manager.installLocal(QUrl::fromLocalFile(archive)));
    QTRY_VERIFY(!manager.replacementRequest().isEmpty());
    const auto pendingStage = manager.m_staging->path();
    manager.shutdown();
    QVERIFY(manager.replacementRequest().isEmpty());
    QVERIFY(!QDir(pendingStage).exists());
    QCOMPARE(host.runtime.record(installation).value("origin").toMap(), origin);
}

void PluginRuntimeTest::manualReplacementConfirmationUi_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<double>("scale");
    QTest::newRow("light-100") << QString("light") << 1.;
    QTest::newRow("dark-100") << QString("dark") << 1.;
    QTest::newRow("light-125") << QString("light") << 1.25;
    QTest::newRow("dark-125") << QString("dark") << 1.25;
}

void PluginRuntimeTest::manualReplacementConfirmationUi()
{
    QFETCH(QString, mode);
    QFETCH(double, scale);
    Host host;
    host.theme.setMode(mode == "dark" ? ThemeStore::Dark : ThemeStore::Light);
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    const auto source = package(host.temporary.path(), "export function activate(){}");
    const QVariantMap origin{{"kind", "marketplace"}, {"repository", "test/original"}};
    QVERIFY(host.runtime.installDirectory(source, origin));
    QTRY_VERIFY(!host.runtime.loading());
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Plugins
ApplicationWindow {
 id: win
 required property PluginManager manager
 property real uiScale: 1
 width: 720; height: 620; visible: true
 PluginInstallConfirmation { objectName: "replacementOwner"; hostItem: win.contentItem; manager: win.manager; uiScale: win.uiScale }
})",
                      QUrl("qrc:/manual-replacement-ui.qml"));
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)}, {"uiScale", scale}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *owner = root->findChild<QObject *>("replacementOwner");
    QVERIFY(owner);
    QVERIFY(!owner->property("item").value<QObject *>());
    for (int attempt = 0; attempt < 3; ++attempt) {
        QVERIFY(manager.installLocal(QUrl::fromLocalFile(source)));
        QTRY_VERIFY(owner->property("opened").toBool());
        QPointer<QObject> popup = owner->property("item").value<QObject *>();
        QVERIFY(popup);
        auto *button = visual(window->contentItem(),
                              attempt == 2 ? "pluginReplacementAccept" : "pluginReplacementCancel");
        QVERIFY(button && button->isVisible() && button->isEnabled());
        QVERIFY(button->width() > 0 && button->height() == 36);
        const auto output = qEnvironmentVariable("ECHO_PLUGIN_REPLACEMENT_ARTIFACTS");
        if (!output.isEmpty() && attempt == 0) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(window->grabWindow().save(output + '/' + mode + '-' + QString::number(scale) +
                                              ".png"));
        }
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            button->mapToScene({button->width() / 2, button->height() / 2}).toPoint());
        QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
        QTRY_VERIFY(popup.isNull());
        QVERIFY(!owner->property("item").value<QObject *>());
        QCOMPARE(host.runtime.record(host.installation())
                     .value("origin")
                     .toMap()
                     .value("kind")
                     .toString(),
                 attempt == 2 ? QString("local") : QString("marketplace"));
    }
}

void PluginRuntimeTest::localBatchContinuesAfterInvalidPackage()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    const auto source = package(host.temporary.path(), "export function activate(c) {}");
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    QSignalSpy notice(&manager, &PluginManager::notice);
    QVERIFY(manager.installLocalBatch({QUrl::fromLocalFile(host.temporary.path() + "/invalid.txt"),
                                       QUrl::fromLocalFile(source)}));
    QTRY_VERIFY(!manager.busy());
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
    QVERIFY(notice.count() >= 2);
    QVERIFY(notice.last()[1].toBool());
    // A valid manifest with an unsafe link fails during worker capture. The
    // completion identity must still release manager busy after rejection.
    QVERIFY(QFile::link(source + "/entry.mjs", source + "/unsafe.mjs"));
    QVERIFY(manager.installLocal(QUrl::fromLocalFile(source)));
    QTRY_VERIFY(!manager.busy());
    QTRY_COMPARE(finished.count(), 2);
    QVERIFY(!finished.last()[1].toBool());
    QCOMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
}

void PluginRuntimeTest::localReplacementDuringCatalogRefresh()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    const auto local =
        QUrl::fromLocalFile(QFINDTESTDATA("../fixtures/plugins/marketplace/archive.echomod"));
    QVERIFY(manager.installLocalBatch({local}));
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    const auto installation = host.runtime.installationForId("org.test.catalog");
    QVERIFY(!installation.isEmpty());
    const auto generation = host.runtime.context(installation)->activationGeneration();
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    QSignalSpy notices(&manager, &PluginManager::notice);

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    manager.m_resolveUrl = [&](const QUrl &) {
        return QUrl("http://127.0.0.1:" + QString::number(server.serverPort()) +
                    "/echo-plugins.json");
    };
    manager.refreshCatalog(true);
    QTRY_VERIFY(server.hasPendingConnections());
    QVERIFY(manager.catalogLoading());
    QVERIFY(manager.installLocalBatch({local}));
    QVERIFY(manager.busy());
    QVERIFY(!notices.isEmpty() && notices.first()[2].toBool());
    QCOMPARE(finished.count(), 0);
    auto *socket = server.nextPendingConnection();
    const QByteArray body = R"({"schemaVersion":2,"plugins":[]})";
    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                  "\r\nConnection: close\r\n\r\n" + body);
    socket->disconnectFromHost();
    QTRY_VERIFY(!manager.catalogLoading() && !manager.busy() && !host.runtime.loading());
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first()[1].toBool());
    QCOMPARE(host.runtime.installationForId("org.test.catalog"), installation);
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QVERIFY(host.runtime.context(installation)->activationGeneration() != generation);
}

void PluginRuntimeTest::arrivingInstallFilesCompleteDependencyBatch()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    const auto provider = pluginPackage(host.temporary.path(), "test.batch-provider",
                                        "export function activate(c){}");
    const auto consumer =
        pluginPackage(host.temporary.path(), "test.batch-consumer", "export function activate(c){}",
                      {{"dependencies", QJsonObject{{"test.batch-provider", "1.0.0"}}}});
    QSignalSpy finished(&host.runtime, &PluginRuntime::managementFinished);
    QVERIFY(manager.installLocalBatch({QUrl::fromLocalFile(consumer)}));
    QVERIFY(manager.busy());
    QVERIFY(manager.installLocalBatch({QUrl::fromLocalFile(provider)}));
    QTRY_COMPARE(finished.count(), 2);
    QTRY_VERIFY(!manager.busy() && !host.runtime.loading());
    for (const auto &id : {"test.batch-provider", "test.batch-consumer"})
        QCOMPARE(host.runtime.state(host.runtime.installationForId(id)), PluginRuntime::Active);
    QVERIFY(finished.first()[1].toBool());
    QVERIFY(finished.last()[1].toBool());
}

void PluginRuntimeTest::qtFileOpenQueuesBeforeServiceInitialization()
{
    ApplicationUrlHandler handler;
    const QUrl url("echomusicnext://plugin?source=https://github.com/owner/"
                   "repo&id=org.test.plugin&version=1.0.0&path=plugins/test");
    QSignalSpy delivered(&handler, &ApplicationUrlHandler::urlRequested);
    QFileOpenEvent first(url);
    QCoreApplication::sendEvent(QCoreApplication::instance(), &first);
    const auto queuedPackage = QUrl::fromLocalFile(QDir::tempPath() + "/queued.echomod");
    QFileOpenEvent queued(queuedPackage);
    QCoreApplication::sendEvent(QCoreApplication::instance(), &queued);
    QCOMPARE(handler.takePending(1), QList<QUrl>{url});
    QCOMPARE(delivered.count(), 0);
    handler.beginDelivery();
    QCOMPARE(delivered.count(), 1);
    QCOMPARE(delivered[0][0].toUrl(), queuedPackage);
    QFileOpenEvent next(url);
    QCoreApplication::sendEvent(QCoreApplication::instance(), &next);
    QCOMPARE(delivered.count(), 2);
    const auto local = QUrl::fromLocalFile(QDir::tempPath() + "/native-open.echomod");
    QFileOpenEvent plugin(local);
    QCoreApplication::sendEvent(QCoreApplication::instance(), &plugin);
    QCOMPARE(delivered.count(), 3);
    QCOMPARE(delivered[2][0].toUrl(), local);
    QFileOpenEvent zip(QUrl::fromLocalFile(QDir::tempPath() + "/old.zip"));
    QCoreApplication::sendEvent(QCoreApplication::instance(), &zip);
    QCOMPARE(delivered.count(), 3);
}

void PluginRuntimeTest::githubMirrorFallbackAndPostShareUnifiedProxy()
{
    Host host;
    NetworkPreferences preferences(host.settings, host.api);
    PluginManager manager(host.runtime, host.settings);
    manager.setNetworkPreferences(&preferences);
    QTcpServer proxy;
    proxy.setProxy(QNetworkProxy::NoProxy);
    QVERIFY(proxy.listen(QHostAddress::LocalHost));
    QList<QByteArray> requests;
    bool rejectOrigin = false;
    connect(&proxy, &QTcpServer::newConnection, &proxy, [&] {
        auto *peer = proxy.nextPendingConnection();
        connect(peer, &QTcpSocket::readyRead, peer, [&, peer] {
            const auto header = peer->property("header").toByteArray() + peer->readAll();
            peer->setProperty("header", header);
            if (!header.contains("\r\n\r\n") || peer->property("answered").toBool())
                return;
            peer->setProperty("answered", true);
            requests.append(header.left(header.indexOf("\r\n")));
            const bool rejected = rejectOrigin || requests.last().contains("/mirror/");
            const QByteArray body(rejected ? "rejected" : "actual download bytes");
            peer->write(
                QByteArray(rejected ? "HTTP/1.1 503 Unavailable\r\n" : "HTTP/1.1 200 OK\r\n") +
                "Content-Length: " + QByteArray::number(body.size()) +
                "\r\nConnection: close\r\n\r\n" + body);
            peer->disconnectFromHost();
        });
        connect(peer, &QTcpSocket::disconnected, peer, &QObject::deleteLater);
    });
    QSignalSpy applied(&preferences, &NetworkPreferences::applied);
    preferences.apply("fixed_servers", {}, QString("http://127.0.0.1:%1").arg(proxy.serverPort()),
                      {}, {}, false, "<local>", 0, 60);
    QTRY_COMPARE(applied.size(), 1);
    const auto previous = QNetworkProxy::applicationProxy();
    const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
    preferences.installApplicationTransport();
    preferences.setGithubProxyUrl("https://mirror.invalid/");
    QList<QUrl> resolved;
    // Keep real mirror selection, retry and Qt proxy I/O; only map the
    // external destination to a private transport fixture (not a catalog).
    manager.m_resolveUrl = [&](const QUrl &url) {
        resolved.append(url);
        return QUrl("http://plugin-source.invalid/" +
                    QString(url.host() == "mirror.invalid" ? "mirror/" : "origin/") +
                    "package.zip");
    };
    int completed = 0;
    QByteArray result;
    QString failure;
    QVariantMap failureDetail;
    const auto finish = [&](QByteArray bytes, QString error, QVariantMap detail) {
        ++completed;
        result = bytes;
        failure = error;
        failureDetail = detail;
    };
    const QUrl source("https://github.com/owner/repo/releases/download/v1/package.zip");
    manager.get(source, 1024, finish);
    QTRY_COMPARE(completed, 1);
    QVERIFY(failure.isEmpty());
    QCOMPARE(result, QByteArray("actual download bytes"));
    QCOMPARE(resolved.size(), 2);
    QVERIFY(resolved[0].toString().startsWith("https://mirror.invalid/https://github.com/"));
    QCOMPARE(resolved[1], source);
    QCOMPARE(requests.size(), 2);
    QVERIFY(requests[0].startsWith("GET http://plugin-source.invalid/mirror/"));
    QVERIFY(requests[1].startsWith("GET http://plugin-source.invalid/origin/"));
    // Statistics/other writes must never use the mirror or be replayed.
    rejectOrigin = true;
    manager.get(source, 1024, finish, QByteArray("{}"));
    QTRY_COMPARE(completed, 2);
    QVERIFY(failure.contains("503"));
    QCOMPARE(resolved.size(), 3);
    QCOMPARE(resolved[2], source);
    QCOMPARE(requests.size(), 3);
    QVERIFY(requests[2].startsWith("POST http://plugin-source.invalid/origin/"));
    QCOMPARE(failureDetail.value("httpStatus").toInt(), 503);
    manager.get(source, 1024, finish);
    QTRY_COMPARE(completed, 3);
    QCOMPARE(failureDetail.value("attempts").toList().size(), 2);
    QCOMPARE(requests.size(), 5);
    manager.shutdown();
}

void PluginRuntimeTest::sourceCatalogNetworkCacheAndOfficialProtection()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    QAbstractItemModelTester catalogTester(manager.catalog(),
                                           QAbstractItemModelTester::FailureReportingMode::QtTest);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    bool fail = false;
    const auto source = package(host.temporary.path(), "export function activate(c) {}");
    QFile file(source + "/manifest.json");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto manifest = file.readAll();
    file.close();
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            auto request = socket->property("request").toByteArray() + socket->readAll();
            socket->setProperty("request", request);
            if (!request.contains("\r\n\r\n"))
                return;
            const QByteArray body =
                fail ? QByteArray("unavailable")
                : request.startsWith("GET /echo-plugins.json ")
                    ? QByteArray(
                          R"({"schemaVersion":2,"plugins":[{"id":"test.runtime","path":"plugins/test"}]})")
                    : QJsonDocument([&] {
                          auto published = QJsonDocument::fromJson(manifest).object();
                          published["distribution"] = QJsonObject{
                              {"artifact", "artifacts/test.echomod"}, {"sha256", QString(64, '0')}};
                          return published;
                      }())
                          .toJson();
            socket->write(
                QByteArray(fail ? "HTTP/1.1 503 Unavailable\r\n" : "HTTP/1.1 200 OK\r\n") +
                "Content-Length: " + QByteArray::number(body.size()) +
                "\r\nConnection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
    });
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(
            "http://127.0.0.1:" + QString::number(server.serverPort()) +
            (url.path().endsWith("echo-plugins.json") ? "/echo-plugins.json" : "/manifest.json"));
    };
    manager.refreshCatalog();
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(manager.catalog()->rowCount(), 1);
    QVERIFY(manager.sourceError().isEmpty());
    manager.setSearch("nothing");
    QCOMPARE(manager.catalog()->rowCount(), 0);
    ShellSettings settings(host.settings);
    QVERIFY(host.router.registerPage({"plugin-management",
                                      "/plugins",
                                      QUrl("qrc:/unused.qml"),
                                      {"view"},
                                      true,
                                      false,
                                      false,
                                      {}}));
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Plugins
import EchoMusic.Shell
Window {
 id: host; visible: true; width: 900; height: 700
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 PluginManagementPage { anchors.fill: parent; manager: host.manager; router: host.router; context: host.router.current; settings: host.settings }
})",
                      QUrl("qrc:/plugin-filter-empty.qml"));
    QScopedPointer<QObject> view(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(view, qPrintable(component.errorString()));
    QTRY_VERIFY(!manager.catalogLoading());
    auto *window = qobject_cast<QQuickWindow *>(view.data());
    QVERIFY(window);
    auto *empty = visual(window->contentItem(), "pluginEmptyText");
    QVERIFY(empty);
    QTRY_COMPARE(empty->property("text").toString(), QString("未找到匹配插件"));
    const auto entries = manager.m_entries;
    manager.m_entries.clear();
    manager.rebuild();
    QTRY_COMPARE(empty->property("text").toString(), QString("暂无在线插件"));
    manager.m_entries = entries;
    manager.rebuild();
    view.reset();
    manager.setSearch("Runtime");
    QCOMPARE(manager.catalog()->rowCount(), 1);
    QVERIFY(!manager.removeSource("github:hoowhoami/echomusicnextplugins"));
    QVERIFY(!manager.addSource("https://github.com/owner/repo/../bad", "bad"));
    fail = true;
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(manager.catalog()->rowCount(), 1);
    QVERIFY(manager.sourceError().contains("503"));
    QCOMPARE(manager.sourceErrorDetail().value("category").toString(), QString("http"));
    QCOMPARE(manager.sourceErrorDetail().value("httpStatus").toInt(), 503);
    fail = false;
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QVERIFY(manager.sourceError().isEmpty());
    QVERIFY(manager.sourceErrorDetail().isEmpty());
    fail = true;
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QVERIFY(manager.patchSource("github:hoowhoami/echomusicnextplugins", "Official", false));
    QCOMPARE(manager.catalog()->rowCount(), 0);
    QCOMPARE(manager.sourceOptions().size(), 2);
    QVERIFY(manager.sourceOptions()[1].toMap().value("disabled").toBool());
    QUrl shared("echomusicnext://plugin");
    QUrlQuery query;
    query.addQueryItem("source", "https://github.com/owner/unavailable");
    query.addQueryItem("id", "test.runtime");
    query.addQueryItem("version", "1.0.0");
    query.addQueryItem("path", "plugins/test");
    shared.setQuery(query);
    QVERIFY(manager.openShare(shared));
    QCOMPARE(manager.shareState(), "need-source");
    QVERIFY(manager.acceptShareSource());
    QTRY_COMPARE(manager.shareState(), "failed");
    QVERIFY(manager.shareError().contains("503"));
    QCOMPARE(manager.sources()->rowCount(), 1);
    manager.shutdown();
}

void PluginRuntimeTest::managementHeaderAndLoadingContentStayAligned()
{
    Host host;
    host.theme.setMotionEnabled(false);
    QVERIFY(
        host.router.registerPage({"plugin-management",
                                  "/plugins",
                                  QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                                  {"view"},
                                  true,
                                  false,
                                  false,
                                  {}}));
    QVERIFY(host.router.navigate("plugin-management", {{"view", "installed"}}));
    PluginManager manager(host.runtime, host.settings);
    ShellSettings settings(host.settings);
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
import EchoMusic.Shell
ApplicationWindow {
    id: win
    required property PluginManager manager
    required property RouteController router
    required property ShellSettings settings
    property real uiScale: 1
    width: 1200; height: 650; visible: true; color: Theme.main
    Item {
        width: win.width / win.uiScale; height: win.height / win.uiScale
        scale: win.uiScale; transformOrigin: Item.TopLeft
        PluginManagementPage {
            anchors.fill: parent; manager: win.manager; router: win.router
            context: win.router.current; settings: win.settings
        }
        // Use the production refresh/update action independently of network completion timing.
        PluginActionButton {
            objectName: "loadingTextProbe"
            x: 24; y: parent.height - height - 24; width: 180
            glyph: "refresh"; text: "更新 Update"
        }
    }
})",
                      QUrl("qrc:/plugin-alignment-test.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    auto *page = visual(window->contentItem(), "pluginManagementPage");
    auto *refresh = visual(page, "pluginRefresh");
    auto *probe = visual(window->contentItem(), "loadingTextProbe");
    QVERIFY(page && refresh && probe);
    QCOMPARE(host.runtime.rowCount(), 0);
    host.runtime.refresh();
    QVERIFY(host.runtime.loading());
    QVERIFY(page->property("initialLoading").toBool());
    QPointer<QQuickItem> installedSkeleton = visual(page, "pluginMarketplaceSkeleton");
    QVERIFY(installedSkeleton);
    QVERIFY(!installedSkeleton->property("marketplace").toBool());
    QTRY_VERIFY(!host.runtime.loading());
    QTRY_VERIFY(installedSkeleton.isNull());
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_ALIGNMENT_OUTPUT");
    if (!output.isEmpty())
        QVERIFY(QDir().mkpath(output));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (qreal scale : {1.0, 1.25})
            for (int width : {1200, 800, 420}) {
                host.theme.setMode(mode);
                window->setProperty("uiScale", scale);
                window->resize(width, 650);
                auto *emptyIcon = visual(page, "pluginEmptyIcon");
                QVERIFY(emptyIcon);
                QTRY_COMPARE(emptyIcon->size(), QSizeF(48, 48));
                // The trailing action must share the page's 24px inset;
                // a stretching nested Flex leaves a large blank tail.
                QTRY_VERIFY(qAbs(refresh->mapToItem(page, {refresh->width(), 0}).x() -
                                 (page->width() - 24)) < 0.5);
                for (bool loading : {false, true}) {
                    for (auto *button : {refresh, probe}) {
                        button->setProperty("loading", loading);
                        button->setProperty("enabled", !loading);
                        auto *row = visual(button, "buttonContentRow");
                        QVERIFY(row);
                        QTRY_VERIFY(
                            qAbs(row->mapToItem(button, {row->width() / 2, row->height() / 2}).x() -
                                 button->width() / 2) < 0.5);
                        if (loading) {
                            auto *spinner = visual(button, "buttonSpinner");
                            QVERIFY(spinner && spinner->isVisible());
                            QTRY_VERIFY(qAbs(spinner
                                                 ->mapToItem(button, {spinner->width() / 2,
                                                                      spinner->height() / 2})
                                                 .y() -
                                             button->height() / 2) < 0.5);
                        }
                    }
                    if (QGuiApplication::platformName() == "offscreen")
                        continue;
                    auto *spinner = visual(refresh, "buttonSpinner");
                    if (loading)
                        QTRY_COMPARE(spinner->property("status").toInt(), 1);
                    Test::FrameSpy frames(window);
                    window->update();
                    QTRY_VERIFY(!frames.isEmpty());
                    const auto image = window->grabWindow();
                    QVERIFY(!image.isNull());
                    if (loading) {
                        const auto dpr = window->devicePixelRatio();
                        const auto topLeft = refresh->mapToScene({0, 0}) * dpr;
                        const qreal unit = scale * dpr;
                        const auto fill = image.pixelColor(qRound(topLeft.x() + 5 * unit),
                                                           qRound(topLeft.y() + 5 * unit));
                        QRect ink;
                        for (int y = qCeil(topLeft.y() + 4 * unit);
                             y < qFloor(topLeft.y() + (refresh->height() - 4) * unit); ++y)
                            for (int x = qCeil(topLeft.x() + 4 * unit);
                                 x < qFloor(topLeft.x() + (refresh->width() - 4) * unit); ++x) {
                                const auto pixel = image.pixelColor(x, y);
                                if (qAbs(qGray(pixel.rgb()) - qGray(fill.rgb())) > 12)
                                    ink = ink.united(QRect(x, y, 1, 1));
                            }
                        QVERIFY(!ink.isEmpty());
                        const QPointF inkCenter(ink.x() + ink.width() / 2.0,
                                                ink.y() + ink.height() / 2.0);
                        const auto center =
                            refresh->mapToScene({refresh->width() / 2, refresh->height() / 2}) *
                            dpr;
                        QVERIFY2(QLineF(inkCenter, center).length() <= 1.5 * unit,
                                 "Rendered loading ring must be centered in the icon action");
                    }
                    if (!output.isEmpty())
                        QVERIFY(image.save(output + QString("/header-%1-%2-%3-%4.png")
                                                        .arg(int(mode))
                                                        .arg(scale)
                                                        .arg(width)
                                                        .arg(loading)));
                }
            }
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void PluginRuntimeTest::managementPageUsesProductionModelsAndDialogs()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    ShellSettings settings(host.settings);
    const auto source =
        package(host.temporary.path(),
                "export function activate(c) { c.ui.registerSettings('Settings.qml'); "
                "c.registerCommand('fail', function() { throw new Error('actual callback "
                "failure\\nfile:///C:/插件/runtime/very-long-path/abcdefghijklmnopqrstuvwxyz/"
                "MyQualityInjector.qml:3:1: module \"QtQuick.Controls\" <missing>'); }); }",
                {"lifecycle", "ui.settings", "commands", "storage.removeOnUninstall"});
    write(source + "/Settings.qml",
          "import QtQuick\nimport EchoMusic.PluginSdk\nItem { required property "
          "EchoPluginContext plugin; implicitHeight: 80; objectName: 'actualPluginSettings' }");
    QSignalSpy installed(&host.runtime, &PluginRuntime::managementFinished);
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_COMPARE(installed.count(), 1);
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view", "highlightPluginId"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management"));
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 property real uiScale: 1
 width:900; height:650; visible:true; color:Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale; scale: win.uiScale; transformOrigin: Item.TopLeft
  PluginManagementPage { anchors.fill:parent; manager:win.manager; router:win.router; context:win.router.current; settings:win.settings }
 }
})",
                      QUrl("qrc:/management-test.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QVERIFY(!visual(window->contentItem(), "pluginRecoveryBanner"));
    QVERIFY(!visual(window->contentItem(), "pluginResumeLoading"));
    const auto exitArtifacts = qEnvironmentVariable("ECHO_PLUGIN_EXIT_ARTIFACTS");
    if (!exitArtifacts.isEmpty()) {
        QDir().mkpath(exitArtifacts);
        window->resize(1000, 800);
        for (const auto mode : {ThemeStore::Dark, ThemeStore::Light}) {
            host.theme.setMode(mode);
            for (const auto scale : {1.0, 1.25}) {
                window->setProperty("uiScale", scale);
                QTest::mouseMove(window, {window->width() - 4, window->height() - 4});
                QTest::qWait(100);
                const auto name = QString("/plugins-%1-%2").arg(int(mode)).arg(scale);
                QVERIFY(window->grabWindow().save(exitArtifacts + name + ".png"));
                auto *surface = visual(window->contentItem(), "pluginCard-test.runtime");
                QVERIFY(surface);
                QTest::mouseMove(window, surface->mapToScene({surface->width() - 8, 8}).toPoint());
                QTest::qWait(220);
                QVERIFY(window->grabWindow().save(exitArtifacts + name + "-hover.png"));
            }
        }
        window->setProperty("uiScale", 1.0);
        host.theme.setMode(ThemeStore::Light);
        host.theme.selectSolid(QColor("#fff0ed"));
        QTest::mouseMove(window, {window->width() - 4, window->height() - 4});
        QTest::qWait(100);
        QVERIFY(window->grabWindow().save(exitArtifacts + "/plugins-tinted.png"));
        host.theme.selectEcho();
        window->resize(900, 650);
        QTest::mouseMove(window, {window->width() - 4, window->height() - 4});
    }
    QVERIFY(!root->findChild<QObject *>("pluginPackageFileDialog"));
    auto *installPackage = visual(window->contentItem(), "pluginInstallPackage");
    QVERIFY(installPackage);
    QCOMPARE(installPackage->property("text").toString(), QString("安装插件"));
    // The picker is the EchoFileDialog QML bridge over a native QFileDialog.
    // Native dialogs run as a GUI-thread exec() queued behind open(); the
    // Windows' native modal loop suspends the test frame at its first qWait;
    // the scheduled closer works inside that loop and with asynchronous
    // pickers, recording that the dialog was visible before dismissal.
    QPointer<QObject> fileDialog;
    bool pickerSeenVisible = false;
    QTimer pickerCloser;
    pickerCloser.setInterval(50);
    connect(&pickerCloser, &QTimer::timeout, &pickerCloser, [&] {
        if (!fileDialog) {
            pickerCloser.stop();
            return;
        }
        if (fileDialog->property("visible").toBool()) {
            pickerSeenVisible = true;
            QVERIFY(QMetaObject::invokeMethod(fileDialog, "close"));
        }
    });
    pickerCloser.start();
    QVERIFY(QMetaObject::invokeMethod(installPackage, "clicked"));
    fileDialog = root->findChild<QObject *>("pluginPackageFileDialog");
    QVERIFY(fileDialog);
    QCOMPARE(fileDialog->property("title").toString(), QString("安装 EchoMusicNext 插件"));
    QCOMPARE(fileDialog->property("nameFilters").toStringList(),
             QStringList{QString("EchoMusicNext 插件 (*.echomod)")});
    QTRY_VERIFY(pickerSeenVisible);
    if (fileDialog)
        QVERIFY(QMetaObject::invokeMethod(fileDialog, "close"));
    QTRY_VERIFY(!fileDialog);
    pickerCloser.stop();
    // The native picker must remain usable after complete destruction and
    // be released on route retirement as well as explicit close. The route
    // change must cancel a queued Windows exec or an already shown async picker.
    QVERIFY(QMetaObject::invokeMethod(installPackage, "clicked"));
    fileDialog = root->findChild<QObject *>("pluginPackageFileDialog");
    QVERIFY(fileDialog);
    QVERIFY(host.router.navigate("search"));
    QTRY_VERIFY(!fileDialog);
    QVERIFY(host.router.navigate("plugin-management"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.runtime"));
    auto *card =
        qobject_cast<QQuickItem *>(visual(window->contentItem(), "pluginCard-test.runtime"));
    QTRY_VERIFY(card->height() > 100);
    auto *idLabel = visual(card, "pluginCardId");
    auto *sourceLabel = visual(card, "pluginCardSource");
    QVERIFY(idLabel && sourceLabel);
    QVERIFY(idLabel->mapToScene({0, 0}).x() < sourceLabel->mapToScene({0, 0}).x());
    QVERIFY(visual(card, "pluginCardDivider"));
    auto *statusTag = visual(card, "pluginCardStatus");
    QVERIFY(statusTag);
    QVERIFY(statusTag->x() > card->width() * 0.5);
    auto *headerIcon = visual(window->contentItem(), "pluginHeaderIcon");
    QVERIFY(headerIcon);
    auto *directoryLabel = visual(window->contentItem(), "pluginDirectory");
    QVERIFY(directoryLabel);
    QCOMPARE(directoryLabel->property("text").toString(), host.runtime.directory());
    QVERIFY(QFile::exists(":/qt/qml/EchoMusic/Controls/icons/puzzle.svg"));
    auto *headerImage = visual(headerIcon, "iconImage");
    QVERIFY(headerImage);
    QVERIFY2(!headerImage->property("source").toUrl().isEmpty(),
             qPrintable(QString("icon visible=%1 color=%2 geometry=%3x%4")
                            .arg(headerIcon->isVisible())
                            .arg(headerIcon->property("color").toString())
                            .arg(headerIcon->width())
                            .arg(headerIcon->height())));
    QTRY_COMPARE(headerIcon->property("status").toInt(), 1);
    QVERIFY(headerIcon->width() > 0);
    QVERIFY(headerIcon->height() > 0);
    QVERIFY(!root->findChild<QObject *>("pluginFailureDialog"));
    QVERIFY(
        QMetaObject::invokeMethod(card, "failureRequested", Q_ARG(QString, host.installation())));
    QPointer<QObject> failureDialog = root->findChild<QObject *>("pluginFailureDialog");
    QVERIFY(failureDialog);
    QTRY_VERIFY(failureDialog->property("opened").toBool());
    QPointer<QQuickItem> copy = visual(window->contentItem(), "pluginFailureCopy");
    QVERIFY(copy && !copy->isEnabled());
    auto *failed = host.runtime.executeCommand(host.installation(), "fail");
    QTRY_COMPARE(failed->state(), EchoPluginOperation::Failed);
    QVERIFY(!host.runtime.safeMode());
    QTRY_VERIFY(visual(window->contentItem(), "pluginFailureText"));
    auto *failureText = visual(window->contentItem(), "pluginFailureText");
    QTRY_VERIFY(failureText->property("text").toString().contains("actual callback failure"));
    const auto message = host.runtime.record(host.installation())
                             .value("failure")
                             .toMap()
                             .value("message")
                             .toString();
    QVERIFY(message.contains("\nfile:///C:/插件/") && message.contains("<missing>"));
    QCOMPARE(failureText->property("text").toString(), message);
    QVERIFY(copy->isEnabled() && copy->isVisible());
    auto *clipboard = QGuiApplication::clipboard();
    const auto restore = preserveClipboard(clipboard);
    const auto previousVersion = QCoreApplication::applicationVersion();
    const auto restoreVersion =
        qScopeGuard([&] { QCoreApplication::setApplicationVersion(previousVersion); });
    QCoreApplication::setApplicationVersion("1.2.3-beta.4+test");
    window->setHeight(500);
    for (int i = 0; i < 5; ++i)
        settings.zoomIn();
    QTRY_COMPARE(failureDialog->property("uiScale").toReal(), 1.25);
    auto *viewport = failureDialog->property("bodyItem").value<QQuickItem *>();
    QVERIFY(viewport);
    auto *close = visual(window->contentItem(), "pluginFailureClose");
    QVERIFY(close && close->parentItem() == copy->parentItem());
    QTRY_VERIFY(copy->x() + copy->width() <= close->x());
    QTRY_VERIFY(copy->mapToItem(viewport, QPointF()).y() >= viewport->height());
    QTRY_VERIFY(viewport->property("contentHeight").toReal() > viewport->height());
    const auto buttonPosition = copy->mapToScene({});
    QVERIFY(viewport->setProperty("contentY", viewport->property("contentHeight").toReal() -
                                                  viewport->height()));
    QVERIFY(viewport->property("contentY").toReal() > 0);
    QCOMPARE(copy->mapToScene({}), buttonPosition);
    const auto time = failureDialog->property("failureTime").toString();
    QVERIFY(!time.isEmpty() && time != "—");
    const auto details =
        QString("插件：Runtime integration\n插件 ID：test.runtime\n插件版本：1.0.0\n"
                "类型：回调异常\n位置：最近一次插件异常\n时间：%1\n\n错误信息\n")
            .arg(time) +
        message;
    clipboard->setText("before copy");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      copy->mapToScene(copy->boundingRect().center()).toPoint());
    const auto report = clipboard->text();
    QVERIFY(report.startsWith("客户端版本：1.2.3-beta.4+test\n操作系统：" +
                              QSysInfo::prettyProductName()));
    QVERIFY(report.contains("\n系统架构：" + QSysInfo::currentCpuArchitecture()));
    QVERIFY(report.contains(QSysInfo::buildCpuArchitecture()));
    QVERIFY(report.endsWith("\n\n" + details));
    QVERIFY(failureDialog->property("opened").toBool());
    QVERIFY(failureText->property("selectedText").toString().isEmpty());
    QVERIFY(viewport->setProperty("contentY", 0));
    settings.resetZoom();
    window->setHeight(650);
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_UI_OUTPUT");
    if (!output.isEmpty()) {
        QDir().mkpath(output);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            settings.resetZoom();
            for (int zoom : {100, 125}) {
                if (zoom == 125)
                    for (int i = 0; i < 5; ++i)
                        settings.zoomIn();
                QTest::qWait(300);
                QVERIFY(window->grabWindow().save(
                    output + QString("/failure-%1-%2.png").arg(int(mode)).arg(zoom)));
            }
        }
        settings.resetZoom();
        host.theme.setMode(ThemeStore::Light);
    }
    QVERIFY(QMetaObject::invokeMethod(failureDialog, "close"));
    QTRY_VERIFY(!failureDialog && !copy);
    card = visual(window->contentItem(), "pluginCard-test.runtime");
    QVERIFY(card);
    QVERIFY(
        QMetaObject::invokeMethod(card, "failureRequested", Q_ARG(QString, host.installation())));
    failureDialog = root->findChild<QObject *>("pluginFailureDialog");
    QTRY_VERIFY(failureDialog && failureDialog->property("opened").toBool());
    copy = visual(window->contentItem(), "pluginFailureCopy");
    QVERIFY(copy && copy->isEnabled());
    clipboard->setText("before keyboard copy");
    copy->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Space);
    QCOMPARE(clipboard->text(), report);
    auto *clearFailure = visual(window->contentItem(), "pluginClearFailure");
    QVERIFY(clearFailure);
    QVERIFY(QMetaObject::invokeMethod(clearFailure, "clicked"));
    QTRY_VERIFY(!failureDialog);
    QVERIFY(host.runtime.record(host.installation()).value("failure").toMap().isEmpty());
    // The bounded row Repeater replaces records after dataChanged. Reacquire
    // its visual delegate after the callback/clear sequence.
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.runtime"));
    card = visual(window->contentItem(), "pluginCard-test.runtime");
    // A marketplace download must not block another installed plugin's settings.
    manager.m_busy = true;
    emit manager.changed();
    auto *settingsButton = visual(card, "pluginCardSettings");
    auto *dataButton = visual(card, "pluginCardData");
    QVERIFY(settingsButton && settingsButton->isEnabled());
    QVERIFY(dataButton && dataButton->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(dataButton, "clicked"));
    QPointer<QObject> dataDialog;
    QTRY_VERIFY((dataDialog = root->findChild<QObject *>("pluginDataDialog")));
    QQuickItem *clearData = nullptr;
    QTRY_VERIFY((clearData = visual(window->contentItem(), "pluginClearData-test.runtime")));
    QVERIFY(!clearData->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(dataDialog, "close"));
    QTRY_VERIFY(!dataDialog);
    QVERIFY(QMetaObject::invokeMethod(settingsButton, "clicked"));
    QTRY_VERIFY(visual(window->contentItem(), "actualPluginSettings"));
    QPointer<QObject> dialog = root->findChild<QObject *>("pluginSettingsDialog");
    QVERIFY(dialog);
    QVERIFY(dialog->property("visible").toBool());
    manager.m_busy = false;
    emit manager.changed();
    QVERIFY(host.router.navigate("search"));
    QTRY_VERIFY(!dialog);
    QVERIFY(host.router.navigate("plugin-management"));
    auto *safe = visual(window->contentItem(), "pluginSafeMode");
    QVERIFY(safe);
    QVERIFY(safe->setProperty("checked", true));
    QVERIFY(QMetaObject::invokeMethod(safe, "toggled"));
    QTRY_VERIFY(host.runtime.safeMode());
    QTRY_COMPARE(host.runtime.state(host.installation()), PluginRuntime::Disabled);
    // Persisted preference is authoritative; QML consumes its notification.
    QVERIFY(host.settings.value("plugins/safeMode").toBool());
    if (!output.isEmpty()) {
        QDir().mkpath(output);
        host.theme.setMode(ThemeStore::Light);
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(output + "/installed-light.png"));
        host.theme.setMode(ThemeStore::Dark);
        QTest::qWait(150);
        QVERIFY(window->grabWindow().save(output + "/installed-dark.png"));
    }
    QPointer<QObject> uninstallDialog;
    const auto openUninstall = [&](const QString &id, bool checked) {
        QVERIFY(!root->findChild<QObject *>("pluginUninstallDialog"));
        QQuickItem *target = nullptr;
        QTRY_VERIFY((target = visual(window->contentItem(), "pluginCard-" + id)));
        QVERIFY(QMetaObject::invokeMethod(target, "uninstallRequested",
                                          Q_ARG(QString, host.runtime.installationForId(id))));
        QTRY_VERIFY((uninstallDialog = root->findChild<QObject *>("pluginUninstallDialog")));
        QTRY_VERIFY(uninstallDialog->property("opened").toBool());
        QTRY_COMPARE(uninstallDialog->property("opacity").toReal(), 1.0);
        auto *data = visual(window->contentItem(), "pluginRemoveData");
        QVERIFY(data && data->isVisible());
        QCOMPARE(data->property("checked").toBool(), checked);
        QVERIFY(!uninstallDialog->property("removeEngines").toBool());
    };
    const auto clickOption = [window](const QString &name) {
        auto *item = visual(window->contentItem(), name);
        QVERIFY(item && item->isVisible() && item->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, {},
                          item->mapToScene(item->boundingRect().center()).toPoint());
    };
    openUninstall("test.runtime", true);
    QVERIFY(uninstallDialog);
    if (!output.isEmpty()) {
        QTest::qWait(100);
        QVERIFY(window->grabWindow().save(output + "/uninstall-dialog.png"));
    }
    clickOption("pluginRemoveDataLabel");
    QVERIFY(!uninstallDialog->property("removeData").toBool());
    QVERIFY(QMetaObject::invokeMethod(uninstallDialog, "close"));
    QTRY_VERIFY(!uninstallDialog);
    QVERIFY(!root->findChild<QObject *>("pluginLocalInstallOverlay"));
    QMimeData draggedPackage;
    draggedPackage.setUrls({QUrl::fromLocalFile(source)});
    QDragEnterEvent enter(QPointF(300, 300), Qt::CopyAction, &draggedPackage, Qt::LeftButton,
                          Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enter);
    QVERIFY(enter.isAccepted());
    QPointer<QObject> dragOverlay;
    QTRY_VERIFY((dragOverlay = root->findChild<QObject *>("pluginLocalInstallOverlay")));
    QTRY_VERIFY(dragOverlay->property("visible").toBool());
    QTRY_COMPARE(dragOverlay->property("opacity").toReal(), 1.0);
    QTRY_VERIFY(visual(window->contentItem(), "pluginLocalInstallIcon"));
    auto *dragIcon = visual(window->contentItem(), "pluginLocalInstallIcon");
    QTRY_COMPARE(dragIcon->property("status").toInt(), 1);
    if (!output.isEmpty())
        QVERIFY(window->grabWindow().save(output + "/local-install-overlay.png"));
    QDropEvent dropped(QPointF(300, 300), Qt::CopyAction, &draggedPackage, Qt::LeftButton,
                       Qt::NoModifier);
    QCoreApplication::sendEvent(window, &dropped);
    QVERIFY(dropped.isAccepted());
    QTRY_VERIFY(!manager.busy());
    QCOMPARE(host.runtime.state(host.installation()), PluginRuntime::Disabled);
    QTRY_VERIFY(!dragOverlay);
    window->setWidth(650);
    QTest::qWait(100);
    auto *tabs = visual(window->contentItem(), "pluginViewTabs");
    safe = visual(window->contentItem(), "pluginSafeMode");
    QVERIFY(tabs && safe);
    QVERIFY(safe->mapToScene({0, 0}).y() >= tabs->mapToScene({0, 0}).y() + tabs->height());
    QSignalSpy settingNotice(&manager, &PluginManager::notice);
    QVERIFY(!manager.requestSettings(host.installation()));
    QCOMPARE(settingNotice.count(), 1);
    QVERIFY(settingNotice[0][1].toBool());
    if (!output.isEmpty())
        QVERIFY(window->grabWindow().save(output + "/installed-narrow.png"));
    QVERIFY(host.runtime.setSafeMode(false));
    const auto blockedSource = pluginPackage(
        host.temporary.path(), "test.blocked", "throw new Error('must remain blocked');",
        {{"dependencies", QJsonObject{{"test.required-core", ">=1.0.0 <2.0.0"}}}});
    host.runtime.importDirectory(blockedSource);
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.state(host.runtime.installationForId("test.blocked")),
             PluginRuntime::Blocked);
    window->setWidth(900);
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.blocked"));
    auto *blockedCard = visual(window->contentItem(), "pluginCard-test.blocked");
    QVERIFY(blockedCard->property("warning").toBool());
    QVERIFY(!blockedCard->property("currentFailure").toBool());
    QCOMPARE(visual(blockedCard, "pluginCardStatus")->property("text").toString(),
             QString("待依赖"));
    if (!output.isEmpty()) {
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(output + (mode == ThemeStore::Light
                                                            ? "/dependency-light.png"
                                                            : "/dependency-dark.png")));
        }
    }
    // Canceling a previous choice must not override the installed manifest on reopen.
    const PluginPaths paths(host.runtime.directory());
    const auto retained = paths.data("test.runtime") + "/keep.txt";
    write(retained, "keep");
    openUninstall("test.runtime", true);
    clickOption("pluginRemoveData");
    clickOption("pluginConfirmUninstall");
    QTRY_VERIFY(!uninstallDialog && !host.runtime.loading());
    QVERIFY(host.runtime.installationForId("test.runtime").isEmpty());
    QVERIFY(QFileInfo::exists(retained));

    write(paths.data("test.blocked") + "/remove.txt", "remove");
    openUninstall("test.blocked", false);
    clickOption("pluginRemoveDataLabel");
    clickOption("pluginConfirmUninstall");
    QTRY_VERIFY(!uninstallDialog && !host.runtime.loading());
    QVERIFY(host.runtime.installationForId("test.blocked").isEmpty());
    QVERIFY(!QDir(paths.data("test.blocked")).exists());
    QVERIFY(QFileInfo::exists(retained));
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    root.reset();
    manager.shutdown();
}

void PluginRuntimeTest::marketplaceIconsUseAcceleratorAndOriginFallback_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("mirror-connection-closed") << 0;
    QTest::newRow("mirror-invalid-image") << 1;
    QTest::newRow("mirror-valid-svg") << 2;
    QTest::newRow("both-fail-then-network-change") << 3;
}
void PluginRuntimeTest::marketplaceIconsUseAcceleratorAndOriginFallback()
{
    QFETCH(int, mode);
    Host host;
    host.theme.setMotionEnabled(false);
    NetworkPreferences preferences(host.settings, host.api);
    preferences.setGithubProxyUrl("https://mirror.invalid");
    PluginManager manager(host.runtime, host.settings);
    manager.setNetworkPreferences(&preferences);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QStringList requests;
    bool originReady = mode != 3;
    const QByteArray svg =
        R"(<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64"><rect width="64" height="64" fill="#1382c4"/></svg>)";
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *peer = server.nextPendingConnection();
        connect(peer, &QTcpSocket::readyRead, peer, [&, peer] {
            auto header = peer->property("header").toByteArray() + peer->readAll();
            peer->setProperty("header", header);
            if (!header.contains("\r\n\r\n") || peer->property("answered").toBool())
                return;
            peer->setProperty("answered", true);
            const auto route = QString::fromLatin1(header.split(' ').value(1));
            requests.append(route);
            if (route == "/mirror.svg" && mode == 0) {
                peer->abort();
                return;
            }
            const bool valid = route == "/origin.svg" ? originReady : mode == 2;
            const auto body = valid ? svg : QByteArray("invalid image response");
            peer->write("HTTP/1.1 200 OK\r\nContent-Type: image/svg+xml\r\nContent-Length: " +
                        QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
            peer->disconnectFromHost();
        });
        connect(peer, &QTcpSocket::disconnected, peer, &QObject::deleteLater);
    });
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(QString("http://127.0.0.1:%1/%2.svg")
                        .arg(server.serverPort())
                        .arg(url.host() == "mirror.invalid" ? "mirror" : "origin"));
    };
    QStringList warnings;
    connect(&host.engine, &QQmlEngine::warnings, &host.engine, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Plugins
ApplicationWindow {
 id: win
 required property PluginManager manager
 property real uiScale: 1
 width:700;height:700;visible:true;color:Theme.main
 Item {
  width:win.width / win.uiScale;height:win.height / win.uiScale
  scale:win.uiScale;transformOrigin:Item.TopLeft
  PluginCard {
   objectName:"networkIconCard";x:30;y:30;width:500;manager:win.manager;marketplace:true
   record:({id:"published-artwork",name:"插件图标",author:"author",version:"1.0.0",compatible:true,installed:false,status:"已发布",iconUrl:"https://raw.githubusercontent.com/author/plugins/HEAD/icon.svg"})
  }
 }
})",
                      QUrl("qrc:/plugin-icon-network-test.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && QTest::qWaitForWindowExposed(window));
    auto *icon = visual(window->contentItem(), "pluginCardIcon");
    auto *fallback = visual(window->contentItem(), "pluginCardIconFallback");
    QVERIFY(icon && fallback);
    if (mode == 3) {
        QTRY_COMPARE(requests.size(), 2);
        QTest::qWait(50);
        QCOMPARE(requests.size(), 2);
        QVERIFY(fallback->isVisible());
        originReady = true;
        preferences.setGithubProxyUrl("");
    }
    QTRY_COMPARE_WITH_TIMEOUT(icon->property("status").toInt(), 1, 5000);
    QVERIFY(!fallback->isVisible());
    QCOMPARE(requests.first(), QString("/mirror.svg"));
    // Qt can retry a prematurely closed GET inside QNetworkAccessManager.
    // The image owner itself must perform only one origin fallback.
    const auto mirrorRequests = requests.count("/mirror.svg");
    QVERIFY(mirrorRequests >= 1 && mirrorRequests <= (mode == 0 ? 2 : 1));
    QCOMPARE(requests.count("/origin.svg"), mode == 2 ? 0 : mode == 3 ? 2 : 1);
    for (const auto &warning : warnings)
        QVERIFY2(!warning.contains("Binding loop") && !warning.contains("Unable to assign") &&
                     !warning.contains("ReferenceError") && !warning.contains("TypeError"),
                 qPrintable(warning));
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_ICON_OUTPUT");
    if (!output.isEmpty()) {
        QDir().mkpath(output);
        for (const bool dark : {false, true}) {
            host.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
            for (const auto scale : {1., 1.25}) {
                window->setProperty("uiScale", scale);
                QTest::qWait(30);
                QVERIFY(window->grabWindow().save(
                    output + QString("/plugin-icon-%1-%2-%3.png").arg(mode).arg(dark).arg(scale)));
            }
        }
    }
}
