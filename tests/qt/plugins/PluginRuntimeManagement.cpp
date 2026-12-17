#include "PluginRuntimeTest.h"
#include "PluginRuntimeEcosystemFixture.h"
#include "EchoPluginDialog.h"

namespace
{
const auto noop = QByteArrayLiteral("export function activate(c){}");
EchoPluginContext *controller(Host &host, QJsonObject extra = {}, bool readOnly = false)
{
    QJsonArray caps{"pluginsRead"};
    if (!readOnly)
        caps.append("pluginsControl");
    extra["capabilities"] = caps;
    extra["requires"] = QJsonObject{{"hostVersion", ">=0.1.0"},
                                    {"sdkVersion", ">=1.0.0 <2.0.0"},
                                    {"features", QJsonArray{"plugins.management"}}};
    const auto path = pluginPackage(host.temporary.path(), "test.control", noop, extra);
    write(path + "/Switches.qml", R"(import QtQuick
import EchoMusic.PluginSdk
Item {
    id: panel
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    objectName: "managementPanel"
    implicitHeight: 80
    property var rows: []
    property var subscription
    Component.onCompleted: {
        subscription = plugin.pluginManagement.observe("list", function(snapshot) {
            panel.rows = snapshot
        })
    }
})");
    host.runtime.importDirectory(path);
    if (!QTest::qWaitFor([&] { return !host.runtime.loading(); }, 5000))
        return nullptr;
    return host.runtime.context(host.runtime.installationForId("test.control"));
}
void allowManagement(Host &host)
{
    auto *store = host.runtime.permissions();
    QObject::connect(store, &PluginPermissionStore::confirmationRequested, store,
                     [store](const QString &id) { store->decide(id, true); });
}
EchoPluginOperation *settle(Host &host, EchoPluginOperation *op)
{
    host.engine.globalObject().setProperty(op->id(), host.engine.newQObject(op));
    if (!QTest::qWaitFor([op] { return op->finished(); }, 5000))
        qFatal("Management operation did not settle");
    return op;
}
bool revoke(Host &host, const QString &cap)
{
    auto *store = host.runtime.permissions();
    for (const auto &record : store->records()) {
        const auto row = record.toMap();
        if (row.value("capability") == cap)
            return store->revoke(row.value("id").toString());
    }
    return false;
}
EchoPluginRegistration *observe(Host &host, EchoPluginContext *scope)
{
    auto callback = host.engine.evaluate(R"JS((function(rows) {
        if (!Array.isArray(rows)) throw new Error("expected array");
        probe.rows = rows;
        probe.calls++;
    }))JS");
    auto *op = settle(host, scope->pluginManagement()->observe("list", callback));
    return qobject_cast<EchoPluginRegistration *>(op->result().value<QObject *>());
}
} // namespace

