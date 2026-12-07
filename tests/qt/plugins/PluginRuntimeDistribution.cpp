#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "PluginSourceEntry.h"

void PluginRuntimeTest::marketplaceFreshContentAndValidationFallback()
{
    Host host;
    NetworkPreferences preferences(host.settings, host.api);
    preferences.setGithubProxyUrl("https://mirror.invalid/");
    PluginManager manager(host.runtime, host.settings);
    manager.setNetworkPreferences(&preferences);
    QFile manifestFile(QFINDTESTDATA("../fixtures/plugins/marketplace/manifest.json"));
    QFile archiveFile(QFINDTESTDATA("../fixtures/plugins/marketplace/archive.echomod"));
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    QVERIFY(archiveFile.open(QIODevice::ReadOnly));
    const auto manifest = manifestFile.readAll(), archive = archiveFile.readAll();
    const auto checksum =
        QString::fromLatin1(QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex());
    auto published = QJsonDocument::fromJson(manifest).object();
    published["distribution"] =
        QJsonObject{{"artifact", "artifacts/plugin.echomod"}, {"sha256", checksum}};
    const auto publication = QJsonDocument(published).toJson();
    const auto index =
        QJsonDocument(QJsonObject{{"schemaVersion", 2},
                                  {"plugins", QJsonArray{QJsonObject{{"id", "org.test.catalog"},
                                                                     {"ref", "release/v1"},
                                                                     {"path", "plugin space"}}}}})
            .toJson();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QList<QUrl> resolved;
    QList<QByteArray> headers;
    bool invalidOrigin = false;
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            auto request = socket->property("bytes").toByteArray() + socket->readAll();
            socket->setProperty("bytes", request);
            if (!request.contains("\r\n\r\n") || socket->property("answered").toBool())
                return;
            socket->setProperty("answered", true);
            if (request.startsWith("GET "))
                headers.append(request);
            const auto target = QUrl::fromEncoded(
                QByteArray::fromPercentEncoding(request.split(' ').value(1).mid(1)));
            const bool mirror = target.host() == "mirror.invalid";
            const auto body = mirror || invalidOrigin ? QByteArray("<html>not a plugin</html>")
                              : target.path().endsWith("echo-plugins.json") ? index
                              : target.path().endsWith(".echomod")          ? archive
                                                                            : publication;
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
    });
    manager.m_resolveUrl = [&](const QUrl &url) {
        if (url.host() == "github.com" || url.host() == "raw.githubusercontent.com" ||
            url.host() == "mirror.invalid")
            resolved.append(url);
        return QUrl("http://127.0.0.1:" + QString::number(server.serverPort()) + '/' +
                    QString::fromLatin1(QUrl::toPercentEncoding(url.toString(QUrl::FullyEncoded))));
    };
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(manager.catalogCount(), 1);
    QVERIFY(manager.sourceError().isEmpty());
    QCOMPARE(resolved.size(), 4);
    QCOMPARE(resolved[0], QUrl("https://mirror.invalid/https://github.com/hoowhoami/"
                               "EchoMusicNextPlugins/raw/HEAD/echo-plugins.json"));
    QCOMPARE(resolved[1], QUrl("https://github.com/hoowhoami/EchoMusicNextPlugins/raw/HEAD/"
                               "echo-plugins.json"));
    QCOMPARE(resolved[3].toString(QUrl::FullyEncoded),
             QString("https://github.com/hoowhoami/echomusicnextplugins/raw/release%2Fv1/"
                     "plugin%20space/manifest.json"));
    for (const auto &header : headers) {
        QVERIFY(header.contains("Cache-Control: no-cache, max-age=0\r\n"));
        QVERIFY(header.contains("Pragma: no-cache\r\n"));
    }
    const auto row = manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    // A refresh route must not become the stored source/artifact identity.
    QCOMPARE(row.value("ref").toString(), QString("release/v1"));
    QVERIFY(row.value("artifactUrl").toString().startsWith("https://raw.githubusercontent.com/"));
    QVERIFY(manager.install(row.value("key").toString()));
    QTRY_VERIFY(!manager.busy());
    QCOMPARE(resolved.size(), 6);
    QVERIFY(resolved[4].toString().startsWith("https://mirror.invalid/https://github.com/"));
    QVERIFY(resolved[5].toString().startsWith("https://github.com/"));
    QCOMPARE(host.runtime.state(host.runtime.installationForId("org.test.catalog")),
             PluginRuntime::Active);
    invalidOrigin = true;
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(manager.catalogCount(), 1);
    QCOMPARE(manager.sourceErrorDetail().value("attempts").toList().size(), 2);
    QCOMPARE(manager.sourceErrorDetail().value("category").toString(), QString("invalid-content"));
    manager.shutdown();
}

