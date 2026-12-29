#include "AccountUiFixture.h"
#include "GlassThemeFixture.h"
#include "DiscoveryService.h"
#include "DiscoveryRouteCoordinator.h"
#include "AccentPalette.h"
#include "NativeWindow.h"
#include "EchoColorValue.h"
#include "EchoPageScrollMetrics.h"
#include "EchoSelectModel.h"
#include "RouteController.h"
#include "SearchRouteCoordinator.h"
#include "SearchModel.h"
#include "ShellSettings.h"
#include "ShellController.h"
#include "ThemeStore.h"
#include "ThemeImageStore.h"
#include "PlaylistDetailService.h"
#include "PlaybackService.h"
#include <QScopeGuard>
#include <QPainter>
#include <QImageReader>
#include <QColorSpace>
#include "ToastService.h"
#include "UiTypography.h"
#include "WindowController.h"
#include "WindowBackdrop.h"
#include "WindowCaption.h"
#include "HyprlandWindowBackdrop.h"
#include <QSGRendererInterface>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QBuffer>
#include <QtTest>
#ifdef Q_OS_WIN
#include "WindowsWindowBackdrop.h"
#include <QOperatingSystemVersion>
#include <dwmapi.h>
#include <thread>
#include <atomic>
#endif
#ifdef Q_OS_MACOS
QVariantMap nativeWindowAppearance(QWindow *window);
QVariantList nativeSystemCaptionFrames(QWindow *window);
#endif
using namespace EchoMusic;
namespace EchoMusic
{
class ThemeStoreTestAccess
{
public:
    static QColor sample(const ThemeStore &store)
    {
        return store.m_imageSample;
    }
    static bool sampling(const ThemeStore &store)
    {
        return store.m_sampleRunning;
    }
    static bool pending(const ThemeStore &store)
    {
        return store.m_sampleTimer.isActive();
    }
    static void waitForWorker(ThemeStore &store)
    {
        store.m_imageWorkers.waitForDone();
    }
    static void holdWorker(ThemeStore &store, QSemaphore &entered, QSemaphore &release)
    {
        store.m_imageWorkers.start([&entered, &release] {
            entered.release();
            release.acquire();
        });
    }
};
class PlaybackServiceTestAccess
{
public:
    static void artwork(PlaybackService &service, const QString &source)
    {
        service.m_track.cover = source;
        service.m_track.title = QStringLiteral("Transparent playback material");
        emit service.changed();
    }
    static quint64 artworkSequence(const PlaybackService &service)
    {
        return service.m_sequence;
    }
    static void lateArtwork(PlaybackService &service, quint64 sequence)
    {
        emit service.m_artwork.ready(sequence, QByteArray("retired pixels"), Qt::blue);
    }
};
} // namespace EchoMusic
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
struct ThemeSession
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore preferences{directory.filePath("theme.ini")};
    ThemeStore theme{preferences};
    ShellSettings shell{preferences};
    WindowController windows{preferences, false};
    ApiClient api{DeviceIdentity::temporary()};
    Test::AccountUiFixture accountUi{api};
    SearchModel search{api};
    RouteController routes;
    ShellController shellController{preferences, routes};
    SearchRouteCoordinator searchRoutes{search, routes, false};
    QQmlEngine engine;
    QScopedPointer<QObject> root;
    QQuickWindow *window = nullptr;
    bool visibleBeforeAttach = false, firstShowReady = false;
    explicit ThemeSession(bool nativeWindow = false) : windows(preferences, nativeWindow) {}
    bool create()
    {
        shellController.attachTheme(theme);
        routes.registerPage({"themes",
                             "/main/themes",
                             QUrl("qrc:/qt/qml/EchoMusic/Themes/ThemeCenterPage.qml"),
                             {},
                             false,
                             false});
        routes.navigate("themes");
        theme.attachToEngine(engine);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        root.reset(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        if (!root) {
            qWarning().noquote() << component.errorString();
            return false;
        }
        window = qobject_cast<QQuickWindow *>(root.data());
        visibleBeforeAttach = window && window->isVisible();
        if (window)
            QObject::connect(window, &QWindow::visibleChanged, &windows, [this] {
                if (window->isVisible())
                    firstShowReady = windows.presentationReady();
            });
        windows.attach(window);
        return window;
    }
    QQuickItem *item(const QString &name)
    {
        return visual(window->contentItem(), name);
    }
    QObject *dialog(const QString &name = "builtinThemeSettingsDialog")
    {
        auto *page = item("themeCenterPage");
        return page ? page->findChild<QObject *>(name) : nullptr;
    }
    QQuickItem *settingsAction(const QString &key = "echo")
    {
        auto *card = item("themeCard-" + key);
        return card ? visual(card, "themeCardSettingsAction") : nullptr;
    }
    void overrideMaterial(const QString &key, const QVariant &value)
    {
        QVariantMap variant{{"material", QVariantMap{{key, value}}}};
        QVERIFY(theme.overrides().put(key, {{"light", variant}, {"dark", variant}}, 1, {}));
    }
    ~ThemeSession()
    {
        routes.shutdown();
        windows.shutdown();
        search.shutdown();
        api.shutdown();
        if (window)
            window->close();
        // Asynchronous Loaders/incubations must settle before the engine dies:
        // QML items deleted through posted events after engine destruction
        // crash in QQmlIncubator::clear (upstream issue #13). Drain a bounded
        // number of rounds, destroy the scene while the engine can still
        // service it, then drain the deferred teardown events it queues.
        for (int round = 0; round < 8; ++round) {
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        root.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
    }
};
void click(QQuickWindow *window, QQuickItem *item)
{
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
}
void render(QQuickWindow *window)
{
    Test::FrameSpy frames(window);
    window->update();
    QTRY_VERIFY(!frames.isEmpty());
}
} // namespace
class ThemeTest : public QObject
{
    Q_OBJECT
private slots:
    void transparentPopupsKeepTheirOwnEdges()
    {
#ifndef Q_OS_MACOS
        QSKIP("Window server alpha-shadow capture requires macOS");
#else
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Native window capture requires Cocoa");
        ThemeSession session(true);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        session.theme.setMotionEnabled(false);
        session.shell.setMotionEnabled(false);
        const auto applyAppearance = [&] {
            session.windows.setAppearance(session.theme.windowFrosted(), session.theme.dark(),
                                          session.theme.transparency());
        };
        connect(&session.theme, &ThemeStore::changed, &session.windows, applyAppearance);
        session.overrideMaterial("windowFrosted", false);
        session.overrideMaterial("transparency", 100);
        applyAppearance();
        const auto captures =
            qEnvironmentVariable("ECHO_WINDOW_CAPTURES", session.directory.path());
        QVERIFY(QDir().mkpath(captures));
        const auto checkEdges = [&](const QString &state) {
            render(session.window);
            const auto prefix = captures + "/alpha-" + state;
            const auto number =
                nativeWindowAppearance(session.window).value("windowNumber").toString();
            // -o hides WindowServer's per-content shadow artifacts as well as the
            // exterior shadow. Capture both so it cannot mask this regression.
            return QTest::qWaitFor(
                [&] {
                    if (QProcess::execute("/usr/sbin/screencapture",
                                          {"-x", "-o", "-l", number, prefix + "-body.png"}) ||
                        QProcess::execute("/usr/sbin/screencapture",
                                          {"-x", "-l", number, prefix + "-native.png"}))
                        return false;
                    const QImage body(prefix + "-body.png"), native(prefix + "-native.png");
                    const auto expected =
                        (QSizeF(session.window->size()) * session.window->devicePixelRatio())
                            .toSize();
                    return !body.isNull() && body.size() == expected && native == body;
                },
                5000);
        };
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const bool zoomed : {false, true}) {
                session.shell.resetZoom();
                if (zoomed)
                    for (int i = 0; i < 5; ++i)
                        session.shell.zoomIn();
                const auto suffix = QString("-%1-%2").arg(int(mode)).arg(zoomed ? 125 : 100);
                QVERIFY(checkEdges("page" + suffix));
                auto *more = session.item("titlebarMoreAction");
                QVERIFY(more);
                auto *tip = more->findChild<QObject *>("iconButtonToolTip");
                QVERIFY(tip);
                // Composition regression only: use the production hint recipe without
                // moving the system pointer shared with other native UI tests.
                QVERIFY(tip->setProperty("requestedVisible", true));
                QTRY_VERIFY(tip->property("visible").toBool());
                QVERIFY(checkEdges("tooltip" + suffix));
                QVERIFY(tip->setProperty("requestedVisible", false));
                QTRY_VERIFY(!tip->property("visible").toBool());
                QVERIFY(QMetaObject::invokeMethod(more, "clicked"));
                auto *menuOwner = session.root->findChild<QObject *>("titlebarMorePopupOwner");
                QVERIFY(menuOwner);
                QPointer<QObject> menu;
                QTRY_VERIFY((menu = menuOwner->property("item").value<QObject *>()) &&
                            menu->property("opened").toBool());
                QVERIFY(checkEdges("menu" + suffix));
                QVERIFY(QMetaObject::invokeMethod(menu, "close"));
                QTRY_VERIFY(menu.isNull());
                QVERIFY(QMetaObject::invokeMethod(session.settingsAction(), "clicked"));
                auto *page = session.item("themeCenterPage");
                QVERIFY(page);
                QPointer<QObject> drawer;
                QTRY_VERIFY((drawer = session.dialog()) && drawer->property("opened").toBool());
                QVERIFY(checkEdges("drawer" + suffix));
                QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
                QTRY_VERIFY(drawer.isNull());
            }
        }
#endif
    }
    void nativeWindowCornersRemainClearDuringResize()
    {
#ifndef Q_OS_MACOS
        QSKIP("Window server corner capture requires macOS");
#else
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Native window capture requires Cocoa");
        ThemeSession session(true);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        session.theme.setMotionEnabled(false);
        // Application.cpp owns this connection in production; ThemeSession
        // constructs Main directly, so exercise that native bridge explicitly.
        const auto applyAppearance = [&] {
            session.windows.setAppearance(session.theme.windowFrosted(), session.theme.dark(),
                                          session.theme.transparency());
        };
        QObject::connect(&session.theme, &ThemeStore::changed, &session.windows, applyAppearance);
        applyAppearance();
        const auto captures =
            qEnvironmentVariable("ECHO_WINDOW_CAPTURES", session.directory.path());
        QVERIFY(QDir().mkpath(captures));
        int count = 0;
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const bool zoomed : {false, true}) {
                session.shell.resetZoom();
                if (zoomed)
                    for (int i = 0; i < 5; ++i)
                        session.shell.zoomIn();
                for (const int variant : {0, 1, 2, 3, 4, 5}) {
                    session.overrideMaterial("transparency", variant == 1                   ? 60
                                                             : variant == 2 || variant == 5 ? 100
                                                             : variant == 4                 ? 99
                                                                                            : 0);
                    const bool frosted = variant == 3 || variant == 5;
                    session.overrideMaterial("windowFrosted", frosted);
                    for (const auto size : {QSize(1100, 650), QSize(1260, 790), QSize(1150, 750)}) {
                        if (variant == 3 && size == QSize(1150, 750)) {
                            session.window->showMinimized();
                            QTRY_COMPARE(session.window->visibility(), QWindow::Minimized);
                            session.window->showNormal();
                            QVERIFY(Test::prepareNativeInput(session.window));
                            session.windows.toggleFullscreen();
                            QTRY_COMPARE_WITH_TIMEOUT(nativeWindowAppearance(session.window)
                                                          .value("fullscreenSettled")
                                                          .toString(),
                                                      QString("full"), 10000);
                            session.windows.toggleFullscreen();
                            QTRY_COMPARE_WITH_TIMEOUT(nativeWindowAppearance(session.window)
                                                          .value("fullscreenSettled")
                                                          .toString(),
                                                      QString("normal"), 10000);
                            QVERIFY(Test::prepareNativeInput(session.window));
                        }
                        session.window->resize(size);
                        render(session.window);
                        const auto appearance = nativeWindowAppearance(session.window);
                        QCOMPARE(appearance.value("applicationBackdropCount").toInt(),
                                 frosted ? 1 : 0);
                        QCOMPARE(appearance.value("backgroundAlpha").toReal(),
                                 variant == 0 ? 1. : 0.);
                        QCOMPARE(appearance.value("shadow").toBool(), frosted || variant == 0);
                        const auto path = captures + QString("/corner-%1-%2-%3-%4.png")
                                                         .arg(int(mode))
                                                         .arg(zoomed)
                                                         .arg(variant)
                                                         .arg(++count);
                        QProcess capture;
                        capture.start("/usr/sbin/screencapture",
                                      {"-x", "-o", "-l",
                                       nativeWindowAppearance(session.window)
                                           .value("windowNumber")
                                           .toString(),
                                       path});
                        QVERIFY(capture.waitForFinished(5000));
                        if (count == 1 && capture.exitCode() != 0)
                            QSKIP(qPrintable("Native window capture unavailable: " +
                                             QString::fromUtf8(capture.readAllStandardError())));
                        QCOMPARE(capture.exitCode(), 0);
                        QImage image(path);
                        QVERIFY(!image.isNull());
                        // Cocoa can report restored geometry while WindowServer still
                        // captures a frame of its minimize/fullscreen animation.
                        const auto expectedSize =
                            (QSizeF(session.window->size()) * session.window->devicePixelRatio())
                                .toSize();
                        const auto recapture = [&] {
                            capture.start("/usr/sbin/screencapture",
                                          {"-x", "-o", "-l",
                                           appearance.value("windowNumber").toString(), path});
                            return capture.waitForFinished(5000) && capture.exitCode() == 0 &&
                                   image.load(path) && image.size() == expectedSize;
                        };
                        if (image.size() != expectedSize)
                            QTRY_VERIFY_WITH_TIMEOUT(recapture(), 5000);
                        for (const auto p : {QPoint(1, 1), QPoint(image.width() - 2, 1),
                                             QPoint(1, image.height() - 2),
                                             QPoint(image.width() - 2, image.height() - 2)}) {
                            const auto pixel = image.pixelColor(p);
                            QVERIFY2(pixel.alpha() < 8,
                                     qPrintable(QString("%1 native corner %2,%3 = %4 alpha %5")
                                                    .arg(path)
                                                    .arg(p.x())
                                                    .arg(p.y())
                                                    .arg(pixel.name())
                                                    .arg(pixel.alpha())));
                        }
                        if (size == QSize(1100, 650) &&
                            !qEnvironmentVariableIsEmpty("ECHO_WINDOW_CAPTURES")) {
                            // Keep a window-server capture including the native shadow for
                            // visual review; grabWindow and -o exclude the exterior pixels.
                            QCOMPARE(QProcess::execute("/usr/sbin/screencapture",
                                                       {"-x", "-l",
                                                        appearance.value("windowNumber").toString(),
                                                        path + ".shadow.png"}),
                                     0);
                        }
                    }
                }
            }
        }
        qInfo() << "Window server captures with clear corners" << count;
#endif
    }
    void nativeCaptionStaysInPlaceDuringResize()
    {
#ifndef Q_OS_MACOS
        QSKIP("AppKit resize requires macOS");
#else
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Native caption test requires Cocoa");
        ThemeSession session(true);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        const auto baseline = nativeWindowAppearance(session.window).value("buttonFrames");
        const auto aligned = [&] {
            return nativeWindowAppearance(session.window).value("buttonFrames") == baseline;
        };
        int displaced = 0;
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const bool zoomed : {false, true}) {
                session.shell.resetZoom();
                if (zoomed)
                    for (int i = 0; i < 5; ++i)
                        session.shell.zoomIn();
                QTRY_VERIFY(aligned());
                for (int step = 0; step < 40; ++step) {
                    session.window->resize(1100 + (step % 10) * 10, 650 + (step % 10) * 8);
                    if (!aligned()) {
                        ++displaced;
                        if (displaced == 1)
                            qInfo() << "Immediate resize caption"
                                    << nativeWindowAppearance(session.window).value("buttonFrames");
                    }
                    QTest::qWait(16);
                }
            }
        }
        qInfo() << "Resize samples displaced" << displaced << "/ 160";
        QCOMPARE(displaced, 0);