void PluginRuntimeTest::installedPluginDirectoryAndControl()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    allowManagement(host);
    auto *scope = controller(host);
    QVERIFY(scope);
    auto *api = scope->pluginManagement();
    auto js = [&](const QString &expr) { return host.engine.evaluate(expr); };
    host.engine.globalObject().setProperty("ctx", host.engine.newQObject(scope));
    js("var probe = {calls:0}");
    auto *lease = observe(host, scope);
    QVERIFY(lease);
    QTRY_COMPARE(js("probe.calls").toInt(), 1);
    QCOMPARE(js("Object.keys(probe.rows[0]).sort().join(',')").toString(),
             "canToggle,enabled,id,installationId,name,reason,state,version");
    QCOMPARE(js("probe.rows[0].reason").toString(), "SelfTarget");
    QVERIFY(!scope->permissions()->granted("pluginsControl"));
    host.runtime.importDirectory(pluginPackage(host.temporary.path(), "test.target", noop), false);
    QTRY_VERIFY(!host.runtime.loading());
    QTRY_COMPARE(js("probe.rows.length").toInt(), 2);
    const auto target = host.runtime.installationForId("test.target");
    QVERIFY(!target.isEmpty());
    auto row = [&] { return js("probe.rows.find(function(r) {return r.id==='test.target'})"); };
    QTRY_VERIFY(row().property("canToggle").toBool());
    QCOMPARE(row().property("state").toString(), "Disabled");
    js("var listing = ctx.pluginManagement.list()");
    QTRY_VERIFY(js("Array.isArray(listing.result)").toBool());
    QCOMPARE(js("listing.result.length").toInt(), 2);
    QCOMPARE(js("ctx.pluginManagement.setEnabled('x','true').errorCode").toString(),
             "InvalidArgument");
    js("var saved = ctx.pluginManagement.setEnabled(probe.rows.find(function(r){return "
       "r.id==='test.target'}).installationId,true)");
    QTRY_VERIFY(js("saved.result && saved.result.enabled").toBool());
    QCOMPARE(js("saved.result.state").toString(), "Disabled");
    QTRY_COMPARE(row().property("state").toString(), "Active");
    QTRY_VERIFY(row().property("canToggle").toBool());
    bool persisted = false;
    for (const auto &item : PluginInstallationStore(host.runtime.directory()).records()) {
        const auto record = item.toMap();
        if (record.value("installation") == target)
            persisted = record.value("enabled").toBool();
    }
    QVERIFY(persisted);
    QCOMPARE(js("ctx.plugins.snapshot.dependencies.length").toInt(), 0);
    const int before = js("probe.calls").toInt();
    manager.m_busy = true;
    emit manager.changed();
    emit manager.changed();
    emit host.runtime.catalogChanged();
    QTRY_COMPARE(row().property("reason").toString(), "Busy");
    QCOMPARE(js("probe.calls").toInt(), before + 1);
    QCOMPARE(settle(host, api->setEnabled(target, false))->errorCode(), "Busy");
    manager.m_busy = false;
    emit manager.changed();
    QTRY_VERIFY(row().property("canToggle").toBool());
    auto *disable = api->setEnabled(target, false);
    auto *rapid = api->setEnabled(target, true);
    QCOMPARE(settle(host, disable)->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(settle(host, rapid)->errorCode(), "Busy");
    QTRY_COMPARE(row().property("state").toString(), "Disabled");
    QTRY_VERIFY(!host.runtime.loading());
    {
        Host restored([&](const QString &root) {
            QVERIFY(PluginPaths::copyTree(host.runtime.directory(), root).isEmpty());
        });
        QCOMPARE(restored.runtime.installationForId("test.target"), target);
        QCOMPARE(restored.runtime.state(target), PluginRuntime::Disabled);
        QCOMPARE(restored.runtime.state(scope->installationId()), PluginRuntime::Active);
    }
    QVERIFY(host.runtime.setEnabled(target, true));
    QTRY_COMPARE(row().property("state").toString(), "Active");
    QTRY_VERIFY(row().property("enabled").toBool());
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.uninstall(target, true));
    QTRY_COMPARE(js("probe.rows.length").toInt(), 1);
    QCOMPARE(settle(host, api->setEnabled(target, true))->errorCode(), "NotFound");

    host.runtime.importDirectory(
        pluginPackage(host.temporary.path(), "test.broken",
                      "export function activate(){throw new Error('private details')}"),
        false);
    QTRY_VERIFY(!host.runtime.loading());
    auto broken = host.runtime.installationForId("test.broken");
    QCOMPARE(settle(host, api->setEnabled(broken, true))->state(), EchoPluginOperation::Succeeded);
    QTRY_VERIFY(
        js("probe.rows.some(function(r){return r.enabled && r.state==='Failed'})").toBool());
    QVERIFY(!js("JSON.stringify(probe.rows)").toString().contains("private details"));
    QTRY_VERIFY(!host.runtime.loading());
    auto *pending = api->setEnabled(broken, false);
    QVERIFY(host.runtime.setSafeMode(true));
    QTRY_VERIFY(!lease->active());
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
    QVERIFY(host.runtime.record(broken).value("enabled").toBool());
}

