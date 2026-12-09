#include "PluginRuntimeTest.h"
#include "PluginRuntimeEcosystemFixture.h"
#include "EchoPluginDialog.h"
#include "ImageCapture.h"
#include <QSemaphore>
#include <QThreadPool>
#include <QtConcurrentRun>
#include "NativeWindow.h"
#include "ApiInterceptors.h"
#include "ShellActionModel.h"
#include <QBuffer>
#include <QFutureWatcher>
#include <QImageReader>
#include <limits>
namespace
{
EchoPluginContext *sessionPlugin(Host &host)
{
    auto path = pluginPackage(host.temporary.path(), "session-ui",
                              "export function activate(c){ c.registerCommand('panel-ping', "
                              "(args) => ({ pong: args.n + 1 })); }",
                              {{"capabilities", QJsonArray{"kugouAuth"}}});
    write(path + "/Panel.qml", R"(import QtQuick
import EchoMusic.PluginSdk
import EchoMusic.Controls
import EchoMusic.Theme
Item {
    id: panel
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    objectName: "sessionUiPanel"
    implicitHeight: content.implicitHeight
    property alias draft: draftInput.text
    property int pong: 0
    Component.onCompleted: {
        const op = panel.plugin.executeCommand('panel-ping', {n: 41})
        const poll = () => {
            if (op.state < 2)
                return Qt.callLater(poll)
            panel.pong = op.state === 2 ? op.result.pong : -1
        }
        Qt.callLater(poll)
    }
    Column {
        id: content
        width: parent.width
        spacing: 12
        Text { text: "插件会话面板"; color: Theme.floatingText; font: Theme.font(14, Theme.regularWeight) }
        EchoTextField { id: draftInput; width: parent.width; text: "preserved" }
        EchoButton { text: "关闭"; onClicked: panel.dialog.close() }
    }
})");
    write(path + "/Broken.qml", "invalid qml");
    write(path + "/Loading.qml", R"(import QtQuick
import EchoMusic.PluginSdk
Rectangle {
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    objectName: "customDialogLoading"
    implicitHeight: 180
    color: "#197944"
    Text { anchors.centerIn: parent; text: parent.dialog.loadingText; color: "white" }
})");
    write(path + "/PopupPanel.qml", R"(import QtQuick
import EchoMusic.PluginSdk
import EchoMusic.Controls
Item {
    id: panel
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    objectName: "pluginSharedPopupPanel"
    implicitHeight: 120
    property alias popup: owner.item
    EchoButton {
        id: trigger; objectName: "pluginSharedPopupTrigger"; text: "插件浮层"
        onClicked: owner.toggle()
    }
    EchoPopupLoader {
        id: owner; hostItem: panel
        sourceComponent: EchoAnchoredPopup {
            anchorItem: trigger; implicitHeight: 80; preferredWidth: 200
        }
    }
})");
    write(path + "/Slow.qml", R"(import QtQuick
import EchoMusic.PluginSdk
Item {
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    implicitHeight: 900
    Repeater { model: 3000; Item { width: 1; height: 1 } }
})");
    host.runtime.importDirectory(path);
    if (!QTest::qWaitFor(
            [&] {
                return host.runtime.state(host.runtime.installationForId("session-ui")) ==
                       PluginRuntime::Active;
            },
            5000))
        return nullptr;
    return host.runtime.context(host.runtime.installationForId("session-ui"));
}
} // namespace
void PluginRuntimeTest::authSnapshotAuthorizationCurrentSessionAndCancellation()
{
    Host host;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    QVERIFY(host.api.setAccount(9007199254740993ULL, "fake-token", "fake-t1"));
    QSignalSpy prompts(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested);
    auto *denied = scope->kugou()->authSnapshot();
    QTRY_COMPARE(prompts.size(), 1);
    QVERIFY(!denied->finished());
    host.runtime.permissions()->decide(prompts.last()[0].toString(), false);
    QCOMPARE(denied->errorCode(), "PermissionDenied");
    auto *first = scope->kugou()->authSnapshot();
    QTRY_COMPARE(prompts.size(), 2);
    host.runtime.permissions()->decide(prompts.last()[0].toString(), true);
    QCOMPARE(first->state(), EchoPluginOperation::Succeeded);
    auto snapshot = first->result().toMap();
    const auto authorization = snapshot.value("Authorization").toString();
    QVERIFY(authorization.contains("token=fake-token"));
    QVERIFY(authorization.contains("userid=9007199254740993"));
    QVERIFY(authorization.contains("t1=fake-t1"));
    QCOMPARE(authorization.split(';').size(), 9);
    QCOMPARE(authorization, host.api.pluginAuthorizationSnapshot());
    // An authorized read is queued, and a session change cancels its delivery.
    auto *stale = scope->kugou()->authSnapshot();
    QVERIFY(host.api.setAccount(42, "new-token", "new-t1"));
    QCOMPARE(stale->state(), EchoPluginOperation::Canceled);
    auto *current = scope->kugou()->authSnapshot();
    QTRY_VERIFY(current->finished());
    QVERIFY(
        current->result().toMap().value("Authorization").toString().contains("token=new-token"));
    QVERIFY(current->result().toMap().value("revision") != snapshot.value("revision"));
    auto records = host.runtime.permissions()->records();
    QVERIFY(!records.isEmpty());
    auto *revoked = scope->kugou()->authSnapshot();
    QVERIFY(host.runtime.permissions()->revoke(records.first().toMap().value("id").toString()));
    QTRY_VERIFY(revoked->finished());
    QCOMPARE(revoked->errorCode(), "PermissionDenied");
    auto *pending = scope->kugou()->authSnapshot();
    QVERIFY(!pending->finished());
    QVERIFY(host.api.setAccount(0, {}, {}));
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
    auto *loggedOut = scope->kugou()->authSnapshot();
    QTRY_COMPARE(prompts.size(), 3);
    host.runtime.permissions()->decide(prompts.last()[0].toString(), true);
    QVERIFY(!loggedOut->result().toMap().value("Authorization").toString().contains("token="));
    // An ordinary API capability does not grant credential access.
    auto *ordinary = ecosystem(host, "", "ordinary");
    QVERIFY(ordinary);
    QCOMPARE(ordinary->kugou()->authSnapshot()->errorCode(), "CapabilityDenied");
    // The middleware projection and explicit snapshot share the exact formatter.
    const QJsonObject identity{{"userid", qint64(42)}, {"token", "test"}, {"mid", "device"}};
    QCOMPARE(ApiInterceptChain::publicRequest({{"identity", identity}})
                 .value("headers")
                 .toObject()
                 .value("Authorization")
                 .toString(),
             ApiInterceptChain::logicalAuthorization(identity));
}
void PluginRuntimeTest::pluginClipboardWritesAndScopeCancellation()
{
    Host host;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    auto *clipboard = QGuiApplication::clipboard();
    auto previous = std::make_unique<QMimeData>();
    if (const auto *mime = clipboard->mimeData())
        for (const auto &format : mime->formats())
            previous->setData(format, mime->data(format));
    const auto restore = qScopeGuard([&] { clipboard->setMimeData(previous.release()); });
    auto *writeOp = scope->clipboard()->write(QString::fromUtf8("会话分享\nhttps://example.test"));
    QTRY_VERIFY(writeOp->finished());
    QCOMPARE(writeOp->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(clipboard->text(), QString::fromUtf8("会话分享\nhttps://example.test"));
    QCOMPARE(scope->clipboard()->write(QString(1024 * 1024 + 1, 'x'))->errorCode(),
             "LimitExceeded");
    QList<QJSValue> imageRoots;
    const auto imageOperation = [&](const QByteArray &bytes) {
        auto *op = scope->clipboard()->writeImage(bytes);
        imageRoots.append(host.engine.newQObject(op));
        return op;
    };
    QCOMPARE(imageOperation({})->errorCode(), "InvalidArgument");
    QCOMPARE(imageOperation(QByteArray(8 * 1024 * 1024 + 1, 'x'))->errorCode(), "LimitExceeded");
    const int allocationLimit = QImageReader::allocationLimit();
    auto *invalidImage = imageOperation("not an image");
    QTRY_VERIFY(invalidImage->finished());
    QCOMPARE(invalidImage->errorCode(), "InvalidArgument");
    QCOMPARE(QImageReader::allocationLimit(), allocationLimit);
    const auto png = [](int width, int height) {
        QImage image(width, height, QImage::Format_ARGB32);
        image.fill(QColor("#123456"));
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        return image.save(&buffer, "PNG") ? bytes : QByteArray();
    };
    const auto imageBytes = png(3, 2);
    QVERIFY(!imageBytes.isEmpty());
    auto *imageWrite = imageOperation(imageBytes);
    QTRY_VERIFY(imageWrite->finished());
    QCOMPARE(imageWrite->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(clipboard->image().size(), QSize(3, 2));
    QCOMPARE(clipboard->image().pixelColor(1, 1), QColor("#123456"));
    const auto largeBytes = png(4097, 1);
    QVERIFY(!largeBytes.isEmpty());
    auto *largeImage = imageOperation(largeBytes);
    QTRY_VERIFY(largeImage->finished());
    QCOMPARE(largeImage->errorCode(), "LimitExceeded");
    QCOMPARE(clipboard->image().size(), QSize(3, 2));
    clipboard->setText("keep clipboard on cancellation");
    auto *cancelledImage = imageOperation(imageBytes);
    QPointer<QFutureWatcherBase> decode = cancelledImage->findChild<QFutureWatcherBase *>();
    QVERIFY(decode);
    auto *cancelled = scope->clipboard()->write("must not appear");
    scope->beginRetire();
    QCOMPARE(cancelled->state(), EchoPluginOperation::Canceled);
    QCOMPARE(cancelledImage->state(), EchoPluginOperation::Canceled);
    QTRY_VERIFY(!decode);
    QCOMPARE(clipboard->text(), "keep clipboard on cancellation");
}
void PluginRuntimeTest::pluginClipboardCaptureLifetimeAndAdmission()
{
    Host host;
    auto window = ecosystemWindow(host, R"(import QtQuick
Rectangle { width: 64; height: 32; color: "#123456" })");
    auto *item = qobject_cast<QQuickItem *>(window.get());
    QVERIFY(item);
    QQuickWindow view;
    view.resize(64, 32);
    item->setParentItem(view.contentItem());
    const auto detach = qScopeGuard([&] { item->setParentItem(nullptr); });
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    ImageCapture encoder;
    auto *lease = encoder.encode(item, 64, 32, "png", 100);
    QTRY_VERIFY_WITH_TIMEOUT(lease->ready(), 10000);
    const auto file = lease->url().toLocalFile();
    QVERIFY(QFile::exists(file));
    QCOMPARE(scope->clipboard()->writeImageCapture(nullptr)->errorCode(), "InvalidArgument");
    // Exercise the public QML method, not just the native C++ entry point.
    host.engine.globalObject().setProperty("captureClipboard",
                                           host.engine.newQObject(scope->clipboard()));
    host.engine.globalObject().setProperty("captureLease", host.engine.newQObject(lease));
    auto *pool = QThreadPool::globalInstance();
    const int previousThreads = pool->maxThreadCount();
    pool->waitForDone();
    pool->setMaxThreadCount(1);
    auto started = std::make_shared<QSemaphore>();
    auto resume = std::make_shared<QSemaphore>();
    auto blocker = QtConcurrent::run([started, resume] {
        started->release();
        resume->acquire();
    });
    const auto unblock = qScopeGuard([&] {
        resume->release();
        pool->waitForDone();
        pool->setMaxThreadCount(previousThreads);
    });
    QVERIFY(started->tryAcquire(1, 5000));
    auto publicResult = host.engine.evaluate("captureClipboard.writeImageCapture(captureLease)");
    QVERIFY2(!publicResult.isError(), qPrintable(publicResult.toString()));
    auto *accepted = qobject_cast<EchoPluginOperation *>(publicResult.toQObject());
    QVERIFY(accepted);
    auto *cancelled = scope->clipboard()->writeImageCapture(lease);
    auto cancelledRoot = host.engine.newQObject(cancelled);
    QCOMPARE(scope->clipboard()->writeImage("not decoded")->errorCode(), "LimitExceeded");
    cancelled->cancel();
    // Cancellation cannot admit another job while its queued worker still exists.
    QCOMPARE(scope->clipboard()->writeImageCapture(lease)->errorCode(), "LimitExceeded");
    lease->dispose();
    QCOMPARE(scope->clipboard()->writeImageCapture(lease)->errorCode(), "InvalidArgument");
    QVERIFY(QFile::exists(file));
    resume->release();
    QTRY_VERIFY_WITH_TIMEOUT(accepted->finished(), 10000);
    QCOMPARE(accepted->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(cancelled->state(), EchoPluginOperation::Canceled);
    auto *clipboard = QGuiApplication::clipboard();
    QCOMPARE(clipboard->image().size(), QSize(64, 32));
    QCOMPARE(clipboard->image().pixelColor(1, 1), QColor("#123456"));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(file), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(encoder.isDrained(), 10000);
    host.engine.globalObject().deleteProperty("captureLease");
    host.engine.globalObject().deleteProperty("captureClipboard");
}
void PluginRuntimeTest::pluginDialogReservedHeightLifecycle()
{
    Host host;
    auto window = ecosystemWindow(host, R"(import QtQuick.Controls.Basic
ApplicationWindow { width: 900; height: 700; visible: true })");
    auto *mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(mainWindow);
    host.mainWindow = mainWindow;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    for (const QVariant &height : {QVariant(159), QVariant(2049), QVariant("invalid"),
                                   QVariant(std::numeric_limits<double>::infinity()),
                                   QVariant(std::numeric_limits<double>::quiet_NaN())})
        QCOMPARE(
            scope->ui()->showDialog({{"component", "Panel.qml"}, {"height", height}})->errorCode(),
            "InvalidArgument");
    auto *open =
        scope->ui()->showDialog({{"component", "Panel.qml"}, {"width", 640}, {"height", 480}});
    QTRY_VERIFY(open->finished());
    QVERIFY2(open->state() == EchoPluginOperation::Succeeded, qPrintable(open->errorMessage()));
    auto *handle = open->result().value<EchoPluginDialog *>();
    QVERIFY(handle);
    QPointer<QObject> popup = handle->findChild<QObject *>("pluginDialog");
    auto *panel = handle->findChild<QQuickItem *>("sessionUiPanel");
    QVERIFY(popup && panel);
    QCOMPARE(popup->property("height").toReal(), 480);
    panel->setImplicitHeight(900);
    QTest::qWait(50);
    QCOMPARE(popup->property("height").toReal(), 480);
    for (int step = 0; step < 5; ++step)
        host.shellSettings.zoomIn();
    QCOMPARE(host.shellSettings.uiScale(), 1.25);
    mainWindow->resize(900, 360);
    QTRY_COMPARE(popup->property("height").toReal(), 256);
    mainWindow->resize(900, 700);
    QTRY_COMPARE(popup->property("height").toReal(), 480);
    handle->close();
    QTRY_VERIFY(popup.isNull());
    host.shellSettings.resetZoom();

    auto *natural = scope->ui()->showDialog({{"component", "Panel.qml"}});
    QTRY_VERIFY(natural->finished());
    QVERIFY(natural->state() == EchoPluginOperation::Succeeded);
    auto *naturalHandle = natural->result().value<EchoPluginDialog *>();
    QPointer<QObject> naturalPopup = naturalHandle->findChild<QObject *>("pluginDialog");
    auto *naturalPanel = naturalHandle->findChild<QQuickItem *>("sessionUiPanel");
    QVERIFY(naturalPopup && naturalPanel);
    const auto naturalHeight = naturalPopup->property("height").toReal();
    naturalPanel->setImplicitHeight(naturalPanel->implicitHeight() + 20);
    QTRY_COMPARE(naturalPopup->property("height").toReal(), naturalHeight + 20);
    naturalHandle->close();
    QTRY_VERIFY(naturalPopup.isNull());

    for (int action = 0; action < 3; ++action) {
        EchoPluginOperation *pending = nullptr;
        QPointer<QObject> loadingPopup;
        bool shellPainted = false, feedbackAtFirstPaint = false;
        qreal firstHeight = 0;
        const auto frameConnection =
            connect(mainWindow, &QQuickWindow::frameSwapped, mainWindow, [&] {
                if (shellPainted)
                    return;
                loadingPopup = scope->findChild<QObject *>("pluginDialog");
                if (!loadingPopup || !loadingPopup->property("visible").toBool())
                    return;
                shellPainted = true;
                auto *feedback = scope->findChild<QQuickItem *>("asyncContentFeedback");
                feedbackAtFirstPaint = feedback && feedback->isVisible() && feedback->height() > 0;
                firstHeight = loadingPopup->property("height").toReal();
                if (action == 0 && !pending->finished())
                    pending->cancel();
                else if (action == 1)
                    mainWindow->hide();
                else
                    for (auto *dialog : scope->findChildren<EchoPluginDialog *>())
                        if (dialog->active())
                            dialog->close();
            });
        pending = scope->ui()->showDialog(
            {{"component", "Slow.qml"}, {"width", 640}, {"height", 480}, {"loading", true}});
        QTRY_VERIFY(shellPainted);
        QObject::disconnect(frameConnection);
        QVERIFY(feedbackAtFirstPaint);
        QCOMPARE(firstHeight, 480);
        QTRY_VERIFY(loadingPopup.isNull());
        QVERIFY(pending->state() == EchoPluginOperation::Canceled ||
                pending->state() == EchoPluginOperation::Succeeded);
        mainWindow->show();
        QTest::qWait(50);
        QVERIFY(!scope->findChild<QObject *>("pluginDialog"));
    }
    auto *last =
        scope->ui()->showDialog({{"component", "Panel.qml"}, {"width", 640}, {"height", 480}});
    QTRY_VERIFY(last->finished());
    auto *lastHandle = last->result().value<EchoPluginDialog *>();
    QPointer<QObject> lastPopup = lastHandle->findChild<QObject *>("pluginDialog");
    QVERIFY(lastPopup);
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("session-ui"), false));
    QTRY_VERIFY(lastPopup.isNull());
}

void PluginRuntimeTest::pluginDialogLoadingStates()
{
    Host host;
    auto window = ecosystemWindow(host, R"(import QtQuick.Controls.Basic
ApplicationWindow { width: 900; height: 700; visible: true })");
    auto *mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(mainWindow);
    host.mainWindow = mainWindow;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    for (const QVariantMap &invalid :
         {QVariantMap{{"loading", "true"}}, QVariantMap{{"loadingText", 1}},
          QVariantMap{{"loadingText", QString(257, 'x')}}, QVariantMap{{"loadingComponent", 1}},
          QVariantMap{{"loadingComponent", "../Loading.qml"}}}) {
        auto options = invalid;
        options.insert("component", "Panel.qml");
        QCOMPARE(scope->ui()->showDialog(options)->errorCode(), "InvalidArgument");
    }
    const auto captureDir = qEnvironmentVariable("ECHO_PLUGIN_UI_CAPTURE_DIR");
    for (const QString &custom : {QString(), QString("Loading.qml"), QString("Broken.qml")}) {
        QVariantMap options{{"component", "Panel.qml"},
                            {"height", 480},
                            {"title", "加载状态"},
                            {"loading", true},
                            {"loadingText", "正在生成分享卡片…"}};
        if (!custom.isEmpty())
            options.insert("loadingComponent", custom);
        auto *opening = scope->ui()->showDialog(options);
        QTRY_VERIFY(opening->finished());
        QCOMPARE(opening->state(), EchoPluginOperation::Succeeded);
        auto *handle = opening->result().value<EchoPluginDialog *>();
        QVERIFY(handle && handle->loading() && !handle->contentReady());
        QPointer<QObject> popup = handle->findChild<QObject *>("pluginDialog");
        QVERIFY(popup && popup->property("opened").toBool());
        QSignalSpy openedAgain(popup, SIGNAL(opened()));
        auto *boundary = handle->findChild<QQuickItem *>("dialogBody");
        auto *panel = handle->findChild<QQuickItem *>("sessionUiPanel");
        QVERIFY(boundary && panel);
        QTRY_VERIFY(boundary->height() > 0);
        if (custom == "Loading.qml") {
            QTRY_VERIFY(handle->findChild<QQuickItem *>("customDialogLoading"));
            auto *customItem = handle->findChild<QQuickItem *>("customDialogLoading");
            QTRY_VERIFY(customItem->isVisible() && customItem->width() > 0);
            const auto image = mainWindow->grabWindow();
            QVERIFY(!image.isNull());
            const auto point = customItem->mapToScene(QPointF(8, 8)) * image.devicePixelRatio();
            QCOMPARE(image.pixelColor(point.toPoint()).rgb(), QColor("#197944").rgb());
        } else {
            QTRY_VERIFY(handle->findChild<QQuickItem *>("asyncContentMessage"));
            auto *message = handle->findChild<QQuickItem *>("asyncContentMessage");
            QCOMPARE(message->property("text").toString(), "正在生成分享卡片…");
            QVERIFY(message->isVisible());
            handle->setLoadingText("即将完成");
            QCOMPARE(message->property("text").toString(), "即将完成");
            auto *animation = handle->findChild<QObject *>("spinnerRotation");
            QVERIFY(animation);
            QTRY_VERIFY(animation->property("running").toBool());
            host.theme.setMotionEnabled(false);
            QTRY_VERIFY(!animation->property("running").toBool());
            host.theme.setMotionEnabled(true);
            handle->setLoadingText("");
            QVERIFY(!message->isVisible());
            handle->setLoadingText("正在加载…");
        }
        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                host.theme.setMode(mode);
                for (int zoom : {100, 125}) {
                    if (zoom == 125)
                        for (int step = 0; step < 5; ++step)
                            host.shellSettings.zoomIn();
                    QTest::qWait(50);
                    QVERIFY(mainWindow->grabWindow().save(
                        captureDir + QString("/loading-%1-%2-%3.png")
                                         .arg(custom.isEmpty() ? "default" : custom)
                                         .arg(int(mode))
                                         .arg(zoom)));
                    host.shellSettings.resetZoom();
                }
            }
        }
        handle->setLoading(false);
        QVERIFY(handle->contentReady() && !handle->loading());
        QCOMPARE(panel->parentItem()->opacity(), 1);
        handle->setErrorMessage("卡片生成失败，请关闭后重试");
        QVERIFY(!handle->contentReady() && !handle->loading());
        QTRY_VERIFY(handle->findChild<QQuickItem *>("asyncContentMessage"));
        QTRY_COMPARE(
            handle->findChild<QQuickItem *>("asyncContentMessage")->property("text").toString(),
            "卡片生成失败，请关闭后重试");
        handle->setErrorMessage("");
        QVERIFY(handle->contentReady());
        handle->setLoading(true);
        QVERIFY(handle->loading());
        handle->setLoading(false);
        QCOMPARE(openedAgain.count(), 0);
        QCOMPARE(popup->property("height").toReal(), 480);
        handle->close();
        QTRY_VERIFY(popup.isNull());
        QVERIFY(!handle->active());
        handle->setLoading(true);
        QVERIFY(!handle->loading());
    }
}