void PluginRuntimeTest::crossRepositoryCatalogInstallAndFailureIsolation()
{
    Host host;
    PluginManager manager(host.runtime, host.settings);
    QFile manifestFile(QFINDTESTDATA("../fixtures/plugins/marketplace/manifest.json"));
    QFile archiveFile(QFINDTESTDATA("../fixtures/plugins/marketplace/archive.echomod"));
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    QVERIFY(archiveFile.open(QIODevice::ReadOnly));
    const auto manifest = manifestFile.readAll(), archive = archiveFile.readAll();
    const auto checksum =
        QString::fromLatin1(QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex());
    auto published = QJsonDocument::fromJson(manifest).object();
    published["distribution"] = QJsonObject{
        {"artifact", "https://github.com/author/independent/releases/download/v1/plugin.echomod"},
        {"sha256", checksum}};
    auto publication = QJsonDocument(published).toJson();
    QByteArray servedArchive = archive;
    QTcpServer indexServer, authorServer;
    QVERIFY(indexServer.listen(QHostAddress::LocalHost));
    QVERIFY(authorServer.listen(QHostAddress::LocalHost));
    QStringList requests;
    bool failAuthor = false;
    const auto wire = [&](QTcpServer &server, bool index) {
        connect(&server, &QTcpServer::newConnection, &server, [&, index, serverPointer = &server] {
            auto *socket = serverPointer->nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, index] {
                auto request = socket->property("bytes").toByteArray() + socket->readAll();
                socket->setProperty("bytes", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                const auto url = QString::fromUtf8(
                    QByteArray::fromPercentEncoding(request.split(' ').value(1).mid(1)));
                requests.append(url);
                bool ok = true;
                QByteArray body;
                if (index)
                    body = QJsonDocument(
                               QJsonObject{
                                   {"schemaVersion", 2},
                                   {"plugins",
                                    QJsonArray{
                                        QJsonObject{
                                            {"id", "org.test.catalog"},
                                            {"repo", "https://github.com/author/independent.git/"},
                                            {"ref", "release/v1"},
                                            {"path", ""}},
                                        QJsonObject{{"id", "missing-plugin"},
                                                    {"repo", "https://github.com/other/missing"},
                                                    {"path", "plugins/missing"}}}}})
                               .toJson();
                else {
                    ok = !url.contains("/other/missing/") && !failAuthor;
                    body = url.endsWith(".echomod") ? servedArchive : publication;
                }
                socket->write(QByteArray(ok ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Missing\r\n") +
                              "Connection: close\r\nContent-Length: " +
                              QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            });
        });
    };
    wire(indexServer, true);
    wire(authorServer, false);
    manager.m_resolveUrl = [&](const QUrl &url) {
        const bool index = url.path().endsWith("echo-plugins.json");
        return QUrl("http://127.0.0.1:" +
                    QString::number(index ? indexServer.serverPort() : authorServer.serverPort()) +
                    '/' + QString::fromLatin1(QUrl::toPercentEncoding(url.toString())));
    };
    manager.refreshCatalog();
    QTRY_VERIFY(manager.loaded());
    QCOMPARE(manager.catalogCount(), 1);
    QVERIFY(!manager.sourceError().isEmpty());
    const auto row = manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    QCOMPARE(row.value("repository").toString(), "author/independent");
    QVERIFY(requests.contains(
        "https://raw.githubusercontent.com/author/independent/release%2Fv1/manifest.json"));
    // Manual marketplace installation can replace a local development copy.
    const auto development = host.temporary.path() + "/development";
    QVERIFY(PluginPackage::extractArchive(archiveFile.fileName(), development).isEmpty());
    QVERIFY(host.runtime.installDirectory(development));
    QTRY_VERIFY(!host.runtime.loading());
    const auto installedBefore = host.runtime.installationForId("org.test.catalog");
    QVERIFY(!installedBefore.isEmpty());
    QVERIFY(manager.install(row.value("key").toString()));
    QTRY_VERIFY(!manager.replacementRequest().isEmpty());
    QVERIFY(manager.busy());
    QCOMPARE(host.runtime.record(installedBefore).value("origin").toMap().value("kind").toString(),
             QString("local"));
    manager.decideReplacement(manager.replacementRequest().value("requestId").toString(), true);
    QTRY_VERIFY(!manager.busy());
    const auto installation = host.runtime.installationForId("org.test.catalog");
    QCOMPARE(installation, installedBefore);
    QVERIFY(!installation.isEmpty());
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QCOMPARE(
        host.runtime.record(installation).value("origin").toMap().value("repository").toString(),
        "author/independent");
    QVERIFY(QFileInfo(host.runtime.directory() + "/org.test.catalog/manifest.json").isFile());
    QVERIFY(
        QFileInfo(PluginPaths(host.runtime.directory()).data("org.test.catalog") + "/values.sqlite")
            .isFile());
    QSignalSpy notices(&manager, &PluginManager::notice);
    const auto key = row.value("key").toString();
    // The official response is identical throughout: only the author publishes a new version.
    published["version"] = "1.0.1";
    publication = QJsonDocument(published).toJson();
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    auto update = manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    QCOMPARE(update.value("version").toString(), QString("1.0.1"));
    QVERIFY(update.value("updateAvailable").toBool());
    // Correct archive hash but a different embedded manifest must be rejected.
    QVERIFY(manager.install(key));
    QTRY_VERIFY(!manager.busy());
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("1.0.0"));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QVERIFY(!notices.isEmpty());
    QVERIFY(notices.last().value(1).toBool());
    QFile nextArchive(QFINDTESTDATA("../fixtures/plugins/marketplace/update.echomod"));
    QVERIFY(nextArchive.open(QIODevice::ReadOnly));
    servedArchive = nextArchive.readAll();
    auto distribution = published.value("distribution").toObject();
    distribution["artifact"] =
        "https://github.com/author/independent/releases/download/v2/plugin.echomod";
    distribution["sha256"] = QString::fromLatin1(
        QCryptographicHash::hash(servedArchive, QCryptographicHash::Sha256).toHex());
    published["distribution"] = distribution;
    publication = QJsonDocument(published).toJson();
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QVERIFY(manager.install(key));
    QTRY_VERIFY(!manager.busy());
    QCOMPARE(host.runtime.installationForId("org.test.catalog"), installation);
    QCOMPARE(host.runtime.record(installation).value("version").toString(), QString("1.0.1"));
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    // A failed or incomplete publication preserves the entire last verified snapshot.
    publication = QByteArray("{}");
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    update = manager.catalog()->data(manager.catalog()->index(0), Qt::UserRole + 1).toMap();
    QCOMPARE(update.value("version").toString(), QString("1.0.1"));
    QCOMPARE(update.value("sha256"), distribution.value("sha256").toVariant());
    QVERIFY(update.value("stale").toBool());
    QString parseError;
    const auto locator =
        PluginSourceEntry::parse({{"id", "org.test.catalog"}}, "author/independent", parseError);
    QVERIFY(!locator.isEmpty());
    for (const auto &bad : QList<QJsonObject>{
             QJsonObject{{"artifact", "../escape.echomod"}, {"sha256", checksum}},
             QJsonObject{{"artifact", "https://user:secret@example.org/plugin.echomod"},
                         {"sha256", checksum}},
             QJsonObject{{"artifact", "plugin.zip"}, {"sha256", checksum}},
             QJsonObject{{"artifact", "plugin.echomod"}, {"sha256", checksum.toUpper()}},
             QJsonObject{{"artifact", "plugin.echomod"}, {"sha256", checksum}, {"extra", true}}}) {
        auto malformed = published;
        malformed["distribution"] = bad;
        QVERIFY(
            PluginSourceEntry::publication(locator, QJsonDocument(malformed).toJson(), parseError)
                .isEmpty());
    }
    failAuthor = true;
    manager.refreshCatalog(true);
    QTRY_VERIFY(!manager.catalogLoading());
    QCOMPARE(manager.catalogCount(), 1);
    QVERIFY(manager.catalog()
                ->data(manager.catalog()->index(0), Qt::UserRole + 1)
                .toMap()
                .value("stale")
                .toBool());
    QString error;
    QVERIFY(PluginSourceEntry::parse({{"id", "con.txt"}}, "author/repo", error).isEmpty());
}