void PluginRuntimeTest::installedPluginAuthorizationAndLifetime()
{
    Host host;
    auto invalid = [&](const QString &cap) {
        const auto path = pluginPackage(host.temporary.path(), "test.invalid", noop,
                                        {{"capabilities", QJsonArray{cap}}});
        return PluginPackage::inspectDirectory(path).error;
    };
    QVERIFY(invalid("pluginsRead").contains("plugins.management"));
    QVERIFY(invalid("pluginsControl").contains("pluginsRead"));
    auto *scope = controller(host);
    QVERIFY(scope);
    auto *api = scope->pluginManagement();
    auto *store = host.runtime.permissions();
    QSignalSpy prompts(store, &PluginPermissionStore::confirmationRequested);
    const auto source = pluginPackage(host.temporary.path(), "test.target", noop);
    host.runtime.importDirectory(source);
    QTRY_VERIFY(!host.runtime.loading());
    const auto target = host.runtime.installationForId("test.target");
    auto *ordinary = host.runtime.context(target);
    QVERIFY(ordinary);
    QCOMPARE(ordinary->pluginManagement()->list()->errorCode(), "CapabilityDenied");
    QCOMPARE(api->setEnabled(target, false)->errorCode(), "PermissionDenied");
    QCOMPARE(api->setEnabled("unknown", false)->errorCode(), "PermissionDenied");
    auto *denied = api->list();
    QTRY_COMPARE(prompts.size(), 1);
    store->decide(prompts.last()[0].toString(), false);
    QCOMPARE(denied->errorCode(), "PermissionDenied");
    QVERIFY(!denied->result().isValid());
    auto *read = api->list();
    QTRY_COMPARE(prompts.size(), 2);
    store->decide(prompts.last()[0].toString(), true);
    QCOMPARE(read->state(), EchoPluginOperation::Succeeded);
    auto *writeDenied = api->setEnabled(target, false);
    QTRY_COMPARE(prompts.size(), 3);
    store->decide(prompts.last()[0].toString(), false);
    QCOMPARE(writeDenied->errorCode(), "PermissionDenied");
    QCOMPARE(host.runtime.state(target), PluginRuntime::Active);
    auto *stale = api->setEnabled(target, false);
    QTRY_COMPARE(prompts.size(), 4);
    write(source + "/entry.mjs", noop + "\n// changed");
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_VERIFY(!host.runtime.loading());
    store->decide(prompts.last()[0].toString(), true);
    QCOMPARE(stale->errorCode(), "TargetChanged");
    QCOMPARE(host.runtime.state(target), PluginRuntime::Active);
    host.engine.evaluate("var probe = {calls:0}");
    auto *first = observe(host, scope);
    QVERIFY(first);
    auto *second = observe(host, scope);
    QVERIFY(second);
    QVERIFY(!first->active());
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
ApplicationWindow { width: 800; height: 600; visible: true })");
    host.mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(host.mainWindow);
    auto *opening = settle(host, scope->ui()->showDialog({{"component", "Switches.qml"}}));
    auto *handle = opening->result().value<EchoPluginDialog *>();
    QVERIFY2(handle && handle->active(), qPrintable(opening->errorMessage()));
    auto *panel = handle->findChild<QQuickItem *>("managementPanel");
    QVERIFY(panel);
    auto item = host.engine.newQObject(panel);
    QTRY_COMPARE(item.property("rows").property("length").toInt(), 2);
    auto *watch = qobject_cast<EchoPluginRegistration *>(
        item.property("subscription").property("result").toQObject());
    QVERIFY(watch && watch->active());
    auto *dialog = panel->property("plugin").value<EchoPluginContext *>();
    QVERIFY(dialog && dialog != scope);
    auto *closing = dialog->pluginManagement()->setEnabled(target, false);
    handle->close();
    QVERIFY(!watch->active());
    QVERIFY(second->active());
    QCOMPARE(closing->state(), EchoPluginOperation::Canceled);
    auto *pending = api->setEnabled(target, false);
    QVERIFY(revoke(host, "pluginsControl"));
    QVERIFY(pending->finished());
    QVERIFY(second->active());
    QVERIFY(scope->permissions()->granted("pluginsRead"));
    auto *waiting = api->setEnabled(target, false);
    QTRY_COMPARE(prompts.size(), 5);
    QVERIFY(revoke(host, "pluginsRead"));
    QVERIFY(!second->active());
    QCOMPARE(waiting->state(), EchoPluginOperation::Canceled);
    store->decide(prompts.last()[0].toString(), true);
    QCOMPARE(host.runtime.state(target), PluginRuntime::Active);
    allowManagement(host);
    auto *account = observe(host, scope);
    QVERIFY(account);
    auto *queued = api->list();
    host.api.advanceSession();
    QVERIFY(!account->active());
    QCOMPARE(queued->state(), EchoPluginOperation::Canceled);
    auto *retiring = observe(host, scope);
    QVERIFY(retiring);
    QVERIFY(host.runtime.setEnabled(scope->installationId(), false));
    QTRY_VERIFY(!retiring->active());
    QTRY_VERIFY(!host.runtime.loading());
    Host limited;
    allowManagement(limited);
    auto *reader = controller(limited, {}, true);
    QVERIFY(reader);
    QCOMPARE(settle(limited, reader->pluginManagement()->list())->state(),
             EchoPluginOperation::Succeeded);
    QCOMPARE(reader->pluginManagement()->setEnabled("unknown", true)->errorCode(),
             "CapabilityDenied");
}

