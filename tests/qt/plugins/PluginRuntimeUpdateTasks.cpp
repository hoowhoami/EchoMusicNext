#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "TestDohServer.h"

namespace
{
const QVariantMap source{{"id", "github:test/catalog"},
                         {"repository", "test/catalog"},
                         {"enabled", true},
                         {"url", "https://github.com/test/catalog"},
                         {"name", "Test catalog"}};
const QVariantMap origin{
    {"kind", "marketplace"}, {"id", "github:test/catalog"}, {"repository", "test/author"}};
QVariantMap offer(const QString &id, const QString &version)
{
    return {{"key", "github:test/catalog:" + id},
            {"sourceId", "github:test/catalog"},
            {"repository", "test/author"},
            {"id", id},
            {"name", id},
            {"version", version},
            {"compatible", true}};
}
QString token(TaskCenterModel *tasks)
{
    return tasks->data(tasks->index(0), TaskCenterModel::TokenRole).toString();
}
int status(TaskCenterModel *tasks)
{
    return tasks->data(tasks->index(0), TaskCenterModel::StatusRole).toInt();
}
TaskDetailsModel *details(TaskCenterModel *tasks)
{
    return tasks->data(tasks->index(0), TaskCenterModel::DetailsRole).value<TaskDetailsModel *>();
}
// Only private HTTP is used. Catalog/publication tests cover their wire formats;
// these cases exercise real installed packages, task commands and update commits.
void serve(QTcpServer &server, std::function<QPair<int, QByteArray>(QByteArray)> response,
           std::function<QByteArray()> headers = {})
{
    QObject::connect(
        &server, &QTcpServer::pendingConnectionAvailable, &server, [&server, response, headers] {
            auto *socket = server.nextPendingConnection();
            const auto read = [socket, response, headers] {
                auto request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n") || socket->property("answered").toBool())
                    return;
                socket->setProperty("answered", true);
                const auto [code, body] = response(request);
                socket->write("HTTP/1.1 " + QByteArray::number(code) +
                              " Result\r\nContent-Length: " + QByteArray::number(body.size()) +
                              "\r\n" + (headers ? headers() : QByteArray()) +
                              "Connection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            };
            QObject::connect(socket, &QTcpSocket::readyRead, socket, read);
            read();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
}
} // namespace

void PluginRuntimeTest::marketplaceManifestRetries()
{
    const auto original = QSslConfiguration::defaultConfiguration();
    const auto restore = qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
    trustTestAuthority();
    Host host({}, true);
    PluginManager manager(host.runtime, host.settings);
    manager.setNetworkPreferences(host.network.get());
    QFile file(package(host.temporary.path(), "export function activate(c) {}") + "/manifest.json");
    QVERIFY(file.open(QIODevice::ReadOnly));
    auto published = QJsonDocument::fromJson(file.readAll()).object();
    published["distribution"] =
        QJsonObject{{"artifact", "artifacts/test.echomod"}, {"sha256", QString(64, '0')}};
    const auto valid = QJsonDocument(published).toJson();
    const QByteArray index =
        R"({"schemaVersion":2,"plugins":[{"id":"test.runtime","path":"plugins/test"}]})";
    QSslServer server;
    QVERIFY(configureTestHttps(server));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto base = QString("https://127.0.0.1:%1").arg(server.serverPort());
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(base + (url.path().endsWith("echo-plugins.json") ? "/index"
                            : url.host() == "mirror.invalid"         ? "/mirror"
                                                                     : "/origin"));
    };
    int indexes = 0, mirrors = 0, origins = 0, redirects = 0;
    int indexCode = 200;
    QList<int> codes{502, 504, 200};
    QByteArray extra, retryAfter;
    bool leakedTag = false;
    serve(
        server,
        [&](QByteArray request) -> QPair<int, QByteArray> {
            leakedTag |= request.toLower().contains("x-echo-local-route");
            extra.clear();
            if (request.startsWith("GET /index ")) {
                ++indexes;
                return {indexCode, index};
            }
            if (request.startsWith("GET /mirror ")) {
                ++mirrors;
                return {503, {}};
            }
            if (request.startsWith("GET /origin ")) {
                ++origins;
                extra = "Location: /raw/manifest.json\r\n";
                return {302, {}};
            }
            ++redirects;
            extra = "X-Cache: MISS\r\nX-Served-By: edge-1\r\nX-GitHub-Request-Id: AAA:BB\r\n"
                    "Set-Cookie: private=test-secret\r\n" +
                    retryAfter;
            return codes.isEmpty() ? qMakePair(500, QByteArray())
                                   : qMakePair(codes.takeFirst(), valid);
        },
        [&] { return extra; });
    int finished = 0;
    QVariantMap last;
    QVariantList entries;
    const auto fetch = [&] {
        origins = redirects = 0;
        manager.fetchSource(source, manager.m_generation,
                            [&](QVariantMap result, QVariantList rows) {
                                ++finished;
                                last = result;
                                entries = rows;
                            });
    };
    host.network->setGithubProxyUrl("https://mirror.invalid/");
    QElapsedTimer timer;
    timer.start();
    fetch();
    QTRY_COMPARE(finished, 1);
    QCOMPARE(mirrors, 1);
    QCOMPARE(origins, 3);
    QCOMPARE(redirects, 3);
    QVERIFY(timer.elapsed() >= 1150);
    QCOMPARE(entries.size(), 1);
    QVERIFY(last.value("lastErrorDetail").toMap().isEmpty());

    host.network->setGithubProxyUrl({});
    manager.m_entries = entries;
    codes = {503, 503, 503};
    fetch();
    QTRY_COMPARE(finished, 2);
    QCOMPARE(origins, 3);
    const auto detail = last.value("lastErrorDetail").toMap();
    QCOMPARE(detail.value("failedCount").toInt(), 1);
    QCOMPARE(detail.value("attempts").toList().size(), 3);
    QVERIFY(entries.value(0).toMap().value("stale").toBool());

    for (int code : {404, 429, 503}) {
        retryAfter = code == 503 ? "Retry-After: 10\r\n" : "";
        codes = {code};
        const int expected = finished + 1;
        fetch();
        QTRY_COMPARE(finished, expected);
        QCOMPARE(origins, 1);
    }
    for (const auto &after : {"1", "Sun, 06 Nov 1994 08:49:37 GMT"}) {
        retryAfter = QByteArray("Retry-After: ") + after + "\r\n";
        codes = {503, 200};
        const int expected = finished + 1;
        timer.restart();
        fetch();
        QTRY_COMPARE(finished, expected);
        QCOMPARE(origins, 2);
        QVERIFY(timer.elapsed() >= (retryAfter.startsWith("Retry-After: 1") ? 1000 : 300));
    }
    retryAfter.clear();
    indexCode = 503;
    fetch();
    QTRY_COMPARE(finished, 8);
    QCOMPARE(indexes, 8);
    QCOMPARE(origins, 0);

    indexCode = 200;
    codes = {503, 200};
    fetch();
    QTRY_VERIFY(redirects == 1 && manager.m_replies.isEmpty());
    manager.shutdown();
    QTest::qWait(400);
    QCOMPARE(origins, 1);
    QCOMPARE(finished, 8);
    QVERIFY(!leakedTag);
}

void PluginRuntimeTest::marketplaceHeatLiveEch()
{
    if (!qEnvironmentVariableIsSet("ECHO_TEST_LIVE_ECH"))
        QSKIP("Explicit opt-in for live read-only statistics");
    Host host({}, true);
    PluginManager manager(host.runtime, host.settings);
    manager.setNetworkPreferences(host.network.get());
    // Index zero is the UI's “all sources” filter.
    const auto sourceId = manager.sourceIds().value(1);
    QVERIFY(!sourceId.isEmpty());
    const QString id = "spectrum-visualizer";
    const auto key = sourceId + ':' + id;
    manager.m_entries = {QVariantMap{{"sourceId", sourceId}, {"id", id}, {"key", key}}};
    QCOMPARE(host.network->dohProvider(), "system");
    manager.refreshStatistics(PluginManager::RefreshMode::Manual, true);
    QVERIFY(manager.m_statsGeneration.has_value());
    QTRY_VERIFY_WITH_TIMEOUT(!manager.m_statsGeneration, 12000);
    QCOMPARE(manager.m_statsFailures, 0);
    QVERIFY(manager.m_stats.value(key).toMap().contains("score"));
    QCOMPARE(manager.m_statsRetryAt, 0);

    // Interrupt only Qt's initial handshake. The two read-only requests use
    // the real ECH path, first with a fresh lookup and then with its cached key.
    QTcpServer proxy;
    proxy.setProxy(QNetworkProxy::NoProxy);
    QVERIFY(proxy.listen(QHostAddress::LocalHost));
    host.network->recoverAfterWake();
    manager.m_network.setProxy(
        QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", proxy.serverPort()));
    for (int i = 0; i < 2; ++i) {
        manager.m_stats.clear();
        manager.refreshStatistics(PluginManager::RefreshMode::Manual, true);
        QTRY_VERIFY(proxy.hasPendingConnections());
        auto *socket = proxy.nextPendingConnection();
        QTRY_VERIFY(socket->canReadLine());
        QVERIFY(socket->readAll().startsWith("CONNECT "));
        socket->write("HTTP/1.1 200 Connection Established\r\n\r\n");
        QTRY_VERIFY(socket->bytesAvailable() > 0);
        socket->readAll();
        socket->disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!manager.m_statsGeneration, 12000);
        QCOMPARE(manager.m_statsFailures, 0);
        QVERIFY(manager.m_stats.value(key).toMap().contains("score"));
    }
}

void PluginRuntimeTest::marketplaceHeatManualRetry()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    manager.m_sources = {source};
    const QString id = "test.retry";
    const auto row = offer(id, "1.0.0");
    manager.m_entries = {row};
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), id, "export function activate(c){}"), origin));
    QTRY_VERIFY(!host.runtime.loading());

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int requests = 0;
    serve(server, [&](const QByteArray &request) -> QPair<int, QByteArray> {
        // Preserve cached offers even when the catalog itself is unavailable.
        if (!request.startsWith("POST /v1/plugins/stats "))
            return {503, "catalog offline"};
        if (++requests <= 2)
            return {503, "statistics offline"};
        return {200, R"({"ok":true,"plugins":[{"sourceId":"github:test/catalog",
            "pluginId":"test.retry","stats":{"installCount":8,"updateCount":1,
            "failureCount":0,"score":27,"lastInstalledAt":"","lastUpdatedAt":""}}]})"};
    });
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort()) + url.path());
    };
    QTest::ignoreMessage(
        QtInfoMsg,
        QRegularExpression(
            "^statistics finished request=[a-f0-9-]+ endpoint=stats https=failed https_status=503 "
            "https_error=\\w+ ech=not_used ech_attempts=0 ech_dns=none ech_provider=none "
            "status=503 elapsed_ms=\\d+$"));
    manager.refreshCatalog();
    QTRY_COMPARE(manager.m_statsFailures, 1);
    const auto retryAt = manager.m_statsRetryAt;
    QVERIFY(retryAt > QDateTime::currentMSecsSinceEpoch());
    manager.refreshInstalled();
    manager.refreshCatalogImpl(PluginManager::RefreshMode::Force, true);
    QTRY_VERIFY(!manager.catalogLoading());
    manager.refreshCatalog(); // Full catalog after an installed-only check.
    QTRY_VERIFY(!manager.catalogLoading());
    QVERIFY(!manager.m_statsGeneration);
    QCOMPARE(manager.m_statsRetryAt, retryAt);
    QCOMPARE(requests, 1);

    manager.refreshInstalled(true);
    QTRY_COMPARE(manager.m_statsFailures, 2);
    QVERIFY(manager.m_statsRetryAt > retryAt);
    manager.refreshInstalled();
    QVERIFY(!manager.m_statsGeneration);
    QCOMPARE(requests, 2);

    manager.refreshCatalog(true, true);
    QTRY_COMPARE(manager.m_statsRetryAt, 0);
    QCOMPARE(manager.m_statsFailures, 0);
    QCOMPARE(requests, 3);
    QCOMPARE(manager.m_stats.value(row.value("key").toString()).toMap().value("score").toInt(), 27);

    // Keep the previous request open across a manual reload. A late failure
    // must not put the freshly populated catalog back into cooldown.
    QTcpServer delayed;
    QVERIFY(delayed.listen(QHostAddress::LocalHost));
    const auto resolve = manager.m_resolveUrl;
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(QString("http://127.0.0.1:%1").arg(delayed.serverPort()) + url.path());
    };
    manager.refreshStatistics(PluginManager::RefreshMode::Force, false);
    QTRY_VERIFY(delayed.hasPendingConnections());
    auto *old = delayed.nextPendingConnection();
    manager.m_resolveUrl = resolve;
    manager.refreshCatalog(true);
    QTRY_COMPARE(requests, 4);
    QTRY_VERIFY(!manager.m_statsGeneration);
    old->write("HTTP/1.1 503 Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    old->disconnectFromHost();
    QTRY_VERIFY(manager.m_replies.isEmpty());
    QCOMPARE(manager.m_statsRetryAt, 0);
    QCOMPARE(manager.m_statsFailures, 0);
}