#endif
    }
    void independentPanelBackgroundsClipAndRelease()
    {
        ThemeSession session;
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
            QSKIP("Panel corner pixels require native RHI");
        session.theme.setMotionEnabled(false);
        session.window->resize(1100, 800);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const qreal scale : {1., 1.25}) {
                session.shell.resetZoom();
                for (int step = 0; step < qRound((scale - 1) * 20); ++step)
                    session.shell.zoomIn();
                QCOMPARE(session.shell.uiScale(), scale);
                for (const bool frost : {false, true}) {
                    session.theme.setFloatingFrosted(frost);
                    for (const auto *name : {"settingsDialogOwner", "builtinThemeSettingsOwner"}) {
                        QObject *owner = nullptr;
                        const auto findOwner = [&](auto &&self, QQuickItem *item) -> QObject * {
                            if (auto *found = item->findChild<QObject *>(name))
                                return found;
                            for (auto *child : item->childItems())
                                if (auto *found = self(self, child))
                                    return found;
                            return nullptr;
                        };
                        QTRY_VERIFY2((owner = findOwner(findOwner, session.window->contentItem())),
                                     name);
                        QVERIFY(!owner->property("item").value<QObject *>());
                        // The production owner rejects opens while its route
                        // host is still being presented; wait before invoking.
                        QTRY_VERIFY(owner->property("available").toBool());
                        QVERIFY(QMetaObject::invokeMethod(
                            owner, "open",
                            Q_ARG(QVariant, (QByteArray(name) == "builtinThemeSettingsOwner"
                                                 ? QVariantMap{{"themeKey", "echo"}}
                                                 : QVariantMap{}))));
                        QPointer<QObject> popup;
                        QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
                        QTRY_VERIFY(popup->property("opened").toBool());
                        QPointer<QQuickItem> mask;
                        if (QByteArray(name) == "settingsDialogOwner") {
                            QVERIFY(!visual(
                                popup->property("contentItem").value<QQuickItem *>()->parentItem(),
                                "popupContentRoundedMask"));
                            QVERIFY(!visual(
                                popup->property("contentItem").value<QQuickItem *>()->parentItem(),
                                "popupContentCapture"));
                        } else {
                            QTRY_VERIFY((mask = visual(popup->property("contentItem")
                                                           .value<QQuickItem *>()
                                                           ->parentItem(),
                                                       "popupContentRoundedMask")));
                        }
                        auto *surface = popup->property("background").value<QQuickItem *>();
                        auto *content = popup->property("contentItem").value<QQuickItem *>();
                        QVERIFY(surface && content);
                        QCOMPARE(QQmlProperty(surface, "border.width").read().toReal(), 0.);
                        QCOMPARE(surface->property("frosted").toBool(), frost);
                        if (frost)
                            QTRY_VERIFY(surface->findChild<QQuickItem *>("floatingBackdropBlur"));
                        for (auto *item : content->findChildren<QQuickItem *>()) {
                            if (item->metaObject()->indexOfProperty("contentY") >= 0)
                                item->setProperty(
                                    "contentY", qMax(0., item->property("contentHeight").toReal() -
                                                             item->height()));
                        }
                        QTest::qWait(100);
                        const auto filled = session.window->grabWindow();
                        content->setOpacity(0);
                        QTest::qWait(70);
                        const auto empty = session.window->grabWindow();
                        content->setOpacity(1);
                        QVERIFY(!filled.isNull() && !empty.isNull());
                        for (const auto p : {QPointF(1, 1), QPointF(surface->width() - 2, 1),
                                             QPointF(1, surface->height() - 2),
                                             QPointF(surface->width() - 2, surface->height() - 2),
                                             QPointF(.1, surface->height() / 2)}) {
                            const auto scene = surface->mapToScene(p) * filled.devicePixelRatio();
                            const auto a = filled.pixelColor(qFloor(scene.x()), qFloor(scene.y()));
                            const auto b = empty.pixelColor(qFloor(scene.x()), qFloor(scene.y()));
                            QVERIFY2(qAbs(a.red() - b.red()) < 4 &&
                                         qAbs(a.green() - b.green()) < 4 &&
                                         qAbs(a.blue() - b.blue()) < 4,
                                     qPrintable(QString("%1 content covers corner/border at %2,%3")
                                                    .arg(name)
                                                    .arg(p.x())
                                                    .arg(p.y())));
                        }
                        const auto captures = qEnvironmentVariable("ECHO_PANEL_CAPTURES");
                        if (!captures.isEmpty()) {
                            QDir().mkpath(captures);
                            QVERIFY(filled.save(captures + QString("/%1-%2-%3-%4.png")
                                                               .arg(name)
                                                               .arg(int(mode))
                                                               .arg(scale)
                                                               .arg(frost)));
                        }
                        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                        QTRY_VERIFY(popup.isNull() && mask.isNull());
                    }
                }
            }
        }
    }
    void statelessControlSingletonsAreOwnedByEachEngine()
    {
        QPointer<EchoColorValue> color;
        QPointer<EchoPageScrollMetrics> metrics;
        {
            QQmlEngine first, second;
            color =
                first.singletonInstance<EchoColorValue *>("EchoMusic.Controls", "EchoColorValue");
            metrics = first.singletonInstance<EchoPageScrollMetrics *>("EchoMusic.Controls",
                                                                       "EchoPageScrollMetrics");
            QVERIFY(color);
            QVERIFY(metrics);
            QCOMPARE(color->parent(), &first);
            QCOMPARE(metrics->parent(), &first);
            QCOMPARE(
                first.singletonInstance<EchoColorValue *>("EchoMusic.Controls", "EchoColorValue"),
                color.data());
            auto *otherColor =
                second.singletonInstance<EchoColorValue *>("EchoMusic.Controls", "EchoColorValue");
            auto *otherMetrics = second.singletonInstance<EchoPageScrollMetrics *>(
                "EchoMusic.Controls", "EchoPageScrollMetrics");
            QVERIFY(otherColor && otherColor != color);
            QVERIFY(otherMetrics && otherMetrics != metrics);
            QCOMPARE(otherColor->parent(), &second);
            QCOMPARE(otherMetrics->parent(), &second);
            QCOMPARE(color->normalize("#abc"), QString("#aabbcc"));
            QVERIFY(metrics->wheelStep() > 0);
        }
        QVERIFY(color.isNull());
        QVERIFY(metrics.isNull());
    }
    void engineBindingsAreIsolatedAndBorrowTheStore()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore firstSettings(directory.filePath("first.ini"));
        EchoMusic::SettingsStore secondSettings(directory.filePath("second.ini"));
        ThemeStore first(firstSettings), second(secondSettings);
        QPointer<ThemeStore> retained(&first);
        {
            QQmlEngine firstEngine, secondEngine;
            first.attachToEngine(firstEngine);
            first.attachToEngine(firstEngine); // Idempotent, before or after singleton use.
            second.attachToEngine(secondEngine);
            QCOMPARE(firstEngine.singletonInstance<ThemeStore *>("EchoMusic.Theme", "ThemeStore"),
                     &first);
            QCOMPARE(secondEngine.singletonInstance<ThemeStore *>("EchoMusic.Theme", "ThemeStore"),
                     &second);
            first.setMode(ThemeStore::Dark);
            second.setMode(ThemeStore::Light);
            QVERIFY(first.dark());
            QVERIFY(!second.dark());
            first.attachToEngine(firstEngine);
        }
        QVERIFY(retained); // Engine teardown never destroys application preferences.
    }
    void missingOrExpiredEngineBindingFailsClosed()
    {
        QQmlEngine engine;
        QVERIFY(!ThemeStore::create(&engine, &engine));
        QVERIFY(engine.hasError());
        QVERIFY(engine.catchError().toString().contains("attached before loading QML"));
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("theme.ini"));
        {
            ThemeStore store(settings);
            store.attachToEngine(engine);
        }
        QVERIFY(!ThemeStore::create(&engine, &engine));
        QVERIFY(engine.hasError());
        engine.catchError();
    }
    void managedImagesNormalizeAndCropWithoutTrustingExtensions()
    {
        QTemporaryDir directory;
        QImage image(3000, 1000, QImage::Format_RGB32);
        image.fill(Qt::red);
        QPainter painter(&image);
        painter.fillRect(QRect(1500, 0, 1500, 1000), Qt::blue);
        painter.end();
        const auto source = directory.filePath("image.dat");
        QVERIFY(image.save(source, "PNG"));
        const auto result = ThemeImageStore::importImage(source, directory.filePath("managed"));
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(ThemeImageStore::validId(result.id));
        QCOMPARE(result.size.width(), 2560);
        QVERIFY(result.size.height() <= 2560);
        QCOMPARE(ThemeImageStore::sample(directory.filePath("managed"), result.id,
                                         QRectF(0, 0, 1200, 800)),
                 QColor(Qt::red));
        QCOMPARE(ThemeImageStore::sample(directory.filePath("managed"), result.id,
                                         QRectF(1400, 0, 1160, 800)),
                 QColor(Qt::blue));
        QFile invalid(directory.filePath("fake.png"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("not an image");
        invalid.close();
        QVERIFY(!ThemeImageStore::importImage(invalid.fileName(), directory.filePath("managed"))
                     .error.isEmpty());
        QVERIFY(!ThemeImageStore::validId("../../image.png"));
    }
    void largePngDoesNotRaiseTheGuiDecoderAllocationLimit()
    {
        QTemporaryDir directory;
        const auto allocation = QImageReader::allocationLimit();
        QImage image(8192, 6144, QImage::Format_RGB32);
        image.fill(QColor("#3a70aa"));
        const auto source = directory.filePath("large.png");
        QVERIFY(image.save(source));
        image = {}; // The caller must not retain the huge original during import.
        const auto result = ThemeImageStore::importImage(source, directory.filePath("managed"));
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.size, QSize(2560, 1920));
        QCOMPARE(result.sample, QColor("#3a70aa"));
        QCOMPARE(QImageReader::allocationLimit(), allocation);
        QCOMPARE(QDir(directory.filePath("managed"))
                     .entryList({".import-*"}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot)
                     .size(),
                 0);
    }
    void backgroundPreviewDoesNotPersistAndLateImportCannotReviveIt()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("preferences.ini"));
        const auto imageDirectory = directory.filePath("images");
        ThemeStore theme(preferences, nullptr, imageDirectory);
        theme.selectSolid(QColor("#abcdef"));
        QImage image(300, 200, QImage::Format_RGB32);
        image.fill(QColor("#3a70aa"));
        const auto file = directory.filePath("source.png");
        QVERIFY(image.save(file));
        theme.importBackground(QUrl::fromLocalFile(file));
        QTRY_VERIFY(!theme.imageImporting());
        QVERIFY(theme.imageError().isEmpty());
        QVERIFY(theme.backgroundPreview());
        QCOMPARE(theme.themeKey(), QString("custom"));
        theme.setBackgroundCrop(QRectF(25, 30, 100, 120));
        theme.setBackgroundText(QColor(Qt::black));
        theme.setTransparency(42);
        theme.setWindowFrosted(true);
        theme.setPanelOpacity(29); // General preferences persist independently.
        {
            ThemeStore reopened(preferences, nullptr, imageDirectory);
            QCOMPARE(reopened.themeKey(), QString("solid"));
            QCOMPARE(reopened.seedColor(), QColor("#abcdef"));
            QCOMPARE(reopened.panelOpacity(), 50);
            QCOMPARE(reopened.transparency(), 0);
            QVERIFY(!reopened.windowFrosted());
            QCOMPARE(reopened.builtinProfile("custom").value("panelOpacity").toInt(), 29);
            QVERIFY(reopened.backgroundImage().isEmpty());
        }
        const auto floatingText = theme.floatingText();
        theme.setBackgroundText(QColor("#ff0000"));
        QCOMPARE(theme.floatingText(), floatingText);
        const auto beforeCrop = theme.backgroundCrop();
        theme.setBackgroundCrop(QRectF(-5, 0, 100, 100));
        QCOMPARE(theme.backgroundCrop(), beforeCrop);
        QVERIFY(theme.applyBackground());
        QVERIFY(!theme.backgroundPreview());
        const auto retained = theme.backgroundImage();
        {
            ThemeStore reopened(preferences, nullptr, imageDirectory);
            QCOMPARE(reopened.themeKey(), QString("custom"));
            QCOMPARE(reopened.backgroundImage(), retained);
            QCOMPARE(reopened.transparency(), 42);
            QVERIFY(reopened.windowFrosted());
            QCOMPARE(reopened.backgroundCrop(), beforeCrop);
            QCOMPARE(reopened.backgroundText(), QColor("#ff0000"));
        }
        theme.selectEcho();
        theme.previewBackground();
        QVERIFY(theme.backgroundPreview());
        theme.setBackgroundShade(70);
        theme.cancelBackground(true);
        QCOMPARE(theme.backgroundShade(), 0);
        QCOMPARE(theme.transparency(), 42);
        QVERIFY(theme.windowFrosted());
        QCOMPARE(theme.themeKey(), QString("custom"));
        QVERIFY(theme.backgroundPreview());
        theme.endBackgroundPreview();
        QCOMPARE(theme.themeKey(), QString("echo"));
        theme.importBackground(QUrl::fromLocalFile(file));
        theme.endBackgroundPreview();
        QTest::qWait(200);
        QCOMPARE(theme.themeKey(), QString("echo"));
        QVERIFY(!theme.imageImporting());
        QCOMPARE(theme.backgroundImage(), retained);
        QVERIFY(QFile::exists(retained.toLocalFile()));
    }
    void savedInactiveBackgroundSamplesOnlyWhenSelected()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        const auto images = directory.filePath("images");
        QImage artwork(128, 64, QImage::Format_RGB32);
        artwork.fill(Qt::white);
        QPainter painter(&artwork);
        painter.fillRect(64, 0, 64, 64, Qt::black);
        painter.end();
        const auto path = directory.filePath("source.png");
        QVERIFY(artwork.save(path));
        {
            ThemeStore seed(preferences, nullptr, images);
            seed.importBackground(QUrl::fromLocalFile(path));
            QTRY_VERIFY(!seed.imageImporting());
            seed.setBackgroundCrop(QRectF(0, 0, 64, 64));
            QTRY_COMPARE(ThemeStoreTestAccess::sample(seed), QColor(Qt::white));
            QVERIFY(seed.applyBackground());
            seed.selectEcho();
        }
        ThemeStore restored(preferences, nullptr, images);
        QCOMPARE(restored.themeKey(), QString("echo"));
        QTest::qWait(250);
        QVERIFY(!ThemeStoreTestAccess::sample(restored).isValid());
        QVERIFY(!ThemeStoreTestAccess::pending(restored));
        QVERIFY(!ThemeStoreTestAccess::sampling(restored));
        restored.previewBackground();
        QTRY_COMPARE(ThemeStoreTestAccess::sample(restored), QColor(Qt::white));
        restored.setBackgroundCrop(QRectF(64, 0, 64, 64));
        QTRY_COMPARE(ThemeStoreTestAccess::sample(restored), QColor(Qt::black));
        restored.endBackgroundPreview();
        QCOMPARE(restored.themeKey(), QString("echo"));
        QTest::qWait(250);
        QVERIFY(!ThemeStoreTestAccess::pending(restored));
        restored.previewBackground();
        QTRY_COMPARE(ThemeStoreTestAccess::sample(restored), QColor(Qt::white));
    }
    void inactiveMissingBackgroundReportsOnlyOnPreview()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        const auto images = directory.filePath("images");
        QImage artwork(128, 64, QImage::Format_RGB32);
        artwork.fill(Qt::white);
        const auto path = directory.filePath("source.png");
        QVERIFY(artwork.save(path));
        QString stored;
        {
            ThemeStore seed(preferences, nullptr, images);
            seed.importBackground(QUrl::fromLocalFile(path));
            QTRY_VERIFY(!seed.imageImporting());
            QVERIFY(seed.applyBackground());
            stored = seed.backgroundImage().toLocalFile();
            seed.selectEcho();
        }
        QVERIFY(QFile::remove(stored));
        ThemeStore restored(preferences, nullptr, images);
        QSignalSpy unavailable(&restored, &ThemeStore::backgroundUnavailable);
        QTest::qWait(250);
        QCOMPARE(unavailable.size(), 0);
        QVERIFY(restored.imageError().isEmpty());
        restored.previewBackground();
        QTRY_COMPARE(unavailable.size(), 1);
        QVERIFY(!restored.imageError().isEmpty());
        QTest::qWait(250);
        QCOMPARE(unavailable.size(), 1);
    }
    void retiredBackgroundSampleDoesNotRestartAfterShutdown()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        ThemeStore theme(preferences, nullptr, directory.filePath("images"));
        QImage artwork(128, 64, QImage::Format_RGB32);
        artwork.fill(Qt::red);
        const auto path = directory.filePath("source.png");
        QVERIFY(artwork.save(path));
        theme.importBackground(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!theme.imageImporting());
        QSemaphore entered, release;
        ThemeStoreTestAccess::holdWorker(theme, entered, release);
        const auto unblock = qScopeGuard([&] {
            release.release();
            ThemeStoreTestAccess::waitForWorker(theme);
        });
        QVERIFY(entered.tryAcquire(1, 1000));
        theme.setBackgroundCrop(QRectF(0, 0, 64, 64));
        QTRY_VERIFY(ThemeStoreTestAccess::sampling(theme));
        theme.setBackgroundCrop(QRectF(64, 0, 64, 64));
        theme.cancelImageWorkForShutdown();
        release.release();
        QTRY_VERIFY(!ThemeStoreTestAccess::sampling(theme));
        QTest::qWait(250);
        QVERIFY(!ThemeStoreTestAccess::pending(theme));
    }
    void unselectedBackgroundRetiresDecodedPixelsAndCanBeReselected()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        ThemeStore theme(preferences, nullptr, directory.filePath("images"));
        QImage artwork(300, 200, QImage::Format_RGB32);
        artwork.fill(QColor("#3a70aa"));
        const auto path = directory.filePath("source.png");
        QVERIFY(artwork.save(path));
        theme.importBackground(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!theme.imageImporting());
        QVERIFY2(theme.imageError().isEmpty(), qPrintable(theme.imageError()));
        QVERIFY(theme.applyBackground());
        const auto stored = theme.backgroundImage();
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
ThemeBackground { width: 320; height: 240 }
)",
                          QUrl());
        QScopedPointer<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *image = object->findChild<QQuickItem *>("themeBackgroundImage");
        QVERIFY(image);
        QTRY_COMPARE(image->property("status").toInt(), 1);
        QCOMPARE(image->property("source").toUrl(), stored);
        QVERIFY(Test::registerGlassTheme(theme.extensions(), directory));
        QVERIFY(theme.extensions()->chooseTheme(Test::glassThemeKey));
        QTRY_COMPARE(image->property("status").toInt(), 0);
        theme.previewBackground();
        QVERIFY(!theme.liquidGlass());
        QTRY_COMPARE(image->property("status").toInt(), 1);
        theme.endBackgroundPreview();
        QVERIFY(theme.liquidGlass());
        QTRY_COMPARE(image->property("status").toInt(), 0);
        theme.previewBackground();
        QVERIFY(theme.applyBackground());
        QVERIFY(theme.extensions()->selectedTheme().isEmpty());
        QTRY_COMPARE(image->property("status").toInt(), 1);
        for (int cycle = 0; cycle < 3; ++cycle) {
            theme.selectEcho();
            QCOMPARE(theme.backgroundImage(), stored);
            QTRY_COMPARE(image->property("status").toInt(), 0);
            QVERIFY(image->property("source").toUrl().isEmpty());
            theme.previewBackground();
            QTRY_COMPARE(image->property("status").toInt(), 1);
            QCOMPARE(image->property("source").toUrl(), stored);
            QVERIFY(theme.applyBackground());
        }
        theme.selectSolid(QColor("#abcdef"));
        QTRY_COMPARE(image->property("status").toInt(), 0);
        QCOMPARE(theme.backgroundImage(), stored);
        QVERIFY(QFile::exists(stored.toLocalFile()));
        QCOMPARE(warnings.size(), 0);
    }
    void backgroundResizePreservesImageProportions_data()
    {
        QTest::addColumn<QRectF>("crop");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("zoom");
        for (bool dark : {false, true})
            for (qreal zoom : {1.0, 1.25})
                for (const auto &kind : {QString("automatic"), QString("whole"),
                                         QString("landscape"), QString("portrait")}) {
                    const auto crop = kind == "whole"       ? QRectF(0, 0, 360, 240)
                                      : kind == "landscape" ? QRectF(60, 40, 240, 160)
                                      : kind == "portrait"  ? QRectF(120, 20, 120, 200)
                                                            : QRectF();
                    QTest::newRow(qPrintable(QString("%1-%2-%3").arg(kind).arg(dark).arg(zoom)))
                        << crop << dark << zoom;
                }
    }
    void backgroundResizePreservesImageProportions()
    {
        QFETCH(QRectF, crop);
        QFETCH(bool, dark);
        QFETCH(qreal, zoom);
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        ThemeStore theme(preferences, nullptr, directory.filePath("images"));
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setCoverAtmosphere(false);
        QImage source(360, 240, QImage::Format_RGB32);
        source.fill(Qt::magenta);
        const QColor surface("#305070");
        QPainter painter(&source);
        painter.fillRect(crop.isEmpty() ? QRectF(source.rect()) : crop, surface);
        painter.fillRect(QRect(160, 100, 40, 40), Qt::red);
        painter.end();
        const auto path = directory.filePath("proportions.png");
        QVERIFY(source.save(path));
        theme.importBackground(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!theme.imageImporting());
        QVERIFY2(theme.imageError().isEmpty(), qPrintable(theme.imageError()));
        if (!crop.isEmpty())
            theme.setBackgroundCrop(crop);
        QVERIFY(theme.applyBackground());
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
Window {
    id: window
    property real zoom: 1
    width: 360; height: 240
    visible: true
    Item {
        width: window.width / window.zoom
        height: window.height / window.zoom
        scale: window.zoom
        transformOrigin: Item.TopLeft
        ThemeBackground { anchors.fill: parent }
    }
}
)",
                          QUrl());
        QScopedPointer<QObject> object(component.createWithInitialProperties({{"zoom", zoom}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.data());
        QVERIFY(window);
        auto *image = visual(window->contentItem(), "themeBackgroundImage");
        QVERIFY(image);
        QTRY_COMPARE(image->property("status").toInt(), 1);
        for (const auto size :
             {QSize(360, 240), QSize(480, 240), QSize(240, 480), QSize(360, 240)}) {
            window->resize(size);
            render(window);
            const auto pixels = window->grabWindow();
            QVERIFY(!pixels.isNull());
            QCOMPARE(pixels.size(), size * window->devicePixelRatio());
            const auto red = [](const QColor &color) {
                return color.red() > 220 && color.green() < 30 && color.blue() < 30;
            };
            int horizontal = 0, vertical = 0;
            for (int x = 0; x < pixels.width(); ++x)
                horizontal += red(pixels.pixelColor(x, pixels.height() / 2));
            for (int y = 0; y < pixels.height(); ++y)
                vertical += red(pixels.pixelColor(pixels.width() / 2, y));
            QVERIFY(horizontal > 20 && vertical > 20);
            QVERIFY2(qAbs(horizontal - vertical) <= 2,
                     qPrintable(QString("%1x%2: square rendered as %3x%4")
                                    .arg(size.width())
                                    .arg(size.height())
                                    .arg(horizontal)
                                    .arg(vertical)));
            // The image fills every corner without exposing pixels outside the
            // user's selection, even when the window has a different aspect.
            for (const auto point :
                 {QPoint(8, 8), QPoint(pixels.width() - 9, 8), QPoint(8, pixels.height() - 9),
                  QPoint(pixels.width() - 9, pixels.height() - 9)})
                QCOMPARE(pixels.pixelColor(point), surface);
            const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                QVERIFY(pixels.save(captures + QString("/background-%1-%2x%3.png")
                                                   .arg(QTest::currentDataTag())
                                                   .arg(size.width())
                                                   .arg(size.height())));
            }
            QCOMPARE(theme.backgroundCrop(), crop);
        }
        QCOMPARE(warnings.size(), 0);
    }
    void managedImagesConvertTaggedColorAndPruneOnlyUnappliedAssets()
    {
        QTemporaryDir directory;
        const auto managed = directory.filePath("managed");
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(QColor("#ba6030"));
        image.setColorSpace(QColorSpace::DisplayP3);
        const auto expected = image.convertedToColorSpace(QColorSpace::SRgb).pixelColor(0, 0);
        const auto source = directory.filePath("tagged.png");
        QVERIFY(image.save(source));
        const auto normalized = ThemeImageStore::importImage(source, managed);
        QVERIFY2(normalized.error.isEmpty(), qPrintable(normalized.error));
        QCOMPARE(normalized.sample, expected);
        EchoMusic::SettingsStore preferences(directory.filePath("preferences.ini"));
        {
            ThemeStore theme(preferences, nullptr, managed);
            theme.importBackground(QUrl::fromLocalFile(source));
            QTRY_VERIFY(!theme.imageImporting());
            QVERIFY(theme.applyBackground());
        }
        const auto retained = QDir(managed).filePath(normalized.id);
        const auto orphan = QDir(managed).filePath(QString(64, 'a') + ".png");
        const auto staging = QDir(managed).filePath(".import-crash");
        QVERIFY(QDir().mkpath(staging));
        QFile pending(QDir(staging).filePath("partial"));
        QVERIFY(pending.open(QIODevice::WriteOnly));
        pending.write("incomplete");
        pending.close();
        QFile extra(orphan);
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.write("unapplied");
        extra.close();
        ThemeStore reopened(preferences, nullptr, managed);
        reopened.pruneImageAssets();
        QTRY_VERIFY(!QFile::exists(orphan));
        QTRY_VERIFY(!QDir(staging).exists());
        QVERIFY(QFile::exists(retained));
        QSignalSpy unavailable(&reopened, &ThemeStore::backgroundUnavailable);
        QVERIFY(QFile::remove(retained));
        // A crop change schedules a new authoritative sample; stale completions
        // from the earlier asset must not change the restored theme.
        reopened.setBackgroundCrop(QRectF(0, 0, 100, 100));
        QTRY_COMPARE(unavailable.count(), 1);
        QVERIFY(!reopened.imageError().isEmpty());
        reopened.reportBackgroundUnavailable(QUrl::fromLocalFile(source));
        reopened.reportBackgroundUnavailable(reopened.backgroundImage());
        QCOMPARE(unavailable.count(), 1);
    }
    void compositorUpdatesCoalesceAndDetachCancels()
    {
#ifdef Q_OS_WIN
        QSKIP("The controlled hyprctl process fixture requires Unix executable scripts");
#endif
        QTemporaryDir directory;
        const auto program = directory.filePath("hyprctl");
        QFile executable(program);
        QVERIFY(executable.open(QIODevice::WriteOnly));
        executable.write(R"(#!/usr/bin/env python3
import json, os, sys, time
from pathlib import Path
with Path(__file__).with_suffix('.log').open('a') as log:
    log.write(json.dumps(sys.argv[1:]) + '\n')
if sys.argv[1] == 'clients':
    print('compositor diagnostic', file=sys.stderr)
    time.sleep(.1)
    print(json.dumps([{'pid': os.getppid(), 'address': '0xbeef', 'title': 'Test'}]))
elif sys.argv[1] == 'dispatch':
    sys.exit(1)
)");
        executable.close();
        QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto originalPath = qgetenv("PATH");
        const auto restorePath = qScopeGuard([originalPath] { qputenv("PATH", originalPath); });
        qputenv("PATH",
                directory.path().toUtf8() + QDir::listSeparator().toLatin1() + originalPath);
        QQuickWindow window;
        window.setTitle("Test");
        HyprlandWindowBackdrop compositor;
        compositor.attach(&window);
        QSignalSpy completed(&compositor, &HyprlandWindowBackdrop::completed);
        compositor.apply(true);
        compositor.apply(false);
        QTRY_COMPARE(completed.size(), 2);
        for (const auto &entry : completed)
            QVERIFY(entry.first().toString().isEmpty());
        QFile log(directory.filePath("hyprctl.log"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        const auto calls = log.readAll().trimmed().split('\n');
        QCOMPARE(calls.size(), 6); // Each registered client, once per latest state.
        QCOMPARE(QJsonDocument::fromJson(calls[2]).array(),
                 QJsonArray({"setprop", "address:0xbeef", "noblur", "0"}));
        QCOMPARE(QJsonDocument::fromJson(calls[5]).array(),
                 QJsonArray({"setprop", "address:0xbeef", "noblur", "1"}));
        compositor.apply(true);
        compositor.attach(nullptr);
        QTest::qWait(200);
        QCOMPARE(completed.size(), 2);
    }
    void compositorAddressDoesNotTouchAnotherWindow()
    {
        const QByteArray clients =
            R"([{"pid":42,"address":"0xabc","title":"Main"},{"pid":42,"address":"0xdef","title":"Plugin"},{"pid":9,"address":"0x123","title":"Main"}])";
        QCOMPARE(HyprlandWindowBackdrop::windowAddress(clients, 42, "Main"), QString("0xabc"));
        QCOMPARE(HyprlandWindowBackdrop::windowAddress(clients, 42, "Plugin"), QString("0xdef"));
        QVERIFY(HyprlandWindowBackdrop::windowAddress(clients, 42, "Other").isEmpty());
        QVERIFY(HyprlandWindowBackdrop::windowAddress("{}", 42, "Main").isEmpty());
        QVERIFY(HyprlandWindowBackdrop::windowAddress(
                    R"([{"pid":42,"address":"0xabc;exec","title":"Main"}])", 42, "Main")
                    .isEmpty());
        QCOMPARE(HyprlandWindowBackdrop::windowAddress(clients, 9, "Other"), QString("0x123"));
    }
    void nativeCaptionKeepsSystemDefaultButtons()
    {
#ifndef Q_OS_MACOS
        QSKIP("AppKit caption positioning requires macOS");
#else
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Native caption test requires Cocoa");
        ThemeSession session;
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        const auto baseline = nativeWindowAppearance(session.window);
        const auto systemFrames = nativeSystemCaptionFrames(session.window);
        QCOMPARE(systemFrames.size(), 3);
        qInfo() << "System caption reference (points):" << systemFrames;
        const auto handle = session.window->winId();
        const auto verify = [&] {
            const auto current = nativeWindowAppearance(session.window);
            if (!current.value("titlebarTransparent").toBool() ||
                !current.value("fullSizeContentView").toBool())
                return false;
            const auto frames = current.value("buttonFrames").toList();
            if (frames != systemFrames)
                return false;
            return current.value("nativeWindow") == baseline.value("nativeWindow") &&
                   current.value("buttonIdentities") == baseline.value("buttonIdentities") &&
                   current.value("buttonTargets") == baseline.value("buttonTargets") &&
                   current.value("buttonActions") == baseline.value("buttonActions");
        };
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const bool zoomed : {false, true}) {
                session.shell.resetZoom();
                if (zoomed)
                    for (int step = 0; step < 5; ++step)
                        session.shell.zoomIn();
                for (int width : {1150, 1280}) {
                    session.window->resize(width, 750);
                    QTRY_VERIFY(verify());
                    QCOMPARE(session.window->winId(), handle);
                }
            }
        }
        session.window->showMaximized();
        QTRY_COMPARE(session.window->visibility(), QWindow::Maximized);
        QTRY_VERIFY(verify());
        session.window->showNormal();
        QTRY_COMPARE(session.window->visibility(), QWindow::Windowed);
        QTRY_VERIFY(verify());
        session.window->showMinimized();
        QTRY_COMPARE(session.window->visibility(), QWindow::Minimized);
        session.window->showNormal();
        QVERIFY(Test::prepareNativeInput(session.window));
        QTRY_VERIFY(verify());
        session.windows.toggleFullscreen();
        QTRY_COMPARE_WITH_TIMEOUT(
            nativeWindowAppearance(session.window).value("fullscreenSettled").toString(),
            QString("full"), 10000);
        QTRY_VERIFY(session.windows.fullscreen());
        session.windows.toggleFullscreen();
        QTRY_COMPARE_WITH_TIMEOUT(
            nativeWindowAppearance(session.window).value("fullscreenSettled").toString(),
            QString("normal"), 10000);
        QVERIFY(!nativeWindowAppearance(session.window).value("nativeFullscreen").toBool());
        QTRY_VERIFY(verify());
        QCOMPARE(session.window->winId(), handle);
#endif
    }
    void toastRepetitionsUseTheSharedBadge()
    {
        ThemeSession session;
        QVERIFY(session.create());
        session.theme.setMotionEnabled(false);
        render(session.window);
        QQmlComponent referenceComponent(&session.engine);
        referenceComponent.setData(
            "import QtQuick\nimport EchoMusic.Controls\nimport EchoMusic.Theme\nEchoBadge { count: "
            "'×12'; colors: Theme.floating }",
            QUrl("qrc:/toast-badge-reference.qml"));
        std::unique_ptr<QObject> reference(referenceComponent.create());
        QVERIFY2(reference, qPrintable(referenceComponent.errorString()));
        const auto capture = qEnvironmentVariable("ECHO_TOAST_CAPTURE_DIR");
        if (!capture.isEmpty())
            QVERIFY(QDir().mkpath(capture));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (bool zoomed : {false, true}) {
                session.shell.resetZoom();
                if (zoomed)
                    for (int step = 0; step < 5; ++step)
                        session.shell.zoomIn();
                for (bool standard : {false, true}) {
                    auto *toasts = session.shellController.toasts();
                    const auto id =
                        toasts->show("歌曲过渡 Transition", ToastService::Info, 0,
                                     standard ? ToastService::Standard : ToastService::Mini);
                    auto *badge = session.item("toastRepetitionBadge");
                    auto *card = session.item("toastCard");
                    QVERIFY(badge && card);
                    QVERIFY(!badge->isVisible());
                    for (int i = 1; i < 12; ++i)
                        QCOMPARE(
                            toasts->show("歌曲过渡 Transition", ToastService::Info, 0,
                                         standard ? ToastService::Standard : ToastService::Mini),
                            id);
                    QTRY_VERIFY(badge->isVisible());
                    QCOMPARE(badge->property("count").toString(), QString("×12"));
                    QCOMPARE(badge->implicitWidth(), reference->property("implicitWidth").toReal());
                    QCOMPARE(badge->implicitHeight(),
                             reference->property("implicitHeight").toReal());
                    QCOMPARE(badge->property("font").value<QFont>(),
                             reference->property("font").value<QFont>());
                    QTRY_VERIFY(qAbs(badge->x() - (card->width() - badge->width() * .65)) < .5);
                    QTRY_VERIFY(qAbs(badge->y() + badge->height() * .28) < .5);
                    auto *viewport = card->parentItem();
                    auto *anchor = viewport->property("anchorItem").value<QQuickItem *>();
                    QVERIFY(anchor);
                    for (int width : {1150, 1250}) {
                        session.window->resize(width, 750);
                        const auto aligned = [&] {
                            const auto rect = anchor->mapRectToItem(viewport->parentItem(),
                                                                    anchor->boundingRect());
                            const auto scale = session.shell.uiScale();
                            return qAbs(viewport->x() + viewport->width() * scale / 2 -
                                        viewport->parentItem()->width() / 2) < .6 &&
                                   qAbs(viewport->y() + viewport->height() * scale -
                                        (rect.y() - 12 * scale)) < .6;
                        };
                        QTRY_VERIFY(aligned());
                        render(session.window);
                    }
                    if (!capture.isEmpty())
                        QVERIFY(session.window->grabWindow().save(capture +
                                                                  QString("/toast-%1-%2-%3.png")
                                                                      .arg(int(mode))
                                                                      .arg(zoomed)
                                                                      .arg(standard)));
                    toasts->dismiss(id);
                    QTRY_VERIFY(!badge->isVisible());
                }
            }
        }
    }
    void snapLayoutAvailability()
    {
        using WindowCaption::supportsSnapLayouts;
        QVERIFY(!supportsSnapLayouts(19045, true, true, false));
        QVERIFY(!supportsSnapLayouts(22000, false, true, false));
        QVERIFY(!supportsSnapLayouts(22621, true, false, false));
        QVERIFY(!supportsSnapLayouts(26100, true, true, true));
        QVERIFY(supportsSnapLayouts(22000, true, true, false));
        WindowBackdrop inactive(false);
        QVERIFY(!inactive.snapLayouts());
    }
    void mainWindowCompositionFlags()
    {
        ThemeSession session;
        QVERIFY(session.create());
        QCOMPARE(session.window->flags(), session.windows.mainWindowFlags());
#ifdef Q_OS_WIN
        QVERIFY(!session.visibleBeforeAttach);
        QVERIFY(session.firstShowReady);
        QVERIFY(session.windows.presentationReady());
        for (int build : {17763, 19045, 22000, 22620, 22621, 26100}) {
            const auto flags = WindowsWindowBackdrop::windowFlags(build);
            // Frameless on every build: the material switch must not change
            // the window presentation, or the persisted geometry ratchets one
            // resize-border ring per restart (see windowFlags).
            QVERIFY(flags.testFlag(Qt::FramelessWindowHint));
            // The Win11 branch keeps the client-extension and caption-painting
            // hints; the Win10 branch predates them.
            QCOMPARE(flags.testFlag(Qt::ExpandedClientAreaHint), build >= 22621);
            QCOMPARE(flags.testFlag(Qt::NoTitleBarBackgroundHint), build >= 22621);
            QCOMPARE(flags.testFlag(Qt::CustomizeWindowHint), build >= 22621);
            QVERIFY(!flags.testFlag(Qt::WindowCloseButtonHint));
        }
#elif defined(Q_OS_MACOS)
        QVERIFY(session.window->flags().testFlag(Qt::ExpandedClientAreaHint));
        QVERIFY(!session.window->flags().testFlag(Qt::CustomizeWindowHint));
#else
        QVERIFY(session.window->flags().testFlag(Qt::FramelessWindowHint));
#endif
    }
    void windowsMainWindowMaterialKeepsNativeFrame()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows 11 22H2+ and native DWM composition");