void PluginRuntimeTest::installedPluginDependencyProtection()
{
    Host host;
    allowManagement(host);
    const auto root = host.temporary.path();
    host.runtime.importDirectory(
        pluginPackage(root, "test.conflict", noop,
                      {{"conflicts", QJsonObject{{"test.provider", "1.0.0"}}}}),
        false);
    QTRY_VERIFY(!host.runtime.loading());
    host.runtime.importDirectory(pluginPackage(root, "test.provider", noop));
    host.runtime.importDirectory(pluginPackage(root, "test.optional", noop));
    host.runtime.importDirectory(pluginPackage(
        root, "test.middle", noop, {{"dependencies", QJsonObject{{"test.provider", "1.0.0"}}}}));
    QTRY_VERIFY(!host.runtime.loading());
    host.runtime.importDirectory(pluginPackage(root, "test.inactive", noop), false);
    QTRY_VERIFY(!host.runtime.loading());
    auto *scope =
        controller(host, {{"dependencies", QJsonObject{{"test.middle", "1.0.0"}}},
                          {"optionalDependencies",
                           QJsonObject{{"test.optional", "1.0.0"}, {"test.inactive", "1.0.0"}}}});
    QVERIFY(scope);
    auto *api = scope->pluginManagement();
    QCOMPARE(settle(host, api->list())->state(), EchoPluginOperation::Succeeded);
    auto change = [&](const QString &id, bool enabled) {
        return settle(host, api->setEnabled(host.runtime.installationForId(id), enabled));
    };
    QCOMPARE(change("test.control", false)->errorCode(), "SelfTarget");
    QCOMPARE(change("test.middle", false)->errorCode(), "CallerDependency");
    QCOMPARE(change("test.provider", false)->errorCode(), "CallerDependency");
    QCOMPARE(change("test.optional", false)->errorCode(), "CallerDependency");
    QCOMPARE(change("test.inactive", true)->errorCode(), "CallerDependency");
    QCOMPARE(change("test.conflict", true)->errorCode(), "CallerConflict");
    QCOMPARE(host.runtime.state(scope->installationId()), PluginRuntime::Active);
    host.runtime.importDirectory(
        pluginPackage(root, "test.blocked", noop,
                      {{"dependencies", QJsonObject{{"test.missing", "1.0.0"}}}}),
        false);
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(change("test.blocked", true)->state(), EchoPluginOperation::Succeeded);
    const auto blocked = host.runtime.installationForId("test.blocked");
    QTRY_COMPARE(host.runtime.state(blocked), PluginRuntime::Blocked);
    QTRY_VERIFY(!host.runtime.loading());
    const auto catalog = PluginPaths(host.runtime.directory()).state("catalog.json");
    QVERIFY(QFile::rename(catalog, catalog + ".bak"));
    QVERIFY(QDir().mkdir(catalog));
    QCOMPARE(change("test.blocked", false)->errorCode(), "StorageError");
    QCOMPARE(host.runtime.state(blocked), PluginRuntime::Blocked);
    QVERIFY(host.runtime.record(blocked).value("enabled").toBool());
    QVERIFY(QDir().rmdir(catalog));
    QVERIFY(QFile::rename(catalog + ".bak", catalog));
    QCOMPARE(change("test.blocked", false)->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.runtime.state(blocked), PluginRuntime::Disabled);
}
