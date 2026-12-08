#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "EchoPluginSharing.h"
#include <QMimeData>
using namespace EchoMusic::PluginTest;
namespace
{
EchoPluginContext *sharingPlugin(Host &host)
{
    const auto path = package(host.temporary.path(), "export function activate(c) {}",
                              {"lifecycle", "sharing.resolvers", "sharing.handlers",
                               "sharing.operations", "clipboard.read", "clipboard.changed"},
                              {"sharing", "clipboardRead", "unrestrictedNetwork"});
    host.runtime.importDirectory(path);
    if (!QTest::qWaitFor(
            [&] {
                return host.runtime.state(host.runtime.installationForId("test.runtime")) ==
                       PluginRuntime::Active;
            },
            5000))
        return nullptr;
    return host.runtime.context(host.runtime.installationForId("test.runtime"));
}
std::unique_ptr<QMimeData> clipboardSnapshot()
{
    auto data = std::make_unique<QMimeData>();
    if (const auto *mime = QGuiApplication::clipboard()->mimeData())
        for (const auto &format : mime->formats())
            data->setData(format, mime->data(format));
    return data;
}
} // namespace
void PluginRuntimeTest::pluginClipboardReadsSubscriptionsAndRevocation()
{
    Host host;
    auto *scope = sharingPlugin(host);
    QVERIFY(scope);
    auto previous = clipboardSnapshot();
    auto *clipboard = QGuiApplication::clipboard();
    const auto restore = qScopeGuard([&] { clipboard->setMimeData(previous.release()); });
    host.engine.globalObject().setProperty("clipboardEvents", 0);
    const auto callback = host.engine.evaluate("(function(){clipboardEvents++;})");
    QVERIFY(!scope->clipboard()->onChanged("ungranted", callback));
    QSignalSpy prompts(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested);
    auto *read = scope->clipboard()->read();
    const auto root = host.engine.newQObject(read);
    QTRY_COMPARE(prompts.size(), 1);
    host.runtime.permissions()->decide(prompts.first()[0].toString(), false);
    QCOMPARE(read->errorCode(), "PermissionDenied");
    prompts.clear();
    clipboard->setText(QString::fromUtf8("完整文本\nhttps://example.test/?a=1&b=2"));
    read = scope->clipboard()->read();
    const auto allowedRoot = host.engine.newQObject(read);
    QTRY_COMPARE(prompts.size(), 1);
    host.runtime.permissions()->decide(prompts.first()[0].toString(), true);
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(read->result().toString(), clipboard->text());
    const auto baseline = scope->findChildren<EchoPluginRegistration *>().size();
    for (int i = 0; i < 100; ++i) {
        auto *transient = scope->clipboard()->onChanged("transient", callback);
        QVERIFY(transient);
        transient->dispose();
    }
    QTest::qWait(1);
    host.engine.collectGarbage();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(scope->findChildren<EchoPluginRegistration *>().size() <= baseline);
    auto *lease = scope->clipboard()->onChanged("watch", callback, true);
    QVERIFY(lease);
    QTRY_COMPARE(host.engine.globalObject().property("clipboardEvents").toInt(), 1);
    for (int i = 0; i < 25; ++i)
        clipboard->setText(QString::number(i));
    QTRY_COMPARE(host.engine.globalObject().property("clipboardEvents").toInt(), 2);
    auto *replacement = scope->clipboard()->onChanged("watch", callback);
    QVERIFY(replacement && !lease->active());
    lease->dispose();
    clipboard->setText("replacement remains active");
    QTRY_COMPARE(host.engine.globalObject().property("clipboardEvents").toInt(), 3);
    const auto rows = host.runtime.permissions()->records();
    for (const auto &value : rows) {
        const auto row = value.toMap();
        if (row.value("capability") == "clipboardRead")
            QVERIFY(host.runtime.permissions()->revoke(row.value("id").toString()));
    }
    QVERIFY(!replacement->active());
    clipboard->setText("no delivery after revocation");
    QTest::qWait(20);
    QCOMPARE(host.engine.globalObject().property("clipboardEvents").toInt(), 3);
    const auto grantConnection =
        connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
                host.runtime.permissions(),
                [store = host.runtime.permissions()](const QString &id, const QVariantMap &) {
                    store->decide(id, true);
                });
    read = scope->clipboard()->read();
    const auto regrantRoot = host.engine.newQObject(read);
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    clipboard->setText(QString(1024 * 1024 + 1, 'x'));
    auto *tooLarge = scope->clipboard()->read();
    const auto largeRoot = host.engine.newQObject(tooLarge);
    QTRY_VERIFY(tooLarge->finished());
    QCOMPARE(tooLarge->errorCode(), "LimitExceeded");
    QVERIFY(!tooLarge->result().isValid());
    auto *accountLease = scope->clipboard()->onChanged("account", callback);
    QVERIFY(accountLease);
    QVERIFY(host.api.setDeviceIdentity(DeviceIdentity::temporary()));
    QVERIFY(!accountLease->active());
    auto *pending = scope->clipboard()->read();
    const auto pendingRoot = host.engine.newQObject(pending);
    scope->beginRetire();
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
    disconnect(grantConnection);
}
void PluginRuntimeTest::pluginSharingResolversHandlersAndCancellation()
{
    Host host;
    auto *scope = sharingPlugin(host);
    QVERIFY(scope);
    auto previous = clipboardSnapshot();
    const auto restore =
        qScopeGuard([&] { QGuiApplication::clipboard()->setMimeData(previous.release()); });
    auto *sharing = scope->sharing();
    QVERIFY(!sharing->registerResolver("ungranted", host.engine.evaluate("({resolve:()=>null})")));
    connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
            host.runtime.permissions(),
            [store = host.runtime.permissions()](const QString &id, const QVariantMap &) {
                store->decide(id, true);
            });
    auto *permission = scope->permissions()->request("sharing");
    const auto permissionRoot = host.engine.newQObject(permission);
    QTRY_COMPARE(permission->state(), EchoPluginOperation::Succeeded);
    host.engine.globalObject().setProperty("shareApi", host.engine.newQObject(sharing));
    host.engine.globalObject().setProperty("shareCalls", host.engine.newArray());
    auto *later = sharing->registerResolver(
        "z",
        host.engine.evaluate(
            R"JS(({priority:10, resolve:function(v){shareCalls.push('z');return {type:'album',id:'99'};}}))JS"));
    QVERIFY(later);
    auto *first = sharing->registerResolver(
        "a",
        host.engine.evaluate(
            R"JS(({priority:10, resolve:function(v){shareCalls.push(v.source+':'+v.text);return {type:'song',id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',query:{albumAudioId:'123',albumId:'42'}};}}))JS"));
    QVERIFY(first);
    auto *op = sharing->resolve("custom:arbitrary share code");
    QList<QJSValue> roots{host.engine.newQObject(op)};
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(op->result().toMap().value("id").toString(), QString(32, 'a'));
    QCOMPARE(op->result().toMap().value("query").toMap().value("albumAudioId").toString(), "123");
    QCOMPARE(host.engine.globalObject().property("shareCalls").property("length").toInt(), 1);
    op = sharing->resolve("echomusicnext://album/88");
    roots.append(host.engine.newQObject(op));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(op->result().toMap().value("id").toString(), "88");
    QCOMPARE(host.engine.globalObject().property("shareCalls").property("length").toInt(), 1);
    auto *invalid = sharing->registerResolver(
        "a", host.engine.evaluate("({priority:10,resolve:()=>({type:'song',id:'invalid'})})"));
    QVERIFY(invalid && !first->active());
    op = sharing->resolve("fallback");
    roots.append(host.engine.newQObject(op));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(op->result().toMap().value("id").toString(), "99");
    invalid->dispose();
    later->dispose();
    auto *recursive = sharing->registerResolver(
        "recursive",
        host.engine.evaluate(
            R"JS(({resolve:function(v){const op=shareApi.resolve(v.text);return {type:'album',id:op.errorCode==='InvalidState'?'77':'66'};}}))JS"));
    QVERIFY(recursive);
    op = sharing->resolve("recursive");
    roots.append(host.engine.newQObject(op));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(op->result().toMap().value("id").toString(), "77");
    recursive->dispose();
    auto *handler = sharing->registerHandler(
        "card",
        host.engine.evaluate(
            R"JS(({types:['song'],handle:function(v){shareCalls.push(v);return true;}}))JS"));
    QVERIFY(handler);
    QGuiApplication::clipboard()->setText("keep until explicit copy");
    const ShareTarget target{ShareResource::Song, QString(32, 'b'), {{"albumAudioId", "987"}}};
    QVERIFY(host.sharing.shareSong(target.id, "Native song", 42, 987,
                                   {{"cover", "https://example.test/art.jpg"}}));
    QTRY_COMPARE(host.engine.globalObject().property("shareCalls").property("length").toInt(), 3);
    QCOMPARE(QGuiApplication::clipboard()->text(), "keep until explicit copy");
    const auto payload =
        host.engine.globalObject().property("shareCalls").property(2).toVariant().toMap();
    QCOMPARE(payload.value("metadata").toMap().value("cover").toString(),
             "https://example.test/art.jpg");
    QVERIFY(payload.value("url").toString().contains("EchoMusicNext/share"));
    op = sharing->copy(shareTargetValue(target), "Explicit copy");
    roots.append(host.engine.newQObject(op));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QVERIFY(QGuiApplication::clipboard()->text().contains("Explicit copy"));
    auto *throwing = sharing->registerHandler(
        "card", host.engine.evaluate("({handle:()=>Promise.reject('declined with error')})"));
    QVERIFY(throwing && !handler->active());
    QVERIFY(host.sharing.shareAlbum("123", "Fallback album"));
    QTRY_VERIFY(QGuiApplication::clipboard()->text().contains("Fallback album"));
    throwing->dispose();
    host.engine.evaluate("var shareFinish; var pendingShareContext; var shareNetworkOperation;");
    auto *pendingResolver = sharing->registerResolver(
        "pending",
        host.engine.evaluate(
            R"JS(({resolve:function(v){pendingShareContext=v.request.context;return new Promise(function(r){shareFinish=r;});}}))JS"));
    QVERIFY(pendingResolver);
    op = sharing->resolve("pending");
    roots.append(host.engine.newQObject(op));
    QTRY_VERIFY(host.engine.globalObject().property("shareFinish").isCallable());
    auto *requestContext = qobject_cast<EchoPluginContext *>(
        host.engine.globalObject().property("pendingShareContext").toQObject());
    QVERIFY(requestContext && requestContext->active());
    const QPointer<EchoPluginContext> requestGuard(requestContext);
    op->cancel();
    QVERIFY(!requestGuard || !requestGuard->active());
    host.engine.globalObject()
        .property("shareFinish")
        .call({host.engine.evaluate("({type:'album',id:'late'})")});
    QTest::qWait(10);
    QCOMPARE(op->state(), EchoPluginOperation::Canceled);
    // The request context must cancel the transport itself, not just suppress
    // a Promise result. A local server intentionally leaves the response open.
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QPointer<QTcpSocket> socket;
    connect(&server, &QTcpServer::newConnection, &server,
            [&] { socket = server.nextPendingConnection(); });
    host.engine.globalObject().setProperty(
        "shareNetworkUrl", QString("http://127.0.0.1:%1/pending").arg(server.serverPort()));
    pendingResolver =
        sharing->registerResolver("pending", host.engine.evaluate(R"JS(({resolve:function(v){
        shareNetworkOperation=v.request.context.net.request({url:shareNetworkUrl});
        return new Promise(function(){});
    }}))JS"));
    QVERIFY(pendingResolver);
    op = sharing->resolve("network cancellation");
    roots.append(host.engine.newQObject(op));
    QTRY_VERIFY(socket);
    op->cancel();
    QTRY_COMPARE(socket->state(), QAbstractSocket::UnconnectedState);
    QCOMPARE(host.engine.globalObject().property("shareNetworkOperation").property("state").toInt(),
             4);
    socket->deleteLater();
    pendingResolver = sharing->registerResolver(
        "pending", host.engine.evaluate("({resolve:()=>new Promise(()=>{})})"));
    QVERIFY(pendingResolver);
    op = sharing->resolve("deadline");
    roots.append(host.engine.newQObject(op));
    QTRY_COMPARE_WITH_TIMEOUT(op->state(), EchoPluginOperation::Succeeded, 18000);
    QVERIFY(!op->result().isValid());
    // Revocation cancels an outstanding request and retires its registration.
    op = sharing->resolve("revoke");
    roots.append(host.engine.newQObject(op));
    QTRY_VERIFY(host.sharing.extensions()->invoking("test.runtime:shareResolver:"));
    for (const auto &value : host.runtime.permissions()->records()) {
        const auto row = value.toMap();
        if (row.value("capability") == "sharing")
            QVERIFY(host.runtime.permissions()->revoke(row.value("id").toString()));
    }
    QTRY_COMPARE(op->state(), EchoPluginOperation::Canceled);
    QVERIFY(!pendingResolver->active());
    permission = scope->permissions()->request("sharing");
    roots.append(host.engine.newQObject(permission));
    QTRY_COMPARE(permission->state(), EchoPluginOperation::Succeeded);
    auto *accountHandler = sharing->registerHandler(
        "account", host.engine.evaluate("({handle:()=>new Promise(()=>{})})"));
    QVERIFY(accountHandler);
    op = sharing->share(shareTargetValue(target));
    roots.append(host.engine.newQObject(op));
    QTRY_VERIFY(host.sharing.extensions()->invoking("test.runtime:shareHandler:"));
    const auto clipboardBefore = QGuiApplication::clipboard()->text();
    QVERIFY(host.api.setDeviceIdentity(DeviceIdentity::temporary()));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Canceled);
    QVERIFY(!accountHandler->active());
    QCOMPARE(QGuiApplication::clipboard()->text(), clipboardBefore);
}
