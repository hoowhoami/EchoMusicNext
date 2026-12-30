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
    QVERIFY(invalid("dspInstall").contains("audio.dsp.install"));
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
    QCOMPARE(ordinary->audio()->installDspEngine("x", "")->errorCode(), "CapabilityDenied");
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

void PluginRuntimeTest::bundledDspEngineInstallation()
{
    Host host;
    auto *audio = host.playback.audioControls();
    auto *registry = audio->providers();
    QTRY_VERIFY_WITH_TIMEOUT(host.playback.engineReady() && !registry->busy(), 15000);
    // Optionally exercise a real SDK-built test.runtime archive carrying ViPER.
    const auto archive = qEnvironmentVariable("ECHO_DSP_VIPER_TEST_PACKAGE");
    const auto engineId =
        archive.isEmpty() ? QStringLiteral("test-dsp") : QStringLiteral("echomusic-viper");
    const QString relative = "engines/test." + QFileInfo(DSP_TEST_LIBRARY).suffix();
    auto source = archive;
    if (source.isEmpty()) {
        source = package(host.temporary.path(), noop, {"audio.dsp.install"}, {"dspInstall"});
        QFile library(DSP_TEST_LIBRARY);
        QVERIFY(library.open(QIODevice::ReadOnly));
        write(source + '/' + relative, library.readAll());
    }
    host.runtime.importDirectory(source);
    QTRY_VERIFY_WITH_TIMEOUT(!host.runtime.loading(), 15000);
    auto *scope = host.runtime.context(host.runtime.installationForId("test.runtime"));
    QVERIFY(scope);
    QFile bundled(scope->package().resolve(relative));
    QVERIFY(bundled.open(QIODevice::ReadOnly));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QVERIFY(hash.addData(&bundled));
    const auto digest = QString::fromLatin1(hash.result().toHex());
    bundled.close();
    auto *store = host.runtime.permissions();
    QSignalSpy prompts(store, &PluginPermissionStore::confirmationRequested);
    auto *api = scope->audio();
    QCOMPARE(api->installDspEngine("../" + relative, digest)->errorCode(), "InvalidArgument");
    QCOMPARE(api->installDspEngine(DSP_TEST_LIBRARY, digest)->errorCode(), "InvalidArgument");
    QCOMPARE(api->installDspEngine(relative, "")->errorCode(), "InvalidArgument");
    QCOMPARE(scope->permissions()->request("dspInstall")->errorCode(), "InvalidArgument");
    auto *denied = api->installDspEngine(relative, digest);
    QTRY_COMPARE(prompts.size(), 1);
    QCOMPARE(prompts.last()[1].toMap().value("resource").toString(), relative + ':' + digest);
    store->decide(prompts.last()[0].toString(), false);
    QCOMPARE(denied->errorCode(), "PermissionDenied");
    QCOMPARE(registry->count(), 0);
    auto *stale = api->installDspEngine(relative, digest);
    QTRY_COMPARE(prompts.size(), 2);
    host.api.advanceSession();
    QCOMPARE(stale->state(), EchoPluginOperation::Canceled);
    store->decide(prompts.last()[0].toString(), true);
    QVERIFY(store->records().isEmpty());

    auto *wrong = api->installDspEngine(relative, QString(64, '0'));
    QTRY_COMPARE(prompts.size(), 3);
    store->decide(prompts.last()[0].toString(), true);
    QCOMPARE(settle(host, wrong)->errorCode(), "InstallFailed");
    QCOMPARE(registry->count(), 0);
    auto *cancel = api->installDspEngine(relative, digest);
    QTRY_COMPARE(prompts.size(), 4);
    store->decide(prompts.last()[0].toString(), true);
    QVERIFY(registry->busy());
    for (const auto &entry : store->records()) {
        const auto grant = entry.toMap();
        if (grant.value("resource").toString() == relative + ':' + digest)
            QVERIFY(store->revoke(grant.value("id").toString()));
    }
    QCOMPARE(cancel->state(), EchoPluginOperation::Canceled);
    QTRY_VERIFY(!registry->busy());
    QCOMPARE(registry->count(), 0);

    // Call the actual author-facing object and observe its JS result.
    host.engine.globalObject().setProperty("ctx", host.engine.newQObject(scope));
    host.engine.globalObject().setProperty("file", relative);
    host.engine.globalObject().setProperty("sha", digest);
    js(host, "var install = ctx.audio.installDspEngine(file, sha)");
    QTRY_COMPARE(prompts.size(), 5);
    store->decide(prompts.last()[0].toString(), true);
    QTRY_COMPARE_WITH_TIMEOUT(registry->count(), 1, 10000);
    QCOMPARE(js(host, "Object.keys(install.result).sort().join(',')").toString(),
             "id,name,version");
    QCOMPARE(js(host, "install.result.id").toString(), engineId);
    QCOMPARE(registry->record(engineId).value("contentHash").toString(), digest);
    QVERIFY(audio->providerId().isEmpty());
    auto *repeat = api->installDspEngine(relative, digest);
    QCOMPARE(settle(host, repeat)->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(prompts.size(), 5);
    QCOMPARE(registry->count(), 1);
    audio->activateProvider(engineId);
    QTRY_VERIFY(!audio->effectPending() && audio->providerId() == engineId);
    const auto installation = scope->installationId();
    const bool linked = scope->package().features.contains("audio.dsp.removeOnUninstall");
    auto *retired = api->installDspEngine(relative, digest);
    QVERIFY(host.runtime.setEnabled(scope->installationId(), false));
    QCOMPARE(retired->state(), EchoPluginOperation::Canceled);
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(audio->providerId(), engineId);
    QCOMPARE(registry->count(), 1);
    QVERIFY(QFileInfo::exists(registry->record(engineId).value("path").toString()));
    QCOMPARE(host.runtime.uninstallOptions(installation).value("removeEngines").toBool(), linked);
    QVERIFY(host.runtime.uninstall(installation, true));
    QTRY_VERIFY_WITH_TIMEOUT(!host.runtime.loading() && !registry->busy() &&
                                 !registry->hasInstallation(installation),
                             15000);
    QCOMPARE(registry->count(), linked ? 0 : 1);
    QCOMPARE(audio->providerId(), linked ? QString() : engineId);
}

void PluginRuntimeTest::bundledDspEngineRemoval()
{
    QTemporaryDir profile;
    const QString relative = "engines/test." + QFileInfo(DSP_TEST_LIBRARY).suffix();
    QFile library(DSP_TEST_LIBRARY);
    QVERIFY(library.open(QIODevice::ReadOnly));
    const auto bytes = library.readAll();
    const auto digest =
        QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    const auto install = [&](Host &host, const QString &id) {
        const QJsonObject requiresHost{
            {"hostVersion", ">=0.1.0"},
            {"sdkVersion", ">=1.0.0"},
            {"features", QJsonArray{"audio.dsp.install", "audio.dsp.removeOnUninstall"}}};
        const auto source =
            pluginPackage(host.temporary.path(), id, noop,
                          {{"capabilities", QJsonArray{"dspInstall"}}, {"requires", requiresHost}});
        write(source + '/' + relative, bytes);
        QVERIFY(host.runtime.installDirectory(source));
        QTRY_VERIFY(!host.runtime.loading());
        auto *scope = host.runtime.context(host.runtime.installationForId(id));
        QVERIFY(scope);
        auto *store = host.runtime.permissions();
        QSignalSpy prompts(store, &PluginPermissionStore::confirmationRequested);
        auto *op = scope->audio()->installDspEngine(relative, digest);
        QTRY_COMPARE(prompts.size(), 1);
        store->decide(prompts.first()[0].toString(), true);
        QCOMPARE(settle(host, op)->state(), EchoPluginOperation::Succeeded);
    };
    {
        Host host({}, false, nullptr, profile.path());
        auto *audio = host.playback.audioControls();
        auto *registry = audio->providers();
        QTRY_VERIFY(host.playback.engineReady() && !registry->busy());
        install(host, "test.one");
        install(host, "test.two");
        const auto first = host.runtime.installationForId("test.one");
        const auto second = host.runtime.installationForId("test.two");
        QCOMPARE(registry->count(), 1);
        QVERIFY(registry->exclusiveEngines(first).isEmpty());
        QVERIFY(host.runtime.uninstall(first, true, true));
        QTRY_VERIFY(!host.runtime.loading() && !registry->busy() &&
                    !registry->hasInstallation(first));
        QCOMPARE(registry->exclusiveEngines(second), QStringList{"test-dsp"});
        audio->activateProvider("test-dsp");
        QTRY_VERIFY(!audio->effectPending() && audio->providerId() == "test-dsp");
    }
    QString retired;
    {
        Host host({}, false, nullptr, profile.path());
        auto *audio = host.playback.audioControls();
        auto *registry = audio->providers();
        QTRY_VERIFY(!audio->effectPending() && audio->providerId() == "test-dsp");
        retired = registry->record("test-dsp").value("path").toString();
        const auto second = host.runtime.installationForId("test.two");
        QCOMPARE(registry->exclusiveEngines(second), QStringList{"test-dsp"});
        QQmlComponent component(&host.engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Plugins
ApplicationWindow {
    id: win
    required property PluginRuntime runtime
    required property string token
    width: 780; height: 560; visible: true
    PluginUninstallDialog {
        id: dialog
        runtime: win.runtime
        installationId: win.token
    }
    Component.onCompleted: Qt.callLater(function() { dialog.open(); })
})",
                          QUrl("qrc:/dsp-uninstall-test.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"runtime", QVariant::fromValue(&host.runtime)}, {"token", second}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        auto *dialog = root->findChild<QObject *>("pluginUninstallDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *check = visual(window->contentItem(), "pluginRemoveEngines");
        auto *label = visual(window->contentItem(), "pluginRemoveEnginesLabel");
        auto *confirm = visual(window->contentItem(), "pluginConfirmUninstall");
        QVERIFY(check && check->isVisible() && label && confirm);
        QVERIFY(label->property("text").toString().contains("Test DSP"));
        QVERIFY(check->property("checked").toBool());
        const auto click = [window](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, {},
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        click(label);
        QVERIFY(!dialog->property("removeEngines").toBool());
        click(check);
        QVERIFY(dialog->property("removeEngines").toBool());
        QVERIFY(!dialog->property("removeData").toBool());
        const auto capture = qEnvironmentVariable("ECHO_DSP_UNINSTALL_CAPTURE");
        if (!capture.isEmpty())
            QVERIFY(window->grabWindow().save(capture));
        click(confirm);
        QTRY_VERIFY(host.runtime.rowCount() == 0 && registry->count() == 0 && !registry->busy());
        QVERIFY(audio->providerId().isEmpty());
        QTRY_VERIFY(!host.runtime.loading());
    }
    {
        Host host({}, false, nullptr, profile.path());
        auto *audio = host.playback.audioControls();
        auto *registry = audio->providers();
        QTRY_VERIFY(host.playback.engineReady() && !registry->busy());
        QCOMPARE(registry->count(), 0);
        QVERIFY(!QFileInfo::exists(retired));
        // Neither importing a previously manual library nor reimporting a
        // plugin library manually gives the plugin deletion rights.
        registry->importFile(QUrl::fromLocalFile(DSP_TEST_LIBRARY));
        QTRY_VERIFY(!registry->busy() && !audio->effectPending() &&
                    audio->providerId() == "test-dsp");
        install(host, "test.manual");
        const auto manual = host.runtime.installationForId("test.manual");
        QVERIFY(!registry->hasInstallation(manual));
        QVERIFY(host.runtime.uninstall(manual, false, true));
        QTRY_VERIFY(!host.runtime.loading());
        QCOMPARE(registry->count(), 1);
        audio->removeProvider("test-dsp");
        QTRY_COMPARE(registry->count(), 0);
        install(host, "test.keep");
        const auto keep = host.runtime.installationForId("test.keep");
        // Failure to persist the uninstall must not consume the ownership.
        const auto path = PluginPaths(host.runtime.directory()).installationCatalog();
        QVERIFY(QFile::rename(path, path + ".bak"));
        QVERIFY(QDir().mkdir(path));
        QSignalSpy result(&host.runtime, &PluginRuntime::managementFinished);
        QVERIFY(host.runtime.uninstall(keep, false, true));
        QTRY_VERIFY(!result.isEmpty());
        QVERIFY(!result.first()[1].toBool());
        QVERIFY(QDir().rmdir(path));
        QVERIFY(QFile::rename(path + ".bak", path));
        QTRY_VERIFY(!host.runtime.loading());
        QCOMPARE(host.runtime.installationForId("test.keep"), keep);
        QCOMPARE(registry->exclusiveEngines(keep), QStringList{"test-dsp"});
        QVERIFY(host.runtime.uninstall(keep, true, false));
        QTRY_VERIFY(!host.runtime.loading() && !registry->busy() &&
                    !registry->hasInstallation(keep));
        QCOMPARE(registry->count(), 1);
        audio->removeProvider("test-dsp");
        QTRY_COMPARE(registry->count(), 0);
        install(host, "test.reimport");
        const auto reimport = host.runtime.installationForId("test.reimport");
        registry->importFile(QUrl::fromLocalFile(DSP_TEST_LIBRARY));
        QTRY_VERIFY(!registry->busy() && !audio->effectPending() &&
                    audio->providerId() == "test-dsp");
        QVERIFY(!registry->hasInstallation(reimport));
        QVERIFY(host.runtime.uninstall(reimport, false, true));
        QTRY_VERIFY(!host.runtime.loading());
        QCOMPARE(registry->count(), 1);
        audio->removeProvider("test-dsp");
        QTRY_COMPARE(registry->count(), 0);
        install(host, "test.recover");
        audio->activateProvider("test-dsp");
        QTRY_VERIFY(!audio->effectPending() && audio->providerId() == "test-dsp");
    }
    // Simulate shutdown immediately after the durable uninstall commit.
    const auto root = profile.filePath("plugins");
    PluginInstallationStore catalog(root);
    const auto rows = catalog.records();
    QCOMPARE(rows.size(), 1);
    const auto row = rows.first().toMap();
    const auto removal = PluginInstallTransaction::remove(
        root, "test.recover", row.value("installation").toString(), true);
    QVERIFY(removal.second.isEmpty());
    QVERIFY(catalog.detach(row, false, true).isEmpty());
    Host recovered({}, false, nullptr, profile.path());
    auto *registry = recovered.playback.audioControls()->providers();
    QVariantMap pending;
    QTRY_VERIFY((catalog.records(nullptr, &pending), pending.isEmpty()));
    QVERIFY(!registry->busy());
    QCOMPARE(registry->count(), 0);
    QCOMPARE(recovered.runtime.rowCount(), 0);
    QVERIFY(recovered.playback.audioControls()->providerId().isEmpty());
}