#else
        if (QGuiApplication::platformName() != "windows" ||
            QOperatingSystemVersion::current().microVersion() < 22621)
            QSKIP("Requires Windows 11 22H2+ and native DWM composition");
        QQuickWindow window;
        auto format = window.format();
        format.setAlphaBufferSize(8);
        window.setFormat(format);
        window.setFlags(WindowBackdrop::mainWindowFlags());
        window.setColor(Qt::transparent);
        window.resize(480, 320);
        const auto handle = reinterpret_cast<HWND>(window.winId());
        // Only the attached alpha D3D main HWND opts out of redirection.
        const bool expectedNoRedirection =
            window.rendererInterface()->graphicsApi() == QSGRendererInterface::Direct3D11 ||
            window.rendererInterface()->graphicsApi() == QSGRendererInterface::Direct3D12;
        WindowsWindowBackdrop backdrop;
        backdrop.attach(&window);
        window.show();
        QVERIFY(Test::prepareNativeInput(&window));
        QVERIFY(backdrop.supported());
        QVERIFY(backdrop.diagnostics().value("subclassInstalled").toBool());
        QCOMPARE(bool(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP),
                 expectedNoRedirection);
        QVERIFY(backdrop.diagnostics().value("requestedAlphaBufferSize").toInt() > 0);
        QWindow raster;
        raster.setSurfaceType(QSurface::RasterSurface);
        const auto rasterHandle = reinterpret_cast<HWND>(raster.winId());
        QVERIFY(!(GetWindowLongPtrW(rasterHandle, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP));
        const auto nonLayered = [&] {
            return !(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_LAYERED);
        };
        const auto hasFrame = [&] {
            return (GetWindowLongPtrW(handle, GWL_STYLE) & WS_THICKFRAME) != 0;
        };
        const auto materialType = [&] {
            int material = 0;
            return SUCCEEDED(DwmGetWindowAttribute(handle, 38, &material, sizeof(material)))
                       ? material
                       : -1;
        };
        QVERIFY(nonLayered());
        QVERIFY(hasFrame());
        const auto hit = [&](int x, int y) {
            RECT bounds{};
            GetWindowRect(handle, &bounds);
            return SendMessageW(handle, WM_NCHITTEST, 0,
                                MAKELPARAM(bounds.left + x, bounds.top + y));
        };
        QCOMPARE(hit(200, 20), LRESULT(HTCLIENT));
        QCOMPARE(hit(200, 150), LRESULT(HTCLIENT));
        QCOMPARE(hit(0, 0), LRESULT(HTTOPLEFT));
        QCOMPARE(hit(0, 150), LRESULT(HTLEFT));
        window.showMaximized();
        QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMaximized));
        QCoreApplication::processEvents();
        QCOMPARE(hit(0, 0), LRESULT(HTCLIENT));
        window.showFullScreen();
        QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowFullScreen));
        // Drain queued style repair: it must not restore the caption bits that
        // Qt deliberately removed for fullscreen or break its state detection.
        QCoreApplication::processEvents();
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
        QVERIFY(!hasFrame());
        QCOMPARE(hit(0, 0), LRESULT(HTCLIENT));
        RECT fullscreenBounds{};
        QVERIFY(GetWindowRect(handle, &fullscreenBounds));
        MONITORINFO monitor{sizeof(MONITORINFO)};
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
        QCOMPARE(fullscreenBounds.left, monitor.rcMonitor.left);
        QCOMPARE(fullscreenBounds.top, monitor.rcMonitor.top);
        QCOMPARE(fullscreenBounds.right, monitor.rcMonitor.right);
        QCOMPARE(fullscreenBounds.bottom, monitor.rcMonitor.bottom);
        window.showNormal();
        QTRY_COMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
        QCoreApplication::processEvents();
        QVERIFY(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION);
        QVERIFY(hasFrame());
        QCOMPARE(hit(0, 0), LRESULT(HTTOPLEFT));
        for (bool dark : {false, true}) {
            for (bool enabled : {true, false, true, false}) {
                QVERIFY2(backdrop.apply(enabled, dark).isEmpty(), "Native material rejected");
                QCoreApplication::processEvents();
                QVERIFY(hasFrame());
                QCOMPARE(reinterpret_cast<HWND>(window.winId()), handle);
                const auto menu = GetSystemMenu(handle, FALSE);
                QVERIFY(menu);
                const auto closeState = GetMenuState(menu, SC_CLOSE, MF_BYCOMMAND);
                QVERIFY(closeState != UINT(-1));
                QVERIFY(!(closeState & (MF_DISABLED | MF_GRAYED)));
            }
        }
        // Plain transparency keeps the desktop visible through the DComp
        // swapchain without a blur material: DWM_BB's blur region renders one
        // static snapshot on this OS, so no material is applied, and the
        // frame is not extended because its glass fill would cover the
        // desktop. The NCCALCSIZE override gives the client the whole window
        // while the theme is translucent: no non-client strip may remain at
        // the edges.
        QVERIFY(backdrop.apply(false, false, 80).isEmpty());
        QCoreApplication::processEvents();
        QVERIFY(hasFrame());
        RECT windowRect{}, clientRect{};
        QVERIFY(GetWindowRect(handle, &windowRect));
        QVERIFY(GetClientRect(handle, &clientRect));
        QCOMPARE(clientRect.right - clientRect.left, windowRect.right - windowRect.left);
        QCOMPARE(clientRect.bottom - clientRect.top, windowRect.bottom - windowRect.top);
        QVERIFY(backdrop.apply(false, false, 0).isEmpty());
        QCoreApplication::processEvents();
        QVERIFY(backdrop.apply(true, true).isEmpty());
        // Qt reinitializes frame/alpha policy on native style changes.
        window.setFlag(Qt::WindowStaysOnTopHint, true);
        QCoreApplication::processEvents();
        window.hide();
        window.show();
        QCoreApplication::processEvents();
        QVERIFY(hasFrame());
        QCOMPARE(reinterpret_cast<HWND>(window.winId()), handle);
        backdrop.attach(nullptr);
        QVERIFY(hasFrame());
        QCOMPARE(bool(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP),
                 expectedNoRedirection);
#endif
    }
    void windowsLegacyAccentPreservesTransparentSurface()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows 10 or Windows 11 21H2 native composition");
#else
        const auto build = QOperatingSystemVersion::current().microVersion();
        if (QGuiApplication::platformName() != "windows" || build >= 22621)
            QSKIP("Requires the legacy Windows Accent path");
        QQuickWindow window;
        auto format = window.format();
        format.setAlphaBufferSize(8);
        window.setFormat(format);
        window.setFlags(WindowBackdrop::mainWindowFlags());
        window.setColor(Qt::transparent);
        window.resize(480, 320);
        WindowsWindowBackdrop backdrop;
        backdrop.attach(&window);
        window.show();
        QVERIFY(Test::prepareNativeInput(&window));
        QVERIFY(backdrop.supported());
        const auto handle = reinterpret_cast<HWND>(window.winId());
        const auto style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        QVERIFY(style & WS_EX_LAYERED);
        QVERIFY(backdrop.diagnostics().value("subclassInstalled").toBool());
        for (bool dark : {false, true}) {
            for (bool enabled : {true, false, true}) {
                QVERIFY(backdrop.apply(enabled, dark).isEmpty());
                QCoreApplication::processEvents();
                const auto state = backdrop.diagnostics();
                qInfo() << "Legacy material diagnostics" << state;
                if (!state.value("accentState").isValid())
                    QSKIP("The system does not expose Accent readback");
                QCOMPARE(state.value("accentState").toInt(), enabled ? 4 : 0);
                QCOMPARE(GetWindowLongPtrW(handle, GWL_EXSTYLE), style);
                QCOMPARE(reinterpret_cast<HWND>(window.winId()), handle);
                QVERIFY(window.requestedFormat().alphaBufferSize() > 0);
            }
            // The Acrylic stays on while the window is dragged: suspending it
            // for the duration of a modal move/size loop made the material
            // visibly disappear for the whole drag.
            SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
            QCOMPARE(backdrop.diagnostics().value("accentState").toInt(), 4);
            SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(backdrop.diagnostics().value("accentState").toInt(), 4);
            SendMessageW(handle, WM_DWMCOMPOSITIONCHANGED, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(backdrop.diagnostics().value("accentState").toInt(), 4);
            QCOMPARE(GetWindowLongPtrW(handle, GWL_EXSTYLE), style);
        }
        backdrop.attach(nullptr);
        QCOMPARE(GetWindowLongPtrW(handle, GWL_EXSTYLE), style);
#endif
    }
    void windowsTaskbarToggleSurvivesEveryBuild()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows native window styles");
#else
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Requires native Windows QPA");
        // The shell only toggles a window from its taskbar button when the
        // native style carries WS_MINIMIZEBOX; a click on a visible window
        // otherwise just activates it. Qt's frameless branch takes the WS_POPUP
        // shortcut and skips every button bit, and only the Win11 flag set
        // carries WindowSystemMenuHint - so the Win10 HWND used to come up as a
        // bare WS_POPUP and could never be minimized from the taskbar.
        const auto flags = WindowBackdrop::mainWindowFlags();
        // The premise the bug rested on, asserted deterministically: Qt only
        // sets WS_MINIMIZEBOX for Qt::WindowMinimizeButtonHint, which the main
        // window flags never carry on any build.
        QVERIFY(!flags.testFlag(Qt::WindowMinimizeButtonHint));
        QQuickWindow window;
        auto format = window.format();
        format.setAlphaBufferSize(8);
        window.setFormat(format);
        window.setFlags(flags);
        window.setColor(Qt::transparent);
        window.resize(480, 320);
        const auto handle = reinterpret_cast<HWND>(window.winId());
        WindowsWindowBackdrop backdrop;
        backdrop.attach(&window);
        window.show();
        QVERIFY(Test::prepareNativeInput(&window));
        QCoreApplication::processEvents();
        const auto minimizeBox = [&] {
            return GetWindowLongPtrW(handle, GWL_STYLE) & WS_MINIMIZEBOX;
        };
        QTRY_VERIFY(minimizeBox());
        // Winuser.h requires WS_SYSMENU alongside the button bits.
        QVERIFY(GetWindowLongPtrW(handle, GWL_STYLE) & WS_SYSMENU);
        // No native caption: the QML one stays the sole painter, so the bits
        // never surface as native buttons (and never bleed through translucency).
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
        // Qt re-derives the native style on state transitions; the policy has to
        // re-assert the bits after each one, or the taskbar toggle regresses
        // silently once the user has maximized or minimized once.
        window.showMaximized();
        QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMaximized));
        QCoreApplication::processEvents();
        QTRY_VERIFY(minimizeBox());
        window.showMinimized();
        QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowMinimized));
        window.showNormal();
        QTRY_COMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
        QCoreApplication::processEvents();
        QTRY_VERIFY(minimizeBox());
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
        // A style wiped behind the policy's back - the shape of the original bug
        // - has to be repaired by the queued repair pass, not only at creation.
        SetWindowLongPtrW(handle, GWL_STYLE,
                          GetWindowLongPtrW(handle, GWL_STYLE) &
                              ~LONG_PTR(WS_SYSMENU | WS_MINIMIZEBOX));
        SendMessageW(handle, WM_THEMECHANGED, 0, 0);
        QTRY_VERIFY(minimizeBox());
        QVERIFY(GetWindowLongPtrW(handle, GWL_STYLE) & WS_SYSMENU);
        // Fullscreen rebuilds the style from scratch and restores it on exit;
        // the bits must be absent there (no taskbar button at all) and back
        // afterwards.
        window.showFullScreen();
        QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowFullScreen));
        QCoreApplication::processEvents();
        QVERIFY(!minimizeBox());
        window.showNormal();
        QTRY_COMPARE(window.windowStates(), Qt::WindowStates(Qt::WindowNoState));
        QCoreApplication::processEvents();
        QTRY_VERIFY(minimizeBox());
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
#endif
    }
    void windowsTaskbarToggleOnLegacyBuildFlags()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows native window styles");
#else
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Requires native Windows QPA");
        // The main window on Windows 10 is created with the legacy flag set -
        // plain frameless, no WindowSystemMenuHint - so Qt's WS_POPUP shortcut
        // leaves the taskbar-toggle bits out entirely. This exercises that
        // exact path on any machine: the policy has to supply them on top of
        // Qt's creation style, which is what the bug fix guarantees.
        QQuickWindow window;
        auto format = window.format();
        format.setAlphaBufferSize(8);
        window.setFormat(format);
        window.setFlags(WindowsWindowBackdrop::windowFlags(19045));
        window.setColor(Qt::transparent);
        window.resize(480, 320);
        const auto handle = reinterpret_cast<HWND>(window.winId());
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_MINIMIZEBOX));
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_SYSMENU));
        WindowsWindowBackdrop backdrop;
        backdrop.attach(&window);
        window.show();
        QVERIFY(Test::prepareNativeInput(&window));
        QCoreApplication::processEvents();
        QVERIFY(GetWindowLongPtrW(handle, GWL_STYLE) & WS_MINIMIZEBOX);
        QVERIFY(GetWindowLongPtrW(handle, GWL_STYLE) & WS_SYSMENU);
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
#endif
    }
    void windowsFullscreenCoversMonitorAcrossNativeTransitions()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows native geometry and state transitions");
#else
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Requires native Windows QPA");
        const bool modern = QOperatingSystemVersion::current().microVersion() >= 22621;
        ThemeSession session;
        QVERIFY(session.create());
        auto &window = *session.window;
        window.resize(1150, 750);
        window.show();
        QVERIFY(Test::prepareNativeInput(&window));
        WindowBackdrop backdrop(true);
        backdrop.attach(&window);
        const auto handle = reinterpret_cast<HWND>(window.winId());
        struct NativeLoopObserver final : QAbstractNativeEventFilter
        {
            HWND handle = nullptr;
            std::atomic_int entries = 0;
            bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
            {
                const auto *event = static_cast<MSG *>(message);
                if (event->hwnd == handle && event->message == WM_ENTERSIZEMOVE)
                    ++entries;
                return false;
            }
        } observer;
        observer.handle = handle;
        qApp->installNativeEventFilter(&observer);
        const auto removeObserver = qScopeGuard([&] { qApp->removeNativeEventFilter(&observer); });
        const auto sendWithoutHangingOnRegression = [&](UINT message, WPARAM wParam,
                                                        LPARAM lParam) {
            const auto before = observer.entries.load();
            // A broken guard must fail the assertion, rather than leave the
            // test blocked forever in user32's modal move/resize loop.
            std::thread escape([&observer, before] {
                Sleep(100);
                if (observer.entries.load() > before) {
                    INPUT input{};
                    input.type = INPUT_KEYBOARD;
                    input.ki.wVk = VK_ESCAPE;
                    SendInput(1, &input, sizeof(INPUT));
                    input.ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(1, &input, sizeof(INPUT));
                }
            });
            const auto join = qScopeGuard([&] { escape.join(); });
            return SendMessageW(handle, message, wParam, lParam);
        };
        const auto normalStyle = GetWindowLongPtrW(handle, GWL_STYLE);
        // Reproduce the native half of Qt's transition before QWindow has
        // published FullScreen. Drain the adapter repair at that exact point.
        const auto nativeFullscreenStyle =
            normalStyle &
            ~LONG_PTR(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_MAXIMIZE);
        SetWindowLongPtrW(handle, GWL_STYLE, nativeFullscreenStyle);
        QCoreApplication::processEvents();
        QVERIFY(!window.windowStates().testFlag(Qt::WindowFullScreen));
        QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION));
        SetWindowLongPtrW(handle, GWL_STYLE, normalStyle);
        QCoreApplication::processEvents();
        const auto coversMonitor = [&] {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            RECT bounds{}, client{};
            POINT origin{};
            if (!GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor) ||
                !GetWindowRect(handle, &bounds) || !GetClientRect(handle, &client) ||
                !ClientToScreen(handle, &origin))
                return false;
            return EqualRect(&bounds, &monitor.rcMonitor) && origin.x == bounds.left &&
                   origin.y == bounds.top && client.right == bounds.right - bounds.left &&
                   client.bottom == bounds.bottom - bounds.top;
        };
        for (bool maximized : {false, true}) {
            window.showNormal();
            QCoreApplication::processEvents();
            const auto normal = window.geometry();
            RECT normalNative{};
            QVERIFY(GetWindowRect(handle, &normalNative));
            if (maximized)
                window.showMaximized();
            window.showFullScreen();
            QTRY_VERIFY(window.windowStates().testFlag(Qt::WindowFullScreen));
            QCoreApplication::processEvents();
            QTRY_VERIFY(coversMonitor());
            QVERIFY(!(GetWindowLongPtrW(handle, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)));
            auto *content = window.property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            QCOMPARE(content->mapRectToScene(content->boundingRect()),
                     QRectF(QPointF(), QSizeF(window.size())));
            RECT fixed{};
            QVERIFY(GetWindowRect(handle, &fixed));
            for (Qt::Edges edges :
                 {Qt::Edges(Qt::LeftEdge), Qt::Edges(Qt::RightEdge), Qt::Edges(Qt::TopEdge),
                  Qt::Edges(Qt::BottomEdge), Qt::LeftEdge | Qt::TopEdge,
                  Qt::RightEdge | Qt::TopEdge, Qt::LeftEdge | Qt::BottomEdge,
                  Qt::RightEdge | Qt::BottomEdge}) {
                auto *resize =
                    session.item("mainWindowResizeHandle-" + QString::number(edges.toInt()));
                QVERIFY(resize && !resize->isVisible());
            }
            for (const auto point :
                 {POINT{fixed.left, fixed.top}, POINT{fixed.right - 1, fixed.top},
                  POINT{fixed.left, fixed.bottom - 1}, POINT{fixed.right - 1, fixed.bottom - 1},
                  POINT{fixed.left, (fixed.top + fixed.bottom) / 2},
                  POINT{fixed.right - 1, (fixed.top + fixed.bottom) / 2},
                  POINT{(fixed.left + fixed.right) / 2, fixed.top},
                  POINT{(fixed.left + fixed.right) / 2, fixed.bottom - 1}})
                QCOMPARE(SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)),
                         LRESULT(HTCLIENT));
            for (WPARAM command :
                 {WPARAM(SC_MOVE), WPARAM(SC_MOVE | HTCAPTION), WPARAM(SC_SIZE | WMSZ_RIGHT)})
                sendWithoutHangingOnRegression(WM_SYSCOMMAND, command, 0);
            for (WPARAM hit :
                 {WPARAM(HTCAPTION), WPARAM(HTLEFT), WPARAM(HTTOPRIGHT), WPARAM(HTBOTTOM)})
                sendWithoutHangingOnRegression(WM_NCLBUTTONDOWN, hit,
                                               MAKELPARAM(fixed.left, fixed.top));
            QCOMPARE(observer.entries.load(), 0);
            for (UINT message : {UINT(WM_MOVING), UINT(WM_SIZING)}) {
                RECT proposed{fixed.left + 40, fixed.top + 30, fixed.right - 20, fixed.bottom - 10};
                QVERIFY(
                    SendMessageW(handle, message, WMSZ_RIGHT, reinterpret_cast<LPARAM>(&proposed)));
                QVERIFY(EqualRect(&proposed, &fixed));
            }
            RECT afterCommands{};
            QVERIFY(GetWindowRect(handle, &afterCommands));
            QVERIFY(EqualRect(&fixed, &afterCommands));
            QVERIFY(window.windowStates().testFlag(Qt::WindowFullScreen));
            window.hide();
            window.show();
            QCoreApplication::processEvents();
            QTRY_VERIFY(coversMonitor());
            window.setWindowStates(Qt::WindowFullScreen | Qt::WindowMinimized);
            QCoreApplication::processEvents();
            QVERIFY(IsIconic(handle));
            window.setWindowStates(Qt::WindowFullScreen);
            QCoreApplication::processEvents();
            QTRY_VERIFY(coversMonitor());
            if (maximized)
                window.showMaximized();
            else
                window.showNormal();
            QCoreApplication::processEvents();
            QCOMPARE(window.windowState(), maximized ? Qt::WindowMaximized : Qt::WindowNoState);
            QCOMPARE(bool(GetWindowLongPtrW(handle, GWL_STYLE) & WS_THICKFRAME), modern);
            if (!maximized) {
                // Qt restores fullscreen from the saved native frame geometry
                // and re-derives DIP by DPR rounding; at fractional scaling the
                // QWindow DIP rect drifts by one (upstream issue #16). The real
                // contract is the native rectangle, verified exactly; the DIP
                // geometry is held to a one-dip tolerance.
                RECT restoredNative{};
                QVERIFY(GetWindowRect(handle, &restoredNative));
                QVERIFY(EqualRect(&normalNative, &restoredNative));
                QVERIFY(qAbs(window.geometry().x() - normal.x()) <= 1);
                QVERIFY(qAbs(window.geometry().y() - normal.y()) <= 1);
                QVERIFY(qAbs(window.geometry().width() - normal.width()) <= 1);
                QVERIFY(qAbs(window.geometry().height() - normal.height()) <= 1);
            }
        }
#endif
    }
    void windowsCustomCaptionKeepsNativeMouseHover()
    {
#ifndef Q_OS_WIN
        QSKIP("Requires Windows native input delivery");
#else
        if (QGuiApplication::platformName() != "windows" ||
            QOperatingSystemVersion::current().microVersion() < 22621)
            QSKIP("Requires Windows 11 22H2+ native input delivery");
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls as C
            import EchoMusic.Controls
            import EchoMusic.Shell
            Window {
                id: host
                width: 480; height: 320; color: "#202020"
                property int captionDoubleClicks: 0
                // Keep the overlay populated like Main.qml's idle ToastViewport.
                Item { parent: C.Overlay.overlay; visible: false }
                EchoWindowDragArea {
                    width: parent.width; height: 60
                    onMoveRequested: host.startSystemMove()
                    onDoubleClickRequested: {
                        host.captionDoubleClicks++;
                        if (host.visibility === Window.Maximized)
                            host.showNormal();
                        else
                            host.showMaximized();
                    }
                }
                EchoIconButton {
                    id: snap
                    objectName: "nativeSnapAction"
                    x: 380; y: 14; width: 34; height: 34; glyph: "square"
                    readonly property Item captionOverlay: C.Overlay.overlay
                    Component.onCompleted: EchoWindowCaption.registerMaximize(snap)
                }
                EchoIconButton {
                    objectName: "nativeHoverAction"
                    x: 180; y: 140; glyph: "play"; text: "Native pointer hint"
                }
                ShellActionDragHandle {
                    objectName: "nativeDragTarget"
                    actionKey: "native-drag-probe"; glyph: "play"
                    x: 70; y: 220; width: 40; height: 40
                }
            }
        )",
                          QUrl());
        QScopedPointer<QObject> owner(component.create());
        QVERIFY2(owner, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(owner.data());
        QVERIFY(window);
        window->setFlags(WindowBackdrop::mainWindowFlags());
        WindowBackdrop backdrop(true);
        backdrop.attach(window);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        auto *button = visual(window->contentItem(), "nativeHoverAction");
        QVERIFY(button);
        const auto handle = reinterpret_cast<HWND>(window->winId());
        const QPoint savedCursor = QCursor::pos();
        const auto cleanup = qScopeGuard([&] {
            INPUT release{};
            release.type = INPUT_MOUSE;
            release.mi.dwFlags = MOUSEEVENTF_LEFTUP;
            SendInput(1, &release, sizeof(INPUT));
            QCursor::setPos(savedCursor);
        });
        const auto nativePoint = [&](QPoint local) {
            RECT rect{};
            GetClientRect(handle, &rect);
            POINT point{MulDiv(local.x(), rect.right, window->width()),
                        MulDiv(local.y(), rect.bottom, window->height())};
            ClientToScreen(handle, &point);
            return point;
        };
        // Use user32 delivery: QTest::mouseClick bypasses WM_NCHITTEST and
        // cannot reproduce Qt's expanded-caption synthetic button sequence.
        const auto empty = nativePoint({80, 80});
        auto *snap = visual(window->contentItem(), "nativeSnapAction");
        QVERIFY(snap);
        auto *overlay = snap->property("captionOverlay").value<QQuickItem *>();
        QVERIFY(overlay && overlay->isVisible());
        const auto snapPoint = nativePoint({397, 31});
        SetCursorPos(empty.x, empty.y);
        QTest::qWait(30);
        QVERIFY(backdrop.snapLayouts());
        QCOMPARE(SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(snapPoint.x, snapPoint.y)),
                 LRESULT(HTMAXBUTTON));
        QSignalSpy snapClicks(snap, SIGNAL(clicked()));
        for (int pass = 0; pass < 2; ++pass) {
            SetCursorPos(snapPoint.x, snapPoint.y);
            QTRY_VERIFY(snap->property("hovered").toBool());
            SendMessageW(handle, WM_MOUSELEAVE, 0, 0);
            QTest::qWait(50);
            QVERIFY(snap->property("hovered").toBool());
            SetCursorPos(empty.x, empty.y);
            QTRY_VERIFY(!snap->property("hovered").toBool());
        }
        QCOMPARE(snapClicks.count(), 0);
        SetCursorPos(empty.x, empty.y);
        for (DWORD action : {DWORD(MOUSEEVENTF_LEFTDOWN), DWORD(MOUSEEVENTF_LEFTUP)}) {
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = action;
            QCOMPARE(SendInput(1, &input, sizeof(INPUT)), UINT(1));
            QTest::qWait(30);
        }
        QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
        QVERIFY(!window->mouseGrabberItem());
        const auto target =
            nativePoint(button->mapToScene(button->boundingRect().center()).toPoint());
        SetCursorPos(target.x, target.y);
        QTRY_VERIFY(button->property("hovered").toBool());
        auto *hint = button->findChild<QObject *>("iconButtonToolTip");
        QVERIFY(hint);
        QTRY_VERIFY(hint->property("popup").value<QObject *>());
        QTRY_VERIFY(hint->property("popup").value<QObject *>()->property("visible").toBool());
        QPointer<QObject> shownHint = hint->property("popup").value<QObject *>();
        QSignalSpy clicks(button, SIGNAL(clicked()));
        // A visible tooltip must not split native down/up delivery, leave the
        // control pressed, or reopen while the same pointer hover continues.
        for (DWORD action : {DWORD(MOUSEEVENTF_LEFTDOWN), DWORD(MOUSEEVENTF_LEFTUP)}) {
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = action;
            QCOMPARE(SendInput(1, &input, sizeof(INPUT)), UINT(1));
            QTest::qWait(30);
        }
        QTRY_COMPARE(clicks.size(), 1);
        QTRY_VERIFY(!button->property("pressed").toBool());
        QVERIFY(!button->property("down").toBool());
        QVERIFY(!window->mouseGrabberItem());
        QTRY_VERIFY(shownHint.isNull());
        QTest::qWait(600);
        QVERIFY(!hint->property("popup").value<QObject *>());
        SetCursorPos(empty.x, empty.y);
        QTRY_VERIFY(!button->property("hovered").toBool());
        // Real held-button motion checks both Quick drag handlers and user32's
        // modal move loop. Release must arrive even while that loop is running.
        const auto startDrag = [](POINT start) {
            return std::thread([start] {
                SetCursorPos(start.x, start.y);
                Sleep(80);
                INPUT input{};
                input.type = INPUT_MOUSE;
                input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
                SendInput(1, &input, sizeof(INPUT));
                Sleep(80);
                for (int step = 1; step <= 6; ++step) {
                    SetCursorPos(start.x + step * 8, start.y + step * 12);
                    Sleep(40);
                }
                input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
                SendInput(1, &input, sizeof(INPUT));
            });
        };
        auto *targetItem = visual(window->contentItem(), "nativeDragTarget");
        QVERIFY(targetItem);
        {
            auto itemDrag = startDrag(nativePoint(targetItem->mapToScene({20, 20}).toPoint()));
            const auto joinItemDrag = qScopeGuard([&] { itemDrag.join(); });
            QQuickItem *ghost = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((ghost = visual(window->contentItem(), "native-drag-probe")) &&
                                         ghost->isVisible(),
                                     5000);
            QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
            QTRY_VERIFY(!ghost->isVisible());
        }
        window->showMaximized();
        QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMaximized));
        QCoreApplication::processEvents();
        auto drag = startDrag(nativePoint({window->width() / 2, 25}));
        const auto joinDrag = qScopeGuard([&] { drag.join(); });
        QTRY_VERIFY_WITH_TIMEOUT(!window->windowStates().testFlag(Qt::WindowMaximized), 5000);
        QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
        QVERIFY(window->width() < window->screen()->geometry().width());
        QCOMPARE(window->property("captionDoubleClicks").toInt(), 0);