void PluginRuntimeTest::marketplaceHeatScaleAndOrder()
{
    QCOMPARE(PluginMarketplaceStats::heatStars({}), -1.);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", -1}}), -1.);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 0}}), 0.);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 20}}), 2.5);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 46}}), 3.5);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 169}}), 4.5);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 326}}), 5.);
    QCOMPARE(PluginMarketplaceStats::heatStars({{"score", 1.e12}}), 5.);
    Host host;
    PluginManager manager(host.runtime, host.settings);
    manager.m_sources = {source};
    auto first = offer("test.first", "1.0.0");
    auto hot = offer("test.hot", "1.0.0");
    auto unknown = offer("test.unknown", "1.0.0");
    manager.m_entries = {unknown, first, hot};
    manager.m_stats[first.value("key").toString()] =
        QVariantMap{{"installCount", 3}, {"updateCount", 2}, {"score", 20}};
    manager.m_stats[hot.value("key").toString()] =
        QVariantMap{{"installCount", 109}, {"updateCount", 27}, {"score", 326}};
    manager.m_loaded = true;
    manager.rebuild();
    const auto row = [&](int index) {
        return manager.catalog()->data(manager.catalog()->index(index), Qt::UserRole + 1).toMap();
    };
    QCOMPARE(row(0).value("id"), hot.value("id"));
    QCOMPARE(row(1).value("id"), first.value("id"));
    QCOMPARE(row(2).value("heatStars").toDouble(), -1.);
    QSignalSpy resets(manager.catalog(), &QAbstractItemModel::modelReset);
    manager.m_stats[first.value("key").toString()] =
        QVariantMap{{"installCount", 10000}, {"updateCount", 0}, {"score", 30000}};
    manager.rebuild();
    QCOMPARE(row(0).value("id"), hot.value("id"));
    QCOMPARE(row(1).value("heatStars").toDouble(), 5.);
    QCOMPARE(resets.size(), 0); // New activity updates stars without moving the card.
    manager.refreshCatalog(false,
                           true); // Re-entry snapshots ranking without another network request.
    QCOMPARE(row(0).value("id"), first.value("id"));
    manager.m_stats[first.value("key").toString()] =
        manager.m_stats.value(hot.value("key").toString());
    manager.refreshCatalog(false, true);
    QCOMPARE(row(0).value("id"), first.value("id")); // Ties preserve declared source order.
}