void PluginRuntimeTest::flatDirectoriesDataManagementAndReinstallIsolation()
{
    Host host;
    const auto source =
        package(host.temporary.path(),
                "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c){ "
                "c.registerCommand('read',()=>awaitOperation(c.io.readValue('value'))); return "
                "awaitOperation(c.io.writeValue('value',42)); }",
                {"lifecycle", "commands", "storage"});
    const QVariantMap firstOrigin{
        {"kind", "marketplace"}, {"id", "github:official/catalog"}, {"repository", "author/first"}};
    QVERIFY(host.runtime.installDirectory(source, firstOrigin));
    QTRY_VERIFY(!host.runtime.loading());
    const auto token = host.installation();
    QVERIFY(QFileInfo(host.runtime.directory() + "/test.runtime/manifest.json").isFile());
    QVERIFY(QFileInfo(PluginPaths(host.runtime.directory()).data("test.runtime") + "/values.sqlite")
                .isFile());
    QVERIFY(!QDir(host.runtime.directory() + "/packages").exists());
    DirectoryCapture capture;
    QDesktopServices::setUrlHandler("file", &capture, "open");
    QVERIFY(host.runtime.openPluginDirectory(token));
    QCOMPARE(capture.opened.toLocalFile(), host.runtime.directory() + "/test.runtime");
    QVERIFY(host.runtime.uninstall(token, false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.dataEntries().size(), 1);
    QVERIFY(host.runtime.dataEntries().first().toMap().value("retained").toBool());
    write(source + "/entry.mjs",
          "import {awaitOperation} from 'echo:plugin-sdk'; export function activate(c){ "
          "c.registerCommand('read',()=>awaitOperation(c.io.readValue('value'))); } ");
    auto secondOrigin = firstOrigin;
    secondOrigin["repository"] = "author/second";
    QVERIFY(host.runtime.installDirectory(source, secondOrigin));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.installation() != token);
    auto *read = host.runtime.executeCommand(host.installation(), "read");
    QVERIFY(read);
    QTRY_VERIFY(read->finished());
    QVERIFY(!read->result().isValid());
    QCOMPARE(host.runtime.dataEntries().size(), 2);
    QVERIFY(host.runtime.uninstall(host.installation(), false));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.installDirectory(source, firstOrigin));
    QTRY_VERIFY(!host.runtime.loading());
    auto *restored = host.runtime.executeCommand(host.installation(), "read");
    QVERIFY(restored);
    QTRY_VERIFY(restored->finished());
    QCOMPARE(restored->result().toInt(), 42);
    QVERIFY(host.runtime.clearPluginData(host.installation()));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
    const auto retained = host.runtime.dataEntries().last().toMap();
    QVERIFY(host.runtime.clearPluginData(retained.value("key").toString()));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.dataEntries().size(), 1);
    // An ordinary plugin called "runtime" must never own the shared image cache.
    const auto guardSource =
        pluginPackage(host.temporary.path(), "cache.guard", "export function activate(c){}");
    QVERIFY(host.runtime.installDirectory(guardSource));
    QTRY_VERIFY(!host.runtime.loading());
    const auto guardImage =
        host.runtime.context(host.runtime.installationForId("cache.guard"))->package().root;
    const auto runtimeSource =
        pluginPackage(host.temporary.path(), "runtime", "export function activate(c){}");
    QVERIFY(host.runtime.installDirectory(runtimeSource));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(QDir().mkpath(PluginPaths(host.runtime.directory()).cache("runtime")));
    QVERIFY(host.runtime.uninstall(host.runtime.installationForId("runtime"), true));
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(QFileInfo(guardImage + "/entry.mjs").isFile());
    QCOMPARE(host.runtime.state(host.runtime.installationForId("cache.guard")),
             PluginRuntime::Active);
}