void PluginRuntimeTest::pluginSharedPopupTriggersUseHostControls()
{
    Host host;
    host.theme.setMotionEnabled(false);
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
ApplicationWindow { width: 800; height: 600; visible: true }
)");
    auto *mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(mainWindow && Test::prepareNativeInput(mainWindow));
    host.mainWindow = mainWindow;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    auto *open = scope->ui()->showDialog({{"component", "PopupPanel.qml"}});
    QTRY_VERIFY(open->finished());
    QVERIFY2(open->state() == EchoPluginOperation::Succeeded, qPrintable(open->errorMessage()));
    const auto retained = host.engine.newQObject(open);
    auto *handle = open->result().value<EchoPluginDialog *>();
    QVERIFY(handle);
    auto *panel = handle->findChild<QQuickItem *>("pluginSharedPopupPanel");
    auto *trigger = handle->findChild<QQuickItem *>("pluginSharedPopupTrigger");
    QVERIFY(panel && trigger);
    QVERIFY(!panel->property("popup").value<QObject *>());
    // SDK readiness means the body exists; its native frame can still be
    // polishing the natural-height dialog and its centered position.
    QRectF previous;
    int stable = 0;
    for (int frame = 0; frame < 60 && stable < 2; ++frame) {
        Test::FrameSpy frames(mainWindow);
        mainWindow->update();
        QVERIFY(!frames.isEmpty() || frames.wait(2000));
        const auto bounds = trigger->mapRectToScene(trigger->boundingRect());
        stable = bounds == previous && !bounds.isEmpty() ? stable + 1 : 0;
        previous = bounds;
    }
    QVERIFY(stable >= 2);
    QVERIFY(Test::prepareNativeInput(mainWindow));
    const auto point = trigger->mapToScene(trigger->boundingRect().center()).toPoint();
    for (int cycle = 0; cycle < 3; ++cycle) {
        Test::moveNativePointer(mainWindow, point);
        QTest::mouseClick(mainWindow, Qt::LeftButton, Qt::NoModifier, point);
        QPointer<QObject> popup = panel->property("popup").value<QObject *>();
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::mousePress(mainWindow, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(popup && popup->property("opened").toBool());
        QTest::mouseRelease(mainWindow, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_VERIFY(popup.isNull());
        QVERIFY(handle->active());
    }
    QTest::mouseClick(mainWindow, Qt::LeftButton, Qt::NoModifier, point);
    QPointer<QObject> popup = panel->property("popup").value<QObject *>();
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    handle->close();
    QTRY_VERIFY(popup.isNull());
}

void PluginRuntimeTest::pluginMainWindowDialogsLifecycle()
{
    Host host;
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
ApplicationWindow {
    id: testWindow
    width: 800; height: 600; visible: true
    property int backgroundClicks: 0
    MouseArea { anchors.fill: parent; onClicked: testWindow.backgroundClicks++ }
    function cover(value: bool): void { EchoPopupCoordinator.setInteractionSuspended(testWindow, value); }
})");
    auto *mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(mainWindow);
    host.mainWindow = mainWindow;
    auto *scope = sessionPlugin(host);
    QVERIFY(scope);
    QCOMPARE(scope->ui()->showDialog({{"component", "../Panel.qml"}})->errorCode(),
             "InvalidArgument");
    QCOMPARE(scope->ui()->showDialog({{"component", "Panel.qml"}, {"modal", "yes"}})->errorCode(),
             "InvalidArgument");
    QList<EchoPluginOperation *> queued;
    for (int i = 0; i < 8; ++i)
        queued.append(scope->ui()->showDialog({{"component", "Panel.qml"}}));
    QCOMPARE(scope->ui()->showDialog({{"component", "Panel.qml"}})->errorCode(), "LimitExceeded");
    for (auto *op : queued)
        op->cancel();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const auto route = host.router.current();
    QCOMPARE(scope->findChildren<EchoPluginDialog *>().size(), 0);
    auto *open = scope->ui()->showDialog({{"component", "Panel.qml"}, {"width", 400}});
    QTRY_VERIFY(open->finished());
    QVERIFY2(open->state() == EchoPluginOperation::Succeeded, qPrintable(open->errorMessage()));
    auto keepOpen = host.engine.newQObject(open);
    auto *handle = open->result().value<EchoPluginDialog *>();
    QPointer<EchoPluginDialog> handleGuard(handle);
    QVERIFY(handle && handle->active());
    auto *popup = handle->findChild<QObject *>("pluginDialog");
    QVERIFY(popup);
    QCOMPARE(popup->property("modal").toBool(), true);
    QCOMPARE(popup->property("width").toInt(), 400);
    QCOMPARE(host.router.current(), route);
    auto *panel = handle->findChild<QQuickItem *>("sessionUiPanel");
    QVERIFY(panel);
    auto *panelPart = scope->ui()->parts()->queryUnique(
        {{"key", "sessionUiPanel"}, {"owner", scope->id()}, {"surface", "dialog"}});
    QVERIFY(panelPart && panelPart->registration()->target() == panel);
    // The dialog renders through a presentation scope whose plugin must dispatch the
    // commands registered on the main context.
    QTRY_COMPARE(panel->property("pong").toInt(), 42);
    const auto captureDir = qEnvironmentVariable("ECHO_PLUGIN_UI_CAPTURE_DIR");
    if (!captureDir.isEmpty()) {
        QDir().mkpath(captureDir);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            for (int zoom = 0; zoom < 2; ++zoom) {
                if (zoom)
                    for (int step = 0; step < 5; ++step)
                        host.shellSettings.zoomIn();
                QTest::qWait(150);
                const auto image = mainWindow->grabWindow();
                QVERIFY(!image.isNull());
                QVERIFY(
                    image.save(captureDir + QString("/dialog-%1-%2.png")
                                                .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                                .arg(zoom)));
                host.shellSettings.resetZoom();
            }
        }
    }
    const auto policy = popup->property("closePolicy");
    QVERIFY(QMetaObject::invokeMethod(window.get(), "cover", Q_ARG(bool, true)));
    QTRY_VERIFY(!popup->property("enabled").toBool());
    QCOMPARE(popup->property("closePolicy").toInt(), 0);
    QVERIFY(handle->active());
    QCOMPARE(panel->property("draft").toString(), "preserved");
    QVERIFY(QMetaObject::invokeMethod(window.get(), "cover", Q_ARG(bool, false)));
    QTRY_VERIFY(popup->property("enabled").toBool());
    QCOMPARE(popup->property("closePolicy"), policy);
    QPointer<QObject> guard(popup);
    QPointer<QObject> panelGuard(panel);
    mainWindow->showMinimized();
    QTest::qWait(50);
    QVERIFY(handle->active());
    QCOMPARE(panel->property("draft").toString(), "preserved");
    mainWindow->showNormal();
    QTest::mouseClick(mainWindow, Qt::LeftButton, Qt::NoModifier, QPoint(8, 8));
    QTRY_VERIFY(!handle->active());
    QCOMPARE(mainWindow->property("backgroundClicks").toInt(), 0);
    QTRY_VERIFY(guard.isNull() && panelGuard.isNull());
    host.engine.collectGarbage();
    QVERIFY(handleGuard); // A retained completed operation still owns a valid result.
    QVERIFY(!handleGuard->active());
    auto *bad = scope->ui()->showDialog({{"component", "Broken.qml"}});
    QTRY_VERIFY(bad->finished());
    QCOMPARE(bad->errorCode(), "ComponentError");
    QPointer<QObject> failedPopup = scope->findChild<QObject *>("pluginDialog");
    QVERIFY(failedPopup);
    QTRY_VERIFY(failedPopup->property("opened").toBool());
    auto *failedMessage = scope->findChild<QQuickItem *>("asyncContentMessage");
    QVERIFY(failedMessage && !failedMessage->property("text").toString().isEmpty());
    QVERIFY(QMetaObject::invokeMethod(failedPopup, "close"));
    QTRY_VERIFY(failedPopup.isNull());
    auto *again = scope->ui()->showDialog(
        {{"component", "Panel.qml"}, {"modal", false}, {"closeOnMask", false}});
    QTRY_VERIFY(again->finished());
    QCOMPARE(again->state(), EchoPluginOperation::Succeeded);
    auto *second = again->result().value<EchoPluginDialog *>();
    QVERIFY(second && second->active());
    auto *reopened = second->findChild<QQuickItem *>("sessionUiPanel");
    QVERIFY(reopened);
    QTRY_COMPARE(reopened->property("pong").toInt(), 42);
    auto *secondPopup = second->findChild<QObject *>("pluginDialog");
    QVERIFY(secondPopup);
    QVERIFY(!secondPopup->property("modal").toBool());
    QTest::mouseClick(mainWindow, Qt::LeftButton, Qt::NoModifier, QPoint(8, 8));
    QTest::qWait(50);
    QVERIFY(second->active());
    QVERIFY(mainWindow->property("backgroundClicks").toInt() > 0);
    QVERIFY(host.api.setAccount(123, "other"));
    QTRY_VERIFY(!second->active());
    auto *cancelled = scope->ui()->showDialog({{"component", "Panel.qml"}});
    cancelled->cancel();
    QCoreApplication::processEvents();
    QCOMPARE(cancelled->state(), EchoPluginOperation::Canceled);
    auto *escape = scope->ui()->showDialog({{"component", "Panel.qml"}});
    QTRY_VERIFY(escape->finished());
    auto *escapeHandle = escape->result().value<EchoPluginDialog *>();
    QVERIFY(escapeHandle);
    mainWindow->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(mainWindow));
    QTest::keyClick(mainWindow, Qt::Key_Escape);
    QTRY_VERIFY(!escapeHandle->active());
    auto *last = scope->ui()->showDialog({{"component", "Panel.qml"}});
    QTRY_VERIFY(last->finished());
    auto *lastHandle = last->result().value<EchoPluginDialog *>();
    QVERIFY(lastHandle);
    mainWindow->hide();
    QTRY_VERIFY(!lastHandle->active());
}
void PluginRuntimeTest::pluginTitlebarActionRapidActivationDialogRace()
{
    Host host;
    auto path = pluginPackage(
        host.temporary.path(), "double-open",
        "export function activate(c) {"
        " let n = 0; const results = {};"
        " c.ui.registerTitlebarActionDefinition('open-panel', {"
        "  title: '自动组队', icon: 'star', defaultPlacement: 'toolbar',"
        "  onClick: () => {"
        "   const op = c.ui.showDialog({component: 'Panel.qml', width: 400});"
        "   const index = ++n;"
        "   const poll = () => {"
        "    if (op.state < 2) return Qt.callLater(poll);"
        "    results['dialog' + index] = op.state === 2 ? 'ok' : String(op.errorCode);"
        "    c.ui.setState(results);"
        "   };"
        "   Qt.callLater(poll);"
        " }"
        " });"
        "}");
    write(path + "/Panel.qml", R"(import QtQuick
import EchoMusic.PluginSdk
Item {
    required property EchoPluginContext plugin
    required property EchoPluginDialog dialog
    objectName: "racePanel"
    implicitHeight: 80
})");
    host.runtime.importDirectory(path);
    QVERIFY(QTest::qWaitFor(
        [&] {
            return host.runtime.state(host.runtime.installationForId("double-open")) ==
                   PluginRuntime::Active;
        },
        5000));
    auto *scope = host.runtime.context(host.runtime.installationForId("double-open"));
    QVERIFY(scope);
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
ApplicationWindow {
    id: testWindow
    width: 800; height: 600; visible: true
})");
    auto *mainWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(mainWindow);
    host.mainWindow = mainWindow;
    QVERIFY(QTest::qWaitForWindowExposed(mainWindow));
    auto *model = host.shell.titlebarActions();
    QString key;
    for (int row = 0; row < model->rowCount() && key.isEmpty(); ++row) {
        const auto index = model->index(row, 0);
        if (model->data(index, ShellActionModel::IdRole).toString() == "open-panel")
            key = model->data(index, ShellActionModel::KeyRole).toString();
    }
    QVERIFY(!key.isEmpty());
    const auto activeDialogCount = [scope] {
        int count = 0;
        for (auto *dialog : scope->findChildren<EchoPluginDialog *>())
            count += dialog->active() ? 1 : 0;
        return count;
    };
    const auto closeAll = [scope] {
        for (auto *dialog : scope->findChildren<EchoPluginDialog *>())
            dialog->close();
    };
    // Back-to-back activations: the action model's busy guard rejects the second
    // invoke while the first onClick operation is still running, so one dialog opens.
    QVERIFY(model->activate(key));
    QVERIFY(!model->activate(key));
    QTRY_COMPARE(scope->ui()->state().value("dialog1").toString(), "ok");
    QCOMPARE(activeDialogCount(), 1);
    closeAll();
    QTRY_COMPARE(activeDialogCount(), 0);
    // Spaced re-activation opens a second stacked dialog. A mask press that arrives
    // while an opening dialog's body still loads cancels that opening operation;
    // dialog authors must treat the Canceled rejection as a dismissal, not a failure.
    QVERIFY(model->activate(key));
    QTRY_COMPARE(scope->ui()->state().value("dialog2").toString(), "ok");
    QVERIFY(model->activate(key));
    QTRY_COMPARE(scope->ui()->state().value("dialog3").toString(), "ok");
    QCOMPARE(activeDialogCount(), 2);
    closeAll();
}