void PluginRuntimeTest::marketplaceCatalogGroupsIdsAndSelectsPublisher()
{
    Host host;
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    const auto official = manager.m_sources.first().toMap();
    auto mirror = source;
    mirror["name"] = "共享插件源";
    auto foreignSource = source;
    foreignSource["id"] = "github:other/catalog";
    foreignSource["name"] = "Other catalog";
    manager.m_sources = {mirror, foreignSource, official};
    auto first = offer("test.grouped", "1.0.0");
    first["sourceId"] = official.value("id");
    first["sourceName"] = official.value("name");
    first["key"] = official.value("id").toString() + ":test.grouped";
    first["artifactUrl"] = "https://example.invalid/original.echomod";
    first["sha256"] = "original";
    auto newer = offer("test.grouped", "2.0.0");
    newer["sourceName"] = mirror.value("name");
    newer["artifactUrl"] = "https://example.invalid/newer.echomod";
    newer["sha256"] = "newer";
    auto foreign = newer;
    foreign["key"] = "github:other/catalog:test.grouped";
    foreign["sourceId"] = foreignSource.value("id");
    foreign["sourceName"] = foreignSource.value("name");
    foreign["repository"] = "other/author";
    foreign["version"] = "99.0.0";
    auto unique = offer("test.unique", "1.0.0");
    unique["sourceName"] = mirror.value("name");
    manager.m_entries = {foreign, newer, unique, first};
    manager.m_stats[newer.value("key").toString()] =
        QVariantMap{{"installCount", 49}, {"updateCount", 24}, {"score", 169}};
    manager.m_loaded = true;
    manager.rebuild();
    const auto row = [&] {
        return manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    };
    QCOMPARE(manager.catalogCount(), 2);
    QCOMPARE(manager.catalog()->rowCount(), 2);
    QCOMPARE(row().value("key"), newer.value("key"));
    QCOMPARE(row().value("artifactUrl"), newer.value("artifactUrl"));
    QCOMPARE(row().value("sha256"), newer.value("sha256"));
    QVERIFY(row().value("sourceConflict").toBool());
    QCOMPARE(row().value("catalogSourceIds").toStringList().size(), 3);
    QSignalSpy resets(manager.catalog(), &QAbstractItemModel::modelReset);
    manager.m_entries = {first, unique, newer, foreign};
    manager.rebuild();
    QCOMPARE(row().value("key"), newer.value("key"));
    QCOMPARE(resets.size(), 0);
    manager.setSourceFilter(foreignSource.value("id").toString());
    QCOMPARE(manager.catalog()->rowCount(), 1);
    QCOMPARE(row().value("key"), foreign.value("key")); // Explicit manual source selection.
    QCOMPARE(manager.catalogOffers().first().toMap().value("key"), newer.value("key"));
    QCOMPARE(manager.catalogCount(), 2);
    manager.setSourceFilter({});
    manager.setSearch("共享插件源");
    QCOMPARE(manager.catalog()->rowCount(), 2);
    manager.setSearch("no matching plugin");
    QCOMPARE(manager.catalog()->rowCount(), 0);
    QCOMPARE(manager.catalogCount(), 2);
    manager.setSearch({});
    auto incompatible = newer;
    incompatible["compatible"] = false;
    manager.m_entries = {first, incompatible, unique, foreign};
    resets.clear();
    manager.rebuild();
    QCOMPARE(row().value("key"), first.value("key"));
    QCOMPARE(resets.size(), 0); // Same ID keeps its native card across publication changes.
    auto disabled = mirror;
    disabled["enabled"] = false;
    manager.m_sources = {disabled, foreignSource, official};
    manager.rebuild();
    QCOMPARE(manager.catalogCount(), 1);
    QCOMPARE(row().value("key"), first.value("key"));
    manager.m_sources = {mirror, foreignSource, official};
    manager.m_entries = {first, newer, unique, foreign};
    manager.rebuild();

    // Render the production market, including its actual Tab count and source label.
    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "marketplace"}}));
    ShellSettings settings(host.settings);
    QStringList warnings;
    QObject observer;
    connect(&host.engine, &QQmlEngine::warnings, &observer, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Plugins
import EchoMusic.Shell
import EchoMusic.Theme
ApplicationWindow {
 id: win
 required property PluginManager manager
 required property RouteController router
 required property ShellSettings settings
 property real uiScale: 1
 width: 920; height: 760; visible: true; color: Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale
  scale: win.uiScale; transformOrigin: Item.TopLeft
  PluginManagementPage { anchors.fill: parent; manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
 }
})",
                      QUrl("qrc:/plugin-grouped-catalog.qml"));
    std::unique_ptr<QObject> scene(
        component.createWithInitialProperties({{"manager", QVariant::fromValue(&manager)},
                                               {"router", QVariant::fromValue(&host.router)},
                                               {"settings", QVariant::fromValue(&settings)}}));
    QVERIFY2(scene, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(scene.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-test.grouped"));
    QPointer<QQuickItem> card = visual(window->contentItem(), "pluginCard-test.grouped");
    auto *tabs = visual(window->contentItem(), "pluginViewTabs");
    QVERIFY(tabs);
    QCOMPARE(tabs->property("counts").toStringList(), QStringList({"0", "2"}));
    auto *label = visual(card, "pluginCardSource");
    QVERIFY(label);
    QVERIFY(label->property("text").toString().contains("共享插件源"));
    QVERIFY(label->property("text").toString().contains("来源冲突"));
    auto *heat = visual(card, "pluginMarketHeat");
    QVERIFY(heat);
    QCOMPARE(heat->property("stars").toDouble(), 4.5);
    auto *tip = heat->findChild<QObject *>("pluginHeatToolTip");
    QVERIFY(tip);
    QVERIFY(!tip->property("popup").value<QObject *>());
    QVERIFY(Test::settleNativeItem(heat));
    Test::moveNativePointer(window,
                            heat->mapToScene({heat->width() / 2, heat->height() / 2}).toPoint());
    QTRY_VERIFY(tip->property("visible").toBool());
    auto *popup = tip->property("popup").value<QObject *>();
    QVERIFY(popup);
    QVERIFY(popup->property("description").toString().contains("安装和更新总量：73"));
    QVERIFY(popup->property("description").toString().contains("更新量：24"));
    QVERIFY(popup->property("description").toString().contains("热度：169"));
    Test::moveNativePointer(window, {window->width() - 8, 8});
    QTRY_VERIFY(!tip->property("popup").value<QObject *>());
    auto *heatContent = visual(heat, "pluginHeatContent");
    QVERIFY(heatContent);
    QCOMPARE(heatContent->property("text").toString(), "热度:");
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_GROUP_OUTPUT");
    if (!output.isEmpty())
        QVERIFY(QDir().mkpath(output));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const auto scale : {1.0, 1.25}) {
            host.theme.setMode(mode);
            window->setProperty("uiScale", scale);
            QVERIFY(Test::settleNativeItem(heat));
            auto *line = visual(heatContent, "buttonLabel");
            auto *stars = visual(heatContent, "pluginHeatStars");
            QVERIFY(line && stars);
            auto *text = qobject_cast<QQuickItem *>(line->property("textItem").value<QObject *>());
            QVERIFY(text);
            const auto image = window->grabWindow();
            if (!output.isEmpty())
                QVERIFY(
                    image.save(output + QString("/grouped-%1-%2.png").arg(int(mode)).arg(scale)));
            const qreal dpr = qreal(image.width()) / window->width();
            const auto backgroundPoint =
                heat->mapToScene({heat->width() - 4, heat->height() / 2}) * dpr;
            const auto background =
                image.pixelColor(qRound(backgroundPoint.x()), qRound(backgroundPoint.y()));
            const auto inkMetrics = [&](QQuickItem *item, const QColor &foreground) {
                const auto area = item->mapRectToScene(item->boundingRect());
                const auto pixels = QRectF(area.topLeft() * dpr, area.size() * dpr)
                                        .toAlignedRect()
                                        .intersected(image.rect());
                const double red = foreground.red() - background.red();
                const double green = foreground.green() - background.green();
                const double blue = foreground.blue() - background.blue();
                const double norm = red * red + green * green + blue * blue;
                QRect bounds;
                double mass = 0, vertical = 0;
                for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                    for (int x = pixels.left(); x <= pixels.right(); ++x) {
                        const auto pixel = image.pixelColor(x, y);
                        const auto coverage = ((pixel.red() - background.red()) * red +
                                               (pixel.green() - background.green()) * green +
                                               (pixel.blue() - background.blue()) * blue) /
                                              norm;
                        if (coverage >= .5)
                            bounds = bounds.united(QRect(x, y, 1, 1));
                        const auto weight = qBound(0., coverage, 1.);
                        mass += weight;
                        vertical += (y + .5) * weight;
                    }
                return qMakePair(bounds, mass > 0 ? vertical / mass : 0.);
            };
            const auto [textInk, textMassCenter] =
                inkMetrics(text, line->property("color").value<QColor>());
            const auto [starInk, starMassCenter] =
                inkMetrics(stars, heat->property("starColor").value<QColor>());
            QVERIFY(!textInk.isEmpty() && !starInk.isEmpty());
            QCOMPARE(stars->width(), 92.);
            if (!output.isEmpty())
                qInfo() << "Heat rendered centers" << mode << scale << textMassCenter
                        << starMassCenter << "bounds" << textInk << starInk;
            const auto gap = (starInk.left() - textInk.right() - 1) / dpr / scale;
            QVERIFY2(gap >= 0 && gap <= 10.,
                     qPrintable(QString("Heat ink gap is %1 logical pixels").arg(gap)));
            // A five-point star has more ink below its bounding-box center.
            // Compare visual weight to catch the reported low-star appearance.
            QVERIFY2(
                qAbs(textMassCenter - starMassCenter) <= 1.,
                qPrintable(QString("Heat label/star optical centers differ: %1 vs %2 device pixels")
                               .arg(textMassCenter)
                               .arg(starMassCenter)));
            Test::moveNativePointer(window, {-8, -8});
            QTRY_VERIFY(!tip->property("requestedVisible").toBool());
            QVERIFY(Test::prepareNativeInput(window));
            Test::moveNativePointer(
                window, heat->mapToScene({heat->width() / 2, heat->height() / 2}).toPoint());
            QTRY_VERIFY2(
                tip->property("visible").toBool(),
                qPrintable(QString("requested=%1 eligible=%2 dismissed=%3 active=%4 cursor=%5,%6")
                               .arg(tip->property("requestedVisible").toBool())
                               .arg(tip->property("eligible").toBool())
                               .arg(tip->property("dismissedUntilHoverEnds").toBool())
                               .arg(window->isActive())
                               .arg(QCursor::pos().x())
                               .arg(QCursor::pos().y())));
            QTest::qWait(150);
            if (!output.isEmpty())
                QVERIFY(window->grabWindow().save(
                    output + QString("/grouped-hover-%1-%2.png").arg(int(mode)).arg(scale)));
            Test::moveNativePointer(window, {window->width() - 8, 8});
            QTRY_VERIFY(!tip->property("requestedVisible").toBool());
            QTRY_VERIFY(!tip->property("popup").value<QObject *>());
        }
    manager.m_entries = {first, incompatible, unique, foreign};
    manager.rebuild();
    QTRY_COMPARE(visual(window->contentItem(), "pluginCard-test.grouped"), card.data());
    QVERIFY(card);
    const QVariantMap installedOrigin{
        {"kind", "marketplace"}, {"id", "github:old/index"}, {"repository", "other/author"}};
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), "test.grouped", "export function activate(c){}"),
        installedOrigin));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(row().value("key"),
             foreign.value("key")); // Installed publisher wins over the official index.
    QCOMPARE(manager.updateCount(), 1);
    QCOMPARE(manager.updateEntries().size(), 1);
    manager.m_batch = true;
    QVERIFY(!manager.install(first.value("key").toString()));
    manager.m_batch = false;
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}

