#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"

void PluginRuntimeTest::installedCatalogHeatAndOrder()
{
    Host host;
    host.theme.setMotionEnabled(false);
    PluginManager manager(host.runtime, host.settings);
    const QVariantMap source{{"id", "github:test/catalog"},
                             {"name", "测试插件源"},
                             {"url", "https://github.com/test/catalog"},
                             {"enabled", true}};
    const QVariantMap origin{{"kind", "marketplace"},
                             {"id", source.value("id")},
                             {"repository", "test/author"},
                             {"name", source.value("name")}};
    auto foreignOrigin = origin;
    foreignOrigin["repository"] = "other/author";
    const QString localId = "test.installed-local", marketId = "test.installed-market",
                  foreignId = "test.installed-foreign";
    const QList<QPair<QString, QVariantMap>> installs{
        {localId, {}}, {marketId, origin}, {foreignId, foreignOrigin}};
    QHash<QString, qint64> times;
    for (const auto &[id, installOrigin] : installs) {
        const auto name = id == marketId  ? "可匹配市场热度的插件"
                          : id == localId ? "本地安装的插件"
                                          : "来自其他作者的插件";
        QVERIFY(host.runtime.installDirectory(pluginPackage(host.temporary.path(), id,
                                                            "export function activate(c){}",
                                                            {{"name", name}}),
                                              installOrigin));
        QTRY_VERIFY(!host.runtime.loading());
        const auto installation = host.runtime.installationForId(id);
        times[id] = host.runtime.record(installation).value("installedAt").toLongLong();
        QVERIFY(times[id] > 0);
    }
    QVERIFY(times[foreignId] > times[marketId] && times[marketId] > times[localId]);
    const QVariantMap stats{{"installCount", 49}, {"updateCount", 24}, {"score", 169}};
    manager.m_sources = {source};
    for (const auto &[id, installOrigin] : installs) {
        Q_UNUSED(installOrigin)
        const auto key = source.value("id").toString() + ':' + id;
        manager.m_entries.append(QVariantMap{{"id", id},
                                             {"key", key},
                                             {"version", "2.0.0"},
                                             {"sourceId", source.value("id")},
                                             {"repository", "test/author"},
                                             {"compatible", true}});
        manager.m_stats[key] = stats;
    }
    manager.m_loaded = true;
    manager.m_statsAt = QDateTime::currentMSecsSinceEpoch();
    manager.rebuild();
    auto *model = manager.installed();
    QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    const auto record = [model](int row) {
        return model->data(model->index(row, 0), PluginRuntime::RecordRole).toMap();
    };
    QCOMPARE(record(0).value("id").toString(), foreignId);
    QCOMPARE(record(1).value("id").toString(), marketId);
    QCOMPARE(record(2).value("id").toString(), localId);
    QCOMPARE(record(1).value("heatStars").toDouble(), 4.5);
    QCOMPARE(record(0).value("heatStars").toDouble(),
             -1.); // Matching ID alone cannot attribute another author's heat.
    QCOMPARE(record(2).value("heatStars").toDouble(), -1.);
    QSignalSpy resets(model, &QAbstractItemModel::modelReset);
    manager.setSearch("market filter does not affect installed view");
    QCOMPARE(model->rowCount(), 3);
    auto disabled = source;
    disabled["enabled"] = false;
    manager.m_sources = {disabled};
    manager.rebuild();
    QCOMPARE(record(1).value("heatStars").toDouble(), -1.);
    manager.m_sources = {source};
    manager.rebuild();
    QCOMPARE(record(1).value("heatStars").toDouble(), 4.5);
    QCOMPARE(resets.size(), 0);

    host.router.registerPage({"plugin-management",
                              "/main/settings/plugins",
                              QUrl("qrc:/qt/qml/EchoMusic/Plugins/PluginManagementPage.qml"),
                              {"view"},
                              true,
                              false,
                              false,
                              {}});
    QVERIFY(host.router.navigate("plugin-management", {{"view", "installed"}}));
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
 width: 920; height: 920; visible: true; color: Theme.main
 Item {
  width: win.width / win.uiScale; height: win.height / win.uiScale
  scale: win.uiScale; transformOrigin: Item.TopLeft
  PluginManagementPage { anchors.fill: parent; manager: win.manager; router: win.router; context: win.router.current; settings: win.settings }
 }
})",
                      QUrl("qrc:/plugin-installed-heat.qml"));
    std::unique_ptr<QObject> scene(component.createWithInitialProperties(
        {{"manager", QVariant::fromValue(&manager)},
         {"router", QVariant::fromValue(&host.router)},
         {"settings", QVariant::fromValue(&host.shellSettings)}}));
    QVERIFY2(scene, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(scene.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    QTRY_VERIFY(visual(window->contentItem(), "pluginCard-" + marketId));
    QPointer<QQuickItem> card = visual(window->contentItem(), "pluginCard-" + marketId);
    auto *heat = visual(card, "pluginMarketHeat");
    QVERIFY(heat && heat->isVisible());
    QCOMPARE(heat->property("stars").toDouble(), 4.5);
    auto *tip = heat->findChild<QObject *>("pluginHeatToolTip");
    QVERIFY(tip);
    QVERIFY(Test::settleNativeItem(heat));
    Test::moveNativePointer(window,
                            heat->mapToScene({heat->width() / 2, heat->height() / 2}).toPoint());
    QTRY_VERIFY(tip->property("visible").toBool());
    QCOMPARE(tip->property("text").toString(), "热度");
    QVERIFY(tip->property("description").toString().contains("安装和更新总量：73"));
    Test::moveNativePointer(window, {window->width() - 8, 8});
    QTRY_VERIFY(!tip->property("popup").value<QObject *>());
    const auto output = qEnvironmentVariable("ECHO_PLUGIN_INSTALLED_OUTPUT");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const auto scale : {1., 1.25}) {
                host.theme.setMode(mode);
                window->setProperty("uiScale", scale);
                QVERIFY(Test::settleNativeItem(heat));
                QVERIFY(window->grabWindow().save(
                    output + QString("/installed-%1-%2.png").arg(int(mode)).arg(scale)));
            }
    }
    auto newStats = stats;
    newStats["score"] = 326;
    manager.m_stats[source.value("id").toString() + ':' + marketId] = newStats;
    manager.rebuild();
    QCOMPARE(visual(window->contentItem(), "pluginCard-" + marketId), card.data());
    QCOMPARE(heat->property("stars").toDouble(), 5.);
    QCOMPARE(record(1).value("id").toString(), marketId);
    QCOMPARE(resets.size(), 0);
    scene.reset();

    const auto marketInstallation = host.runtime.installationForId(marketId);
    QVERIFY(host.runtime.installDirectory(pluginPackage(host.temporary.path() + "/update", marketId,
                                                        "export function activate(c){}",
                                                        {{"version", "2.0.0"}}),
                                          origin));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.record(marketInstallation).value("installedAt").toLongLong(),
             times[marketId]);
    QCOMPARE(record(1).value("id").toString(), marketId); // An update is not a new installation.
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path() + "/failed", marketId,
                      "export function activate(c){throw new Error('update failed');}",
                      {{"version", "3.0.0"}}),
        origin));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.record(marketInstallation).value("version").toString(), "2.0.0");
    QCOMPARE(host.runtime.record(marketInstallation).value("installedAt").toLongLong(),
             times[marketId]);
    const auto localInstallation = host.runtime.installationForId(localId);
    QVERIFY(host.runtime.uninstall(localInstallation, false));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.installDirectory(
        pluginPackage(host.temporary.path(), localId, "export function activate(c){}")));
    QTRY_VERIFY(!host.runtime.loading());
    times[localId] = host.runtime.record(host.runtime.installationForId(localId))
                         .value("installedAt")
                         .toLongLong();
    QVERIFY(times[localId] > times[foreignId]);
    QCOMPARE(record(0).value("id").toString(), localId);
    const auto stored = PluginInstallationStore(host.runtime.directory()).records();
    for (const auto &value : stored) {
        const auto item = value.toMap();
        QCOMPARE(item.value("installedAt").toLongLong(), times.value(item.value("id").toString()));
    }
    const auto copyInstallations = [&](const QString &target, bool legacy) {
        const auto paths = PluginPaths(host.runtime.directory());
        QVariantList records = stored;
        if (legacy)
            for (auto &value : records) {
                auto item = value.toMap();
                item.remove("installedAt");
                value = item;
            }
        QVERIFY(PluginInstallationStore(target).save(records).isEmpty());
        for (const auto &[id, installOrigin] : installs) {
            Q_UNUSED(installOrigin)
            QVERIFY(PluginPaths::copyTree(paths.code(id), PluginPaths(target).code(id)).isEmpty());
        }
    };
    {
        Host restored([&](const QString &root) { copyInstallations(root, false); });
        PluginManager restoredManager(restored.runtime, restored.settings);
        for (const auto &[id, time] : times.asKeyValueRange())
            QCOMPARE(restored.runtime.record(restored.runtime.installationForId(id))
                         .value("installedAt")
                         .toLongLong(),
                     time);
        QCOMPARE(restoredManager.installed()
                     ->data(restoredManager.installed()->index(0, 0), PluginRuntime::IdRole)
                     .toString(),
                 localId);
    }
    {
        Host legacy([&](const QString &root) { copyInstallations(root, true); });
        PluginManager legacyManager(legacy.runtime, legacy.settings);
        auto *legacyModel = legacyManager.installed();
        QCOMPARE(legacyModel->data(legacyModel->index(0, 0), PluginRuntime::IdRole).toString(),
                 localId);
        QCOMPARE(legacyModel->data(legacyModel->index(1, 0), PluginRuntime::IdRole).toString(),
                 foreignId);
        for (int row = 0; row < legacyModel->rowCount(); ++row)
            QVERIFY(!legacyModel->data(legacyModel->index(row, 0), PluginRuntime::RecordRole)
                         .toMap()
                         .value("installedAt")
                         .isValid());
    }
}