#endif
    }
    void nativeWindowMaterialKeepsQtWindowOwnership()
    {
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Cocoa ownership check requires the native macOS backend");
        WindowBackdrop backdrop(true);
        {
            QQuickWindow window;
            window.setColor(Qt::transparent);
            window.setFlags(Qt::Window | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
            window.resize(480, 320);
            window.show();
            QVERIFY(Test::prepareNativeInput(&window));
            backdrop.attach(&window);
            QVERIFY(backdrop.supported());
            const auto nativeView = window.winId();
#ifdef Q_OS_MACOS
            const auto native = nativeWindowAppearance(&window).value("nativeWindow");
#endif
            for (int round = 0; round < 6; ++round) {
                QVERIFY2(backdrop.apply(true, round % 2).isEmpty(), "Native material rejected");
                window.resize(480 + round * 10, 320 + round * 10);
                render(&window);
                QCOMPARE(window.winId(), nativeView);
                QVERIFY(backdrop.apply(false, false).isEmpty());
#ifdef Q_OS_MACOS
                QCOMPARE(nativeWindowAppearance(&window).value("backgroundAlpha").toReal(), 1.0);
                QVERIFY(nativeWindowAppearance(&window).value("shadow").toBool());
                for (int transparency : {80, 99, 100}) {
                    QVERIFY(backdrop.apply(false, round % 2, transparency).isEmpty());
                    const auto appearance = nativeWindowAppearance(&window);
                    QCOMPARE(appearance.value("backgroundAlpha").toReal(), 0.0);
                    QVERIFY(!appearance.value("opaque").toBool());
                    QVERIFY(!appearance.value("shadow").toBool());
                    QVERIFY(appearance.value("closeButton").toBool());
                    QCOMPARE(appearance.value("nativeWindow"), native);
                }
                QVERIFY(backdrop.apply(true, round % 2, 100).isEmpty());
                QCOMPARE(nativeWindowAppearance(&window).value("backgroundAlpha").toReal(), 0.0);
                QVERIFY(nativeWindowAppearance(&window).value("shadow").toBool());
#endif
            }
            qInfo() << "Native material graphics API:" << window.rendererInterface()->graphicsApi();
            QVERIFY(backdrop.apply(true, false).isEmpty());
            backdrop.attach(nullptr);
            QVERIFY(!backdrop.supported());
            QVERIFY(backdrop.apply(false, false).isEmpty());
            QCOMPARE(window.winId(), nativeView);
            backdrop.attach(&window);
            QVERIFY(backdrop.apply(true, true).isEmpty());
            window.close();
        }
        QVERIFY(!backdrop.supported());
        QVERIFY(backdrop.apply(false, false).isEmpty());
    }
    void glassFollowsOnlyTheActiveView()
    {
        ThemeSession session;
        session.theme.attachToEngine(session.engine);
        session.theme.setMotionEnabled(false);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
    id: window
    width: 400; height: 360; visible: true
    property int tab: 0
    Item {
        anchors.fill: parent
        EchoPageState.presentation: EchoRoutePresentation { id: route; objectName: "route" }
        EchoPageScrollContainer {
            id: viewport
            objectName: "viewport"
            width: 400; height: 200
            scrollView: window.tab === 0 ? list : window.tab === 1 ? grid : plain
            ListView {
                id: list
                objectName: "list"
                anchors.fill: parent
                visible: window.tab === 0
                bottomMargin: 19
                displayMarginBeginning: 2
                displayMarginEnd: 3
                model: 50
                delegate: Rectangle { width: 400; height: 40 }
            }
            GridView {
                id: grid
                objectName: "grid"
                anchors.fill: parent
                visible: window.tab === 1
                cellWidth: 100; cellHeight: 40
                model: 80
                delegate: Item { width: 100; height: 40 }
            }
            Flickable {
                id: plain
                objectName: "plain"
                anchors.fill: parent
                visible: window.tab === 2
                contentHeight: 850
            }
        }
        EchoSpinner { objectName: "refresh"; y: 210 }
    }
})",
                          QUrl("qrc:/active-glass-view.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *viewport = visual(window->contentItem(), "viewport");
        auto *list = visual(window->contentItem(), "list");
        auto *grid = visual(window->contentItem(), "grid");
        auto *plain = visual(window->contentItem(), "plain");
        auto *spinner = visual(window->contentItem(), "refresh");
        auto *route = root->findChild<QObject *>("route");
        QVERIFY(viewport && list && grid && plain && spinner && route);
        auto *animation = spinner->findChild<QObject *>("spinnerRotation");
        QVERIFY(animation && !animation->property("running").toBool());
        session.theme.setMotionEnabled(true);
        QTRY_VERIFY(animation->property("running").toBool());
        spinner->setVisible(false);
        QTRY_VERIFY(!animation->property("running").toBool());
        spinner->setVisible(true);
        QTRY_VERIFY(animation->property("running").toBool());
        session.theme.setMotionEnabled(false);
        QTRY_VERIFY(!animation->property("running").toBool());
        const auto current = [route] { return route->property("playerView").value<QObject *>(); };
        QVERIFY(!current());
        list->setProperty("contentY", 230);
        render(window);
        const auto extent = list->property("contentHeight");
        QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
        QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
        render(window);
        QCOMPARE(list->height(), 200.);
        QCOMPARE(list->property("bottomMargin").toDouble(), 19.);
        QCOMPARE(list->property("contentHeight"), extent);
        QCOMPARE(list->property("contentY").toDouble(), 230.);
        if (window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
            QVERIFY(!current());
            QCOMPARE(list->property("displayMarginEnd").toInt(), 3);
            return;
        }
        QTRY_COMPARE(current(), list);
        const auto strip = viewport->property("playerUnderlap").toInt();
        QVERIFY(strip > 0);
        QCOMPARE(list->property("displayMarginEnd").toInt(), strip);
        QVERIFY(list->property("displayMarginBeginning").toInt() > 2);
        QVERIFY(root->setProperty("tab", 1));
        QCOMPARE(list->property("displayMarginBeginning").toInt(), 2);
        QTRY_COMPARE(current(), grid);
        QCOMPARE(list->property("displayMarginEnd").toInt(), 3);
        QCOMPARE(grid->property("displayMarginEnd").toInt(), strip);
        QVERIFY(root->setProperty("tab", 2));
        QTRY_COMPARE(current(), plain);
        QCOMPARE(grid->property("displayMarginEnd").toInt(), 0);
        viewport->setVisible(false);
        QTRY_VERIFY(!current());
        viewport->setVisible(true);
        QTRY_COMPARE(current(), plain);
        session.overrideMaterial("transparency", 25);
        QTRY_VERIFY(!current());
        session.overrideMaterial("transparency", 0);
        QTRY_COMPARE(current(), plain);
        session.theme.selectEcho();
        QTRY_VERIFY(!current());
    }

    void glassControlMotion()
    {
        ThemeSession session;
        session.theme.attachToEngine(session.engine);
        QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
        QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
        session.theme.setMotionEnabled(true);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Controls
Window {
    width: 416; height: 256; visible: true
    color: Theme.shell
    EchoDetailTabs { x: 32; width: 352; labels: ["歌曲", "专辑", "歌手"]; onPicked: i => currentIndex = i }
    EchoTabBar { x: 24; y: 66; width: 368; labels: ["推荐", "收藏", "最近播放"]; onPicked: i => currentIndex = i }
    EchoTextField { x: 24; y: 130; width: 240; placeholderText: "搜索音乐" }
    EchoButton { objectName: "action"; x: 280; y: 130; width: 112; text: "播放全部" }
    EchoSwitch { x: 24; y: 198; checked: true }
    EchoSlider { x: 86; y: 198; width: 244; value: 0.62 }
    EchoCheckBox { x: 356; y: 201; checked: true }
})",
                          QUrl("qrc:/glass-controls.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto item = [window](const QString &name) { return visual(window->contentItem(), name); };
        auto *action = item("action");
        QVERIFY(action && item("detailTabIndicator"));
        const auto box = action->mapRectToScene(action->boundingRect());
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        QSignalSpy clicks(action, SIGNAL(clicked()));
        for (bool dark : {false, true}) {
            session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
            session.theme.setMotionEnabled(false);
            session.theme.selectEcho();
            render(window);
            const auto plain = window->grabWindow();
            QVERIFY(!plain.isNull());
            QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
            render(window);
            // Ordinary buttons, forms, detail tabs and inline segmented controls
            // have identical pixels in both themes. No dormant optical layer.
            QVERIFY(!item("glassButtonSurface") && !item("tabSelectionGlass"));
            QCOMPARE(window->grabWindow(), plain);
            if (!captures.isEmpty() && QDir().mkpath(captures))
                QVERIFY(plain.save(captures + (dark ? "/dark.png" : "/light-controls.png")));
            session.theme.setMotionEnabled(true);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, box.center().toPoint());
            QTRY_VERIFY(action->property("visualScale").toReal() < .99);
            QCOMPARE(action->mapRectToScene(action->boundingRect()), box);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, box.center().toPoint());
            QTRY_COMPARE(action->property("visualScale").toReal(), 1.);
        }
        QCOMPARE(clicks.size(), 2);
        click(window, item("tab-2"));
        QVERIFY(!item("tabSelectionGlass"));
    }

    void glassMaterialPixels()
    {
        ThemeSession session;
        session.theme.attachToEngine(session.engine);
        QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
        QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
        session.theme.setMotionEnabled(false);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
    width: 420; height: 136; visible: true
    Rectangle {
        id: scene
        anchors.fill: parent
        color: '#808080'
        Rectangle { x: 62; width: 9; height: parent.height; color: '#ff8050' }
        Rectangle { x: 82; width: 12; height: parent.height; color: '#2080f0' }
        Rectangle { x: 294; width: 106; height: parent.height; color: '#40a488' }
    }
    ShaderEffectSource { id: texture; sourceItem: scene; visible: false; mipmap: true; sourceRect: Qt.rect(20, 20, 380, 96); textureSize: Qt.size(380, 96) }
    EchoLiquidGlass {
        objectName: "lens"; x: 20; y: 20; width: 380; height: 96
        source: texture; themed: true; interactive: false
        tint: "transparent"; radius: 48; thickness: 32; blur: 6; highlight: .27
    }
})",
                          QUrl("qrc:/glass-material.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        if (window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
            QSKIP("Material transfer requires a shader backend");
        auto *lens = visual(window->contentItem(), "lens");
        QVERIFY(lens);
        QTRY_VERIFY(lens->property("ready").toBool());
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        for (bool dark : {false, true}) {
            session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
            render(window);
            const auto frame = window->grabWindow();
            if (!captures.isEmpty() && QDir().mkpath(captures))
                QVERIFY(frame.save(captures + (dark ? "/lens-dark.png" : "/lens-light.png")));
            const auto dpr = window->effectiveDevicePixelRatio();
            auto pixel = [&](int x, int y) {
                return frame.pixelColor((QPointF(x, y) * dpr).toPoint());
            };
            // Upstream Tint 50, neutral mid-grey, away from any rim or texture edge.
            const int middle = pixel(210, 68).red();
            QVERIFY(qAbs(middle - (dark ? 134 : 197)) <= 2);
            QVERIFY(pixel(210, 20).red() > middle + 20);
            QVERIFY(pixel(350, 68).green() > pixel(350, 68).red() + 60);
            QCOMPARE(pixel(21, 21), QColor("#808080"));
            QVERIFY(lens->setProperty("refraction", 0.));
            render(window);
            const auto flat = window->grabWindow();
            const QRect center(qRound(170 * dpr), qRound(56 * dpr), 40, 20);
            QCOMPARE(frame.copy(center), flat.copy(center));
            const QRect arc(qRound(33 * dpr), qRound(30 * dpr), qRound(82 * dpr), qRound(28 * dpr));
            QVERIFY(frame.copy(arc) != flat.copy(arc));
            QVERIFY(lens->setProperty("refraction", .65));
        }
    }

    void glassTitleAndScrollEdges()
    {
        ThemeSession session;
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("edges.sqlite"));
        DiscoveryService discovery(session.api, playback, session.accountUi.account);
        DiscoveryRouteCoordinator coordinator(discovery, session.routes, false);
        const auto cleanup = qScopeGuard([&] {
            // Retire the page and finish pending delegates before the window
            // destroys its incubation controller.
            session.routes.shutdown();
            discovery.shutdown();
            if (session.window)
                session.window->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (auto *controller = session.engine.incubationController())
                controller->incubateFor(100);
            session.root.reset();
            session.window = nullptr;
            playback.shutdown();
        });
        session.shell.acceptUserAgreement();
        session.shell.setMotionEnabled(false);
        session.theme.setMode(ThemeStore::Dark);
        QVERIFY(session.create());
        session.theme.setMotionEnabled(false);
        session.window->resize(1160, 720);
        QVERIFY(QTest::qWaitForWindowExposed(session.window));
        session.shellController.attachPlayback(playback);
        QVERIFY(session.root->setProperty("playbackService", QVariant::fromValue(&playback)));
        QTRY_VERIFY(session.item("searchInput"));
        auto *input = session.item("searchInput");
        auto *searchGlass = session.item("searchGlass");
        QVERIFY(searchGlass);
        auto *search = searchGlass->property("target").value<QQuickItem *>();
        QVERIFY(search);
        QTRY_COMPARE(search->height(), 30.);
        QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
        QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
        QTRY_COMPARE(search->height(), 34.);
        for (auto name : {"titlebarBackAction", "titlebarForwardAction", "titlebarMoreAction"}) {
            auto *button = session.item(name);
            QVERIFY2(button, name);
            QCOMPARE(button->height(), search->height());
            QCOMPARE(button->width(), search->height());
        }
        QJsonArray songs;
        for (int i = 1; i <= 6; ++i)
            songs.append(QJsonObject{{"id", QString::number(i)},
                                     {"hash", QString("%1").arg(i, 32, 16, QChar('0'))},
                                     {"title", QString("晚风 · 0%1").arg(i)},
                                     {"artists", QJsonArray{QJsonObject{{"name", "Echo"}}}}});
        QVERIFY(session.routes.navigate("home"));
        QTRY_VERIFY(session.item("recommendationCardsView"));
        discovery.recommendationCards()->find("daily")->accept({{"songs", songs}},
                                                               session.api.sessionRevision());
        auto *view = session.item("recommendationCardsView");
        auto *top = session.item("titleScrollEdge");
        auto *bottom = session.item("playerScrollEdge");
        QVERIFY(top && bottom);
        const auto active = [](QQuickItem *item) {
            return item->property("item").value<QQuickItem *>();
        };
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        auto capture = [&](QString name) {
            render(session.window);
            auto frame = session.window->grabWindow();
            if (!captures.isEmpty() && QDir().mkpath(captures))
                frame.save(captures + "/" + name + ".png");
        };
        session.theme.setMotionEnabled(true);
        QVERIFY(Test::settleNativeItem(search));
        const auto rect = search->mapRectToScene(search->boundingRect());
        capture("rest");
        input->forceActiveFocus(Qt::OtherFocusReason);
        QTRY_VERIFY(input->hasActiveFocus());
        QTest::qWait(120);
        QCOMPARE(search->mapRectToScene(search->boundingRect()), rect);
        QCOMPARE(search->scale(), 1.);
        capture("focus");
        input->setFocus(false);
        QTRY_VERIFY(!input->hasActiveFocus());
        QCOMPARE(search->mapRectToScene(search->boundingRect()), rect);
        session.theme.setMotionEnabled(false);
        QVERIFY(!active(top));
        if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
            QVERIFY(!active(bottom));
            return;
        }
        QTRY_VERIFY(active(bottom));
        const auto viewport = view->size();
        QVERIFY(view->setProperty("contentY", 236.));
        QTRY_VERIFY(active(top));
        QTRY_VERIFY(active(top)->property("adjacent").toBool());
        QTRY_VERIFY(active(bottom)->property("adjacent").toBool());
        QCOMPARE(view->size(), viewport);
        auto *title = session.item("titleScrollCapture");
        auto *panel = session.item("playerScrollGlass");
        QVERIFY(title && panel);
        QTRY_VERIFY(title->property("texture").value<QObject *>());
        // Feed live rows straight to the material. Never bake a blurred
        // edge strip or the shell's own controls into the glass.
        auto *rows = view->property("contentItem").value<QQuickItem *>();
        QVERIFY(rows);
        for (auto *surface : {title, panel}) {
            auto *texture = surface->property("texture").value<QQuickItem *>();
            QVERIFY(texture);
            QCOMPARE(texture->property("sourceItem").value<QQuickItem *>(), rows);
            QVERIFY(texture->property("mipmap").toBool());
        }
        auto *searchSurface = session.item("searchScrollGlass");
        QVERIFY(searchSurface);
        auto *searchLens = visual(searchSurface, "glassButtonLens");
        QVERIFY(searchLens && searchLens->property("shellLens").toBool());
        QCOMPARE(searchLens->property("source").value<QObject *>(),
                 title->property("texture").value<QObject *>());
        QCOMPARE(panel->property("drift").toReal(), 0.);
        capture("scroll");
        const auto withEdges = session.window->grabWindow();
        top->setVisible(false);
        bottom->setVisible(false);
        capture("clipped");
        const auto clipped = session.window->grabWindow();
        for (auto *edge : {top, bottom}) {
            auto *target = (edge == top ? title : panel)->property("target").value<QQuickItem *>();
            QVERIFY(target);
            const auto area = target->mapRectToScene(target->boundingRect());
            const auto dpr = session.window->effectiveDevicePixelRatio();
            const QRect pixels((area.topLeft() * dpr).toPoint(), (area.size() * dpr).toSize());
            QVERIFY(withEdges.copy(pixels) != clipped.copy(pixels));
            edge->setVisible(true);
        }
        session.theme.setMotionEnabled(true);
        QVERIFY(QMetaObject::invokeMethod(view, "flick", Q_ARG(qreal, 0), Q_ARG(qreal, -920)));
        QTRY_VERIFY(panel->property("drift").toReal() < -.01);
        QTRY_VERIFY(title->property("drift").toReal() < -.01);
        QVERIFY(QMetaObject::invokeMethod(view, "cancelFlick"));
        QTRY_COMPARE(panel->property("drift").toReal(), 0.);
        QVERIFY(QMetaObject::invokeMethod(view, "flick", Q_ARG(qreal, 0), Q_ARG(qreal, 740)));
        QTRY_VERIFY(panel->property("drift").toReal() > .01);
        session.theme.setMotionEnabled(false);
        QCOMPARE(panel->property("drift").toReal(), 0.);
        QVERIFY(QMetaObject::invokeMethod(view, "cancelFlick"));
        if (qEnvironmentVariableIsSet("ECHO_THEME_MOTION_FRAMES") && !captures.isEmpty()) {
            session.theme.setMotionEnabled(true);
            QVERIFY(view->setProperty("contentY", 64.));
            QElapsedTimer timer;
            timer.start();
            for (qreal velocity : {-1400., 1250.}) {
                QVERIFY(QMetaObject::invokeMethod(view, "flick", Q_ARG(qreal, 0),
                                                  Q_ARG(qreal, velocity)));
                const auto until = timer.elapsed() + 1050;
                while (timer.elapsed() < until) {
                    QTest::qWait(12);
                    const auto frame =
                        session.window->grabWindow().scaledToWidth(1150, Qt::SmoothTransformation);
                    QVERIFY(frame.save(captures + QString("/edge-%1.jpg").arg(timer.elapsed()),
                                       "JPG", 96));
                }
            }
            QVERIFY(QMetaObject::invokeMethod(view, "cancelFlick"));
            session.theme.setMotionEnabled(false);
        }
        QVERIFY(view->setProperty("contentY", 236.));
        session.theme.setMode(ThemeStore::Light);
        capture("light");
        session.theme.setCoverColor(QColor("#4268ab"));
        session.theme.setCoverAtmosphere(true);
        capture("atmosphere");
        session.overrideMaterial("transparency", 25);
        QTRY_VERIFY(!active(top) && !active(bottom));
        session.overrideMaterial("transparency", 0);
        QTRY_VERIFY(active(top) && active(bottom));
        // positionViewAtEnd aligns the final row. Include the bottom margin
        // to exercise the actual scroll limit after the delegates settle.
        QVERIFY(QMetaObject::invokeMethod(view, "positionViewAtEnd"));
        render(session.window);
        const auto end = view->property("originY").toReal() +
                         view->property("contentHeight").toReal() +
                         view->property("bottomMargin").toReal() - view->height();
        QVERIFY(view->setProperty("contentY", end));
        QTRY_VERIFY(view->property("atYEnd").toBool());
        QTRY_VERIFY(!active(bottom));
        QTRY_VERIFY(!active(panel));
        capture("end");
        QVERIFY(!active(bottom));
        session.theme.selectEcho();
        QTRY_VERIFY(!active(top));
        QTRY_COMPARE(search->height(), 30.);
        if (auto *controller = session.engine.incubationController())
            QTRY_COMPARE(controller->incubatingObjectCount(), 0);
    }

    void liquidGlassFollowsHostSurfaces()
    {
        ThemeSession session;
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("glass.sqlite"));
        const auto cleanup = qScopeGuard([&] {
            if (session.window)
                session.window->close();
            session.root.reset();
            session.window = nullptr;
            playback.shutdown();
        });
        session.shell.setMotionEnabled(false);
        session.theme.setMode(ThemeStore::Light);
        QVERIFY(session.create());
        session.theme.setMotionEnabled(false);
        QVERIFY(QTest::qWaitForWindowExposed(session.window));
        const auto available = session.window->screen()->availableGeometry();
        const auto size = QSize(1150, 920).boundedTo(available.size());
        session.window->setGeometry(
            QRect(available.center() - QPoint(size.width() / 2, size.height() / 2), size));
        session.shellController.attachPlayback(playback);
        QVERIFY(session.root->setProperty("playbackService", QVariant::fromValue(&playback)));
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        const auto snapshot = [&](const QString &name) {
            render(session.window);
            const auto image = session.window->grabWindow();
            if (!captures.isEmpty() && QDir().mkpath(captures))
                image.save(captures + "/glass-" + name + ".png");
            return image;
        };
        QVERIFY(Test::prepareNativeInput(session.window));
        QTRY_VERIFY(session.settingsAction() && session.settingsAction()->isEnabled());
        QVERIFY(Test::settleNativeItem(session.settingsAction()));
        auto *search = session.item("searchGlass");
        auto *player = session.item("playerGlass");
        auto *material = session.item("themePlayerPanelMaterial");
        QVERIFY(search && player && material && material->isVisible());
        const auto ready = [](QQuickItem *item) {
            return item && item->property("ready").toBool();
        };
        const auto empty = [](QQuickItem *item) {
            return !item->property("item").value<QObject *>();
        };
        QVERIFY(empty(search) && empty(player));
        click(session.window, session.settingsAction());
        QTRY_VERIFY(session.item("floatingFrostControl"));
        QVERIFY(!session.item("liquidGlassControl"));
        QVERIFY(!session.item("floatingMaterialControl"));
        auto *frost = session.item("floatingFrostControl");
        QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
        render(session.window);
        QVERIFY(frost->isVisible() && frost->isEnabled());
        QVERIFY(!frost->property("checked").toBool());
        auto *viewport = session.item("builtinSettingsViewport");
        QVERIFY(viewport);
        viewport->setProperty("contentY", qMax(0., viewport->property("contentHeight").toReal() -
                                                       viewport->height()));
        render(session.window);
        QVERIFY(Test::settleNativeItem(frost));
        click(session.window, frost);
        QTRY_VERIFY(frost->property("checked").toBool());
        QTRY_VERIFY(session.theme.floatingFrosted());
        auto *page = session.item("themeCenterPage");
        QVERIFY(page);
        QPointer<QObject> drawer = session.dialog();
        QVERIFY(drawer && QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!drawer);
        QCOMPARE(session.theme.extensions()->themeGroup("default")->count(), 3);
        QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
        QCOMPARE(session.theme.extensions()->themeGroup("default")->count(), 4);
        QCOMPARE(session.theme.extensions()->themeGroup("dynamic")->count(), 0);
        QTRY_VERIFY(session.item("themeCard-" + Test::glassThemeKey));
        auto *card = session.item("themeCard-" + Test::glassThemeKey);
        auto *preview = visual(card, "themeCardPreviewAction");
        QVERIFY(preview && preview->isVisible());
        QVERIFY(!visual(card, "themeCardSettingsAction")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(preview, "click"));
        QTRY_VERIFY(session.theme.liquidGlass());
        QVERIFY(session.theme.extensions()->selectedTheme().isEmpty());
        session.theme.extensions()->cancelPreview();
        QTRY_VERIFY(!session.theme.liquidGlass());
        auto *boundary = session.item("sidebarBoundary");
        QVERIFY(boundary);
        const auto dividerColor = boundary->property("lineColor").value<QColor>();
        QVERIFY(dividerColor.alpha() > 0);
        const auto before = snapshot("off");
        const auto echoShell = session.theme.shell();
        QVERIFY(QMetaObject::invokeMethod(card, "click"));
        QTRY_VERIFY(session.theme.liquidGlass());
        QVERIFY(!session.theme.floatingFrosted());
        QCOMPARE(session.theme.extensions()->selectedTheme(), Test::glassThemeKey);
        session.theme.setFloatingFrosted(false);
        if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
            render(session.window);
            QVERIFY(empty(search) && empty(player) && material->isVisible());
            return;
        }
        QTRY_VERIFY(ready(search) && ready(player) && !material->isVisible());
        QTRY_VERIFY(session.item("titleNavigationGlassGroup"));
        QVERIFY(session.item("titleNavigationGlassGroup")->property("buttonGroup").toBool());
        session.overrideMaterial("floatingFrosted", true);
        click(session.window, session.settingsAction());
        QTRY_VERIFY(session.item("floatingFrostControl"));
        drawer = session.dialog();
        QVERIFY(drawer);
        QTRY_VERIFY(ready(visual(session.window->contentItem(), "floatingGlassLens")));
        snapshot("frost");
        session.theme.overrides().remove("floatingFrosted");
        QTRY_VERIFY(!visual(session.window->contentItem(), "floatingGlassLens"));
        QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!drawer);
        const auto path = session.directory.filePath("glass.png");
        QVERIFY(before.save(path));
        QCOMPARE(session.theme.shell(), echoShell);
        auto *base = session.item("themeBaseSurface");
        QVERIFY(base);
        QCOMPARE(base->property("color").value<QColor>(), echoShell);
        const auto after = snapshot("on");
        QVERIFY(!after.isNull());
        auto *sidebar = session.item("sidebarGlass");
        QTRY_VERIFY(ready(sidebar));
        auto *rail = sidebar->property("target").value<QQuickItem *>();
        QVERIFY(rail);
        const auto expanded = rail->width();
        QCOMPARE(sidebar->property("radius").toReal(), 0.);
        QCOMPARE(sidebar->property("elevation").toReal(), 0.);
        QCOMPARE(sidebar->property("highlight").toReal(), 0.);
        QCOMPARE(boundary->property("lineColor").value<QColor>(), dividerColor);
        QVERIFY(player->property("radius").toReal() > 0);
        session.shell.toggleSidebar();
        QTRY_VERIFY(rail->width() < expanded && !rail->property("resizing").toBool());
        QCOMPARE(sidebar->property("radius").toReal(), 0.);
        QCOMPARE(boundary->property("lineColor").value<QColor>(), dividerColor);
        QVERIFY(!snapshot("rail").isNull());
        session.shell.toggleSidebar();
        QTRY_COMPARE(rail->width(), expanded);
        auto *button = session.settingsAction();
        QVERIFY(button);
        QVERIFY(Test::settleNativeItem(button));
        session.theme.setMotionEnabled(true);
        for (const bool dark : {false, true}) {
            session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
            QTest::mouseMove(session.window, {3, 3});
            QTRY_VERIFY(!button->property("hovered").toBool());
            QTest::qWait(320);
            const auto rect = button->mapRectToScene(button->boundingRect());
            const auto ratio = session.window->effectiveDevicePixelRatio();
            const QRect pixels((rect.topLeft() * ratio).toPoint(), (rect.size() * ratio).toSize());
            const auto rest = snapshot(dark ? "night" : "day").copy(pixels);
            // Do not warp the user's cursor. Cocoa can reconcile hover with
            // the system cursor during a frame. Only compare settled samples
            // taken while the real button still owns the simulated hover.
            const auto hoveredFrame = [&](int x, const QString &name) {
                const QPoint point(x, qRound(rect.center().y()));
                QElapsedTimer stable;
                QImage frame;
                const bool settled = QTest::qWaitFor(
                    [&] {
                        if (!button->property("hovered").toBool() || !stable.isValid()) {
                            QTest::mouseMove(session.window, point);
                            stable.restart();
                            return false;
                        }
                        if (stable.elapsed() < 190)
                            return false;
                        frame = session.window->grabWindow();
                        return !frame.isNull() && button->property("hovered").toBool();
                    },
                    2500);
                if (!settled)
                    return QImage();
                if (!captures.isEmpty())
                    frame.save(captures + "/glass-" + name + ".png");
                return frame.copy(pixels);
            };
            const auto left =
                hoveredFrame(qRound(rect.left() + 10), dark ? "night-hover" : "day-hover");
            QVERIFY(!left.isNull());
            QCOMPARE(button->property("visualScale").toReal(), 1.);
            const auto right =
                hoveredFrame(qRound(rect.right() - 10), dark ? "night-right" : "day-right");
            QVERIFY(!right.isNull());
            QCOMPARE(left, right);
            const QPoint sample(qRound(6 * ratio), left.height() / 2);
            const int delta = qGray(left.pixel(sample)) - qGray(rest.pixel(sample));
            QVERIFY(dark ? delta > 5 : delta < -4);
            QVERIFY(!visual(button, "glassButtonSurface"));
        }
        QTest::mouseMove(session.window, {3, 3});
        session.theme.setMotionEnabled(false);
        session.theme.setMode(ThemeStore::Light);
        for (auto *glass : {search, player}) {
            auto *target = glass->property("target").value<QQuickItem *>();
            QVERIFY(target);
            auto *lens = visual(glass, glass->objectName() + "Lens");
            QVERIFY(lens);
            const auto aligned = [&] {
                const auto expected = target->mapRectToScene(target->boundingRect());
                const auto actual = lens->mapRectToScene(lens->boundingRect());
                return QLineF(actual.topLeft(), expected.topLeft()).length() < .01 &&
                       QLineF(actual.bottomRight(), expected.bottomRight()).length() < .01;
            };
            QTRY_VERIFY(aligned());
            const auto rect = target->mapRectToScene(target->boundingRect());
            const auto scale = session.window->effectiveDevicePixelRatio();
            const QRect pixels((rect.topLeft() * scale).toPoint(), (rect.size() * scale).toSize());
            QVERIFY(before.copy(pixels) != after.copy(pixels));
            session.shell.zoomIn();
            render(session.window);
            QTRY_VERIFY(aligned());
            session.shell.resetZoom();
            render(session.window);
            QTRY_VERIFY(aligned());
        }
        // Glass belongs to the toolbar group and the player pane, never to
        // individual actions, nested player strips or sidebar rows.
        for (auto name : {"titlebarBackAction", "titlebarForwardAction", "titlebarMoreAction",
                          "playerbar-action-play-toggle", "playerbar-action-volume",
                          "playerbarMoreAction", "playerbarCenterActions", "playerbarRightActions",
                          "sidebarCollapseTrigger", "themeCardSettingsAction"}) {
            auto *member = session.item(name);
            QVERIFY2(member, name);
            QVERIFY(!visual(member, "glassButtonSurface"));
        }
        QVERIFY(!visual(rail, "glassButtonLens"));
        for (auto name : {"titleNavigationGlassGroup", "titleWindowGlassGroup"}) {
            auto *group = session.item(name);
            QVERIFY2(group, name);
            QTRY_VERIFY(ready(visual(group, "glassButtonLens")));
            auto *plate = visual(group, "glassButtonSurface");
            QVERIFY(plate && plate->width() > plate->height());
            QCOMPARE(plate->property("radius").toReal(), plate->height() / 2);
        }
        // Add a second group so the test
        // exercises real scrolling on both large and small windows.
        for (int i = 0; i < 5; ++i) {
            auto *entry = new AppearanceEntry(nullptr);
            entry->key = QString("fixture:theme:%1").arg(i);
            entry->title = QString("Fixture %1").arg(i);
            entry->kind = "theme";
            entry->type = "dynamic";
            entry->config = new AppearanceConfiguration(
                session.directory.filePath(QString("test-%1.json").arg(i)), {}, {}, entry);
            QVERIFY(session.theme.extensions()->insert(entry));
        }
        QTRY_VERIFY(session.item("themeCatalog-dynamic"));
        auto *list = session.item("themeCatalogScroll");
        QVERIFY(list && !session.item("themeBrowseTabs"));
        const auto initialSize = session.window->size();
        session.window->resize(initialSize.width(), 620);
        render(session.window);
        const auto dpr = session.window->effectiveDevicePixelRatio();
        auto *scrollLens = session.item("playerScrollGlass");
        QTRY_VERIFY(ready(scrollLens));
        auto *edge = session.item("playerScrollEdge");
        QVERIFY(edge);
        QTRY_COMPARE(scrollLens->property("artwork").value<QObject *>(),
                     edge->property("backdrop").value<QObject *>());
        QCOMPARE(scrollLens->property("flowView").value<QObject *>(), list);
        auto *panel = scrollLens->property("target").value<QQuickItem *>();
        QVERIFY(panel);
        const auto bounds = panel->mapRectToScene(panel->boundingRect());
        const QRect panelCrop((bounds.topLeft() * dpr).toPoint(), (bounds.size() * dpr).toSize());
        const auto resting = snapshot("top");
        if (qEnvironmentVariableIsSet("ECHO_THEME_MOTION_FRAMES") && !captures.isEmpty()) {
            for (int i = 0; i <= 50; ++i) {
                QVERIFY(list->setProperty("contentY", 32 + i * 3));
                snapshot(QString("pass-%1").arg(i, 2, 10, QChar('0')));
            }
        }
        QVERIFY(list->setProperty("contentY", 114));
        const auto covers = snapshot("covers");
        QVERIFY(list->setProperty("contentY", 165));
        const auto scrolled = snapshot("scroll");
        QVERIFY(!scrolled.isNull());
        QVERIFY(resting.copy(panelCrop) != scrolled.copy(panelCrop));
        // Compare the very same frame at zero displacement. A moving list
        // behind a translucent plate would pass the previous checks alone.
        auto *panelEffect = visual(scrollLens, "playerScrollGlassLens");
        QVERIFY(panelEffect);
        QVERIFY(panelEffect->property("shellLens").toBool());
        QVERIFY(panelEffect->setProperty("refraction", 0.0));
        const auto planar = snapshot("planar");
        QVERIFY(planar.copy(panelCrop) != scrolled.copy(panelCrop));
        QVERIFY(list->setProperty("contentY", 114));
        const auto flatCovers = snapshot("covers-flat");
        // Require a visible bend on the long edge, away from the rounded
        // caps. A single changed antialiased pixel used to satisfy this test.
        const auto rim = panelCrop.adjusted(qRound(32 * dpr), 0, -qRound(32 * dpr), 0);
        int changed = 0;
        for (int y = rim.top(); y < rim.top() + qRound(8 * dpr); ++y) {
            for (int x = rim.left(); x <= rim.right(); ++x) {
                const auto a = covers.pixel(x, y);
                const auto b = flatCovers.pixel(x, y);
                if (qAbs(qRed(a) - qRed(b)) >= 8 || qAbs(qGreen(a) - qGreen(b)) >= 8 ||
                    qAbs(qBlue(a) - qBlue(b)) >= 8)
                    ++changed;
            }
        }
        QVERIFY2(changed > rim.width() * dpr / 4, qPrintable(QString::number(changed)));
        QVERIFY(list->setProperty("contentY", 165));
        QVERIFY(panelEffect->setProperty("refraction", 0.65));
        const auto end = list->property("contentHeight").toReal() +
                         list->property("bottomMargin").toReal() - list->height();
        QVERIFY(list->setProperty("contentY", end));
        auto *dynamic = session.item("themeCatalog-dynamic");
        QVERIFY(dynamic);
        QTRY_VERIFY(dynamic->mapRectToScene(dynamic->boundingRect()).bottom() <= bounds.top());
        if (end > 300) {
            QTRY_VERIFY(ready(session.item("backToTopGlass")));
            click(session.window, session.item("backToTopButton"));
            QTRY_VERIFY(!session.item("backToTopGlass"));
        } else {
            QVERIFY(list->setProperty("contentY", 0));
        }
        QTRY_COMPARE(list->property("contentY").toReal(), 0.);
        session.window->resize(initialSize);
        QVERIFY(!session.item("liquidGlassSky"));
        session.theme.setMotionEnabled(true);
        render(session.window);
        const auto still = session.window->grabWindow();
        QTest::qWait(120);
        render(session.window);
        const auto stationary = session.window->grabWindow();
        const QRect sample(still.width() * 2 / 3, still.height() / 6, 100, 100);
        QVERIFY(still.copy(sample) == stationary.copy(sample));
        session.theme.setMotionEnabled(false);
        session.overrideMaterial("transparency", 100);
        QTRY_VERIFY(empty(search) && empty(player) && empty(scrollLens));
        QTRY_VERIFY(!session.item("liquidGlassSky"));
        session.overrideMaterial("transparency", 0);
        QTRY_VERIFY(ready(search) && ready(player));
        PlaybackServiceTestAccess::artwork(playback, QUrl::fromLocalFile(path).toString());
        playback.lyricAppearance()->setBackgroundStyle("flow");
        auto *owner = session.root->findChild<QObject *>("playbackPageOwner");
        QVERIFY(owner && QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
        QPointer<QObject> lyrics = owner->property("item").value<QObject *>();
        QTRY_VERIFY(lyrics && lyrics->property("opened").toBool());
        QTRY_VERIFY(empty(search) && empty(player));
        auto *transport = session.item("playbackTransport");
        QVERIFY(transport);
        QVERIFY(!visual(transport, "glassButtonSurface"));
        QTRY_VERIFY(session.item("playbackCollapseAction") &&
                    visual(session.item("playbackCollapseAction"), "glassButtonSurface"));
        QVERIFY(!session.item("transportGlass"));
        auto *background = lyrics->property("backgroundSurface").value<QQuickItem *>();
        QVERIFY(background);
        QTRY_VERIFY(background->property("blurReady").toBool());
        QVERIFY(!snapshot("playback").isNull());
        session.theme.selectEcho();
        QTRY_VERIFY(session.item("playbackCollapseAction") &&
                    !visual(session.item("playbackCollapseAction"), "glassButtonSurface"));
        QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
        QVERIFY(!visual(transport, "glassButtonSurface"));
        QTRY_VERIFY(session.item("playbackCollapseAction") &&
                    visual(session.item("playbackCollapseAction"), "glassButtonSurface"));
        QVERIFY(!session.item("transportGlass"));
        QVERIFY(QMetaObject::invokeMethod(lyrics, "close"));
        QTRY_VERIFY(!lyrics);
        QTRY_VERIFY(ready(search) && ready(player));
        session.theme.resetAppearanceAdjustments();
        QVERIFY(session.theme.liquidGlass());
        session.theme.selectEcho();
        QTRY_VERIFY(empty(search) && empty(player) && material->isVisible());
    }
    void skinFadesOnceAndAtmosphereTintsTheFinishedPanel()
    {
        ThemeSession session;
        // Start with the reference palette before QML can animate from system dark.
        session.theme.setMode(ThemeStore::Light);
        QVERIFY(session.create());
        session.theme.setPanelOpacity(100);
        render(session.window);
        auto *panel = session.item("mainPanelSurface");
        QVERIFY(panel);
        const auto point = panel->mapToScene(QPointF(12, 150));
        const auto pixel = [&] {
            const auto image = session.window->grabWindow();
            const auto dpr = session.window->devicePixelRatio();
            return image.pixelColor(qRound(point.x() * dpr), qRound(point.y() * dpr));
        };
        const auto before = pixel();
        QCOMPARE(before.alpha(), 255);
        session.theme.setCoverColor(QColor("#0040ff"));
        session.theme.setCoverAtmosphere(true);
        render(session.window);
        const auto tinted = pixel();
        qInfo() << "Panel atmosphere pixels:" << before << tinted
                << session.theme.coverAtmosphereColor();
        // The final tint must remain visible even over a 100% opaque panel.
        // Painting atmosphere beneath the panel incorrectly erases it entirely.
        QVERIFY(tinted.red() < before.red() - 8);
        QVERIFY(tinted.blue() > tinted.red() + 8);
        session.overrideMaterial("transparency", 80);
        render(session.window);
        qInfo() << "80% transparency pixel:" << pixel()
                << session.item("themeWindowBackground")->opacity();
        QVERIFY(qAbs(pixel().alpha() - 51) <= 2);
        session.overrideMaterial("transparency", 100);
        render(session.window);
        QCOMPARE(pixel().alpha(), 0);
        QCOMPARE(panel->opacity(), 1.0);
        QCOMPARE(session.item("playerPanelSurface")->opacity(), 1.0);
    }
    void playbackTransparencyReplacesShellAndRestoresOnExit()
    {
        ThemeSession session;
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("playback.sqlite"));
        const auto cleanup = qScopeGuard([&] {
            if (session.window)
                session.window->close();
            session.root.reset();
            session.window = nullptr;
            playback.shutdown();
        });
        session.theme.setMotionEnabled(false);
        QVERIFY(session.create());
        if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
            QSKIP("Native playback material pixels require RHI");
        session.shellController.attachPlayback(playback);
        QVERIFY(session.root->setProperty("playbackService", QVariant::fromValue(&playback)));
        QImage artwork(256, 256, QImage::Format_RGB32);
        artwork.fill(QColor("#d84c28"));
        const auto path = session.directory.filePath("opaque-cover.png");
        QVERIFY(artwork.save(path));
        PlaybackServiceTestAccess::artwork(playback, QUrl::fromLocalFile(path).toString());
        auto *pageOwner = session.root->findChild<QObject *>("playbackPageOwner");
        QVERIFY(pageOwner);
        QPointer<QObject> page;
        const auto openPage = [&] {
            const auto invoked =
                QMetaObject::invokeMethod(pageOwner, "open", Q_ARG(QVariant, QVariantMap{}));
            page = pageOwner->property("item").value<QObject *>();
            return invoked && !page.isNull();
        };
        auto *shell = session.item("shellContent");
        auto *skin = session.item("themeWindowBackground");
        QVERIFY(shell && skin);
        WindowBackdrop nativeBackdrop(true);
        nativeBackdrop.attach(session.window);
        QString materialError;
        QObject::connect(&session.theme, &ThemeStore::changed, &nativeBackdrop, [&] {
            if (nativeBackdrop.supported())
                materialError =
                    nativeBackdrop.apply(session.theme.windowFrosted(), session.theme.dark(),
                                         session.theme.transparency());
        });
        const auto snapshot = [&] {
            render(session.window);
            return session.window->grabWindow();
        };
        for (const bool zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                session.theme.setMode(mode);
                for (const bool frost : {false, true})
                    for (const int transparency : {0, 60, 100}) {
                        session.overrideMaterial("transparency", transparency);
                        session.overrideMaterial("windowFrosted", frost);
                        QVERIFY2(materialError.isEmpty(), qPrintable(materialError));
#ifdef Q_OS_MACOS
                        const auto native = nativeWindowAppearance(session.window);
                        QCOMPARE(native.value("backgroundAlpha").toReal(),
                                 frost || transparency > 0 ? 0. : 1.);
                        QCOMPARE(native.value("backdropCount").toInt(), frost ? 1 : 0);
#endif
                        playback.lyricAppearance()->setBackgroundStyle("flow");
                        QVERIFY(openPage());
                        QTRY_VERIFY(page->property("opened").toBool());
                        QVERIFY(Test::prepareNativeInput(session.window));
                        QTRY_VERIFY(!shell->isVisible() && !skin->isVisible());
                        auto *background =
                            page->property("backgroundSurface").value<QQuickItem *>();
                        QVERIFY(background);
                        if (!frost && transparency < 100)
                            QTRY_VERIFY(background->property("blurReady").toBool());
                        else
                            QTRY_VERIFY(
                                !background->findChild<QQuickItem *>("playbackBackgroundTexture"));
                        auto *cover = session.item("playbackPageCover");
                        QVERIFY(cover);
                        QTRY_COMPARE(cover->property("status").toInt(), 1);
                        QTest::qWait(100);
                        const auto image = snapshot();
                        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
                        if (!captures.isEmpty()) {
                            QDir().mkpath(captures);
                            QVERIFY(image.save(captures + QString("/lyric-%1-%2-%3-%4.png")
                                                              .arg(int(mode))
                                                              .arg(zoomed)
                                                              .arg(frost)
                                                              .arg(transparency)));
                        }
                        const auto dpr = image.width() / qreal(session.window->width());
                        const auto sample = [&](QPointF position) {
                            return image.pixelColor(qRound(position.x() * dpr),
                                                    qRound(position.y() * dpr));
                        };
                        const auto material = sample(background->mapToScene(QPointF(12, 120)));
                        qInfo() << "Main lyric material" << mode << frost << transparency
                                << material;
                        const int expected = frost ? 140 : qRound(255 * (1 - transparency / 100.));
                        QVERIFY(qAbs(material.alpha() - expected) <= 2);
                        const auto coverPixel = sample(
                            cover->mapToScene(QPointF(cover->width() / 2, cover->height() / 2)));
                        QCOMPARE(coverPixel.alpha(), 255);
                        QVERIFY(coverPixel.red() > coverPixel.blue() + 60);
                        QCOMPARE(cover->opacity(), 1.);
                        QVERIFY(QMetaObject::invokeMethod(page, "close"));
                        QTRY_VERIFY(page.isNull());
                        QTRY_VERIFY(shell->isVisible() && skin->isVisible());
                    }
            }
        }
        // Frost removes the shell from the entering frame, not just onOpened.
        // The previous close reloads the bar's asynchronous thumbnail. Verify
        // an actual loaded-cover flight, rather than its intentional placeholder.
        auto *bar = session.item("playerbar");
        QVERIFY(bar);
        auto *sourceCover = bar->property("coverItem").value<QQuickItem *>();
        QVERIFY(sourceCover);
        QTRY_COMPARE(sourceCover->property("status").toInt(), 1);
        render(session.window);
        session.theme.setMotionEnabled(true);
        session.overrideMaterial("windowFrosted", true);
        QVERIFY(openPage());
        QTRY_VERIFY(page->property("visible").toBool());
        QVERIFY(!page->property("opened").toBool());
        QVERIFY(!shell->isVisible() && !skin->isVisible());
        QTRY_VERIFY(page->property("coverMoving").toBool());
        auto *motion = session.item("playbackPageMotion");
        QVERIFY(motion);
        QTRY_VERIFY(motion->property("progress").toReal() > .05);
        QVERIFY(sourceCover->property("resourceActive").toBool());
        QCOMPARE(sourceCover->property("status").toInt(), 1);
        const auto beforeFlightRect = motion->property("currentRect").toRectF();
        const auto flight = snapshot();
        const auto flightCenter =
            motion->mapToScene(motion->property("currentRect").toRectF().center());
        const auto flightDpr = flight.width() / qreal(session.window->width());
        const auto flightPixel = flight.pixelColor(qRound(flightCenter.x() * flightDpr),
                                                   qRound(flightCenter.y() * flightDpr));
        qInfo() << "Frost cover flight pixel" << flightPixel << beforeFlightRect
                << motion->property("currentRect") << motion->property("progress");
        const auto flightCaptures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        if (!flightCaptures.isEmpty())
            QVERIFY(flight.save(flightCaptures + "/frost-cover-flight.png"));
        QCOMPARE(flightPixel.alpha(), 255);
        QVERIFY(flightPixel.red() > flightPixel.blue() + 60);
        QTRY_VERIFY(page->property("opened").toBool());
        QTRY_VERIFY(!sourceCover->property("resourceActive").toBool());
        QVERIFY(QMetaObject::invokeMethod(page, "close"));
        QTRY_VERIFY(shell->isVisible() && skin->isVisible());
        QTRY_VERIFY(page.isNull());
        session.overrideMaterial("windowFrosted", false);
        session.overrideMaterial("transparency", 60);
        QVERIFY(openPage());
        QVERIFY(!page->property("opened").toBool());
        QVERIFY(shell->isVisible() && skin->isVisible());
        QTRY_VERIFY(page->property("opened").toBool());
        QVERIFY(!shell->isVisible() && !skin->isVisible());
        QVERIFY(QMetaObject::invokeMethod(page, "close"));
        QTRY_VERIFY(page.isNull());
        QVERIFY(shell->isVisible() && skin->isVisible());
    }
    void playlistNavigationKeepsTheShellMaterialContinuous()
    {
        ThemeSession session;
        PlaybackService playback(session.api, session.preferences, nullptr,
                                 session.directory.filePath("playback.sqlite"));
        SongMetadataService songMetadata(session.api);
        PlaylistDetailService playlists(
            session.api, playback, session.accountUi.playlists, session.accountUi.mutations,
            *session.accountUi.library.order(), songMetadata, session.routes, false);
        playlists.registerRoutes(session.routes);
        // Production Main retains route loaders. Tear those down before their
        // borrowed playlist/playback services, including on an assertion failure.
        const auto cleanup = qScopeGuard([&] {
            if (session.window)
                session.window->close();
            session.root.reset();
            session.window = nullptr;
            playlists.shutdown();
            session.routes.shutdown();
            playback.shutdown();
        });
        session.shell.setMotionEnabled(false);
        // This compares route material at identical static palette values.
        session.theme.setMotionEnabled(false);
        QVERIFY(session.create());
        session.window->resize(1150, 800);
        auto *panel = session.item("mainPanelSurface");
        auto *titlebar = session.item("shellTitleBar");
        QVERIFY(panel && titlebar);
        const auto settled = [&] {
            auto *controller = session.engine.incubationController();
            if (!controller)
                return true;
            controller->incubateFor(10);
            return controller->incubatingObjectCount() == 0;
        };
        QImage background(320, 240, QImage::Format_RGB32);
        background.fill(QColor("#597bab"));
        const auto imagePath = session.directory.filePath("background.png");
        QVERIFY(background.save(imagePath));
        for (const auto &skin : {QString("echo"), QString("solid"), QString("custom")}) {
            if (skin == "echo")
                session.theme.selectEcho();
            else if (skin == "solid")
                session.theme.selectSolid(QColor("#c67d45"));
            else {
                session.theme.importBackground(QUrl::fromLocalFile(imagePath));
                QTRY_VERIFY(!session.theme.imageImporting());
                QVERIFY(session.theme.imageError().isEmpty());
                QVERIFY(session.theme.applyBackground());
            }
            for (bool dark : {false, true})
                for (int variant : {0, 1, 2, 3}) {
                    const int transparency = variant % 2 ? 60 : 0;
                    session.shell.resetZoom();
                    if (variant >= 2)
                        for (int i = 0; i < 5; ++i)
                            session.shell.zoomIn();
                    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    session.theme.setPanelOpacity(70);
                    session.overrideMaterial("transparency", transparency);
                    session.theme.setCoverColor(QColor("#0033ff"));
                    session.theme.setCoverAtmosphere(true);
                    session.routes.navigate("themes");
                    QTRY_VERIFY(settled());
                    if (skin == "custom") {
                        auto *artwork = session.item("themeBackgroundImage");
                        QVERIFY(artwork);
                        // Import completion owns the managed file; Qt's
                        // asynchronous scene image has a separate lifecycle.
                        QTRY_COMPARE(artwork->property("status").toInt(), 1); // Image.Ready
                    }
                    render(session.window);
                    const auto before = session.window->grabWindow();
                    QVERIFY(session.routes.navigate("playlist-detail", {}, "material-check"));
                    QTRY_VERIFY(session.item("playlistDetailPage"));
                    QTRY_VERIFY(session.item("songCatalogView"));
                    QTRY_VERIFY(settled());
                    auto *context = playlists.contextFor(session.routes.current());
                    if (!context->songs()->count()) {
                        QJsonArray songs;
                        for (int i = 0; i < 80; ++i)
                            songs.append(QJsonObject{{"id", QString::number(i)},
                                                     {"title", "Material scroll check"}});
                        context->songs()->appendSongs(songs);
                    }
                    auto *catalog = session.item("songCatalogView");
                    auto *viewport = visual(catalog, "discoverySongs");
                    auto *header = visual(catalog, "songDetailHeader");
                    QVERIFY(viewport);
                    QVERIFY(header);
                    viewport->setProperty("contentY", -viewport->property("topMargin").toReal());
                    QTRY_COMPARE(catalog->property("scrollTop").toReal(), 0.);
                    QTRY_COMPARE(header->property("progress").toReal(), 0.);
                    QTRY_VERIFY(session.item("songDelegate"));
                    render(session.window);
                    const auto compareMaterial = [&] {
                        const auto after = session.window->grabWindow();
                        const auto dpr = session.window->devicePixelRatio();
                        // The unoccupied left gutter crosses titlebar, sliver,
                        // sticky toolbar and list. Compare the same viewport
                        // pixels, since the cover atmosphere is a gradient.
                        for (qreal y : {titlebar->height() / 2, titlebar->height() + 20,
                                        titlebar->height() + 210, panel->height() - 80}) {
                            const auto point = panel->mapToScene(QPointF(8, y)) * dpr;
                            const auto expected = before.pixelColor(point.toPoint());
                            const auto actual = after.pixelColor(point.toPoint());
                            QVERIFY2(qAbs(actual.red() - expected.red()) <= 2 &&
                                         qAbs(actual.green() - expected.green()) <= 2 &&
                                         qAbs(actual.blue() - expected.blue()) <= 2 &&
                                         qAbs(actual.alpha() - expected.alpha()) <= 2,
                                     qPrintable(QString("%1 dark=%2 transparency=%3 y=%4: %5 vs %6")
                                                    .arg(skin)
                                                    .arg(dark)
                                                    .arg(transparency)
                                                    .arg(y)
                                                    .arg(actual.name(QColor::HexArgb),
                                                         expected.name(QColor::HexArgb))));
                        }
                    };
                    compareMaterial();
                    viewport->setProperty("contentY", 500);
                    QTRY_VERIFY(catalog->property("scrollTop").toReal() > 300);
                    QTRY_COMPARE(header->property("progress").toReal(), 1.);
                    render(session.window);
                    compareMaterial();
                    const auto artifacts = qEnvironmentVariable("ECHO_THEME_MATERIAL_ARTIFACTS");
                    if (!artifacts.isEmpty()) {
                        QVERIFY(QDir().mkpath(artifacts));
                        QVERIFY(session.window->grabWindow().save(
                            artifacts + QString("/playlist-material-%1-%2-%3.png")
                                            .arg(skin)
                                            .arg(dark)
                                            .arg(variant)));
                    }
                }
        }
    }
    void backgroundFailureUsesTheSharedNoticeViewport()
    {
        ThemeSession session;
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QVERIFY(session.create());
        render(session.window);
        const auto id = session.shellController.toasts()->show("背景图片不可用，已显示主题默认底色",
                                                               ToastService::Warning, 0);
        render(session.window);
        auto *message = session.item("toastMessage");
        auto *card = session.item("toastCard");
        QVERIFY(message && card);
        QCOMPARE(message->property("text").toString(),
                 QString("背景图片不可用，已显示主题默认底色"));
        QTRY_COMPARE(card->height(), 36.0);
        QVERIFY(message->width() > 100);
        QVERIFY(card->mapToScene(QPointF()).y() < session.item("playerPanelSurface")->y());
        session.shellController.toasts()->dismiss(id);
        QCOMPARE(warnings.count(), 0);
    }
    void artworkTerminalResultsAndCancellation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        PlaybackArtwork artwork;
        QSignalSpy ready(&artwork, &PlaybackArtwork::ready);
        quint64 sequence = 0;
        for (const auto &color :
             {QColor(Qt::gray), QColor(Qt::black), QColor(Qt::white), QColor(Qt::transparent)}) {
            QImage image(16, 16, QImage::Format_ARGB32);
            image.fill(color);
            const auto path = directory.filePath(QString::number(++sequence) + ".png");
            QVERIFY(image.save(path));
            artwork.load(QUrl::fromLocalFile(path).toString(), sequence);
            QTRY_COMPARE(ready.size(), 1);
            const auto result = ready.takeFirst();
            QCOMPARE(result[0].toULongLong(), sequence);
            QVERIFY(!result[1].toByteArray().isEmpty());
            QVERIFY(!result[2].value<QColor>().isValid());
        }
        const auto invalid = directory.filePath("invalid.png");
        QFile file(invalid);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("invalid image");
        file.close();
        for (const auto &source :
             {QString(), QString("unsupported:cover"), QUrl::fromLocalFile(invalid).toString(),
              QUrl::fromLocalFile(directory.filePath("missing.png")).toString()}) {
            artwork.load(source, ++sequence);
            QTRY_COMPARE(ready.size(), 1);
            const auto result = ready.takeFirst();
            QCOMPARE(result[0].toULongLong(), sequence);
            QVERIFY(result[1].toByteArray().isEmpty());
            QVERIFY(!result[2].value<QColor>().isValid());
        }
        // Even two requests for the same playback sequence have separate generations.
        const auto valid = directory.filePath("replacement.png");
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(QColor("#d03050"));
        QVERIFY(image.save(valid));
        artwork.load({}, ++sequence);
        artwork.load(QUrl::fromLocalFile(valid).toString(), sequence);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.takeFirst()[2].value<QColor>(), QColor("#d03050"));
        artwork.load({}, ++sequence);
        artwork.cancel();
        QCoreApplication::processEvents();
        QVERIFY(ready.isEmpty());
    }
    void sharedPaletteTransition_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("zoom");
        for (const bool dark : {false, true})
            for (const qreal zoom : {1., 1.25})
                QTest::newRow(qPrintable(QString("%1-%2").arg(dark ? "dark" : "light").arg(zoom)))
                    << dark << zoom;
    }
    void sharedPaletteTransition()
    {
        QFETCH(bool, dark);
        QFETCH(qreal, zoom);
        QTemporaryDir dir;
        SettingsStore preferences(dir.filePath("theme.ini"));
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.useCoverAccent();
        theme.setCoverAtmosphere(true);
        theme.setMotionEnabled(false);
        theme.setCoverColor(QColor("#d03050"));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Controls
Window {
    id: host
    required property real zoom
    width: 640 * zoom; height: 260 * zoom; visible: true
    color: Theme.main
    Item {
        width: 640; height: 260
        scale: host.zoom; transformOrigin: Item.TopLeft
        ThemeBackground { anchors.fill: parent }
        Rectangle { objectName: "primarySample"; x: 20; y: 20; width: 140; height: 80; color: Theme.accent }
        Rectangle { objectName: "floatingSample"; x: 180; y: 20; width: 140; height: 80; color: Theme.floating.accent }
        Rectangle { objectName: "atmosphereSample"; x: 340; y: 20; width: 140; height: 80; color: Theme.store.coverAtmosphereColor }
        EchoButton { objectName: "sharedAccentAction"; x: 20; y: 120; text: "共享主题色" }
    }
})",
                          QUrl("qrc:/shared-palette-transition.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties({{"zoom", zoom}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QVERIFY(Test::prepareNativeInput(window));
        auto *primary = visual(window->contentItem(), "primarySample");
        auto *floating = visual(window->contentItem(), "floatingSample");
        auto *atmosphere = visual(window->contentItem(), "atmosphereSample");
        auto *button = visual(window->contentItem(), "sharedAccentAction");
        QVERIFY(primary && floating && atmosphere && button);
        Test::moveNativePointer(window, {window->width() - 4, window->height() - 4});
        theme.setMotionEnabled(true);
        const auto start = theme.accent();
        const auto target = normalizeAccent(QColor("#20b060"), dark);
        theme.setCoverColor(QColor("#20b060"));
        QVERIFY(theme.colorTransitionActive());
        QCOMPARE(theme.accent(), start);
        bool middle = false;
        int frames = 0;
        const auto output = qEnvironmentVariable("ECHO_COLOR_MOTION_ARTIFACTS");
        if (!output.isEmpty())
            QVERIFY(QDir().mkpath(output));
        while (theme.colorTransitionActive()) {
            Test::FrameSpy frameSpy(window);
            window->update();
            QVERIFY(frameSpy.wait());
            const auto frame = window->grabWindow();
            QVERIFY(!frame.isNull());
            const auto color = theme.accent();
            QCOMPARE(primary->property("color").value<QColor>(), color);
            QCOMPARE(floating->property("color").value<QColor>(), theme.floatingAccent());
            QCOMPARE(atmosphere->property("color").value<QColor>(), theme.coverAtmosphereColor());
            QCOMPARE(button->property("foreground").value<QColor>(), theme.accentText());
            auto *fill = button->property("background").value<QQuickItem *>();
            QVERIFY(fill);
            const auto buttonColor = fill->property("color").value<QColor>();
            QVERIFY(qAbs(buttonColor.red() - color.red()) < 3 &&
                    qAbs(buttonColor.green() - color.green()) < 3 &&
                    qAbs(buttonColor.blue() - color.blue()) < 3);
            QVERIFY(ThemeStore::contrast(theme.onAccent(), theme.accent()) >= 4.5);
            QVERIFY(ThemeStore::contrast(theme.accentText(), theme.main()) >= 4.5);
            if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
                for (auto *sample : {primary, floating, atmosphere}) {
                    const auto point = sample->mapToScene(sample->boundingRect().center());
                    const auto density = frame.width() / qreal(window->width());
                    const auto pixel =
                        frame.pixelColor(qRound(point.x() * density), qRound(point.y() * density));
                    const auto expected = sample->property("color").value<QColor>();
                    QVERIFY(qAbs(pixel.red() - expected.red()) < 3 &&
                            qAbs(pixel.green() - expected.green()) < 3 &&
                            qAbs(pixel.blue() - expected.blue()) < 3);
                }
            }
            if (color != start && color != target) {
                middle = true;
                ++frames;
                if (!output.isEmpty() && frames == 5)
                    QVERIFY(frame.save(output + "/palette-" +
                                       QString::fromLatin1(QTest::currentDataTag()) + ".png"));
            }
        }
        QVERIFY(middle && frames > 2);
        QCOMPARE(theme.accent(), target);
        // Fast changes start at the presented palette, and only the last target wins.
        theme.setCoverColor(QColor("#e3bd35"));
        QTest::qWait(90);
        const auto interrupted = theme.accent();
        theme.setCoverColor(QColor("#4362d8"));
        QCOMPARE(theme.accent(), interrupted);
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#4362d8"), dark));
        // Manual colors and light/dark/theme changes use the same publisher.
        theme.setAccent(QColor("#9b4bbe"));
        QVERIFY(theme.colorTransitionActive());
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#9b4bbe"), dark));
        theme.setMode(dark ? ThemeStore::Light : ThemeStore::Dark);
        QVERIFY2(
            theme.colorTransitionActive(),
            qPrintable(QString("mode=%1 visible=%2 visibility=%3 state=%4 opacity=%5 motion=%6")
                           .arg(theme.mode())
                           .arg(window->isVisible())
                           .arg(window->visibility())
                           .arg(window->windowState())
                           .arg(window->opacity())
                           .arg(theme.motionEnabled())));
        while (theme.colorTransitionActive()) {
            QTest::qWait(8);
            QVERIFY(ThemeStore::contrast(theme.text(), theme.main()) >= 4.5);
            QVERIFY(ThemeStore::contrast(theme.accentText(), theme.main()) >= 4.5);
            QVERIFY(ThemeStore::contrast(theme.onAccent(), theme.accent()) >= 4.5);
            QVERIFY(ThemeStore::contrast(theme.floatingAccentText(), theme.floatingBackground()) >=
                    4.5);
        }
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#9b4bbe"), !dark));
        theme.useThemeAccent();
        QTRY_VERIFY(!theme.colorTransitionActive());
        const auto previousAccent = theme.accent();
        theme.selectSolid(QColor("#d08040"));
        QVERIFY(theme.colorTransitionActive());
        QCOMPARE(theme.accent(), previousAccent);
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), QColor("#d08040"));
        const QVariantMap contribution{{"palette", QVariantMap{{"accent", "#cd4271"}}}};
        QVERIFY(theme.overrides().put("transition-test",
                                      {{"light", contribution}, {"dark", contribution}}, 0, {}));
        QVERIFY(theme.colorTransitionActive());
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), QColor("#cd4271"));
        theme.overrides().remove("transition-test");
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), QColor("#d08040"));
        const auto beforeContinuousInput = theme.accent();
        for (int i = 0; i < 6; ++i) {
            theme.setAccent(QColor(30 + i * 3, 115, 215));
            QTest::qWait(16);
        }
        const auto responding = theme.accent();
        QVERIFY(qAbs(responding.red() - beforeContinuousInput.red()) +
                    qAbs(responding.green() - beforeContinuousInput.green()) +
                    qAbs(responding.blue() - beforeContinuousInput.blue()) >
                5);
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.accent(), normalizeAccent(QColor(45, 115, 215), !dark));
        // Explicit translucent theme text keeps its alpha during interpolation;
        // readability correction applies only to opaque semantic foregrounds.
        const QVariantMap translucent{
            {"palette", QVariantMap{{"text", "#20000000"}, {"secondaryText", "#40000000"}}},
            {"floating", QVariantMap{{"text", "#20000000"}, {"secondaryText", "#40000000"}}}};
        QVERIFY(theme.overrides().put("alpha-test", {{"light", translucent}, {"dark", translucent}},
                                      0, {}));
        QTest::qWait(80);
        QVERIFY(theme.colorTransitionActive());
        QVERIFY(theme.text().alpha() < 255 && theme.secondaryText().alpha() < 255 &&
                theme.floatingText().alpha() < 255 && theme.floatingSecondaryText().alpha() < 255);
        QTRY_VERIFY(!theme.colorTransitionActive());
        QCOMPARE(theme.text(), QColor("#20000000"));
        theme.overrides().remove("alpha-test");
        // Exercise window retirement last: Cocoa's native minimize completion
        // can arrive after Qt has already published its requested state.
        theme.setMotionEnabled(false);
        theme.selectEcho();
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.useCoverAccent();
        theme.setCoverColor(QColor("#4362d8"));
        theme.setMotionEnabled(true);
        theme.setCoverColor(QColor("#d03050"));
        QTest::qWait(30);
        theme.setMotionEnabled(false);
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#d03050"), dark));
        QVERIFY(!theme.colorTransitionActive());
        theme.setMotionEnabled(true);
        theme.setCoverColor(QColor("#20b060"));
        QTest::qWait(90);
        window->hide();
        QTRY_VERIFY_WITH_TIMEOUT(!theme.colorTransitionActive(), 50);
        QCOMPARE(theme.accent(), target);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(Test::prepareNativeInput(window));
        render(window);
        QVERIFY(!theme.colorTransitionActive());
        auto *resumedFill = button->property("background").value<QQuickItem *>();
        QVERIFY(resumedFill);
        const auto resumed = resumedFill->property("color").value<QColor>();
        QVERIFY(qAbs(resumed.red() - target.red()) < 3 &&
                qAbs(resumed.green() - target.green()) < 3 &&
                qAbs(resumed.blue() - target.blue()) < 3);
        theme.setCoverColor(QColor("#d03050"));
        window->showMinimized();
        QTRY_VERIFY_WITH_TIMEOUT(!theme.colorTransitionActive(), 50);
        theme.setAccent(QColor("#7085c4"));
        QVERIFY(!theme.colorTransitionActive());
        auto *hiddenFill = button->property("background").value<QQuickItem *>();
        QVERIFY(hiddenFill);
        auto *feedback = hiddenFill->findChild<QObject *>("actionColorFeedback");
        QVERIFY(feedback);
        QTRY_VERIFY_WITH_TIMEOUT(!feedback->property("running").toBool(), 50);
        window->showNormal();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_VERIFY(window->isVisible() && window->windowState() != Qt::WindowMinimized &&
                    window->visibility() != QWindow::Minimized);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(!theme.colorTransitionActive());
        QCOMPARE(warnings.size(), 0);
        qInfo() << "Shared palette intermediate frames" << frames;
    }
    void defaultBrandAccentIsBlue()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("preferences.ini"));
        ThemeStore theme(preferences);
        const QColor brand("#0071e3");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QCOMPARE(theme.accent(), brand);
            QCOMPARE(theme.previewPalette(theme.dark(), {}, false).value("accent").value<QColor>(),
                     brand);
            QCOMPARE(theme.previewPalette(theme.dark(), QColor("#abcdef"), true)
                         .value("accent")
                         .value<QColor>(),
                     QColor("#abcdef"));
        }
        theme.setAccent(QColor("#20b060"));
        ThemeStore restored(preferences);
        QCOMPARE(restored.customColor(), QColor("#20b060"));
        theme.resetAppearanceAdjustments();
        QCOMPARE(theme.accent(), brand);
        const auto imagePath = directory.filePath("background.png");
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(QColor("#d03050"));
        QVERIFY(image.save(imagePath));
        theme.importBackground(QUrl::fromLocalFile(imagePath));
        QTRY_VERIFY(!theme.imageImporting());
        QVERIFY(theme.imageError().isEmpty());
        QCOMPARE(theme.accent(), brand);
        const QColor chosen("#20b060");
        theme.setAccent(chosen);
        QCOMPARE(theme.accent(), chosen);
        theme.resetBackgroundAdjustments();
        QCOMPARE(theme.accent(), chosen);
        QVERIFY(theme.applyBackground());
        auto saved =
            QJsonDocument::fromJson(preferences.value("appearance/preferences").toByteArray())
                .object();
        auto draft = saved.value("draft").toObject();
        QVERIFY(!draft.contains("accent"));
        // A stale draft field must not override any of the three profile choices.
        draft["accent"] = "#aa1122";
        saved["draft"] = draft;
        preferences.setValue("appearance/preferences", QJsonDocument(saved).toJson());
        ThemeStore reopened(preferences);
        QCOMPARE(reopened.themeKey(), QString("custom"));
        QCOMPARE(reopened.accent(), chosen);
        reopened.useCoverAccent();
        QCOMPARE(reopened.accentSource(), QString("cover"));
        reopened.useThemeAccent();
        QCOMPARE(reopened.accent(), brand);
        reopened.setAccent(chosen);
        reopened.resetBuiltinProfile("custom");
        QCOMPARE(reopened.accent(), brand);
    }
    void trackAccentWaitsForReplacementArtwork_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("zoom");
        QTest::newRow("light-100") << false << 1.;
        QTest::newRow("light-125") << false << 1.25;
        QTest::newRow("dark-100") << true << 1.;
        QTest::newRow("dark-125") << true << 1.25;
    }
    void trackAccentWaitsForReplacementArtwork()
    {
        QFETCH(bool, dark);
        QFETCH(double, zoom);
        ThemeSession session;
        session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        for (int step = 0; step < qRound((zoom - 1) * 20); ++step)
            session.shell.zoomIn();
        session.theme.useCoverAccent();
        QVERIFY(session.create());
        PlaybackService playback(session.api, session.preferences);
        playback.preferences()->setAutoNext(false);
        // Same binding as AccountBootstrap; all observers see every published
        // state, including synchronous selection and asynchronous decode.
        connect(&playback, &PlaybackService::changed, &session.theme,
                [&] { session.theme.setCoverColor(playback.coverColor()); });
        QSignalSpy closed(&playback, &PlaybackService::closed);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QHash<QString, QPointer<QTcpSocket>> requests;
        QList<QColor> colors;
        const auto shutdown = qScopeGuard([&] {
            playback.shutdown();
            (void)QTest::qWaitFor([&] { return !closed.isEmpty(); }, 15000);
        });
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, &server, [&, socket] {
                    const auto bytes =
                        socket->property("request").toByteArray() + socket->readAll();
                    socket->setProperty("request", bytes);
                    if (bytes.contains("\r\n\r\n"))
                        requests.insert(QString::fromLatin1(bytes.split(' ').value(1)), socket);
                });
            }
        });
        const auto respond = [&](const QString &path, const QColor &color) {
            auto *socket = requests.value(path).data();
            if (!socket || socket->state() != QAbstractSocket::ConnectedState)
                return false;
            QImage image(32, 32, QImage::Format_RGB32);
            image.fill(color);
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            if (!image.save(&buffer, "PNG"))
                return false;
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                          QByteArray::number(bytes.size()) + "\r\nConnection: close\r\n\r\n" +
                          bytes);
            socket->disconnectFromHost();
            return true;
        };
        const auto song = [&](int index, const QString &path) {
            PlaybackTrack track;
            track.id = QString::number(index);
            track.title = QString("Artwork %1").arg(index);
            track.localPath = session.directory.filePath(QString("missing-%1.wav").arg(index));
            if (!path.isEmpty())
                track.cover = QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path);
            return track;
        };
        const auto capture = [&](const QString &stage) {
            render(session.window);
            const auto directory = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
            if (directory.isEmpty())
                return true;
            QDir().mkpath(directory);
            return session.window->grabWindow().save(
                directory + QString("/track-accent-%1-%2.png").arg(QTest::currentDataTag(), stage));
        };
        const QColor red("#d03050"), green("#20b060");
        playback.playTracks({song(1, "/red")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/red"));
        QVERIFY(respond("/red", red));
        QTRY_COMPARE(playback.coverColor(), red);
        QVERIFY(capture("red"));
        connect(&playback, &PlaybackService::changed, &playback,
                [&] { colors.append(playback.coverColor()); });
        playback.playTracks({song(2, "/blue")}, 0, "Artwork", "artwork-test");
        const auto retired = PlaybackServiceTestAccess::artworkSequence(playback);
        QTRY_VERIFY(requests.contains("/blue"));
        QCOMPARE(playback.coverColor(), red);
        QTRY_COMPARE(session.theme.accent(), normalizeAccent(red, dark));
        QVERIFY(capture("waiting"));
        // Select again before the previous HTTP response arrives.
        playback.playTracks({song(3, "/green")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/green"));
        PlaybackServiceTestAccess::lateArtwork(playback, retired);
        QCOMPARE(playback.coverColor(), red);
        QVERIFY(respond("/green", green));
        QTRY_COMPARE(playback.coverColor(), green);
        QTRY_COMPARE(session.theme.accent(), normalizeAccent(green, dark));
        QVERIFY(capture("green"));
        // Waiting for replacement pixels must not flash the default accent.
        QVERIFY(!colors.isEmpty());
        for (const auto &color : colors)
            QVERIFY(color == red || color == green);
        // A terminal empty source, network failure or achromatic image must
        // release the previous song's accent instead of retaining it forever.
        const QColor brand("#0071e3");
        playback.playTracks({song(4, {})}, 0, "Artwork", "artwork-test");
        playback.loadCurrentArtwork();
        QTRY_COMPARE(playback.coverColor(), brand);
        playback.playTracks({song(5, "/before-failure")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/before-failure"));
        QVERIFY(respond("/before-failure", red));
        QTRY_COMPARE(playback.coverColor(), red);
        playback.playTracks({song(6, "/failure")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/failure"));
        QCOMPARE(playback.coverColor(), red);
        // An explicit HTTP error finishes the request deterministically. A bare
        // socket close can trigger Qt's transparent GET retry until its timeout.
        requests.value("/failure")
            ->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: "
                    "close\r\n\r\n");
        requests.value("/failure")->disconnectFromHost();
        QTRY_COMPARE(playback.coverColor(), brand);
        playback.playTracks({song(7, "/before-gray")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/before-gray"));
        QVERIFY(respond("/before-gray", green));
        QTRY_COMPARE(playback.coverColor(), green);
        playback.playTracks({song(8, "/gray")}, 0, "Artwork", "artwork-test");
        QTRY_VERIFY(requests.contains("/gray"));
        QCOMPARE(playback.coverColor(), green);
        QVERIFY(respond("/gray", QColor("#808080")));
        QTRY_COMPARE(playback.coverColor(), brand);
        QVERIFY(!playback.coverPng().isEmpty());
        QTRY_COMPARE(session.theme.accent(), normalizeAccent(brand, dark));
        QVERIFY(capture("fallback-blue"));
        PlaybackServiceTestAccess::lateArtwork(playback, retired);
        QCOMPARE(playback.coverColor(), brand);
        // A regenerated theme cover must keep both its texture and rounded
        // presentation while Image.Loading. Exercise every themed recipe
        // through the same controlled network delay, with real rendered pixels.
        const QStringList recipes{"Music/ThemedIconCover", "Discovery/DiscoveryThemedCover",
                                  "Discovery/FreeListenCover"};
        const bool gpuRendering =
            session.window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;
        for (int index = 0; index < recipes.size(); ++index) {
            QQmlComponent component(&session.engine,
                                    QUrl("qrc:/qt/qml/EchoMusic/" + recipes[index] + ".qml"));
            QVariantMap properties{
                {"width", 120}, {"height", 120}, {"x", 350}, {"y", 100}, {"z", 10000}};
            if (index == 0)
                properties.insert("iconPath", "M9 18V5l12-2v13");
            QScopedPointer<QQuickItem> cover(
                qobject_cast<QQuickItem *>(component.createWithInitialProperties(properties)));
            QVERIFY2(cover, qPrintable(component.errorString()));
            cover->setParentItem(session.window->contentItem());
            cover->setTransformOrigin(QQuickItem::TopLeft);
            cover->setScale(zoom);
            QTRY_COMPARE(cover->property("status").toInt(), 1); // Image.Ready
            render(session.window);
            const qreal dpr = qreal(session.window->grabWindow().width()) / session.window->width();
            const QRect region(qRound((350 + 5 * zoom) * dpr), qRound((100 + 5 * zoom) * dpr),
                               qRound(110 * zoom * dpr), qRound(110 * zoom * dpr));
            const auto before = session.window->grabWindow().copy(region);
            QVERIFY(capture(QString("cover-%1-before").arg(index)));
            QPointer<QQuickItem> mask = visual(cover.data(), "coverMaskEffect");
            QVERIFY(mask);
            const auto path = QString("/theme-cover-%1").arg(index);
            cover->setProperty("source",
                               QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
            QTRY_VERIFY(requests.contains(path));
            QCOMPARE(cover->property("status").toInt(), 2); // Image.Loading
            QVERIFY(cover->property("hasArtwork").toBool());
            QCOMPARE(visual(cover.data(), "coverMaskEffect"), mask.data());
            render(session.window);
            if (gpuRendering)
                QCOMPARE(session.window->grabWindow().copy(region), before);
            QVERIFY(capture(QString("cover-%1-waiting").arg(index)));
            QVERIFY(respond(path, green));
            QTRY_COMPARE(cover->property("status").toInt(), 1);
            render(session.window);
            QVERIFY(capture(QString("cover-%1-ready").arg(index)));
            if (gpuRendering)
                QTRY_VERIFY_WITH_TIMEOUT(
                    (session.window->update(), session.window->grabWindow().copy(region) != before),
                    3000);
            cover->setProperty("resourceActive", false);
            QTRY_VERIFY(!visual(cover.data(), "coverMaskEffect"));
            QVERIFY(!cover->property("hasArtwork").toBool());
        }
        playback.stop();
        QCOMPARE(playback.coverColor(), brand);
        playback.queue()->clear();
        QVERIFY(!playback.coverColor().isValid());
        QVERIFY(!playback.hasTrack());
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void coverAndAppearancePreferencesShareTheProductionStore()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("preferences.ini"));
        ThemeStore theme(preferences);
        theme.setMode(ThemeStore::Light);
        theme.setFloatingFrosted(true);
        theme.useCoverAccent();
        theme.setCoverColor(QColor("#eb8080"));
        QCOMPARE(theme.accentSource(), QString("cover"));
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#eb8080"), false));
        theme.setCoverAtmosphere(true);
        theme.setAtmosphereHeight(10);
        theme.setAtmosphereStrength(999);
        theme.setTransparency(125);
        QVERIFY(!theme.liquidGlass());
        QVERIFY(Test::registerGlassTheme(theme.extensions(), directory));
        QVERIFY(theme.extensions()->chooseTheme(Test::glassThemeKey));
        QVERIFY(!theme.floatingFrosted());
        theme.setFloatingFrosted(true);
        theme.setWindowFrosted(true);
        ThemeStore reopened(preferences);
        QCOMPARE(reopened.accentSource(), QString("cover"));
        QVERIFY(reopened.coverAtmosphere());
        QCOMPARE(reopened.atmosphereHeight(), 20);
        QCOMPARE(reopened.atmosphereStrength(), 200);
        QCOMPARE(reopened.transparency(), 100);
        QVERIFY(reopened.floatingFrosted());
        QVERIFY(!reopened.liquidGlass());
        QVERIFY(Test::registerGlassTheme(reopened.extensions(), directory));
        QVERIFY(reopened.liquidGlass());
        reopened.setFloatingFrosted(false);
        QVERIFY(reopened.liquidGlass());
        QVERIFY(!reopened.windowFrosted());
        reopened.resetAppearanceAdjustments();
        QCOMPARE(reopened.accentSource(), QString("theme"));
        QVERIFY(!reopened.coverAtmosphere());
        QCOMPARE(reopened.transparency(), 0);
        QVERIFY(!reopened.floatingFrosted());
        QVERIFY(reopened.liquidGlass());
        reopened.selectEcho();
        QVERIFY(!reopened.liquidGlass());
        QVERIFY(!reopened.windowFrosted());
    }
#ifdef Q_OS_MACOS
    void shellFontPreparationIsScopedAndKeepsTextPixels()
    {
        ThemeSession session;
        session.theme.attachToEngine(session.engine);
        session.theme.setMotionEnabled(false);
        QQmlComponent component(&session.engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
Window {
    width: 480; height: 150
    color: Theme.main
    Column {
        Text { text: "歌曲推荐 Music"; font: Theme.spacedFont(24, Theme.semiboldWeight, -.6); color: Theme.text }
        Text { text: "正在播放 · 中文歌曲"; font: Theme.font(14, Theme.boldWeight); color: Theme.text }
        Text { text: "搜索音乐 123"; font: Theme.font(13, Theme.mediumWeight); color: Theme.text }
        Text { text: "最近播放"; font: Theme.font(12, Theme.regularWeight); color: Theme.secondaryText }
    }
})",
                          QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        QVERIFY(!prepareShellFontMetrics(*window, session.theme));
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        for (const int scale : {100, 125}) {
            session.theme.setMode(scale == 100 ? ThemeStore::Light : ThemeStore::Dark);
            session.theme.setGlobalFontSizeScale(scale);
            session.theme.setGlobalFontWeightOffset(scale - 100);
            render(window);
            const auto before = window->grabWindow();
            QVERIFY(!before.isNull());
            auto scope = prepareShellFontMetrics(*window, session.theme);
            QVERIFY(scope);
            for (int frame = 0; frame < 12; ++frame)
                render(window);
            scope.reset();
            QCOMPARE(window->grabWindow(), before);
            // Entry can interrupt preparation with a queued GUI callback.
            scope = prepareShellFontMetrics(*window, session.theme);
            window->grabWindow();
            scope.reset();
            render(window);
            QCOMPARE(window->grabWindow(), before);
        }
    }
#endif
    void fractionalSourceFontSizeKeepsFamilyAndWeight()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("font.ini"));
        ThemeStore theme(preferences);
        const auto base = theme.applicationFont();
        const auto whole = theme.styledFont(base, 25, 650, 0.1, false, false);
        const auto half = theme.styledFont(base, 12.5, 650, 0.1, false, false);
        QCOMPARE(whole.pixelSize(), 25);
        // The fractional path converts through QFontInfo, which needs a font
        // engine to report points per pixel. The offscreen platform can expose
        // no font database at all.
        if (QFontDatabase::families().isEmpty())
            QSKIP("This platform exposes no font database to measure");
        QVERIFY(qAbs(half.pointSizeF() * 2 - QFontInfo(whole).pointSizeF()) < 0.01);
        QCOMPARE(half.families(), base.families());
        QCOMPARE(half.weight(), QFont::Weight(650));
        QCOMPARE(half.letterSpacing(), whole.letterSpacing());
    }
    void lyricFontsPersistAndResolveIndependently()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("fonts.ini"));
        ThemeStore theme(preferences);
        const auto system = uiFont("system-ui");
        QString selected;
        for (const auto &family : theme.fontFamilies()) {
            if (family != system.families().first()) {
                selected = family;
                break;
            }
        }
        // Per-surface lyric fonts can only be told apart when the platform
        // offers a second installed family to select.
        if (selected.isEmpty())
            QSKIP("This platform exposes no alternative font family");
        QVERIFY(!selected.isEmpty());
        theme.setGlobalFont(selected);
        QCOMPARE(theme.lyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.desktopLyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.miniLyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.taskbarLyricBaseFont(), theme.applicationFont());
        theme.setLyricFont("system-ui");
        theme.setDesktopLyricFont(selected);
        theme.setMiniLyricFont("system-ui");
        theme.setTaskbarLyricFont(selected);
        theme.setGlobalFont("system-ui");
        QCOMPARE(theme.lyricBaseFont(), system);
        QCOMPARE(theme.desktopLyricBaseFont().families().first(), selected);
        QCOMPARE(theme.miniLyricBaseFont(), system);
        QCOMPARE(theme.taskbarLyricBaseFont().families().first(), selected);
        theme.setGlobalFont(selected);
        QCOMPARE(theme.lyricBaseFont(), system);
        QCOMPARE(theme.miniLyricBaseFont(), system);
        {
            ThemeStore restored(preferences);
            QCOMPARE(restored.globalFont(), selected);
            QCOMPARE(restored.lyricFont(), QString("system-ui"));
            QCOMPARE(restored.desktopLyricFont(), selected);
            QCOMPARE(restored.miniLyricFont(), QString("system-ui"));
            QCOMPARE(restored.taskbarLyricFont(), selected);
            QCOMPARE(restored.desktopLyricBaseFont().families(), uiFont(selected).families());
        }
        theme.setLyricFont("follow");
        theme.setDesktopLyricFont("follow");
        theme.setMiniLyricFont("follow");
        theme.setTaskbarLyricFont("follow");
        QCOMPARE(theme.lyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.desktopLyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.miniLyricBaseFont(), theme.applicationFont());
        QCOMPARE(theme.taskbarLyricBaseFont(), theme.applicationFont());
        theme.setMiniLyricFont("EchoMissingFont-NotInstalled");
        QCOMPARE(theme.miniLyricFont(), QString("follow"));
        theme.setGlobalFont("system-ui");
    }
    void productionShellAndThemeTextFollowGlobalTypography()
    {
        ThemeSession session;
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QVERIFY(session.create());
        QTRY_VERIFY(session.item("themeCenterPage"));
        struct Sample
        {
            QPointer<QQuickItem> item;
            QFont font;
        };
        QList<Sample> samples;
        const auto collect = [&](auto &&self, QQuickItem *item) -> void {
            const auto font = item->property("font");
            if (font.canConvert<QFont>() && !item->property("text").toString().isEmpty())
                samples.append({item, font.value<QFont>()});
            for (auto *child : item->childItems())
                self(self, child);
        };
        collect(collect, session.window->contentItem());
        QVERIFY(samples.size() >= 20);
        const auto selected = QFontDatabase::hasFamily(QStringLiteral("Helvetica"))
                                  ? QStringLiteral("Helvetica")
                                  : QFontDatabase::families().value(0);
        for (const auto &preference : {selected, QStringLiteral("system-ui")}) {
            session.theme.setGlobalFont(preference);
            QTRY_COMPARE(session.window->property("font").value<QFont>().families(),
                         session.theme.applicationFont().families());
            for (const auto &sample : samples) {
                QVERIFY(sample.item);
                QTRY_COMPARE(sample.item->property("font").value<QFont>().families(),
                             session.theme.applicationFont().families());
                const auto font = sample.item->property("font").value<QFont>();
                QCOMPARE(font.pixelSize(), sample.font.pixelSize());
                QCOMPARE(font.weight(), sample.font.weight());
                QCOMPARE(font.letterSpacing(), sample.font.letterSpacing());
            }
        }
        QCOMPARE(warnings.count(), 0);
    }

    void initTestCase()
    {
        QQuickStyle::setStyle("Basic");
        configureUiTypography();
    }
    void init()
    {
        // Some Qt property binding warnings bypass QQmlEngine::warnings.
        // Do not accept a passing UI assertion with runtime QML diagnostics.
        QTest::failOnWarning(QRegularExpression(".*(?:QML|Binding loop detected|QQuickItem:).*"));
    }
    void originalColorGolden_data()
    {
        QTest::addColumn<QJsonObject>("sample");
        QFile input(QStringLiteral(ECHO_THEME_GOLDEN));
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto document = QJsonDocument::fromJson(input.readAll()).object();
        int index = 0;
        for (const auto &sample : document.value("cases").toArray())
            QTest::newRow(qPrintable(QString::number(index++))) << sample.toObject();
        QCOMPARE(index, 176);
    }
    void originalColorGolden()
    {
        QFETCH(QJsonObject, sample);
        const bool dark = sample.value("dark").toBool();
        const QColor seed(sample.value("seed").toString());
        const auto normalized = normalizeAccent(seed, dark);
        QCOMPARE(normalized.name(), sample.value("normalized").toString());
        QList<QColor> surfaces;
        for (const auto &surface : sample.value("surfaces").toArray())
            surfaces.append(QColor(surface.toString()));
        // Both normalized custom colors and unnormalized theme accents must match.
        for (bool raw : {false, true}) {
            const auto expected = sample.value(raw ? "rawPalette" : "palette").toObject();
            const auto actual = accentPalette(raw ? seed : normalized, dark, surfaces);
            QCOMPARE(actual.primary.name(), expected.value("primary").toString());
            QCOMPARE(actual.atmosphere.name(), expected.value("atmosphere").toString());
            QCOMPARE(actual.primaryText.name(), expected.value("primaryText").toString());
            QCOMPARE(actual.onPrimary.name(), expected.value("onPrimary").toString());
            QCOMPARE(actual.hover.name(), expected.value("hover").toString());
            QCOMPARE(actual.pressed.name(), expected.value("pressed").toString());
            QCOMPARE(actual.subtle.name(), expected.value("subtle").toString());
            QCOMPARE(actual.onSubtle.name(), expected.value("onSubtle").toString());
        }
    }
    void windowControlsOnEveryTheme()
    {
        ThemeSession session;
        session.shell.setMotionEnabled(false);
        QVERIFY(session.create());
        session.theme.setMotionEnabled(false);
        QVERIFY(Test::prepareNativeInput(session.window));
        QTRY_VERIFY(session.item("themeCenterPage") &&
                    session.item("themeCenterPage")->property("pageActive").toBool());
        session.theme.setMode(ThemeStore::Dark);
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        int amount = 10;
        const QStringList keys{"echo", "solid", "custom"};
        for (const auto &key : keys) {
            if (key == "custom")
                session.window->resize(1100, 780);
            QTRY_VERIFY(session.settingsAction(key));
            QVERIFY(QMetaObject::invokeMethod(session.settingsAction(key), "click"));
            QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
            QPointer<QObject> dialog = session.dialog();
            // The popup can open before the route has incubated its form delegates.
            QTRY_VERIFY(dialog && dialog->property("bodyItem").value<QQuickItem *>() &&
                        session.item("skinTransparencyControl") &&
                        session.item("windowFrostControl") && session.item("accentSourceControl"));
            render(session.window);
            auto *viewport = session.item("builtinSettingsViewport");
            auto *frost = session.item("windowFrostControl");
            QCOMPARE(session.item("skinSwatch-0") != nullptr, key == "solid");
            QTRY_VERIFY(session.item("panelOpacityControl"));
            auto *panel = session.item("panelOpacityControl");
            if (key != "custom") {
                auto *shade = session.item("backgroundShadeControl");
                QVERIFY(shade && shade->isVisible());
                QCOMPARE(shade->property("maximum").toInt(), 85);
                auto *slider = shade->findChild<QQuickItem *>("themeRangeSlider");
                QVERIFY(slider);
                slider->forceActiveFocus();
                QTest::keyClick(session.window, Qt::Key_Right);
                QTRY_COMPARE(session.theme.builtinProfile(key).value("backgroundShade").toInt(), 1);
                QCOMPARE(session.theme.backgroundShade(), 1);
            }
            QVERIFY(panel->isVisible());
            QCOMPARE(panel->property("value").toInt(), 50);
            auto *range = session.item("skinTransparencyControl");
            QVERIFY(viewport && range && frost);
            auto *slider = range->findChild<QQuickItem *>("themeRangeSlider");
            QVERIFY(slider);
            QCOMPARE(range->property("value").toInt(), 0);
            QVERIFY(!frost->property("checked").toBool());
            session.theme.setWindowFrostCapability(false, {});
            QTRY_VERIFY(!frost->isEnabled());
            QTRY_VERIFY(session.item("windowFrostHint") &&
                        session.item("windowFrostHint")->isVisible());
            session.theme.setWindowFrostCapability(true, {});
            QTRY_VERIFY(frost->isEnabled());
            render(session.window);
            if (key == "echo")
                QVERIFY(viewport->property("contentHeight").toReal() <= viewport->height() + 1);
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                QVERIFY(session.window->grabWindow().save(captures + "/" + key + "-settings.png"));
            }
            if (key == "custom") {
                QVERIFY(!session.item("backgroundAccentAction"));
                QVERIFY(session.item("backgroundTextAction"));
                auto *mode = session.item("themeColorModeControl");
                auto *accent = session.item("accentSourceControl");
                QVERIFY(mode && accent);
                QPointer<QQuickItem> editor = session.item("themeImageEditor");
                auto *divider = session.item("themeEditorDivider");
                QVERIFY(editor && divider);
                const auto splitLayout = [&] {
                    return editor && divider->isVisible() && divider->height() > 250 &&
                           editor->mapToScene({editor->width(), 0}).x() <
                               divider->mapToScene({0, 0}).x() &&
                           divider->mapToScene({0, 0}).x() < viewport->mapToScene({0, 0}).x();
                };
                QTRY_VERIFY(splitLayout());
                const auto formWidth = mode->width();
                QVERIFY(qAbs(editor->width() / (editor->width() + formWidth) - 0.65) < 0.01);
                const auto previewSize = editor->size();
                QVERIFY(mode->width() >= viewport->width() - 25);
                QVERIFY(mode->mapToScene({0, 0}).y() < accent->mapToScene({0, 0}).y());
                QCOMPARE(mode->mapToScene({0, 0}).x(), accent->mapToScene({0, 0}).x());
                accent->forceActiveFocus();
                QTest::keyClick(session.window, Qt::Key_Down);
                QTest::keyClick(session.window, Qt::Key_Return);
                QTRY_COMPARE(session.theme.builtinProfile(key).value("accentSource").toString(),
                             QString("cover"));
                QTest::keyClick(session.window, Qt::Key_Down);
                QTest::keyClick(session.window, Qt::Key_Return);
                QTRY_VERIFY(session.item("customAccentAction") &&
                            session.item("customAccentAction")->isVisible());
                QCOMPARE(session.theme.accentSource(), QString("theme"));
                render(session.window);
                QCOMPARE(editor->size(), previewSize);
                if (!captures.isEmpty())
                    QVERIFY(session.window->grabWindow().save(captures + "/custom-accent.png"));
                session.window->resize(800, 750);
                for (int i = 0; i < 5; ++i)
                    session.shell.zoomIn();
                QTRY_VERIFY(mode->mapToScene(QPointF{}).y() < accent->mapToScene(QPointF{}).y());
                QTRY_COMPARE(mode->mapToScene(QPointF{}).x(), accent->mapToScene(QPointF{}).x());
                render(session.window);
                QTRY_VERIFY(splitLayout());
                if (!captures.isEmpty())
                    QVERIFY(session.window->grabWindow().save(captures + "/custom-zoom.png"));
                const auto previewOrigin = editor->mapToScene({0, 0});
                QTRY_VERIFY(viewport->property("contentHeight").toReal() > viewport->height());
                viewport->setProperty("contentY", viewport->property("contentHeight").toReal() -
                                                      viewport->height());
                render(session.window);
                QCOMPARE(editor->mapToScene({0, 0}), previewOrigin);
                QVERIFY(editor->width() >= mode->width());
                if (!captures.isEmpty())
                    QVERIFY(session.window->grabWindow().save(captures + "/custom-scroll.png"));
                viewport->setProperty("contentY", 0);
                session.window->resize(500, 600);
                QTRY_VERIFY(!divider->isVisible());
                QTRY_VERIFY(editor && editor->mapToScene({0, editor->height()}).y() <
                                          range->mapToScene({0, 0}).y());
                render(session.window);
                if (!captures.isEmpty())
                    QVERIFY(session.window->grabWindow().save(captures + "/custom-narrow.png"));
                session.window->resize(800, 750);
                QTRY_VERIFY(splitLayout());
            }
            const auto top =
                range->mapToItem(viewport, QPointF{}).y() + viewport->property("contentY").toReal();
            viewport->setProperty("contentY",
                                  qBound(0., top - 50,
                                         qMax(0., viewport->property("contentHeight").toReal() -
                                                      viewport->height())));
            render(session.window);
            QVERIFY(Test::settleNativeItem(frost));
            click(session.window, frost);
            QTRY_VERIFY(frost->property("checked").toBool());
            slider->forceActiveFocus();
            for (int i = 0; i < amount; ++i)
                QTest::keyClick(session.window, Qt::Key_Right);
            QTRY_COMPARE(range->property("value").toInt(), amount);
            QCOMPARE(session.theme.themeKey(), "echo");
            QCOMPARE(session.theme.transparency(), 10);
            QVERIFY(session.theme.windowFrosted());
            auto *modeControl = session.item("themeColorModeControl");
            QVERIFY(modeControl);
            auto *options = modeControl->property("optionModel").value<EchoSelectModel *>();
            QVERIFY(options);
            QCOMPARE(options->count(), 4);
            QVERIFY(options->optionForValue("default").isEmpty());
            QTRY_COMPARE(modeControl->property("currentText").toString(), "跟随软件设置");
            modeControl->forceActiveFocus();
            QTest::keyClick(session.window, Qt::Key_Down);
            QTRY_VERIFY(modeControl->property("popupActive").toBool());
            if (!captures.isEmpty() && key == "echo") {
                render(session.window);
                QVERIFY(session.window->grabWindow().save(captures + "/echo-modes.png"));
            }
            QTest::keyClick(session.window, Qt::Key_Return);
            QTRY_COMPARE(modeControl->property("currentText").toString(), "跟随系统");
            QCOMPARE(session.theme.builtinProfile(key).value("colorMode").toString(), "system");
            QCOMPARE(session.theme.mode(), ThemeStore::Dark);
            auto *panelSlider = panel->findChild<QQuickItem *>("themeRangeSlider");
            QVERIFY(panelSlider);
            panelSlider->forceActiveFocus();
            QTest::keyClick(session.window, Qt::Key_Right);
            QTRY_COMPARE(session.theme.builtinProfile(key).value("panelOpacity").toInt(), 51);
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog);
            amount += 5;
        }
        amount = 10;
        for (const auto &key : keys) {
            const auto values = session.theme.builtinProfile(key);
            QCOMPARE(values.value("transparency").toInt(), amount);
            QCOMPARE(values.value("panelOpacity").toInt(), 51);
            QVERIFY(values.value("windowFrosted").toBool());
            session.theme.resetBuiltinProfile(key);
            const auto defaults = session.theme.builtinProfile(key);
            QCOMPARE(defaults.value("transparency").toInt(), 0);
            QVERIFY(!defaults.value("windowFrosted").toBool());
            amount += 5;
        }
    }
    void independentBuiltinProfiles()
    {
        QTemporaryDir temp;
        SettingsStore settings(temp.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMode(ThemeStore::Light);
        QVERIFY(theme.patchBuiltinProfile("solid", {{"colorMode", "dark"},
                                                    {"seedColor", "#ff1177"},
                                                    {"transparency", 56},
                                                    {"backgroundShade", 35},
                                                    {"windowFrosted", true},
                                                    {"floatingFrosted", true}}));
        QVERIFY(!theme.patchBuiltinProfile("echo", {{"backgroundShade", 86}}));
        QVERIFY(!theme.patchBuiltinProfile("echo", {{"backgroundShade", -1}}));
        QVERIFY(!theme.patchBuiltinProfile("echo", {{"backgroundShade", 1.5}}));
        QVERIFY(!theme.patchBuiltinProfile("echo", {{"transparency", 101}}));
        QVERIFY(!theme.patchBuiltinProfile("echo", {{"windowFrosted", 1}}));
        QVERIFY(!theme.patchBuiltinProfile("custom", {{"coverAtmosphere", true}}));
        QVERIFY(!theme.patchBuiltinProfile("custom", {{"seedColor", "#ff1177"}}));
        QVERIFY(!theme.selectBuiltinTheme("transparent"));
        QVERIFY(!theme.selectBuiltinTheme("frosted"));
        QCOMPARE(theme.themeKey(), "echo");
        QVERIFY(!theme.dark() && !theme.colorModeOverridden());
        QVERIFY(theme.selectBuiltinTheme("solid"));
        QVERIFY(theme.windowFrosted() && theme.floatingFrosted() && theme.dark());
        QCOMPARE(theme.mode(), ThemeStore::Light);
        QCOMPARE(theme.colorModeOverrideOwner(), "纯色");
        QCOMPARE(theme.accent(), QColor("#ff1177"));
        QCOMPARE(theme.transparency(), 56);
        QCOMPARE(theme.backgroundShade(), 35);
        theme.selectEcho();
        QCOMPARE(theme.backgroundShade(), 0);
        QVERIFY(!theme.dark() && !theme.windowFrosted() && !theme.floatingFrosted());
        QCOMPARE(theme.transparency(), 0);
        ThemeStore restored(settings);
        QCOMPARE(restored.builtinProfile("solid").value("transparency").toInt(), 56);
        QCOMPARE(restored.builtinProfile("solid").value("backgroundShade").toInt(), 35);
        restored.resetBuiltinProfile("solid");
        QCOMPARE(restored.builtinProfile("solid").value("backgroundShade").toInt(), 0);
        QCOMPARE(restored.builtinProfile("solid").value("transparency").toInt(), 0);
        QCOMPARE(restored.themeKey(), "echo");
        QVERIFY(!restored.selectBuiltinTheme("custom"));
        settings.setValue(
            "appearance/preferences",
            QByteArray(
                R"({"version":4,"theme":"solid","profiles":{"solid":{"transparency":-1,"panelOpacity":24}}})"));
        ThemeStore partial(settings);
        QCOMPARE(partial.panelOpacity(), 24);
        QCOMPARE(partial.transparency(), 0);
        QSignalSpy selection(partial.extensions()->themes(), &QAbstractItemModel::dataChanged);
        partial.selectEcho();
        QCOMPARE(selection.count(), 2);
    }
    void preferenceOwnershipAndReset()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore preferences(temp.filePath("settings.ini"));
        ThemeStore theme(preferences);
        theme.selectSolid(QColor("#abcdef"));
        theme.setMode(ThemeStore::Dark);
        theme.setAccent(QColor("#ff00ff"));
        theme.setPanelOpacity(37);
        QCOMPARE(theme.customColor(), QColor("#ff00ff"));
        QCOMPARE(theme.accent(), normalizeAccent(QColor("#ff00ff"), true));
        ThemeStore reopened(preferences);
        QCOMPARE(reopened.customColor(), theme.customColor());
        QCOMPARE(reopened.accent(), theme.accent());
        QVERIFY(reopened.customAccent());
        reopened.resetAppearanceAdjustments();
        QCOMPARE(reopened.mode(), ThemeStore::Dark); // Original reset does not change mode or skin.
        QCOMPARE(reopened.seedColor(), QColor("#6b9bd1"));
        QCOMPARE(reopened.themeKey(), QString("solid"));
        QCOMPARE(reopened.accent(), QColor("#6b9bd1"));
        QCOMPARE(reopened.panelOpacity(), 50);
        QVERIFY(!reopened.customAccent());
        reopened.setMode(ThemeStore::System);
        reopened.adoptSystemScheme(Qt::ColorScheme::Light);
        QVERIFY(!reopened.dark());
        reopened.adoptSystemScheme(Qt::ColorScheme::Dark);
        QVERIFY(reopened.dark());
        ThemeStore restored(preferences);
        QCOMPARE(restored.mode(), ThemeStore::System);
        EchoColorValue value(nullptr);
        QCOMPARE(value.normalize(" #aBc "), QString("#aabbcc"));
        QCOMPARE(value.normalize("not-a-color"), QString("#0071e3"));
        QCOMPARE(value.normalize("red"), QString("#0071e3"));
    }
    void customEditorUsesTheRealCropAndClosesItsSubsurfaces()
    {
        ThemeSession session;
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = session.item("themeCenterPage")));
        // The item can be discoverable before asynchronous page initialization.
        QTRY_VERIFY(page->isEnabled() && page->property("pageActive").toBool());
        QTRY_VERIFY(session.item("themeCard-custom"));
        QVERIFY(QMetaObject::invokeMethod(session.item("themeCard-custom"), "click"));
        QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
        QTRY_VERIFY(session.item("importBackgroundAction"));
        QCOMPARE(session.theme.themeKey(), "echo");
        QImage source(200, 600, QImage::Format_RGB32);
        source.fill(QColor("#3a70aa"));
        const auto file = session.directory.filePath("portrait.png");
        QVERIFY(source.save(file));
        session.theme.importBackground(QUrl::fromLocalFile(file));
        QTRY_VERIFY(!session.theme.imageImporting());
        auto *whole = session.item("selectWholeBackgroundAction");
        auto *reselect = session.item("reselectBackgroundAction");
        QVERIFY(whole && reselect);
        QTRY_COMPARE(whole->width(), reselect->width());
        for (auto *action : {whole, reselect}) {
            auto *label = visual(action, "buttonLabel");
            QVERIFY(label);
            QTRY_VERIFY(label->width() + .1 >= label->implicitWidth());
        }
        auto *editor = session.item("themeImageEditor");
        auto *artwork = session.item("backgroundCropArtwork");
        auto *selection = session.item("backgroundCropSelection");
        QVERIFY(editor && artwork && selection);
        QTRY_COMPARE(artwork->property("status").toInt(), 1);
        if (qEnvironmentVariableIsSet("ECHO_THEME_SCREENSHOTS")) {
            render(session.window);
            session.window->grabWindow().save(qEnvironmentVariable("ECHO_THEME_SCREENSHOTS") +
                                              "/editor.png");
        }
        QTRY_VERIFY(selection->width() > 0 && selection->height() > 0);
        QTRY_VERIFY(selection->isEnabled());
        render(session.window);
        QVERIFY(Test::prepareNativeInput(session.window));
        QVERIFY(qAbs(artwork->x() - (artwork->parentItem()->width() - artwork->width()) / 2) < 0.1);
        selection->forceActiveFocus();
        QTRY_VERIFY(selection->hasActiveFocus());
        QTest::keyClick(session.window, Qt::Key_Right);
        QVERIFY(session.theme.backgroundCrop().width() > 0);
        click(session.window, session.item("applyBackgroundAction"));
        QTRY_VERIFY(!session.theme.backgroundPreview());
        QTRY_VERIFY(!session.dialog());
        QCOMPARE(session.theme.themeKey(), "custom");
        QVERIFY(QMetaObject::invokeMethod(session.settingsAction("custom"), "click"));
        QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
        QTRY_VERIFY((editor = session.item("themeImageEditor")));
        QTRY_VERIFY((selection = session.item("backgroundCropSelection")));
        auto *reset = session.item("resetBackgroundAction");
        QVERIFY(reset);
        auto *resetLabel = visual(reset, "buttonLabel");
        QVERIFY(resetLabel);
        QTRY_VERIFY(resetLabel->width() + 0.1 >= resetLabel->implicitWidth());
        const auto applied = session.theme.backgroundCrop();
        selection->forceActiveFocus();
        QTest::keyClick(session.window, Qt::Key_Left, Qt::ShiftModifier);
        QTRY_VERIFY(session.theme.backgroundPreview());
        QVERIFY(session.theme.backgroundCrop() != applied);
        const auto pending = session.theme.backgroundCrop();
        auto *divider = session.item("themeEditorDivider");
        QVERIFY(divider && divider->isVisible());
        QPointer<QQuickItem> originalSelection(selection);
        session.window->resize(500, 600);
        QTRY_VERIFY(!divider->isVisible());
        session.window->resize(800, 750);
        QTRY_VERIFY(divider->isVisible());
        QTRY_VERIFY(originalSelection &&
                    originalSelection == session.item("backgroundCropSelection"));
        QCOMPARE(session.theme.backgroundCrop(), pending);
        auto *shade = session.item("backgroundShadeControl");
        QVERIFY(shade);
        auto *shadeSlider = shade->findChild<QQuickItem *>("themeRangeSlider");
        QVERIFY(shadeSlider);
        shadeSlider->forceActiveFocus();
        QTest::keyClick(session.window, Qt::Key_Right);
        QTRY_COMPARE(session.theme.backgroundShade(), 1);
        render(session.window);
        click(session.window, session.item("backgroundTextAction"));
        QPointer<QObject> picker = editor->property("textColorDialog").value<QObject *>();
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(session.dialog(), "close"));
        QTRY_VERIFY(picker.isNull());
        QCOMPARE(session.theme.backgroundCrop(), applied);
        QVERIFY(!session.theme.backgroundPreview());
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        if (!captures.isEmpty()) {
            QDir().mkpath(captures);
            QVERIFY(QMetaObject::invokeMethod(session.settingsAction("custom"), "click"));
            QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
            for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                session.theme.setMode(mode);
                render(session.window);
                QTest::qWait(200);
                QVERIFY(session.window->grabWindow().save(
                    captures + (mode == ThemeStore::Dark ? "/custom-editor-dark.png"
                                                         : "/custom-editor-light.png")));
            }
        }
        QCOMPARE(warnings.count(), 0);
    }
    void landscapeCropToolbarAndPlayerMask()
    {
        ThemeSession session;
        session.shell.setMotionEnabled(false);
        QVERIFY(session.create());
        session.theme.setMotionEnabled(false);
        session.theme.setMode(ThemeStore::Dark);
        session.window->resize(1100, 780);
        QVERIFY(Test::prepareNativeInput(session.window));
        QString path = qEnvironmentVariable("ECHO_THEME_LANDSCAPE");
        if (path.isEmpty()) {
            path = session.directory.filePath("landscape.png");
            QImage image(1280, 720, QImage::Format_RGB32);
            image.fill(QColor("#537aa8"));
            QVERIFY(image.save(path));
        }
        session.theme.importBackground(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!session.theme.imageImporting());
        QVERIFY(session.theme.applyBackground());
        QTRY_VERIFY(session.settingsAction("custom"));
        QVERIFY(QMetaObject::invokeMethod(session.settingsAction("custom"), "click"));
        QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
        QTRY_VERIFY(session.item("backgroundCropHint") && session.item("panelOpacityControl"));
        auto *whole = session.item("selectWholeBackgroundAction");
        auto *reselect = session.item("reselectBackgroundAction");
        auto *hint = session.item("backgroundCropHint");
        auto *art = session.item("backgroundCropArtwork");
        QVERIFY(whole && reselect && art);
        QTRY_COMPARE(art->property("status").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(whole, "click"));
        render(session.window);
        QVERIFY(hint->mapToScene({hint->width(), 0}).x() < whole->mapToScene({0, 0}).x());
        QCOMPARE(whole->mapToScene({0, 0}).y(), reselect->mapToScene({0, 0}).y());
        QVERIFY(art->mapToScene({0, art->height()}).y() < hint->mapToScene({0, 0}).y());
        const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        if (!captures.isEmpty()) {
            QDir().mkpath(captures);
            QTest::qWait(200);
            QVERIFY(session.window->grabWindow().save(captures + "/landscape.png"));
        }
        auto *material = session.item("themePlayerPanelMaterial");
        auto *bar = session.item("playerPanelSurface");
        QVERIFY(material && bar);
        for (const int opacity : {0, 100}) {
            session.theme.setPanelOpacity(opacity);
            QTRY_COMPARE(material->property("color").value<QColor>().alpha(), opacity ? 255 : 0);
            QCOMPARE(bar->opacity(), 1.);
            QCOMPARE(session.theme.backgroundShade(), 0);
        }
        session.window->resize(800, 750);
        for (int i = 0; i < 5; ++i)
            session.shell.zoomIn();
        QTRY_VERIFY(hint->mapToScene({0, hint->height()}).y() < whole->mapToScene({0, 0}).y());
        render(session.window);
        if (!captures.isEmpty())
            QVERIFY(session.window->grabWindow().save(captures + "/landscape-zoom.png"));
    }
    void themeDescriptionHintOnlyWhenTruncated()
    {
        ThemeSession session;
        session.shell.setMotionEnabled(false);
        session.theme.setMotionEnabled(false);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        session.window->resize(800, 750);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = session.item("themeCard-solid")) && card->isVisible());
        // Wait for the compact sidebar and three-column grid before hit testing.
        QTRY_VERIFY(session.item("themeCard-custom") &&
                    session.item("themeCard-custom")->x() > card->x());
        auto *tip = card->findChild<QObject *>("themeDescriptionToolTip");
        QVERIFY(tip);
        auto *label = tip->property("parent").value<QQuickItem *>();
        QVERIFY(label && Test::settleNativeItem(label));
        const auto hover = [&] {
            Test::moveNativePointer(session.window,
                                    label->mapToScene(label->boundingRect().center()).toPoint());
        };
        const auto popup = [&] { return tip->property("popup").value<QObject *>(); };
        const auto capture = [&](const QString &name) {
            const auto captures = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
            if (captures.isEmpty())
                return;
            QVERIFY(QDir().mkpath(captures));
            render(session.window);
            QVERIFY(session.window->grabWindow().save(captures + "/" + name + ".png"));
        };
        const auto size = card->size();
        QCOMPARE(label->property("lineCount").toInt(), 1);
        hover();
        QTRY_VERIFY(card->property("hovered").toBool());
        QVERIFY(!label->property("truncated").toBool());
        QVERIFY(!tip->property("requestedVisible").toBool());
        QVERIFY(!popup());
        const QString twoLines = QStringLiteral("从色板中选择喜欢的颜色，也可以自定义配色。");
        card->setProperty("description", twoLines);
        QTRY_COMPARE(label->property("lineCount").toInt(), 2);
        QVERIFY(!label->property("truncated").toBool());
        QVERIFY(!tip->property("requestedVisible").toBool());
        QVERIFY(!popup());
        QCOMPARE(card->size(), size);
        capture("theme-description-two-lines");
        const QString full =
            twoLines + QStringLiteral("主题会根据所选颜色调整背景、播放栏和文字的明暗。");
        card->setProperty("description", full);
        QTRY_VERIFY(label->property("truncated").toBool());
        QCOMPARE(label->property("lineCount").toInt(), 2);
        QTRY_VERIFY(tip->property("requestedVisible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(tip->property("visible").toBool(), 2000);
        QPointer<QObject> shown = popup();
        QVERIFY(shown);
        QCOMPARE(shown->property("text").toString(), full);
        QCOMPARE(card->size(), size);
        capture("theme-description");
        card->setProperty("description", twoLines);
        QTRY_VERIFY(shown.isNull());
        QVERIFY(!tip->property("requestedVisible").toBool());
        Test::moveNativePointer(session.window, {3, 3});
        session.theme.setGlobalFontSizeScale(125);
        QTRY_VERIFY(card->height() > size.height());
        QTRY_COMPARE(label->property("lineCount").toInt(), 2);
        QVERIFY(!label->property("truncated").toBool());
        card->setProperty("description", full);
        QTRY_VERIFY(label->property("truncated").toBool());
        QCOMPARE(label->property("lineCount").toInt(), 2);
        QVERIFY(Test::settleNativeItem(label));
        hover();
        QTRY_VERIFY(popup() && popup()->property("visible").toBool());
        shown = popup();
        click(session.window, label);
        QTRY_COMPARE(session.theme.themeKey(), "solid");
        QTRY_VERIFY(shown.isNull());
    }

    void catalogActionsRemainVisibleOutsideArtwork()
    {
        ThemeSession session;
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        QQmlComponent component(&session.engine,
                                QUrl("qrc:/qt/qml/EchoMusic/Themes/ThemeCatalogCard.qml"));
        const auto captures = qEnvironmentVariable("ECHO_THEME_CARD_ACTION_CAPTURE_DIR");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            session.theme.setMode(mode);
            for (const bool white : {false, true}) {
                QImage artwork(160, 100, QImage::Format_RGB32);
                artwork.fill(white ? Qt::white : Qt::black);
                const auto path = session.directory.filePath(white ? "white.png" : "black.png");
                QVERIFY(artwork.save(path));
                for (const qreal width : {230., 310.})
                    for (const qreal scale : {1., 1.25}) {
                        QScopedPointer<QObject> owner(component.createWithInitialProperties(
                            {{"themeName", QString("一段很长的主题名称，用于检查操作入口")},
                             {"description", QString("主题说明与缩略图保持独立。")},
                             {"selected", false},
                             {"extension", true},
                             {"hasSettings", true},
                             {"previewSource", QUrl::fromLocalFile(path)},
                             {"width", width}}));
                        QVERIFY2(owner, qPrintable(component.errorString()));
                        auto *card = qobject_cast<QQuickItem *>(owner.data());
                        QVERIFY(card);
                        card->setParentItem(session.window->contentItem());
                        card->setPosition({60, 120});
                        card->setTransformOrigin(QQuickItem::TopLeft);
                        card->setScale(scale);
                        card->setZ(10000);
                        // Sample the card over a clean theme surface, not over
                        // unrelated foreground controls in the fixture window.
                        for (auto *underlying : session.window->contentItem()->childItems())
                            if (underlying != card)
                                underlying->setVisible(false);
                        session.window->setColor(session.theme.main());
                        auto *thumbnail = visual(card, "themeThumbnail");
                        auto *preview = visual(card, "themeCardPreviewAction");
                        auto *settings = visual(card, "themeCardSettingsAction");
                        QVERIFY(thumbnail && preview && settings);
                        QQuickItem *image = nullptr;
                        QTRY_VERIFY((image = visual(thumbnail, "coverImage")) &&
                                    image->property("status").toInt() == 1);
                        render(session.window);
                        Test::moveNativePointer(session.window, {700, 700});
                        QVERIFY(preview->isVisible() && settings->isVisible());
                        const auto bottom =
                            thumbnail->mapRectToScene(thumbnail->boundingRect()).bottom();
                        for (auto *action : {preview, settings}) {
                            const auto bounds = action->mapRectToScene(action->boundingRect());
                            QVERIFY(bounds.top() > bottom);
                            QVERIFY(card->mapRectToScene(card->boundingRect()).contains(bounds));
                            QCOMPARE(action->size(), QSizeF(32, 32));
                        }
                        QSignalSpy previews(owner.data(), SIGNAL(previewRequested()));
                        QSignalSpy settingsRequests(owner.data(), SIGNAL(settingsRequested()));
                        QSignalSpy chosen(owner.data(), SIGNAL(chosen()));
                        click(session.window, preview);
                        QCOMPARE(previews.size(), 1);
                        QCOMPARE(chosen.size(), 0);
                        click(session.window, settings);
                        QCOMPARE(settingsRequests.size(), 1);
                        QCOMPARE(chosen.size(), 0);
                        settings->forceActiveFocus(Qt::TabFocusReason);
                        QTest::keyClick(session.window, Qt::Key_Space);
                        QCOMPARE(settingsRequests.size(), 2);
                        QCOMPARE(chosen.size(), 0);
                        if (!captures.isEmpty() && width == 230. && scale == 1.25) {
                            Test::moveNativePointer(session.window, {700, 700});
                            render(session.window);
                            const auto frame = session.window->grabWindow();
                            const auto area = card->mapRectToScene(card->boundingRect());
                            const auto dpr = frame.devicePixelRatio();
                            QVERIFY(
                                frame
                                    .copy(QRectF(area.topLeft() * dpr, area.size() * dpr)
                                              .toAlignedRect())
                                    .save(captures +
                                          QString("/card-%1-%2.png").arg(int(mode)).arg(white)));
                        }
                        card->setProperty("extension", false);
                        QVERIFY(!preview->isVisible() && settings->isVisible());
                    }
            }
        }
    }

    void realThemeCardsAndColorDialogs()
    {
        ThemeSession session;
        QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
        QVERIFY(session.create());
        QVERIFY(Test::prepareNativeInput(session.window));
        QTRY_VERIFY(session.settingsAction("solid") &&
                    session.settingsAction("solid")->isEnabled());
        QVERIFY(!session.item("themeBrowseTabs"));
        QVERIFY(!session.item("appearanceAction"));
        QVERIFY(!session.item("themeCard-transparent") && !session.item("themeCard-frosted"));
        QVERIFY(!session.dialog());
        for (const auto &key : {"echo", "solid", "custom"}) {
            QTRY_VERIFY(session.settingsAction(key) && session.settingsAction(key)->isVisible());
        }
        // A selected background is insufficient: the shared check must load.
        QQuickItem *selectionCheck = nullptr;
        QTRY_VERIFY((selectionCheck = session.item("selectionCheck")));
        QTRY_COMPARE(selectionCheck->property("status").toInt(), 1);
        const QString screenshots = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            const auto captureThumbnail = [&](const QString &name) {
                auto *thumbnail = session.item("themeThumbnail");
                if (!thumbnail)
                    return false;
                const auto grab = thumbnail->grabToImage();
                return grab && QTest::qWaitFor([&] { return !grab->image().isNull(); }) &&
                       grab->saveToFile(screenshots + name);
            };
            session.theme.setMode(ThemeStore::Light);
            render(session.window);
            QTest::qWait(220);
            QVERIFY(session.window->grabWindow().save(screenshots + "/theme-catalog-light.png"));
            QVERIFY(captureThumbnail("/theme-thumbnail-light.png"));
            session.theme.setMode(ThemeStore::Dark);
            render(session.window);
            QTest::qWait(220);
            QVERIFY(session.window->grabWindow().save(screenshots + "/theme-catalog-dark.png"));
            QVERIFY(captureThumbnail("/theme-thumbnail-dark.png"));
            session.theme.setMode(ThemeStore::Light);
        }
        QTRY_VERIFY(Test::settleNativeItem(session.settingsAction("solid")));
        click(session.window, session.settingsAction("solid"));
        QTRY_VERIFY(session.dialog() && session.dialog()->property("opened").toBool());
        QTRY_VERIFY(session.item("skinSwatch-0"));
        const auto editedSeed = [&] {
            return QColor(session.theme.builtinProfile("solid").value("seedColor").toString());
        };
        render(session.window);
        auto *swatch = session.item("skinSwatch-0");
        QVERIFY(swatch);
        QCOMPARE(swatch->height(), 32.0);
        QVERIFY(Test::settleNativeItem(swatch));
        click(session.window, swatch);
        QTRY_COMPARE(editedSeed(), QColor("#7da3ce"));
        auto *customize = session.item("customSkinAction");
        QVERIFY(customize);
        click(session.window, customize);
        auto *page = session.item("themeCenterPage");
        QVERIFY(page);
        QPointer<QObject> picker = session.dialog("skinColorPicker");
        QVERIFY(picker);
        const auto presets = picker->property("presets").value<QStringList>();
        QCOMPARE(presets.size(), 18);
        // The dialog palette intentionally has a different order from the main 24-color palette.
        QCOMPARE(presets.mid(0, 8), (QStringList{"#7da3ce", "#6eafb7", "#bd97bb", "#ce929c",
                                                 "#bcaa81", "#87a793", "#9293bf", "#6b7180"}));
        QTRY_VERIFY(picker->property("opened").toBool());
        QQuickItem *hex = nullptr;
        QTRY_VERIFY((hex = session.item("colorHexInput")));
        // Wait for actual rendered popup geometry before native input.
        render(session.window);
        const QString beforeInput = qEnvironmentVariable("ECHO_THEME_SCREENSHOTS");
        if (!beforeInput.isEmpty()) {
            QDir().mkpath(beforeInput);
            QVERIFY(
                session.window->grabWindow().save(beforeInput + "/theme-color-dialog-input.png"));
        }
        click(session.window, hex);
        QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
        for (const char key : QByteArray("#abc"))
            QTest::keyClick(session.window, key);
        QTRY_COMPARE(picker->property("draft").toString(), QString("#abc"));
        QCOMPARE(editedSeed(), QColor("#7da3ce"));
        auto *clear = visual(hex, "clearTextAction");
        QVERIFY(clear && clear->isVisible());
        click(session.window, clear);
        QTRY_COMPARE(picker->property("draft").toString(), QString());
        QCOMPARE(picker->property("normalized").toString(), QString("#0071e3"));
        QCOMPARE(editedSeed(), QColor("#7da3ce"));
        click(session.window, session.item("colorCancelAction"));
        QTRY_VERIFY(picker.isNull());
        QCOMPARE(editedSeed(), QColor("#7da3ce"));
        click(session.window, customize);
        QTRY_VERIFY((picker = session.dialog("skinColorPicker")));
        QTRY_VERIFY(picker->property("opened").toBool());
        render(session.window);
        picker->setProperty("draft", QString("#abc"));
        // This path uses the real confirmation button and typed command.
        click(session.window, session.item("colorConfirmAction"));
        QTRY_COMPARE(editedSeed(), QColor("#aabbcc"));
        QTRY_VERIFY(picker.isNull());
        session.theme.setMode(ThemeStore::Light);
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            session.window->update();
            QTest::qWait(220);
            QVERIFY(session.window->grabWindow().save(screenshots + "/theme-palette-light.png"));
        }
        click(session.window, customize);
        QTRY_VERIFY((picker = session.dialog("skinColorPicker")));
        QTRY_VERIFY(picker->property("opened").toBool());
        render(session.window);
        for (int i = 0; i < 5; ++i)
            session.shell.zoomIn();
        QCOMPARE(session.shell.uiScale(), 1.25);
        session.window->resize(1250, 800);
        auto *confirm = session.item("colorConfirmAction");
        QVERIFY(confirm);
        QTRY_VERIFY(confirm->mapToScene(QPointF(confirm->width(), confirm->height())).x() <=
                    session.window->width() - 8);
        if (!screenshots.isEmpty()) {
            session.window->update();
            QTest::qWait(220);
            QVERIFY(
                session.window->grabWindow().save(screenshots + "/theme-color-dialog-light.png"));
        }
        // Resize/zoom crosses a Cocoa window update; verify native input still
        // targets the test window before dispatching a keyboard close.
        QVERIFY(Test::prepareNativeInput(session.window));
        QTest::keyClick(session.window, Qt::Key_Escape);
        QTRY_VERIFY(picker.isNull());
        QCOMPARE(session.theme.themeKey(), "echo");
        QPointer<QObject> solidDialog = session.dialog();
        click(session.window, session.item("applyBuiltinTheme"));
        QTRY_COMPARE(session.theme.themeKey(), "solid");
        QCOMPARE(session.theme.seedColor(), QColor("#aabbcc"));
        QTRY_VERIFY(!solidDialog);
        session.theme.selectEcho();
        session.theme.setMode(ThemeStore::Dark);
        session.theme.setAccent(QColor("#f59e0b"));
        click(session.window, session.settingsAction());
        QPointer<QObject> drawer = session.dialog();
        QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("opened").toBool());
        render(session.window);
        auto *source = session.item("accentSourceControl");
        QVERIFY(source);
        QCOMPARE(source->property("currentIndex").toInt(), 2);
        source->forceActiveFocus();
        QTest::keyClick(session.window, Qt::Key_Up);
        QTest::keyClick(session.window, Qt::Key_Return);
        QTRY_VERIFY(!session.theme.customAccent());
        QCOMPARE(session.theme.accentSource(), QString("cover"));
        QCOMPARE(source->property("currentIndex").toInt(), 1);
        QTest::keyClick(session.window, Qt::Key_Down);
        QTest::keyClick(session.window, Qt::Key_Return);
        QTRY_VERIFY(session.theme.customAccent());
        QCOMPARE(source->property("currentIndex").toInt(), 2);
        QTRY_VERIFY(!source->property("popup").value<QObject *>());
        QTRY_VERIFY(source->mapToScene(QPointF(source->width(), source->height())).x() <=
                    session.window->width() - 8);
        if (!screenshots.isEmpty()) {
            session.window->update();
            QTest::qWait(220);
            QVERIFY(session.window->grabWindow().save(screenshots + "/theme-settings-dark.png"));
        }
        const auto before = session.theme.customColor();
        click(session.window, session.item("customAccentAction"));
        QPointer<QObject> accentPicker = session.dialog("accentColorPicker");
        QVERIFY(accentPicker);
        QTRY_VERIFY(accentPicker->property("opened").toBool());
        render(session.window);
        auto *pickerContent = accentPicker->property("contentItem").value<QQuickItem *>();
        QVERIFY(pickerContent);
        auto *pickerClose = visual(pickerContent, "colorPickerClose");
        QVERIFY(pickerClose);
        QCOMPARE(pickerClose->size(), QSizeF(32, 32));
        const auto pickerScale = accentPicker->property("uiScale").toReal();
        QTRY_VERIFY(qAbs(pickerClose->mapToScene(QPointF(32, 0)).x() -
                         (accentPicker->property("x").toReal() +
                          (accentPicker->property("width").toReal() - 24) * pickerScale)) < 0.5);
        accentPicker->setProperty("draft", QString("#f0f"));
        QCOMPARE(session.theme.customColor(), before);
        if (!screenshots.isEmpty()) {
            session.window->update();
            QTest::qWait(220);
            QVERIFY(
                session.window->grabWindow().save(screenshots + "/theme-color-dialog-dark.png"));
        }
        // Find the active popup's content, not an earlier closed dialog's items.
        auto *accentContent = accentPicker->property("contentItem").value<QQuickItem *>();
        QVERIFY(accentContent);
        click(session.window, visual(accentContent, "colorConfirmAction"));
        QTRY_COMPARE(session.theme.customColor(), QColor("#ff00ff"));
        QTRY_VERIFY(accentPicker.isNull());
        render(session.window);
        click(session.window, session.item("resetAppearanceAction"));
        QTRY_VERIFY(!session.theme.customAccent());
        QCOMPARE(editedSeed(), QColor("#aabbcc"));
        QCOMPARE(session.theme.mode(), ThemeStore::Dark);
        QCOMPARE(session.theme.panelOpacity(), 50);
        // Route deactivation closes the shared in-app spectrum as well.
        session.theme.setAccent(before);
        render(session.window);
        click(session.window, session.item("customAccentAction"));
        QTRY_VERIFY((accentPicker = session.dialog("accentColorPicker")));
        QTRY_VERIFY(accentPicker->property("opened").toBool());
        accentContent = accentPicker->property("contentItem").value<QQuickItem *>();
        QPointer<QObject> activePicker = accentPicker;
        QVERIFY(!accentPicker->property("spectrumPopup").value<QObject *>());
        render(session.window);
        click(session.window, visual(accentContent, "colorSpectrumAction"));
        QPointer<QObject> spectrumPicker =
            accentPicker->property("spectrumPopup").value<QObject *>();
        QVERIFY(spectrumPicker);
        QTRY_VERIFY(spectrumPicker->property("visible").toBool());
        QTRY_VERIFY(spectrumPicker->property("opened").toBool());
        auto *spectrum = spectrumPicker->property("contentItem").value<QQuickItem *>();
        QVERIFY(spectrum);
        QCOMPARE(spectrum->property("value").toString(), before.name());
        if (!screenshots.isEmpty())
            QVERIFY(session.window->grabWindow().save(screenshots + "/theme-spectrum-dark.png"));
        auto *field = visual(spectrum, "colorSaturationValue");
        QVERIFY(field);
        // Draft-only pointer editing does not commit theme preferences.
        QTest::mouseClick(
            session.window, Qt::LeftButton, Qt::NoModifier,
            field->mapToScene({field->width() * 0.8, field->height() * 0.3}).toPoint());
        QTRY_VERIFY(accentPicker->property("draft").toString() != before.name());
        QCOMPARE(session.theme.customColor(), before);
        session.routes.navigate("search");
        QTRY_VERIFY(!drawer || !drawer->property("visible").toBool());
        QTRY_VERIFY(!activePicker || !activePicker->property("visible").toBool());
        QTRY_VERIFY(!spectrumPicker || !spectrumPicker->property("visible").toBool());
        QCOMPARE(warnings.size(), 0);
    }
};
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ThemeTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "ThemeTest.moc"