void PluginRuntimeTest::marketplacePublisherUpdatesRetainIdentityAndData()
{
    Host host;
    const auto id = QString("test.publisher");
    const auto initial =
        pluginPackage(host.temporary.path(), id,
                      "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c) "
                      "{ return awaitOperation(c.io.writeValue('kept',41)); }");
    QVERIFY(host.runtime.installDirectory(initial, origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId(id);
    QVERIFY(!installation.isEmpty());
    auto mirrorOrigin = origin;
    mirrorOrigin["id"] = "github:mirror/catalog";
    mirrorOrigin["repository"] = "TEST/Author";
    const auto update = pluginPackage(host.temporary.path() + "/update", id,
                                      "export function activate(c){}", {{"version", "2.0.0"}});
    auto hostileOrigin = mirrorOrigin;
    hostileOrigin["repository"] = "other/author";
    QVERIFY(!host.runtime.installDirectory(update, hostileOrigin));
    QVERIFY(!host.runtime.installDirectory(
        update)); // Local input cannot take over a market installation.
    QVERIFY(host.runtime.installDirectory(update, mirrorOrigin));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.installationForId(id), installation);
    QCOMPARE(host.runtime.record(installation).value("version").toString(), "2.0.0");
    QCOMPARE(host.runtime.record(installation).value("origin").toMap(), mirrorOrigin);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *kept = scope->io()->readValue("kept");
    auto guard = host.engine.newQObject(kept);
    QTRY_VERIFY(kept->finished());
    QCOMPARE(kept->result().toInt(), 41);
    QVERIFY(host.runtime.uninstall(installation, false));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.installDirectory(update, origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto reinstalled = host.runtime.installationForId(id);
    QVERIFY(!reinstalled.isEmpty());
    scope = host.runtime.context(reinstalled);
    QVERIFY(scope);
    kept = scope->io()->readValue("kept");
    guard = host.engine.newQObject(kept);
    QTRY_VERIFY(kept->finished());
    QCOMPARE(kept->result().toInt(), 41);
}

void PluginRuntimeTest::marketplaceUpdateTasksFilterDismissAndReplace()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    manager.m_sources = {source};
    for (const auto &id : {QString("test.update"), QString("test.incompatible")}) {
        QVERIFY(host.runtime.installDirectory(
            pluginPackage(host.temporary.path(), id, "export function activate(c){}"), origin));
        QTRY_VERIFY(!host.runtime.loading());
    }
    auto current = offer("test.update", "2.0.0");
    auto incompatible = offer("test.incompatible", "2.0.0");
    incompatible["compatible"] = false;
    incompatible["error"] = "Host is too old";
    auto otherPublisher = current;
    otherPublisher["repository"] = "another/author";
    otherPublisher["sourceId"] = "another/source";
    manager.m_entries = {current, incompatible, otherPublisher, offer("not.installed", "2.0.0")};
    manager.attachTasks(*host.shell.tasks());
    auto *tasks = host.shell.tasks();
    QCOMPARE(tasks->count(), 1);
    QCOMPARE(status(tasks), int(TaskCenterModel::Pending));
    QCOMPARE(details(tasks)->rowCount(), 2);
    int incompatibleRow = -1;
    for (int i = 0; i < details(tasks)->rowCount(); ++i)
        if (details(tasks)->data(details(tasks)->index(i), TaskDetailsModel::NameRole).toString() ==
            "test.incompatible")
            incompatibleRow = i;
    QVERIFY(incompatibleRow >= 0);
    QCOMPARE(details(tasks)
                 ->data(details(tasks)->index(incompatibleRow), TaskDetailsModel::ErrorRole)
                 .toString(),
             QString("Host is too old"));
    QVERIFY(details(tasks)
                ->data(details(tasks)->index(incompatibleRow), TaskDetailsModel::ActionsRole)
                .toList()
                .isEmpty());
    const auto previous = token(tasks);
    QVERIFY(tasks->invokeAction("plugin-updates", previous, "later"));
    QCOMPARE(tasks->count(), 0);
    auto mirror = source;
    mirror["id"] = "github:mirror/catalog";
    auto mirrored = current;
    mirrored["sourceId"] = mirror.value("id");
    mirrored["key"] = "github:mirror/catalog:test.update";
    manager.m_sources = {mirror, source};
    manager.m_entries[0] = mirrored;
    manager.setSearch("unrelated filter");
    QCOMPARE(tasks->count(), 0);
    manager.m_sources = {source};
    current["version"] = "3.0.0";
    manager.m_entries[0] = current;
    manager.rebuild();
    QCOMPARE(tasks->count(), 1);
    QCOMPARE(details(tasks)->rowCount(), 1);
    QVERIFY(!tasks->invokeAction("plugin-updates", previous, "update-all"));
    auto disabled = source;
    disabled["enabled"] = false;
    manager.m_sources = {disabled};
    manager.rebuild();
    QCOMPARE(tasks->count(), 0);
    manager.m_sources = {source};
    manager.rebuild();
    QCOMPARE(tasks->count(), 1);
    manager.shutdown();
    QCOMPARE(tasks->count(), 0);
}

void PluginRuntimeTest::marketplaceUpdateActionsFollowRuntime()
{
    Host host;
    const QString id = "test.update";
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), id, "export function activate(c){}"), origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId(id);
    PluginManager manager(host.runtime, host.settings);
    manager.m_sources = {source};
    manager.m_entries = {offer(id, "2.0.0")};
    auto *tasks = host.shell.tasks();
    manager.attachTasks(*tasks);
    QCOMPARE(tasks->count(), 1);
    const auto generation = token(tasks);
    auto *items = details(tasks);
    QVERIFY(items);
    items->setExpanded(false);
    const auto detail = items->index(0).data(TaskDetailsModel::IdRole).toString();
    const auto actions = [&] {
        return tasks->index(0).data(TaskCenterModel::ActionsRole).toList();
    };
    const auto itemActions = [&] {
        return items->index(0).data(TaskDetailsModel::ActionsRole).toList();
    };
    QSignalSpy resets(items, &QAbstractItemModel::modelReset);
    QSignalSpy changes(tasks, &QAbstractItemModel::dataChanged);
    QSignalSpy detailChanges(items, &QAbstractItemModel::dataChanged);
    QSignalSpy rebuilds(&manager, &PluginManager::changed);

    // Stage another publication. Loading notifications must not read it before
    // the catalog owner explicitly publishes the new snapshot.
    manager.m_entries = {offer(id, "3.0.0")};
    for (bool enabled : {false, true}) {
        QVERIFY(host.runtime.setEnabled(installation, enabled));
        QTRY_VERIFY(!host.runtime.loading());
        QCOMPARE(items->index(0).data(TaskDetailsModel::IdRole).toString(), detail);
    }
    QVERIFY(!changes.isEmpty());
    QVERIFY(host.runtime.setSafeMode(true));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.setSafeMode(false));
    QVERIFY(host.runtime.loading());
    QCOMPARE(actions().size(), 2);
    QCOMPARE(actions().first().toMap().value("id").toString(), "later");
    QVERIFY(actions().first().toMap().value("enabled").toBool());
    QVERIFY(!actions().last().toMap().value("enabled").toBool());
    QCOMPARE(itemActions().size(), 1);
    QVERIFY(!itemActions().first().toMap().value("enabled").toBool());
    QVERIFY(!tasks->invokeAction("plugin-updates", generation, "update-all"));
    QVERIFY(!tasks->invokeAction("plugin-updates", generation, "update", detail));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(actions().last().toMap().value("enabled").toBool());
    QVERIFY(itemActions().first().toMap().value("enabled").toBool());
    QCOMPARE(token(tasks), generation);
    QCOMPARE(details(tasks), items);
    QVERIFY(!items->expanded());
    QCOMPARE(resets.count(), 0);
    QCOMPARE(rebuilds.count(), 0);
    QCOMPARE(detailChanges.count(), changes.count());
    for (const auto &change : changes)
        QCOMPARE(change.at(2).value<QList<int>>(), QList<int>{TaskCenterModel::ActionsRole});
    for (const auto &change : detailChanges)
        QCOMPARE(change.at(2).value<QList<int>>(), QList<int>{TaskDetailsModel::ActionsRole});
    QCOMPARE(items->index(0).data(TaskDetailsModel::IdRole).toString(), detail);
    manager.rebuild();
    QVERIFY(items->index(0).data(TaskDetailsModel::IdRole).toString() != detail);
    QVERIFY(!tasks->invokeAction("plugin-updates", generation, "update", detail));
}