void PluginRuntimeTest::codeAndDataJournalRecovery()
{
    QTemporaryDir temporary;
    const auto root = temporary.path() + "/plugins";
    const PluginPaths paths(root);
    const auto token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto source = package(temporary.path(), "export function activate(c){}");
    auto first = PluginPackage::importDirectory(source, paths.images(), token);
    QVERIFY(first.error.isEmpty());
    auto initial = PluginInstallTransaction::begin(root, first, {});
    QVERIFY2(initial.second.isEmpty(), qPrintable(initial.second));
    const QVariantList catalog{QVariantMap{{"id", first.id},
                                           {"installation", token},
                                           {"enabled", true},
                                           {"origin", QVariantMap{{"kind", "local"}}},
                                           {"transaction", QFileInfo(initial.first).fileName()}}};
    QVERIFY(PluginInstallationStore(root).save(catalog).isEmpty());
    QVERIFY(PluginInstallTransaction::recover(root).isEmpty());
    write(paths.data(first.id) + "/test.txt", "original");
    write(source + "/entry.mjs", "export function activate(c){ throw Error('new'); }");
    const auto second = PluginPackage::importDirectory(source, paths.images(), token);
    const auto update = PluginInstallTransaction::begin(root, second, first);
    QVERIFY(update.second.isEmpty());
    write(paths.data(first.id) + "/test.txt", "uncommitted");
    QVERIFY(PluginInstallTransaction::recover(root).isEmpty());
    QFile code(paths.code(first.id) + "/entry.mjs"), data(paths.data(first.id) + "/test.txt");
    QVERIFY(code.open(QIODevice::ReadOnly));
    QVERIFY(data.open(QIODevice::ReadOnly));
    QVERIFY(!code.readAll().contains("throw"));
    QCOMPARE(data.readAll(), "original");
    code.close();
    data.close();
    const auto removal = PluginInstallTransaction::remove(root, first.id, token, true);
    QVERIFY(removal.second.isEmpty());
    QVERIFY(!QDir(paths.code(first.id)).exists());
    QVERIFY(PluginInstallTransaction::recover(root).isEmpty());
    QVERIFY(QDir(paths.code(first.id)).exists());
    const auto committedRemoval = PluginInstallTransaction::remove(root, first.id, token, true);
    QVERIFY(committedRemoval.second.isEmpty());
    QVERIFY(PluginInstallationStore(root).detach(catalog.first().toMap(), false).isEmpty());
    QVERIFY(PluginInstallTransaction::recover(root).isEmpty());
    QVERIFY(!QDir(paths.code(first.id)).exists());
    QVERIFY(!QDir(paths.data(first.id)).exists());
}