void PluginRuntimeTest::marketplaceUpdateTasksRunBatchAndRetry()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    auto mirror = source;
    mirror["id"] = "github:mirror/catalog";
    manager.m_sources = {source, mirror};
    QFile manifestFile(QFINDTESTDATA("../fixtures/plugins/marketplace/manifest.json"));
    QFile archiveFile(QFINDTESTDATA("../fixtures/plugins/marketplace/archive.echomod"));
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    QVERIFY(archiveFile.open(QIODevice::ReadOnly));
    const auto descriptor = PluginPackage::inspectManifest(manifestFile.readAll());
    const auto archive = archiveFile.readAll();
    QVERIFY(descriptor.error.isEmpty());
    const auto initial = pluginPackage(host.temporary.path(), descriptor.id,
                                       "export function activate(c){}", {{"version", "0.9.0"}});
    QVERIFY(host.runtime.installDirectory(initial, origin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installation = host.runtime.installationForId(descriptor.id);
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), "test.failed", "export function activate(c){}"),
        origin));
    QTRY_VERIFY(!host.runtime.loading());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int successfulDownloads = 0, failedDownloads = 0;
    serve(server, [&](const QByteArray &request) -> QPair<int, QByteArray> {
        if (request.startsWith("GET /package ")) {
            ++successfulDownloads;
            return {200, archive};
        }
        if (request.startsWith("GET /failed ")) {
            ++failedDownloads;
            return {503, "offline fixture"};
        }
        return {200, "{}"};
    });
    const auto base = QString("http://127.0.0.1:%1").arg(server.serverPort());
    manager.m_resolveUrl = [base](const QUrl &url) {
        return QUrl(base +
                    (url.path() == "/package" || url.path() == "/failed" ? url.path() : "/stats"));
    };
    auto update = offer(descriptor.id, descriptor.version);
    update["key"] = "github:mirror/catalog:" + descriptor.id;
    update["sourceId"] = mirror.value("id");
    update["artifactUrl"] = base + "/package";
    update["manifest"] = descriptor.manifest;
    update["sha256"] =
        QString::fromLatin1(QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex());
    auto failed = offer("test.failed", "2.0.0");
    failed["artifactUrl"] = base + "/failed";
    auto older = offer(descriptor.id, "0.9.0");
    manager.m_entries = {older, update, failed};
    manager.attachTasks(*host.shell.tasks());
    auto *tasks = host.shell.tasks();
    const auto pendingToken = token(tasks);
    QVERIFY(tasks->invokeAction("plugin-updates", pendingToken, "update-all"));
    QCOMPARE(status(tasks), int(TaskCenterModel::Running));
    QCOMPARE(token(tasks), pendingToken); // Pending starts the same run.
    QVERIFY(!manager.install(update.value("key").toString()));
    QTRY_VERIFY(!manager.busy() && !manager.updatingAll() && !host.runtime.loading());
    QCOMPARE(successfulDownloads, 1);
    QCOMPARE(failedDownloads, 1);
    QCOMPARE(status(tasks), int(TaskCenterModel::Error));
    QCOMPARE(host.runtime.record(installation).value("version").toString(), descriptor.version);
    QCOMPARE(host.runtime.record(installation).value("origin").toMap().value("id"),
             mirror.value("id"));
    QVERIFY(!host.runtime.record(installation).value("enabled").toBool());
    QCOMPARE(
        details(tasks)->data(details(tasks)->index(0), TaskDetailsModel::StatusRole).toString(),
        QString("已更新"));
    QVERIFY(!details(tasks)
                 ->data(details(tasks)->index(1), TaskDetailsModel::ErrorRole)
                 .toString()
                 .isEmpty());

    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property TaskCenterModel tasks
 width: 760; height: 720; visible: true
 TaskCenterDialog {service:win.tasks; Component.onCompleted:open()}
})",
                      QUrl("qrc:/plugin-update-task-window.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> scene(
        component.createWithInitialProperties({{"tasks", QVariant::fromValue(tasks)}}));
    QVERIFY2(scene, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(scene.get());
    QVERIFY(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(visual(window->contentItem(), "taskAction-plugin-updates//retry-failed"));
    QTRY_VERIFY(visual(window->contentItem(), "taskProgress-plugin-updates"));
    QVERIFY(!visual(window->contentItem(), "taskProgress-plugin-updates")->isVisible());
    auto *dialog = scene->findChild<QObject *>("taskCenterDialog");
    QVERIFY(dialog);
    QTRY_COMPARE(dialog->property("opacity").toReal(), 1.);
    const auto retry = [&] {
        return visual(window->contentItem(), "taskAction-plugin-updates//retry-failed");
    };
    const auto failedToken = token(tasks);
    QVERIFY(host.runtime.setSafeMode(true));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.setSafeMode(false));
    QVERIFY(retry() && !retry()->isEnabled());
    QVERIFY(!tasks->invokeAction("plugin-updates", failedToken, "retry-failed"));
    QTRY_VERIFY(!host.runtime.loading() && retry() && retry()->isEnabled());
    QCOMPARE(token(tasks), failedToken);
    QCOMPARE(failedDownloads, 1);
    const auto capture = qEnvironmentVariable("ECHO_PLUGIN_TASK_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            QTest::qWait(350); // Capture settled theme colors, not the transition.
            for (int width : {760, 480}) {
                window->resize(width, 720);
                QTest::qWait(100);
                QVERIFY(window->grabWindow().save(
                    capture + QString("/tasks-%1-%2.png").arg(int(mode)).arg(width)));
            }
        }
    }
    QVERIFY(QMetaObject::invokeMethod(
        visual(window->contentItem(), "taskAction-plugin-updates//retry-failed"), "clicked"));
    QTRY_VERIFY(!manager.busy() && !manager.updatingAll() && !host.runtime.loading());
    QCOMPARE(successfulDownloads, 1); // A failed-only retry cannot reinstall successful items.
    QCOMPARE(failedDownloads, 2);
    QCOMPARE(status(tasks), int(TaskCenterModel::Error));
    QVERIFY(tasks->dismiss("plugin-updates", token(tasks)));
    manager.setSearch("closed result");
    QCOMPARE(tasks->count(), 0);
    manager.m_entries.removeLast();
    manager.rebuild();
    QCOMPARE(status(tasks), int(TaskCenterModel::Completed));
    QTRY_COMPARE_WITH_TIMEOUT(tasks->count(), 0, 6000); // Transient completion expires after 5s.
    manager.setSearch("anything");
    QCOMPARE(tasks->count(), 0);
    QVERIFY(host.runtime.uninstall(installation, false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(tasks->count(), 0);
    QVERIFY(manager.m_updateJobs.isEmpty());
}

void PluginRuntimeTest::marketplaceStartupCheckDefersRecoversAndStops()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    manager.m_sources = {source};
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    bool fail = true;
    int requests = 0, authorRequests = 0;
    serve(server, [&](const QByteArray &request) -> QPair<int, QByteArray> {
        if (request.startsWith("GET /manifest ")) {
            ++authorRequests;
            return {404, "uninstalled author is not needed for startup"};
        }
        ++requests;
        return fail
                   ? QPair<int, QByteArray>{503, "offline fixture"}
                   : QPair<int, QByteArray>{
                         200,
                         R"({"schemaVersion":2,"plugins":[{"id":"not.installed","repo":"https://github.com/test/unused"}]})"};
    });
    manager.m_resolveUrl = [&](const QUrl &url) {
        return QUrl(QString("http://127.0.0.1:%1/").arg(server.serverPort()) +
                    (url.path().endsWith("echo-plugins.json") ? "index" : "manifest"));
    };
    manager.startStartupUpdateCheck();
    manager.startStartupUpdateCheck();
    QCOMPARE(manager.m_startupCheck.interval(), 5000);
    manager.m_busy = true;
    manager.m_startupCheck.start(0);
    QTRY_VERIFY(manager.m_startupReady);
    QCOMPARE(requests, 0);
    manager.m_busy = false;
    emit manager.changed();
    QTRY_VERIFY(requests == 1 && !manager.catalogLoading());
    QVERIFY(!manager.m_startupChecked);
    manager.setSearch("no polling");
    QTest::qWait(50);
    QCOMPARE(requests, 1);
    fail = false;
    manager.startupNetworkChanged(); // Same path as the native reachability signal.
    QTRY_VERIFY2(manager.m_startupChecked, qPrintable(manager.sourceError()));
    QCOMPARE(requests, 2);
    manager.startupNetworkChanged();
    QCOMPARE(requests, 2);
    QCOMPARE(authorRequests, 0);
    QVERIFY(!manager.m_catalogComplete);
    QVERIFY(!manager.loaded());
    manager.refreshCatalog(); // The later marketplace visit must load the full catalog.
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(requests, 3);
    QCOMPARE(authorRequests, 1);
    QVERIFY(manager.m_catalogComplete);
    QVERIFY(manager.loaded());
    manager.shutdown();
    manager.startupNetworkChanged();
    QCOMPARE(requests, 3);

    PluginManager closing(host.runtime, host.settings);
    closing.m_sources = {source};
    closing.startStartupUpdateCheck();
    QVERIFY(closing.m_startupCheck.isActive());
    closing.shutdown();
    QVERIFY(!closing.m_startupCheck.isActive());
    closing.startStartupUpdateCheck();
    QVERIFY(!closing.m_startupCheck.isActive());
}