void PluginRuntimeTest::dataManagementProductionDialogAndRetirement()
{
    Host host;
    const auto source =
        package(host.temporary.path(), "export function activate(c){}", {"lifecycle", "storage"});
    QVERIFY(host.runtime.installDirectory(source));
    QTRY_VERIFY(!host.runtime.loading());
    auto *writeValue = host.runtime.context(host.installation())->io()->writeValue("erase", 42);
    QTRY_VERIFY(writeValue->finished());
    const auto installOther = [&](const QString &id) {
        const auto other = package(host.temporary.path() + '/' + id,
                                   "export function activate(c){}", {"lifecycle", "storage"});
        QFile file(other + "/manifest.json");
        if (!file.open(QIODevice::ReadOnly))
            return false;
        auto manifest = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        manifest["id"] = id;
        manifest["name"] = id;
        write(other + "/manifest.json", QJsonDocument(manifest).toJson());
        return host.runtime.installDirectory(other);
    };
    QVERIFY(installOther("test.other"));
    QTRY_VERIFY(!host.runtime.loading());
    const auto otherInstallation = host.runtime.installationForId("test.other");
    QVERIFY(!otherInstallation.isEmpty());
    auto *otherValue = host.runtime.context(otherInstallation)->io()->writeValue("keep", 17);
    QTRY_VERIFY(otherValue->finished());
    QVERIFY(installOther("test.retained"));
    QTRY_VERIFY(!host.runtime.loading());
    auto *retainedValue = host.runtime.context(host.runtime.installationForId("test.retained"))
                              ->io()
                              ->writeValue("keep", 99);
    QTRY_VERIFY(retainedValue->finished());
    QVERIFY(host.runtime.uninstall(host.runtime.installationForId("test.retained"), false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(host.runtime.dataEntries().size(), 3);
    QQmlComponent component(&host.engine);
    component.setData(R"QML(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Plugins
ApplicationWindow {
 id: window
 required property PluginRuntime runtime
 width: 900; height: 700; visible: true
 EchoPopupLoader {
  objectName: "dataDialogOwner"
  hostItem: window.contentItem
  sourceComponent: PluginDataDialog { runtime: window.runtime }
 }
})QML",
                      QUrl("qrc:/plugin-data-window.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> scene(
        component.createWithInitialProperties({{"runtime", QVariant::fromValue(&host.runtime)}}));
    QVERIFY2(scene, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(scene.get());
    QVERIFY(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *owner = scene->findChild<QObject *>("dataDialogOwner");
    QVERIFY(owner);
    QVERIFY(!scene->findChild<QObject *>("pluginDataDialog"));
    QStringList warnings;
    const auto connection = connect(&host.engine, &QQmlEngine::warnings, scene.get(),
                                    [&](const QList<QQmlError> &errors) {
                                        for (const auto &error : errors)
                                            warnings.append(error.toString());
                                    });
    const auto disconnect = qScopeGuard([connection] { QObject::disconnect(connection); });
    const QVariant selection = QVariantMap{{"installationId", host.installation()}};
    QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, selection)));
    QTRY_VERIFY(scene->findChild<QObject *>("pluginDataDialog"));
    auto *dialog = scene->findChild<QObject *>("pluginDataDialog");
    QPointer<QObject> lifetime(dialog);
    QTRY_VERIFY(dialog->property("visible").toBool());
    QTRY_COMPARE(dialog->property("opacity").toReal(), 1.);
    auto entries = [&] { return dialog->property("entries").toList(); };
    QTRY_COMPARE(entries().size(), 1);
    QCOMPARE(entries().first().toMap().value("key").toString(), host.installation());
    QVERIFY(!visual(window->contentItem(), "pluginClearData-test.other"));
    QVERIFY(!visual(window->contentItem(), "pluginClearData-test.retained"));
    // Switching scope dismisses a pending destructive action from the old card.
    QTRY_VERIFY(visual(window->contentItem(), "pluginClearData-test.runtime"));
    QVERIFY(QMetaObject::invokeMethod(visual(window->contentItem(), "pluginClearData-test.runtime"),
                                      "clicked"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginConfirmClearData"));
    QVERIFY(dialog->setProperty("installationId", otherInstallation));
    QVERIFY(dialog->property("pending").toMap().isEmpty());
    QTRY_VERIFY(!visual(window->contentItem(), "pluginConfirmClearData"));
    QTRY_COMPARE(entries().size(), 1);
    QCOMPARE(entries().first().toMap().value("id").toString(), QString("test.other"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginClearData-test.other"));
    QVERIFY(dialog->setProperty("installationId", QString()));
    QTRY_COMPARE(entries().size(), 1);
    QVERIFY(entries().first().toMap().value("retained").toBool());
    QCOMPARE(entries().first().toMap().value("id").toString(), QString("test.retained"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginClearData-test.retained"));
    QVERIFY(dialog->setProperty("installationId", host.installation()));
    QTRY_COMPARE(entries().size(), 1);
    const auto directory = qEnvironmentVariable("ECHO_PLUGIN_DISTRIBUTION_CAPTURE_DIR");
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        host.theme.setMode(mode);
        Test::FrameSpy frames(window);
        window->resize(mode == ThemeStore::Light ? 900 : 901, 701);
        window->requestUpdate();
        QTRY_VERIFY(!frames.isEmpty());
        if (!directory.isEmpty()) {
            QVERIFY(QDir().mkpath(directory));
            QVERIFY(window->grabWindow().save(
                directory + (mode == ThemeStore::Light ? "/data-light.png" : "/data-dark.png")));
        }
    }
    QTRY_VERIFY(visual(window->contentItem(), "pluginClearData-test.runtime"));
    QVERIFY(QMetaObject::invokeMethod(visual(window->contentItem(), "pluginClearData-test.runtime"),
                                      "clicked"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginConfirmClearData"));
    QVERIFY(QMetaObject::invokeMethod(visual(window->contentItem(), "pluginConfirmClearData"),
                                      "clicked"));
    QTRY_VERIFY(!host.runtime.loading());
    auto *read = host.runtime.context(host.installation())->io()->readValue("erase");
    QTRY_VERIFY(read->finished());
    QVERIFY(!read->result().isValid());
    auto *otherRead = host.runtime.context(otherInstallation)->io()->readValue("keep");
    QTRY_VERIFY(otherRead->finished());
    QCOMPARE(otherRead->result().toInt(), 17);
    QVERIFY(dialog->setProperty("installationId", QString()));
    QTRY_VERIFY(visual(window->contentItem(), "pluginClearData-test.retained"));
    QVERIFY(QMetaObject::invokeMethod(
        visual(window->contentItem(), "pluginClearData-test.retained"), "clicked"));
    QTRY_VERIFY(visual(window->contentItem(), "pluginConfirmClearData"));
    QVERIFY(QMetaObject::invokeMethod(visual(window->contentItem(), "pluginConfirmClearData"),
                                      "clicked"));
    QTRY_VERIFY(!host.runtime.loading());
    QTRY_COMPARE(entries().size(), 0);
    QVERIFY(QMetaObject::invokeMethod(owner, "close"));
    QTRY_VERIFY(lifetime.isNull());
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
}
