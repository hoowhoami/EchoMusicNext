#include <QOperatingSystemVersion>
#include <QJsonArray>
#include "AccountUiFixture.h"
#include "QrLoginTestAccess.h"
#include <QBuffer>
#include <QImage>
#include "RouteController.h"
#include "NativeWindow.h"
#include "SearchModel.h"
#include "SearchRouteCoordinator.h"
#include "ShellSettings.h"
#include "ShellController.h"
#include "ThemeStore.h"
#include "UiTypography.h"
#include "WindowController.h"
#include "PlaybackService.h"
#include "RenderedInk.h"
#include <QAbstractItemModelTester>
#include <QFont>
#include <QDir>
#include <QPointer>
#include <QScopeGuard>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickStyle>
#include <QSignalSpy>
#include <QSGRendererInterface>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QNetworkProxy>
#include <QWheelEvent>
#include <QPointingDevice>
#include "BrowserVerificationSession.h"
#include <QtTest>
#ifdef Q_OS_MACOS
#include <thread>
#include <atomic>
#endif
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static bool restoring(const PlaybackService &playback)
    {
        return playback.m_queueRestorePending;
    }
    static void seedPlayerBar(PlaybackService &playback)
    {
        // Domain presentation only; no audio, provider response or real account.
        playback.m_track.id = "playerbar-alignment";
        playback.m_track.localPath = "/playerbar-alignment-only.wav";
        playback.m_track.title = QStringLiteral("解释 Track");
        playback.m_track.artist = QStringLiteral("许嵩 Artist");
        playback.m_position = 42000;
        playback.m_duration = 277000;
        playback.m_playing = true;
        emit playback.changed();
        emit playback.positionChanged();
    }
    static void seedLongArtists(PlaybackService &playback, bool longTitle = false)
    {
        seedPlayerBar(playback);
        playback.m_track.title =
            longTitle ? "Wake (Live) - A very long concert recording title" : "Wake (Live)";
        playback.m_track.artist = "Simon & Garfunkel / Benjamin";
        playback.m_track.catalogMetadata.insert(
            "artist_refs", QJsonArray{QJsonObject{{"id", "33351"}, {"name", "Simon & Garfunkel"}},
                                      QJsonObject{{"id", "177130"}, {"name", "Benjamin"}}});
        emit playback.changed();
    }
    static void setBarTimeline(PlaybackService &playback, qint64 time, bool playing)
    {
        playback.m_playing = playing;
        playback.m_position = time;
        playback.lyricText()->setPosition(time);
        emit playback.changed();
        emit playback.timelineReset();
        emit playback.positionChanged();
    }
    static void setPlayerTitle(PlaybackService &playback, const QString &title)
    {
        playback.m_track.title = title;
        emit playback.changed();
    }
};
// Canonical UI-only catalog rows; no provider response or account is fabricated.
class UserPlaylistModelTestAccess
{
public:
    static void pinned(UserPlaylistModel &model, const QStringList &covers = {})
    {
        model.beginResetModel();
        model.m_rows.clear();
        for (quint32 kind : {1u, 2u}) {
            UserPlaylistModel::Row row;
            row.globalId = QString("sidebar-test-%1").arg(kind);
            row.title = kind == 1 ? QStringLiteral("默认歌单") : QStringLiteral("我喜欢的音乐");
            row.defaultKind = kind;
            row.cover = covers.value(kind - 1);
            row.sourceCode = 1;
            model.m_rows.append(row);
        }
        model.endResetModel();
        emit model.changed();
    }
};
// Canonical control-flow seam. capabilities() has no upstream HTTP and these
// values do not serve as provider samples or successful login evidence.
class ApiClientTestAccess
{
public:
    // Keep the logical request, detach its native loopback callback until the
    // test supplies a terminal result after startup storage has drained.
    static quint64 holdRenewal(ApiClient &api)
    {
        const auto native = operation(api, QStringLiteral("login_token"));
        if (!native)
            return 0;
        const auto held = native | (quint64(1) << 60);
        auto pending = api.m_pending.take(native);
        api.m_pending.insert(held, std::move(pending));
        return held;
    }
    static quint64 holdCandidate(ApiClient &api, quint64 user)
    {
        for (auto it = api.m_pending.cbegin(); it != api.m_pending.cend(); ++it) {
            if (it->request.value("operation") != QStringLiteral("user_detail") ||
                it->request.value("identity").toObject().value("userid").toInteger() !=
                    qint64(user))
                continue;
            auto pending = *it;
            const auto native = it.key();
            api.cancelRequest(native);
            static quint64 sequence = quint64(1) << 61;
            const auto held = ++sequence;
            pending.logicalId = held;
            api.m_pending.insert(held, pending);
            return held;
        }
        return 0;
    }
    static quint64 operation(ApiClient &api, const QString &name)
    {
        for (auto it = api.m_pending.cbegin(); it != api.m_pending.cend(); ++it)
            if (it->request.value("operation").toString() == name)
                return it.key();
        return 0;
    }
    static void reply(ApiClient &api, quint64 request, int status, const QByteArray &payload)
    {
        api.deliver(request, api.sessionRevision(), status, payload);
    }
    static void challenge(ApiClient &api, quint64 request)
    {
        reply(api, request, 5,
              R"({"kind":"challenge","challenge":{"event_id":"switch-control-flow"}})");
    }
    static int pendingCount(const ApiClient &api)
    {
        return api.m_pending.size();
    }
};
class SavedAccountModelTestAccess
{
public:
    static void holdValidation(SavedAccountModel &saved, quint64 id)
    {
        saved.m_operation->validationRequest = id;
    }
};
class AccountControllerTestAccess
{
public:
    static void enableOnline(AccountController &controller)
    {
        controller.m_online = true;
    }
    static quint64 holdSms(AccountController &controller, ApiClient &api, bool sending)
    {
        controller.m_online = true;
        controller.m_smsCountdown = 0;
        controller.m_smsTimer.stop();
        const auto id = api.capabilities();
        if (sending)
            controller.m_sendSms = id;
        else
            controller.m_smsLogin = id;
        emit controller.changed();
        return id;
    }
};
} // namespace EchoMusic
namespace
{
RouteController::Definition definition(QString name, bool cached = true)
{
    RouteController::Definition result{name,
                                       "/" + name + "/:id",
                                       QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml"),
                                       {"tab"},
                                       cached};
    return result;
}
void drain()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}
QQuickItem *findVisual(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = findVisual(child, name))
            return found;
    return nullptr;
}
QQuickItem *findVisibleVisual(QQuickItem *root, const QString &name)
{
    if (!root->isVisible())
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = findVisibleVisual(child, name))
            return found;
    return nullptr;
}
bool isToolTip(const QObject *object)
{
    return object->inherits("QQuickToolTip") || object->inherits("EchoMusic::EchoHintPopup");
}
QObject *probe(QObject *root, RouteContext *context)
{
    auto *item = qobject_cast<QQuickItem *>(root);
    if (auto *window = qobject_cast<QQuickWindow *>(root))
        item = window->contentItem();
    return item && context ? findVisual(item, "probe-" + context->instanceId()) : nullptr;
}
} // namespace
class ShellTest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle("Basic");
        configureUiTypography();
    }
    void resumeHintOnlyPausesInsideCard()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Local pointer regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("resume.sqlite"));
        const auto cleanup = qScopeGuard([&] {
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QVERIFY(QTest::qWaitFor([&] { return !closed.isEmpty(); }, 15000));
            api.shutdown();
        });
        QSignalSpy loaded(playback.resume(), &PlaybackResume::recordsLoaded);
        playback.preferences()->setRememberProgress(true);
        QTRY_VERIFY(!loaded.isEmpty());
        PlaybackTrack track;
        track.id = track.localPath = dir.filePath("chapter.wav");
        track.title = "Chapter";
        track.durationMs = 60000;
        playback.resume()->checkpoint("queue:playlist:8", "List", track, 7000, 60000);
        RouteController router;
        QVERIFY(router.registerPage(
            {"playlist-detail", "/playlist", QUrl("qrc:/page.qml"), {}, true, true, false, {}}));
        QVERIFY(router.navigate("playlist-detail", {}, "8"));
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQuickWindow window;
        window.resize(420, 180);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/ResumeDeck.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"playback", QVariant::fromValue(&playback)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"availableHeight", 160}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *deck = qobject_cast<QQuickItem *>(root.data());
        QVERIFY(deck);
        deck->setParentItem(window.contentItem());
        deck->setPosition({20, 20});
        deck->setSize({348, 82});
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = findVisual(deck, "resumeCard")) && card->width() > 100);
        QTest::mouseMove(&window, card->mapToScene({80, 40}).toPoint());
        QTRY_VERIFY(deck->property("held").toBool());
        QTest::mouseMove(&window, card->mapToScene({1, 1}).toPoint());
        QTRY_VERIFY(!deck->property("held").toBool());
    }
    void sidebarLongPlaylistTitleKeepsItsLineOnHover()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Library
            import EchoMusic.Theme
            Window {
                width: 360; height: 180; visible: true
                color: Theme.shell
                Item {
                    objectName: "rowHost"; x: 20; y: 20
                    SidebarPlaylistRow {
                        width: 184
                        title: "很长的中文歌单名称以及 English playlist title 0123456789"
                        coverUrl: ""; cloudListId: 7; globalId: "probe"
                        creatorGlobalId: "owner"; kind: "owned"; defaultKind: 0
                    }
                }
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *host = findVisual(window->contentItem(), "rowHost");
        auto *row = findVisual(host, "sidebarPlaylistRow");
        auto *label = findVisual(row, "sidebarPlaylistTitle");
        auto *play = findVisual(row, "sidebarPlaylistPlay");
        QVERIFY(row && label && play);
        QVERIFY(!row->contains(QPointF(1, 1)));
        QVERIFY(row->contains(row->boundingRect().center()));
        auto *text = label->property("textItem").value<QQuickItem *>();
        QVERIFY(text);
        const auto render = [&] {
            Test::FrameSpy frames(window);
            window->update();
            return QTest::qWaitFor([&] { return !frames.isEmpty(); });
        };
        const auto inkCenter = [&] {
            const auto projected = label->property("firstLineInkCenter");
            double value = projected.toDouble();
            if (!projected.isValid() && !QMetaObject::invokeMethod(label, "firstLineInkCenter",
                                                                   Q_RETURN_ARG(double, value)))
                return qQNaN();
            return label->mapToScene({0, value}).y();
        };
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (qreal scale : {1., 1.25}) {
                host->setScale(scale);
                for (const auto &title :
                     {QStringLiteral("很长的中文歌单名称以及 English playlist title"),
                      QStringLiteral("A very long playlist with gypq and 0123456789"),
                      QStringLiteral("xxxxxxxxxxxx ÅÉgypq ZZZZZZZZZZZZZZZZZ")}) {
                    row->setProperty("title", title);
                    for (int width : {166, 184, 200}) {
                        row->setWidth(width);
                        // Input notifications and layout polish can land in different
                        // frames on Cocoa. Establish the actual unfocused/full-width
                        // baseline together; never snapshot the preceding hover layout.
                        const auto baselineReady = [&] {
                            window->contentItem()->forceActiveFocus(Qt::OtherFocusReason);
                            Test::moveNativePointer(window, {340, 160});
                            if (window->grabWindow().isNull())
                                return false;
                            return !row->property("hovered").toBool() && !play->isVisible() &&
                                   qAbs(text->width() - label->width()) < .01 &&
                                   qAbs(label->mapToItem(row, {label->width(), 0}).x() -
                                        (row->width() - row->property("rightPadding").toReal())) <
                                       .01;
                        };
                        QTRY_VERIFY(baselineReady());
                        const auto height = label->height();
                        const auto center = label->mapToScene({0, label->height() / 2}).y();
                        const auto glyphCenter = inkCenter();
                        const auto baseline =
                            text->mapToScene({0, text->property("baselineOffset").toReal()}).y();
                        QVERIFY(qIsFinite(glyphCenter));
                        const auto textWidth = text->width();
                        QCOMPARE(text->property("lineCount").toInt(), 1);
                        Test::moveNativePointer(window, row->mapToScene({10, 20}).toPoint());
                        QTRY_VERIFY(play->isVisible());
                        QVERIFY(render());
                        QCOMPARE(text->width(), textWidth);
                        QCOMPARE(label->height(), height);
                        QVERIFY(qAbs(label->mapToScene({0, label->height() / 2}).y() - center) <
                                .01);
                        QVERIFY(qAbs(inkCenter() - glyphCenter) < .01);
                        // Centering the newly elided glyph bounds can keep the
                        // ink center stable while moving the shared prefix.
                        QVERIFY(
                            qAbs(text->mapToScene({0, text->property("baselineOffset").toReal()})
                                     .y() -
                                 baseline) < .01);
                        QCOMPARE(text->property("lineCount").toInt(), 1);
                        const auto textRight = text->mapToScene({text->width(), 0}).x();
                        QVERIFY(textRight <=
                                row->mapToScene(
                                       {row->width() - row->property("rightPadding").toReal(), 0})
                                    .x());
                        QVERIFY(label->mapToScene({0, 0}).x() >=
                                play->mapToScene({play->width(), 0}).x());
                        const auto captures = qEnvironmentVariable("ECHO_SIDEBAR_ROW_CAPTURE_DIR");
                        if (width == 184) {
                            QVERIFY(Test::prepareNativeInput(window));
                            Test::moveNativePointer(window, row->mapToScene({10, 20}).toPoint());
                            QTRY_VERIFY(play->isVisible());
                            QVERIFY(Test::settleNativeItem(play));
                            Test::moveNativePointer(
                                window, play->mapToScene(play->boundingRect().center()).toPoint());
                            QTRY_VERIFY(play->property("hovered").toBool());
                            QTRY_COMPARE(play->property("visualScale").toReal(), 1.1);
                            QCOMPARE(play->property("foreground").value<QColor>(),
                                     theme.property("accentText").value<QColor>());
                        }
                        if (!captures.isEmpty() && width == 184) {
                            QVERIFY(QDir().mkpath(captures));
                            QVERIFY(window->grabWindow().save(
                                captures + QString("/row-%1-%2-%3.png")
                                               .arg(int(mode))
                                               .arg(scale)
                                               .arg(title.startsWith("A") ? "latin" : "mixed")));
                        }
                    }
                }
            }
        }
        QVERIFY(!findVisual(row, "sidebarPlaylistEdit"));
        QVERIFY(!findVisual(row, "sidebarPlaylistRemove"));
        QSignalSpy plays(row, SIGNAL(playRequested(double)));
        QSignalSpy opens(row, SIGNAL(openRequested(double)));
        host->setScale(1);
        row->setWidth(184);
        for (const auto &kind : {QStringLiteral("owned"), QStringLiteral("collected")}) {
            row->setProperty("kind", kind);
            Test::moveNativePointer(window, row->mapToScene({10, 20}).toPoint());
            QVERIFY(render());
            QTRY_VERIFY(play->isVisible());
            QCOMPARE(play->property("text").toString(), QStringLiteral("播放歌单"));
            QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                              row->mapToScene({10, 20}).toPoint());
            row->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(window, Qt::Key_Menu);
            QTest::keyClick(window, Qt::Key_F10, Qt::ShiftModifier);
            QCOMPARE(plays.count(), 0);
            const auto point = play->mapToScene(play->boundingRect().center()).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QCOMPARE(plays.count(), 1);
            QCOMPARE(plays.first()[0].toDouble(), 7.);
            QCOMPARE(opens.count(), 0);
            plays.clear();
        }
        row->setProperty("playbackBusy", true);
        QVERIFY(!play->isEnabled());
        QQuickItem *busySpinner = nullptr;
        QTRY_VERIFY(busySpinner = findVisibleVisual(play, "playbackButtonSpinner"));
        QPointer<QObject> retiredSpinner = busySpinner;
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          play->mapToScene(play->boundingRect().center()).toPoint());
        QCOMPARE(plays.count(), 0);
        QCOMPARE(opens.count(), 0);
        row->setProperty("playbackBusy", false);
        QTRY_VERIFY(retiredSpinner.isNull());
        const auto titlePoint = label->mapToScene(label->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, titlePoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, titlePoint);
        QCOMPARE(opens.count(), 1);
        row->setProperty("collapsed", true);
        row->setWidth(42);
        QVERIFY(render());
        QVERIFY(!play->isVisible());
        const auto coverPoint = play->mapToScene(play->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, coverPoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, coverPoint);
        QCOMPARE(opens.count(), 2);
        QCOMPARE(plays.count(), 0);
    }
    void smsRequestsShareOneSubmissionLifetime()
    {
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi(api);
        auto &controller = accountUi.controller;
        controller.openLogin();
        controller.setMethod(1);
        for (const bool sending : {true, false}) {
            const auto id = AccountControllerTestAccess::holdSms(controller, api, sending);
            const auto count = ApiClientTestAccess::pendingCount(api);
            QCOMPARE(controller.sendingSms(), sending);
            QCOMPARE(controller.busy(), !sending);
            controller.sendSms(QStringLiteral("13800000000"));
            controller.submitSms(QStringLiteral("13800000000"), QStringLiteral("unit-code"));
            QCOMPARE(ApiClientTestAccess::pendingCount(api), count);
            QCOMPARE(controller.sendingSms(), sending);
            QCOMPARE(controller.busy(), !sending);
            QVERIFY(api.cancel(id));
            QTRY_VERIFY(!controller.sendingSms() && !controller.busy());
        }
        controller.closeLogin();
    }
    void liveQrMethodSwitchesCreateFreshSessions()
    {
        if (!qEnvironmentVariableIsSet("ECHO_LIVE_QR_SWITCH"))
            QSKIP("Opt-in anonymous create/switch/cancel only; no account login");
        ApiClient api(DeviceIdentity::temporary());
        int expiries = 0;
        Test::AccountUiFixture fixture(api);
        AccountControllerTestAccess::enableOnline(fixture.controller);
        fixture.controller.openLogin();
        for (auto *qr :
             {fixture.controller.qr(), fixture.controller.qq(), fixture.controller.wechat()})
            connect(qr, &QrLoginService::changed, this,
                    [qr, &expiries] { expiries += qr->state() == QrLoginService::State::Expired; });
        for (int method : {0, 3, 4, 0, 3, 4}) {
            fixture.controller.setMethod(method);
            auto *active = method == 0   ? fixture.controller.qr()
                           : method == 3 ? fixture.controller.qq()
                                         : fixture.controller.wechat();
            QCOMPARE(active->state(), QrLoginService::State::Creating);
            QVERIFY(active->imageDataUrl().isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(active->state() != QrLoginService::State::Creating, 65000);
            QCOMPARE(active->state(), QrLoginService::State::Waiting);
            QVERIFY(!active->imageDataUrl().isEmpty());
            for (auto *qr :
                 {fixture.controller.qr(), fixture.controller.qq(), fixture.controller.wechat()})
                if (qr != active) {
                    QCOMPARE(qr->state(), QrLoginService::State::Idle);
                    QVERIFY(qr->imageDataUrl().isEmpty());
                }
        }
        // Switch again while creation has no chance to complete on the GUI.
        fixture.controller.setMethod(0);
        fixture.controller.setMethod(3);
        fixture.controller.setMethod(4);
        fixture.controller.setMethod(0);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.qr.state(), QrLoginService::State::Waiting, 65000);
        QCOMPARE(expiries, 0);
        fixture.controller.closeLogin();
        QCOMPARE(fixture.qr.state(), QrLoginService::State::Idle);
        QSignalSpy closed(&api, &ApiClient::closed);
        api.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void productionLoginSurfaceUsesOnlyItsBackground()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi(api);
        SearchModel search(api);
        RouteController routes;
        SearchRouteCoordinator searchRoutes(search, routes, false);
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1400, 1000);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        qInfo() << "Login rendering platform" << QGuiApplication::platformName() << "graphics API"
                << window->rendererInterface()->graphicsApi();
        // EchoFloatingSurface gates the frosted effect graph on RhiShader
        // shading: the software rasterizer, OpenVG and an unresolved backend
        // keep the plain fill (its comment says exactly that). Mirror the gate
        // here so the offscreen platform expects the plain fill even with the
        // frosted hint on - on GPU-backed platforms the expectation is the
        // frosted hint itself, unchanged.
        const auto graphicsApi = window->rendererInterface()->graphicsApi();
        const bool frostedSupported = graphicsApi != QSGRendererInterface::Unknown &&
                                      graphicsApi != QSGRendererInterface::Software &&
                                      graphicsApi != QSGRendererInterface::OpenVG &&
                                      graphicsApi != QSGRendererInterface::Null;
        const auto artifacts = qEnvironmentVariable("ECHO_ACCOUNT_ARTIFACTS");
        if (!artifacts.isEmpty())
            QDir().mkpath(artifacts);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto scale : {1.0, 1.25}) {
                shell.resetZoom();
                while (shell.uiScale() < scale - 0.001)
                    shell.zoomIn();
                for (const bool frost : {false, true}) {
                    theme.setFloatingFrosted(frost);
                    for (int cycle = 0; cycle < 2; ++cycle) {
                        accountUi.controller.openLogin();
                        auto *card = findVisibleVisual(window->contentItem(), "loginCard");
                        QVERIFY(card);
                        QTest::qWait(150);
                        auto *backdrop = window->property("echoBackdropRoot").value<QQuickItem *>();
                        QVERIFY(backdrop);
                        QCOMPARE(backdrop->objectName(), QString("loginBackdropScene"));
                        QCOMPARE(card->property("hasBackdrop").toBool(), frost && frostedSupported);
                        const auto image = window->grabWindow();
                        QVERIFY(!image.isNull());
                        const auto point = card->mapToScene({12, card->height() / 2});
                        const auto pixel =
                            image.pixelColor(qRound(point.x() * image.width() / window->width()),
                                             qRound(point.y() * image.height() / window->height()));
                        if (!artifacts.isEmpty() && cycle == 0)
                            QVERIFY(image.save(artifacts + QString("/login-%1-%2-frost%3.png")
                                                               .arg(int(mode))
                                                               .arg(scale)
                                                               .arg(frost)));
                        const auto expected = theme.elevated();
                        qInfo() << "Login surface" << mode << scale << frost << cycle << "pixel"
                                << pixel << "expected" << expected;
                        QVERIFY2(qAbs(pixel.red() - expected.red()) <= 3 &&
                                     qAbs(pixel.green() - expected.green()) <= 3 &&
                                     qAbs(pixel.blue() - expected.blue()) <= 3,
                                 "Login surface must not sample its own card/effect graph");
                        accountUi.controller.closeLogin();
                        QTRY_VERIFY(!findVisibleVisual(window->contentItem(), "loginCard"));
                        QTRY_COMPARE(window->property("echoBackdropRoot")
                                         .value<QQuickItem *>()
                                         ->objectName(),
                                     QString("shellFrame"));
                    }
                }
            }
        }
        root.reset();
        api.shutdown();
    }
    void browserVerificationClosesOnlyItsOwnDialog()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        ShellSettings shell(preferences);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer proxy;
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(proxy.serverPort()));
        Test::AccountUiFixture accountUi(api);
        connect(accountUi.controller.verification(),
                &VerificationService::returnToApplicationRequested, &windows,
                &WindowController::showWindow);
        SearchModel search(api);
        RouteController routes;
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1400, 900);
        QVERIFY(Test::prepareNativeInput(window));
        auto *page = findVisibleVisual(window->contentItem(), "shellContent");
        QVERIFY(page);
        QQmlComponent recipe(&engine);
        recipe.setData(R"(
import QtQuick
import EchoMusic.Controls
QtObject {
 id: host
 required property Item page
 property alias formOwner: formOwner
 property alias drawerOwner: drawerOwner
 property int closedCount: 0
 property EchoPopupLoader form: EchoPopupLoader { id: formOwner; hostItem: host.page
  sourceComponent: EchoDialog { heading: "业务表单"; managedDismiss: true
   onDismissRequested: close()
   onClosed: host.closedCount++
   body: EchoTextField { objectName: "businessVerificationDraft"; text: "保留未保存草稿" }
  }
 }
 property EchoPopupLoader drawer: EchoPopupLoader { id: drawerOwner; hostItem: host.page
  sourceComponent: EchoDrawer { onClosed: host.closedCount++; contentItem: Text { text: "业务抽屉" } }
 }
})",
                       QUrl());
        QScopedPointer<QObject> business(
            recipe.createWithInitialProperties({{"page", QVariant::fromValue(page)}}));
        QVERIFY2(business, qPrintable(recipe.errorString()));
        auto *formOwner = business->property("formOwner").value<QObject *>();
        auto *drawerOwner = business->property("drawerOwner").value<QObject *>();
        QVERIFY(formOwner && drawerOwner);
        QVERIFY(QMetaObject::invokeMethod(formOwner, "open", Q_ARG(QVariant, QVariantMap{})));
        QVERIFY(QMetaObject::invokeMethod(drawerOwner, "open", Q_ARG(QVariant, QVariantMap{})));
        QPointer<QObject> form = formOwner->property("item").value<QObject *>();
        QPointer<QObject> drawer = drawerOwner->property("item").value<QObject *>();
        QVERIFY(form && drawer);
        QTRY_VERIFY(form->property("opened").toBool() && drawer->property("opened").toBool());
        QPointer<QQuickItem> draft;
        QTRY_VERIFY((draft = form->property("bodyItem").value<QQuickItem *>()));
        QCOMPARE(draft->objectName(), QString("businessVerificationDraft"));
        for (const bool cancel : {false, true}) {
            auto *verification = accountUi.controller.verification();
            const auto original = api.userDetail(); // Anonymous identity; HTTP stays on loopback.
            ApiClientTestAccess::challenge(api, original);
            const auto info = ApiClientTestAccess::operation(api, "get_verify_info");
            QVERIFY(info);
            ApiClientTestAccess::reply(
                api, info, 0,
                R"({"provider":"tencent","verification_type":23,"app_id":"197787253"})");
            QTRY_VERIFY(verification->open());
            QTRY_VERIFY(!page->isEnabled());
            QTRY_VERIFY(!form->property("enabled").toBool());
            QPointer<QObject> verificationDialog;
            QTRY_VERIFY((verificationDialog = root->findChild<QObject *>("verificationDialog")));
            QTRY_VERIFY(verificationDialog->property("opened").toBool());
            QVERIFY(verificationDialog->property("enabled").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(8, 8));
            QVERIFY(verification->open());
            QCOMPARE(formOwner->property("item").value<QObject *>(), form.data());
            QCOMPARE(drawerOwner->property("item").value<QObject *>(), drawer.data());
            QCOMPARE(business->property("closedCount").toInt(), 0);
            if (cancel) {
                verification->cancel();
            } else {
                // Exercise the production loopback callback without opening an
                // external browser or claiming a real provider proof/login.
                auto *browser = verification->findChild<BrowserVerificationSession *>();
                QVERIFY(browser);
                const auto url = browser->start();
                QVERIFY(!url.isEmpty());
                const QByteArray proof =
                    R"({"ret":0,"ticket":"generated-control-proof","randstr":"generated"})";
                const auto authority = url.authority().toLatin1();
                const QByteArray request =
                    "POST /result HTTP/1.1\r\nHost: " + authority + "\r\nOrigin: http://" +
                    authority + "\r\nX-Echo-Verification: " + url.fragment().toLatin1() +
                    "\r\nContent-Type: application/json\r\nContent-Length: " +
                    QByteArray::number(proof.size()) + "\r\n\r\n" + proof;
                QTcpSocket peer;
                peer.setProxy(QNetworkProxy::NoProxy);
                peer.connectToHost(url.host(), quint16(url.port()));
                QTRY_COMPARE(peer.state(), QAbstractSocket::ConnectedState);
                QCOMPARE(peer.write(request), qint64(request.size()));
                QTRY_VERIFY(ApiClientTestAccess::operation(api, "sidedt"));
                const auto submitted = ApiClientTestAccess::operation(api, "sidedt");
                ApiClientTestAccess::reply(api, submitted, 0, R"({"acknowledged":true})");
            }
            QTRY_VERIFY(!verification->open());
            QTRY_VERIFY(verificationDialog.isNull());
            QTRY_VERIFY(page->isEnabled());
            QVERIFY(form && drawer);
            QVERIFY(form->property("visible").toBool());
            QVERIFY(drawer->property("visible").toBool());
            QTRY_VERIFY(form->property("enabled").toBool());
            QVERIFY(draft && draft == form->property("bodyItem").value<QQuickItem *>());
            QCOMPARE(draft->property("text").toString(), QString("保留未保存草稿"));
            QCOMPARE(business->property("closedCount").toInt(), 0);
        }
        QVERIFY(QMetaObject::invokeMethod(formOwner, "close"));
        QVERIFY(QMetaObject::invokeMethod(drawerOwner, "close"));
        QTRY_VERIFY(form.isNull() && drawer.isNull());
        // Search also has focus-based dismissal outside the shared owner.
        auto *searchInput = findVisibleVisual(window->contentItem(), "searchInput");
        QVERIFY(searchInput);
        auto *searchBox = searchInput->parentItem()->parentItem();
        searchInput->setProperty("text", QString("保留搜索词"));
        QVERIFY(QMetaObject::invokeMethod(searchBox, "focusSearch"));
        QPointer<QObject> suggestions;
        QTRY_VERIFY((suggestions = root->findChild<QObject *>("searchSuggestionsPopup")));
        QTRY_VERIFY(suggestions->property("opened").toBool());
        const auto searchVerification = api.userDetail();
        ApiClientTestAccess::challenge(api, searchVerification);
        const auto searchInfo = ApiClientTestAccess::operation(api, "get_verify_info");
        QVERIFY(searchInfo);
        ApiClientTestAccess::reply(
            api, searchInfo, 0,
            R"({"provider":"tencent","verification_type":23,"app_id":"197787253"})");
        QTRY_VERIFY(accountUi.controller.verification()->open());
        QVERIFY(suggestions && suggestions->property("visible").toBool());
        accountUi.controller.verification()->cancel();
        QTRY_VERIFY(!accountUi.controller.verification()->open());
        QTest::qWait(50); // Flush the search box's queued outside-focus dismissal.
        QVERIFY(suggestions && suggestions->property("visible").toBool());
        QCOMPARE(searchInput->property("text").toString(), QString("保留搜索词"));
        QVERIFY(QMetaObject::invokeMethod(searchBox, "dismissSearch"));
        QTRY_VERIFY(suggestions.isNull());
        QCOMPARE(warnings.size(), 0);
        routes.shutdown();
        windows.shutdown();
    }
    void productionAccountSwitchValidationAndCancellation()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer proxy;
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(proxy.serverPort()));
        Test::AccountUiFixture accountUi(api);
        QSignalSpy ready(&accountUi.storage, &StorageService::accountsReady);
        accountUi.storage.initialize(directory.filePath("accounts.sqlite"));
        QTRY_COMPARE(ready.size(), 1);
        const auto authorization = [](qint64 id) {
            return QJsonDocument(QJsonObject{{"user_id", id},
                                             {"token", "control-flow-token"},
                                             {"nickname", QString("Account %1").arg(id)}})
                .toJson();
        };
        QVERIFY(accountUi.account.adoptQrAuthorization(authorization(1)));
        QTRY_VERIFY(!accountUi.saved.busy());
        QVERIFY(accountUi.account.adoptQrAuthorization(authorization(2)));
        QTRY_VERIFY(!accountUi.saved.busy());
        SearchModel search(api);
        RouteController routes;
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1400, 900);
        QVERIFY(Test::prepareNativeInput(window));
        auto visible = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        auto click = [&](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        };
        auto *owner = root->findChild<QObject *>("accountSwitcherDialogOwner");
        QVERIFY(owner);
        QSignalSpy switched(&accountUi.saved, &SavedAccountModel::switched);
        const auto hold = [&] {
            const auto id = ApiClientTestAccess::holdCandidate(api, 1);
            if (id)
                SavedAccountModelTestAccess::holdValidation(accountUi.saved, id);
            return id;
        };
        const auto artifacts = qEnvironmentVariable("ECHO_ACCOUNT_SWITCH_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (const auto mode : {ThemeStore::Dark, ThemeStore::Light}) {
            theme.setMode(mode);
            for (const auto scale : {1.0, 1.25}) {
                shell.resetZoom();
                while (shell.uiScale() < scale - 0.001)
                    shell.zoomIn();
                QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
                QTRY_VERIFY(visible("savedAccountAction"));
                QTRY_VERIFY(owner->property("opened").toBool());
                click(visible("savedAccountAction"));
                const auto held = hold();
                QVERIFY(held);
                QTRY_VERIFY(visible("savedAccountAction")->property("loading").toBool());
                QCOMPARE(visible("savedAccountAction")->property("text").toString(),
                         QString("正在验证…"));
                QCOMPARE(accountUi.account.userId(), quint64(2));
                if (!artifacts.isEmpty()) {
                    QTest::qWait(30);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/loading-%1-%2.png").arg(int(mode)).arg(scale)));
                }
                ApiClientTestAccess::reply(api, held, 5, R"({"kind":"authentication"})");
                QTRY_VERIFY(!accountUi.saved.busy());
                QTRY_COMPARE(visible("savedAccountAction")->property("text").toString(),
                             QString("重新登录"));
                QVERIFY(visible("savedAccountSwitchError"));
                QCOMPARE(accountUi.account.state(), AccountService::State::SignedIn);
                if (!artifacts.isEmpty()) {
                    QTest::qWait(30);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/expired-%1-%2.png").arg(int(mode)).arg(scale)));
                }
                click(visible("savedAccountAction"));
                QTRY_VERIFY(accountUi.controller.loginOpen());
                QTRY_VERIFY(!visible("savedAccountAction"));
                QTRY_VERIFY(visible("accountReloginPrompt"));
                QrLoginServiceTestAccess::authorize(*accountUi.controller.qr(), authorization(3));
                QCOMPARE(accountUi.account.userId(), quint64(2));
                QVERIFY(accountUi.controller.errorMessage().contains("不一致"));
                QTRY_VERIFY(visible("loginAccountError"));
                QVERIFY(
                    visible("loginAccountError")->property("text").toString().contains("不一致"));
                if (!artifacts.isEmpty()) {
                    QTest::qWait(30);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/relogin-%1-%2.png").arg(int(mode)).arg(scale)));
                }
                accountUi.controller.closeLogin();
                QCOMPARE(accountUi.account.userId(), quint64(2));
                QTRY_VERIFY(owner->property("item").value<QObject *>() == nullptr);
                // A direct retry clears the expired marker and starts a new owner operation.
                QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
                QTRY_VERIFY(visible("savedAccountAction"));
                QVERIFY(accountUi.saved.switchAccount(1));
                const auto cancelled = hold();
                QVERIFY(cancelled);
                QVERIFY(QMetaObject::invokeMethod(owner, "close"));
                QTRY_VERIFY(!accountUi.saved.busy());
                emit api.succeeded(cancelled, R"({"id":1})");
                QCOMPARE(accountUi.account.userId(), quint64(2));
                QCOMPARE(switched.size(), 0);
                QTRY_VERIFY(owner->property("item").value<QObject *>() == nullptr);
            }
        }
        // A candidate challenge disables the shell, but must retain the switcher
        // and candidate until the verification dialog is explicitly cancelled.
        QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
        QTRY_VERIFY(visible("savedAccountAction"));
        click(visible("savedAccountAction"));
        const auto challenged = hold();
        QVERIFY(challenged);
        ApiClientTestAccess::challenge(api, challenged);
        QTRY_VERIFY(accountUi.controller.verification()->open());
        QVERIFY(owner->property("visible").toBool());
        QCOMPARE(accountUi.saved.switchingUserId(), quint64(1));
        accountUi.controller.verification()->cancel();
        QTRY_VERIFY(!accountUi.saved.busy());
        QCOMPARE(accountUi.account.userId(), quint64(2));
        QVERIFY(QMetaObject::invokeMethod(owner, "close"));
        QTRY_VERIFY(owner->property("item").value<QObject *>() == nullptr);
        QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
        QTRY_VERIFY(visible("savedAccountAction"));
        click(visible("savedAccountAction"));
        const auto loginChallenge = hold();
        QVERIFY(loginChallenge);
        ApiClientTestAccess::challenge(api, loginChallenge);
        const auto info = ApiClientTestAccess::operation(api, "get_verify_info");
        QVERIFY(info);
        ApiClientTestAccess::reply(api, info, 0, R"({"verification_type":38,"provider":"login"})");
        QCOMPARE(accountUi.controller.verification()->verificationType(), quint32(38));
        accountUi.controller.verification()->beginLogin();
        QVERIFY(accountUi.controller.loginOpen());
        QCOMPARE(accountUi.account.userId(), quint64(2));
        QVERIFY(accountUi.controller.loginPrompt().contains("Account 1"));
        QrLoginServiceTestAccess::authorize(*accountUi.controller.qr(), authorization(1));
        QCOMPARE(accountUi.account.userId(), quint64(1));
        QVERIFY(!accountUi.controller.loginOpen());
        QTRY_VERIFY(!accountUi.saved.busy());
        QCOMPARE(warnings.size(), 0);
        routes.shutdown();
        windows.shutdown();
    }
    void startupRenewal_data()
    {
        QTest::addColumn<qint64>("lifetime");
        QTest::addColumn<QString>("outcome");
        QTest::newRow("far") << qint64(86400) << QStringLiteral("skip");
        QTest::newRow("near") << qint64(300) << QStringLiteral("success");
        QTest::newRow("expired") << qint64(-5) << QStringLiteral("authentication");
        QTest::newRow("missing") << qint64(0) << QStringLiteral("success");
        QTest::newRow("offline") << qint64(300) << QStringLiteral("transport");
        QTest::newRow("shutdown") << qint64(300) << QStringLiteral("shutdown");
    }
    void startupRenewal()
    {
        QFETCH(qint64, lifetime);
        QFETCH(QString, outcome);
        QTemporaryDir directory;
        const auto path = directory.filePath("startup.sqlite");
        {
            StorageService seed;
            QSignalSpy ready(&seed, &StorageService::accountsReady);
            seed.initialize(path);
            QTRY_COMPARE(ready.size(), 1);
            seed.saveAccount(1,
                             {1,
                              "Profile",
                              {},
                              "old",
                              1,
                              {},
                              lifetime ? "first" : "",
                              lifetime ? QDateTime::currentSecsSinceEpoch() + lifetime : 0},
                             true);
            QTRY_COMPARE(ready.size(), 2);
        }
        ApiClient api;
        QVERIFY(api.setNetworkTransport(1));
        AccountService account(api);
        StorageService storage;
        SavedAccountModel saved(api, account, storage);
        QrLoginService qr(api);
        UserPlaylistModel playlists(api);
        AccountController controller(api, account, saved, qr, playlists, true);
        quint64 held = 0;
        bool requestedProfile = false;
        bool requestedPlaylists = false;
        connect(&account, &AccountService::sessionAdopted, &controller, [&] {
            held = ApiClientTestAccess::holdRenewal(api);
            requestedProfile = ApiClientTestAccess::operation(api, "user_detail");
            requestedPlaylists = ApiClientTestAccess::operation(api, "user_playlist");
        });
        storage.initialize(path);
        QTRY_VERIFY(saved.ready() && !saved.busy());
        QCOMPARE(account.userId(), quint64(1));
        QCOMPARE(requestedProfile, outcome == "skip");
        QCOMPARE(requestedPlaylists, outcome == "skip");
        QCOMPARE(bool(held), outcome != "skip");
        if (!held)
            return;
        QCOMPARE(account.state(), AccountService::State::Refreshing);
        if (outcome == "shutdown")
            controller.shutdown();
        if (outcome == "authentication")
            ApiClientTestAccess::reply(api, held, 5, R"({"kind":"authentication","code":20017})");
        else if (outcome == "transport")
            ApiClientTestAccess::reply(api, held, 5, R"({"kind":"transport"})");
        else
            ApiClientTestAccess::reply(
                api, held, 0, R"({"user_id":1,"token":"renewed","refresh_credential":"second"})");
        QCOMPARE(controller.sessionExpiredOpen(), outcome == "authentication");
        const bool load = outcome == "success" || outcome == "transport";
        QCOMPARE(bool(ApiClientTestAccess::operation(api, "user_detail")), load);
        QCOMPARE(bool(ApiClientTestAccess::operation(api, "user_playlist")), load);
        QTRY_VERIFY(!saved.busy());
        StoredAccount record;
        QVERIFY(saved.findAccount(1, record));
        QCOMPARE(record.token, outcome == "success" ? "renewed" : "old");
        QCOMPARE(account.nickname(), "Profile");
        controller.shutdown();
    }
    void productionAuthenticationExpiredDialogAndSessionIsolation()
    {
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1)); // No real account/network requests.
        Test::AccountUiFixture accounts(api);
        QSignalSpy ready(&accounts.storage, &StorageService::accountsReady);
        accounts.storage.initialize(directory.filePath("accounts.sqlite"));
        QTRY_COMPARE(ready.size(), 1);
        const auto adopt = [&](qint64 user, const QString &token) {
            return accounts.account.adoptLoginAuthorization(
                QJsonDocument(QJsonObject{{"user_id", user},
                                          {"token", token},
                                          {"nickname", "UI control account"}})
                    .toJson());
        };
        QVERIFY(adopt(1, "initial-token"));
        QTRY_VERIFY(!accounts.saved.busy());
        SearchModel search(api);
        RouteController routes;
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accounts.library)},
             {"accountController", QVariant::fromValue(&accounts.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1400, 900);
        QVERIFY(Test::prepareNativeInput(window));
        auto *owner = root->findChild<QObject *>("authExpiredDialogOwner");
        QVERIFY(owner);
        const auto popup = [&] { return owner->property("item").value<QObject *>(); };
        QVERIFY(!popup()); // No hidden dialog instance.
        const QByteArray expired =
            R"({"kind":"authentication","code":35005,"message":"账号认证无效，请重新登录"})";
        const auto fail = [&](quint64 request) {
            ApiClientTestAccess::reply(api, request, 5, expired);
        };
        fail(api.validateAccount(2, "candidate-token", {}));
        fail(api.validateAccount(1, "different-current-account-token", {}));
        fail(api.search(ApiClient::SearchKind::Song, QString(), 1, 30,
                        {AuthenticationMode::DeviceOnly}));
        ApiClientTestAccess::reply(api, api.validateAccount(1, "initial-token", {}), 5,
                                   R"({"kind":"business","code":20010,"message":"服务拒绝"})");
        QVERIFY(!accounts.controller.sessionExpiredOpen());
        QVERIFY(!popup());
        const auto artifacts = qEnvironmentVariable("ECHO_AUTH_EXPIRED_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        int cycle = 0;
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto scale : {1.0, 1.25}) {
                shell.resetZoom();
                while (shell.uiScale() < scale - 0.001)
                    shell.zoomIn();
                const auto token = QString("ui-token-%1").arg(++cycle);
                QVERIFY(adopt(1, token));
                QTRY_VERIFY(!accounts.saved.busy());
                const auto route = routes.current();
                fail(api.validateAccount(1, token, {}));
                QTRY_VERIFY(popup() && popup()->property("opened").toBool());
                QPointer<QObject> surface = popup();
                QCOMPARE(surface->property("heading").toString(), QStringLiteral("登录已过期"));
                QCOMPARE(surface->property("uiScale").toDouble(), shell.uiScale());
                QCOMPARE(accounts.account.state(), AccountService::State::ReauthenticationRequired);
                QCOMPARE(accounts.account.userId(), quint64(1));
                QCOMPARE(routes.current(), route);
                fail(api.validateAccount(1, token, {}));
                QCOMPARE(popup(), surface.data()); // Concurrent failures share one surface.
                if (!artifacts.isEmpty()) {
                    window->update();
                    QTest::qWait(80);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/expired-%1-%2.png")
                                        .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                        .arg(scale)));
                }
                auto *button = findVisibleVisual(
                    window->contentItem(), cycle % 2 ? "authExpiredLater" : "authExpiredLogin");
                QVERIFY(button);
                QTest::mouseClick(
                    window, Qt::LeftButton, Qt::NoModifier,
                    button->mapToScene({button->width() / 2, button->height() / 2}).toPoint());
                QTRY_VERIFY(surface.isNull());
                QVERIFY(!accounts.controller.sessionExpiredOpen());
                QCOMPARE(accounts.account.userId(), quint64(1));
                QCOMPARE(accounts.controller.loginOpen(), cycle % 2 == 0);
                fail(api.validateAccount(1, token, {}));
                QVERIFY(!accounts.controller.sessionExpiredOpen()); // Debounce / active form.
                accounts.controller.closeLogin();
            }
        }
        QVERIFY(adopt(1, "last-token"));
        QTRY_VERIFY(!accounts.saved.busy());
        fail(api.validateAccount(1, "last-token", {}));
        QTRY_VERIFY(popup() && popup()->property("opened").toBool());
        QPointer<QObject> retired = popup();
        const auto stale = api.validateAccount(1, "last-token", {});
        QVERIFY(adopt(2, "new-account-token"));
        QTRY_VERIFY(retired.isNull());
        fail(stale);
        QVERIFY(!accounts.controller.sessionExpiredOpen());
        QVERIFY(!popup());
        QCOMPARE(accounts.account.userId(), quint64(2));
        QTRY_VERIFY(!accounts.saved.busy());
        fail(api.validateAccount(2, "new-account-token", {}));
        QTRY_VERIFY(popup() && popup()->property("opened").toBool());
        retired = popup();
        window->hide();
        QTRY_VERIFY(retired.isNull());
        QVERIFY(!accounts.controller.sessionExpiredOpen());
        QVERIFY(warnings.isEmpty());
    }
    void productionAccountEntryOverlayAndDraftLifetime()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi(api);
        SearchModel search(api);
        RouteController routes;
        SearchRouteCoordinator searchRoutes(search, routes, false);
        routes.navigate("search");
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1400, 900);
        QVERIFY(Test::prepareNativeInput(window));
        auto visible = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        auto click = [&](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        };
        auto *route = routes.current();
        // The offscreen platform's input helper does not wait for exposure;
        // wait for production layouts before calculating the hover coordinate.
        Test::FrameSpy initialFrames(window);
        window->update();
        QTRY_VERIFY(!initialFrames.isEmpty());
        const auto nativeTipCount = [&] {
            QSet<QObject *> visited;
            int count = 0;
            const auto visit = [&](auto &&self, QObject *object) -> void {
                if (!object || visited.contains(object))
                    return;
                visited.insert(object);
                count += isToolTip(object);
                for (auto *child : object->children())
                    self(self, child);
                if (auto *item = qobject_cast<QQuickItem *>(object))
                    for (auto *child : item->childItems())
                        self(self, child);
            };
            visit(visit, root.data());
            return count;
        };
        const auto nativeBusinessPopups = [&] {
            QSet<QObject *> visited;
            QList<QObject *> found;
            const auto visit = [&](auto &&self, QObject *object) -> void {
                if (!object || visited.contains(object))
                    return;
                visited.insert(object);
                if (object->inherits("QQuickPopup") && !isToolTip(object))
                    found.append(object);
                for (auto *child : object->children())
                    self(self, child);
                if (auto *item = qobject_cast<QQuickItem *>(object))
                    for (auto *child : item->childItems())
                        self(self, child);
            };
            visit(visit, root.data());
            return found;
        };
        qInfo() << "Production Main idle business Popups:" << nativeBusinessPopups().size();
        QCOMPARE(nativeBusinessPopups().size(), 0);
        for (int cycle = 0; cycle < 3; ++cycle) {
            auto *trigger = visible("sidebarAccountTrigger");
            QVERIFY(trigger);
            click(trigger);
            QTRY_COMPARE(nativeBusinessPopups().size(), 1);
            QPointer<QObject> retired = nativeBusinessPopups().first();
            QTRY_VERIFY(retired->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(retired, "close"));
            QTRY_VERIFY(retired.isNull());
            QTRY_COMPARE(nativeBusinessPopups().size(), 0);
        }
        Test::moveNativePointer(window, {400, 15});
        QTest::qWait(550);
        qInfo() << "Production Main idle native ToolTips:" << nativeTipCount();
        QCOMPARE(nativeTipCount(), 0);
        for (const auto &name : {"titlebarBackAction", "titlebar-action-recognize"}) {
            auto *disabled = visible(name);
            QVERIFY2(disabled && !disabled->isEnabled(),
                     qPrintable(QString("%1 exists=%2 enabled=%3 back=%4 route=%5")
                                    .arg(name)
                                    .arg(disabled != nullptr)
                                    .arg(disabled ? disabled->isEnabled() : false)
                                    .arg(routes.canGoBack())
                                    .arg(routes.current()->name())));
            QSignalSpy clicks(disabled, SIGNAL(clicked()));
            Test::moveNativePointer(window, disabled->mapToScene({17, 17}).toPoint());
            QTRY_VERIFY(disabled->property("hoverHighlighted").toBool());
            auto *background = disabled->property("background").value<QQuickItem *>();
            QVERIFY(background);
            QVERIFY(background->property("color").value<QColor>().alpha() > 0);
            click(disabled);
            QCOMPARE(clicks.size(), 0);
            QCOMPARE(routes.current(), route);
        }
        auto *user = visible("sidebarUserLink");
        QVERIFY(user);
        auto *shortcut = visible("sidebarLayoutTrigger");
        QVERIFY(shortcut);
        auto *tip = shortcut->findChild<QObject *>(QStringLiteral("iconButtonToolTip"));
        QVERIFY(tip);
        const auto hoverPoint =
            shortcut->mapToScene({shortcut->width() / 2, shortcut->height() / 2}).toPoint();
        Test::moveNativePointer(window, hoverPoint);
        QTRY_VERIFY(shortcut->property("hovered").toBool());
        QTRY_VERIFY(tip->property("requestedVisible").toBool());
        QTRY_VERIFY2(
            tip->property("visible").toBool(),
            qPrintable(QString("eligible=%1 dismissed=%2 requested=%3 has-popup=%4 at=%5,%6")
                           .arg(tip->property("eligible").toBool())
                           .arg(tip->property("dismissedUntilHoverEnds").toBool())
                           .arg(tip->property("requestedVisible").toBool())
                           .arg(tip->property("popup").value<QObject *>() != nullptr)
                           .arg(hoverPoint.x())
                           .arg(hoverPoint.y())));
        qInfo() << "Production Main hovered native ToolTips:" << nativeTipCount();
        QCOMPARE(nativeTipCount(), 1);
        // Open without moving the pointer: an existing popup hint must close
        // even though its painted anchor still occupies the same position.
        accountUi.controller.openLogin();
        QTRY_VERIFY(!shortcut->isEnabled());
        QTRY_VERIFY(!tip->property("visible").toBool());
        QTRY_COMPARE(nativeTipCount(), 0);
        QTest::qWait(550);
        QVERIFY(!tip->property("visible").toBool());
        accountUi.controller.closeLogin();
        QTRY_VERIFY(shortcut->isEnabled());
        QVERIFY(Test::prepareNativeInput(window));
        Test::moveNativePointer(window, {window->width() - 20, window->height() / 2});
        QTRY_VERIFY(!shortcut->property("hovered").toBool());
        Test::moveNativePointer(
            window,
            shortcut->mapToScene({shortcut->width() / 2, shortcut->height() / 2}).toPoint());
        QTRY_VERIFY(shortcut->property("hovered").toBool());
        QTRY_VERIFY(tip->property("requestedVisible").toBool());
        QVERIFY(!tip->property("visible").toBool());
        // Also cancel a hint which has not completed its 500ms delay yet.
        accountUi.controller.openLogin();
        QTest::qWait(550);
        QVERIFY(!tip->property("visible").toBool());
        accountUi.controller.closeLogin();
        click(user);
        QTRY_VERIFY(accountUi.controller.loginOpen());
        QTRY_VERIFY(visible("loginOverlay"));
        auto *back = visible("loginBackButton");
        QVERIFY(back);
        QCOMPARE(back->position(), QPointF(24, 48));
        QCOMPARE(back->size(), QSizeF(40, 40));
        QCOMPARE(routes.current(), route);
        for (const auto mode : {ThemeStore::Dark, ThemeStore::Light}) {
            if (!accountUi.controller.loginOpen())
                accountUi.controller.openLogin();
            theme.setMode(mode);
            accountUi.controller.setMethod(2);
            QQuickItem *username = nullptr, *password = nullptr;
            QTRY_VERIFY((username = visible("loginUsername")) &&
                        (password = visible("loginPassword")));
            auto *submit = visible("loginSubmit");
            QVERIFY(submit);
            QVERIFY(username->width() > 250);
            QCOMPARE(username->height(), 56.0);
            QCOMPARE(password->height(), username->height());
            QCOMPARE(submit->height(), username->height());
            QCOMPARE(submit->width(), username->width());
            QCOMPARE(password->y() - username->y() - username->height(), 16.0);
            for (auto *control : {username, password, submit}) {
                auto *surface = control->property("background").value<QQuickItem *>();
                QVERIFY(surface);
                QCOMPARE(surface->property("radius").toReal(), 6.0);
            }
            QCOMPARE(username->property("font").value<QFont>().pixelSize(), 15);
            QCOMPARE(submit->property("font").value<QFont>().pixelSize(), 15);
            qreal previousRight = -1;
            const QStringList labels{QStringLiteral("酷狗"), QStringLiteral("微信"),
                                     QStringLiteral("QQ"), QStringLiteral("验证码"),
                                     QStringLiteral("账号")};
            int displayed = 0;
            for (const int method : {0, 4, 3, 1, 2}) {
                auto *button = visible("loginMethod-" + QString::number(method));
                auto *icon = visible("loginMethodIcon-" + QString::number(method));
                auto *caption = visible("loginMethodCaption-" + QString::number(method));
                QVERIFY(button && icon && caption);
                QVERIFY(button->x() > previousRight);
                previousRight = button->x() + button->width();
                QCOMPARE(caption->property("text").toString(), labels.at(displayed++));
                click(button);
                QTRY_COMPARE(accountUi.controller.method(), method);
                QVERIFY(button->property("selected").toBool());
                const auto top = icon->mapToItem(button, {0, 0}).y();
                const auto textTop = caption->mapToItem(button, {0, 0}).y();
                QCOMPARE(textTop - top - icon->height(), 4.0);
                QCOMPARE(top, button->height() - textTop - caption->height());
            }
            username->setProperty("text", QStringLiteral("test draft"));
            password->setProperty("text", QStringLiteral("test draft password"));
            QPointer<QQuickItem> draft = password;
            username->forceActiveFocus();
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!accountUi.controller.loginOpen());
            QTRY_VERIFY(draft.isNull());
            accountUi.controller.openLogin();
            accountUi.controller.setMethod(2);
            QTRY_VERIFY(visible("loginPassword"));
            QVERIFY(visible("loginPassword")->property("text").toString().isEmpty());
            accountUi.controller.setMethod(3);
            QCOMPARE(accountUi.controller.method(), 3);
            QTRY_COMPARE(visible("loginQrTitle")->property("text").toString(),
                         QStringLiteral("QQ 登录"));
            accountUi.controller.setMethod(4);
            QTRY_COMPARE(visible("loginQrTitle")->property("text").toString(),
                         QStringLiteral("微信登录"));
            accountUi.controller.setMethod(1);
            QTRY_VERIFY(visible("loginMobile") && visible("loginSmsCode") &&
                        visible("loginSendSms"));
            QCOMPARE(visible("loginMobile")->height(), 56.0);
            QCOMPARE(visible("loginSmsSubmit")->height(), 56.0);
            QJsonArray candidates;
            for (int row = 1; row <= 1000; ++row)
                candidates.append(
                    QJsonObject{{"user_id", row},
                                {"nickname", QStringLiteral("unit-account-%1").arg(row)},
                                {"avatar_url", ""},
                                {"username", ""}});
            QVERIFY(accountUi.controller.smsCandidates()->replace(candidates));
            QQuickItem *candidateList = nullptr;
            QTRY_VERIFY((candidateList = visible("smsCandidateList")));
            QCOMPARE(candidateList->property("count").toInt(), 1000);
            const auto *content = candidateList->property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            QTRY_VERIFY(content->childItems().size() > 0);
            QVERIFY(content->childItems().size() < 24);
            auto *back = visible("smsCandidatesBack");
            auto *firstCandidate = visible("smsCandidateRow-0");
            QVERIFY(back && firstCandidate);
            QTRY_COMPARE(back->mapToItem(candidateList, {back->width(), 0}).x(),
                         firstCandidate->width());
            candidateList->setProperty("contentY", 720 * 40);
            QTest::qWait(120);
            QVERIFY(content->childItems().size() < 24);
            accountUi.controller.resetSmsCandidates();
            accountUi.controller.setMethod(2);
            const auto artifacts = qEnvironmentVariable("ECHO_ACCOUNT_ARTIFACTS");
            if (!artifacts.isEmpty()) {
                QDir().mkpath(artifacts);
                QTest::qWait(30);
                QVERIFY(window->grabWindow().save(artifacts + (mode == ThemeStore::Dark
                                                                   ? "/login-dark.png"
                                                                   : "/login-light.png")));
            }
            accountUi.controller.setMethod(0);
            QrLoginServiceTestAccess::present(accountUi.qr, QrLoginService::State::Waiting);
            QQuickItem *qrPanel = nullptr;
            QTRY_VERIFY((qrPanel = visible("loginQrPanel")));
            auto *qrSurface = visible("loginQrSurface"), *subtitle = visible("loginQrSubtitle");
            auto *statusRow = visible("loginQrStatusRow"), *status = visible("loginQrStatus"),
                 *refresh = visible("loginQrRefresh");
            auto *footer = visible("loginMethodsFooter"),
                 *footerTitle = visible("loginMethodsTitle"), *card = visible("loginCard");
            QVERIFY(qrSurface && subtitle && statusRow && status && refresh && footer &&
                    footerTitle && card);
            QCOMPARE(qrSurface->size(), QSizeF(204, 204));
            // Showing the previously hidden QR panel schedules Column polish;
            // wait for its geometry instead of reading before the layout pass.
            QTRY_COMPARE(qrSurface->y() - subtitle->mapToItem(qrPanel, {0, subtitle->height()}).y(),
                         10.0);
            QCOMPARE(statusRow->y() - qrSurface->y() - qrSurface->height(), 24.0);
            // The right-hand refresh action must not displace the status label.
            QCOMPARE(status->x() + status->width() / 2, statusRow->width() / 2);
            QCOMPARE(refresh->x() + refresh->width(), statusRow->width());
            // QML snaps anchor centers to pixels. A 16.5px line height
            // can place its center a quarter pixel from the unsnapped value.
            QVERIFY(qAbs(refresh->y() + refresh->height() / 2 - statusRow->height() / 2) <= 0.5);
            QCOMPARE(refresh->size(), QSizeF(28, 28));
            QCOMPARE(refresh->property("contentItem").value<QQuickItem *>()->size(),
                     QSizeF(14, 14));
            QCOMPARE(footer->mapToItem(card, {0, 0}).x(), 33.0); // 1px border + px-8.
            QCOMPARE(footer->mapToItem(card, {0, footer->height()}).y(), card->height() - 29);
            QCOMPARE(footerTitle->property("text").toString(), QStringLiteral("选择登录方式"));
            const auto lastMethod = visible("loginMethod-0");
            QVERIFY(lastMethod);
            QCOMPARE(lastMethod->mapToItem(footer, {0, 0}).y() - footerTitle->y() -
                         footerTitle->height(),
                     12.0);
            QVERIFY(qrPanel->mapToItem(card, {0, qrPanel->height() + 6}).y() <
                    footer->mapToItem(card, {0, 0}).y());
            QImage codeImage(204, 204, QImage::Format_RGB32);
            codeImage.fill(Qt::white);
            // A canonical contrast pattern reveals the underlying image through
            // the overlay. This is not a fabricated provider/scan-success sample.
            for (int y = 21; y < 183; ++y)
                for (int x = 21; x < 183; ++x)
                    if ((x / 9 + y / 9) % 2)
                        codeImage.setPixelColor(x, y, Qt::black);
            QByteArray png;
            QBuffer buffer(&png);
            QVERIFY(buffer.open(QIODevice::WriteOnly));
            QVERIFY(codeImage.save(&buffer, "PNG"));
            const auto imageUrl =
                QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
            for (const int method : {0, 3, 4}) {
                accountUi.controller.setMethod(method);
                auto *qr = method == 0   ? accountUi.controller.qr()
                           : method == 3 ? accountUi.controller.qq()
                                         : accountUi.controller.wechat();
                QrLoginServiceTestAccess::present(*qr, QrLoginService::State::Waiting, imageUrl);
                auto *title = visible("loginQrTitle");
                subtitle = visible("loginQrSubtitle");
                qrPanel = visible("loginQrPanel");
                qrSurface = visible("loginQrSurface");
                auto *image = visible("loginQrImage");
                QVERIFY(title && subtitle && qrPanel && qrSurface && image);
                QCOMPARE(image->size(), QSizeF(204, 204));
                QVERIFY(!qrSurface->property("radius").isValid());
                QVERIFY(!qrSurface->property("color").isValid());
                QTRY_COMPARE(subtitle->mapToItem(qrPanel, QPointF{}).y() -
                                 title->mapToItem(qrPanel, {0, title->height()}).y(),
                             qrSurface->y() -
                                 subtitle->mapToItem(qrPanel, {0, subtitle->height()}).y());
                for (const auto state :
                     {QrLoginService::State::Scanned, QrLoginService::State::Authorizing,
                      QrLoginService::State::Expired, QrLoginService::State::Error}) {
                    QrLoginServiceTestAccess::present(*qr, state, imageUrl);
                    QTRY_VERIFY(visible("loginQrStateIcon"));
                    QVERIFY(image->isVisible());
                    auto *layer = visible("loginQrStateOverlay");
                    auto *viewport = visible("loginQrImageViewport");
                    auto *stateIcon = visible("loginQrStateIcon");
                    QVERIFY(layer && viewport && stateIcon);
                    QCOMPARE(layer->size(), image->size());
                    QCOMPARE(layer->mapToItem(qrSurface, {0, 0}),
                             image->mapToItem(qrSurface, {0, 0}));
                    QCOMPARE(stateIcon->mapToItem(layer, {24, 24}), QPointF(102, 102));
                    QVERIFY(layer->z() > viewport->z());
                    QCOMPARE(viewport->size(),
                             mode == ThemeStore::Dark ? QSizeF(162, 162) : QSizeF(204, 204));
                    QVERIFY(viewport->clip());
                    QCOMPARE(image->property("source").toUrl(), QUrl(imageUrl));
                    QVERIFY(!visible("loginQrStateTitle"));
                    QVERIFY(!visible("loginQrStateDescription"));
                    QVERIFY(!visible("loginQrRetry"));
                    auto *below = visible("loginQrStatus");
                    QVERIFY(below);
                    const auto text = below->property("text").toString();
                    if (state == QrLoginService::State::Scanned) {
                        QVERIFY(text.startsWith(QStringLiteral("已扫码")));
                        QVERIFY(text.contains(QStringLiteral("确认登录")));
                    } else if (state == QrLoginService::State::Authorizing)
                        QCOMPARE(text, QStringLiteral("正在登录"));
                    else if (state == QrLoginService::State::Expired)
                        QCOMPARE(text, QStringLiteral("二维码已过期"));
                    else
                        QCOMPARE(text, qr->errorMessage());
                    QCOMPARE(bool(visible("loginQrRefresh")),
                             state != QrLoginService::State::Authorizing);
                    if (!artifacts.isEmpty()) {
                        QTest::qWait(50);
                        QVERIFY(window->grabWindow().save(
                            artifacts + QString("/login-qr-%1-state%2-%3.png")
                                            .arg(method)
                                            .arg(int(state))
                                            .arg(mode == ThemeStore::Dark ? "dark" : "light")));
                    }
                }
                QrLoginServiceTestAccess::present(*qr, QrLoginService::State::Waiting, imageUrl);
                QTRY_COMPARE(visible("loginQrImageViewport")->size(), QSizeF(204, 204));
                if (!artifacts.isEmpty()) {
                    QTest::qWait(50);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/login-qr-%1-%2.png")
                                        .arg(method)
                                        .arg(mode == ThemeStore::Dark ? "dark" : "light")));
                }
            }
            accountUi.controller.setMethod(0);
            QrLoginServiceTestAccess::present(accountUi.qr, QrLoginService::State::Waiting,
                                              imageUrl);
            if (!artifacts.isEmpty()) {
                QTest::qWait(30);
                QVERIFY(window->grabWindow().save(artifacts + (mode == ThemeStore::Dark
                                                                   ? "/login-qr-dark.png"
                                                                   : "/login-qr-light.png")));
            }
            accountUi.controller.closeLogin();
        }
        if (!shell.sidebarCollapsed())
            shell.toggleSidebar();
        QTRY_VERIFY(shell.sidebarCollapsed());
        QVERIFY(!visible("sidebarAccountTrigger"));
        auto *railAvatar = visible("sidebarUserLink");
        QVERIFY(railAvatar);
        QTRY_COMPARE(railAvatar->width(), 42.0);
        click(railAvatar);
        QTRY_VERIFY(accountUi.controller.loginOpen());
        accountUi.controller.closeLogin();
        shell.toggleSidebar();
        QTRY_VERIFY(!shell.sidebarCollapsed());
        auto *trigger = visible("sidebarAccountTrigger");
        QVERIFY(trigger);
        QVERIFY(Test::settleNativeItem(trigger));
        click(trigger);
        QPointer<QObject> panel;
        QTRY_VERIFY((panel = root->findChild<QObject *>("sidebarAccountPopover")));
        QTRY_VERIFY(panel->property("opened").toBool());
        QCOMPARE(panel->property("width").toReal(), 320.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(panel.isNull());
        QCOMPARE(warnings.size(), 0);
        routes.shutdown();
        windows.shutdown();
    }
    void explicitRefreshRecreatesNativeStaticAndPluginRoutes()
    {
        RouteController routes;
        QVERIFY(routes.registerPage(definition("catalog")));
        QVERIFY(routes.registerPage(definition("static", false)));
        QVERIFY(routes.registerPluginPage(definition("plugin")));
        for (const auto &name : {"catalog", "static", "plugin"}) {
            QVERIFY(routes.navigate(name, {{"tab", "albums"}}, "resource"));
            QPointer<RouteContext> original = routes.current();
            const auto instance = original->instanceId();
            QVERIFY(original->viewState()->save("ui", {{"offset", 413.5}}));
            QSignalSpy activated(&routes, &RouteController::pageActivated);
            QSignalSpy refreshed(&routes, &RouteController::pageRefreshed);
            routes.refresh();
            QVERIFY(routes.current()->instanceId() != instance);
            QCOMPARE(activated.count(), 1);
            QCOMPARE(refreshed.count(), 1);
            QCOMPARE(refreshed.first().first().value<RouteContext *>(), routes.current());
            QCOMPARE(routes.current()->query().value("tab").toString(), QString("albums"));
            QCOMPARE(routes.current()->resourceId(), QString("resource"));
            QVERIFY(routes.current()->viewState()->load("ui").isEmpty());
            drain();
            QVERIFY(!original);
        }
        routes.shutdown();
    }
    void historyTabsRefreshAndExclusions()
    {
        RouteController routes;
        QAbstractItemModelTester model(&routes,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(routes.registerPage(definition("playlist")));
        QVERIFY(routes.registerPage(definition("search", false)));
        QVERIFY(routes.registerPage(definition("themes", false)));
        QVERIFY(!routes.navigate("home"));
        QVERIFY(routes.navigate("playlist", {{"tab", QString("songs")}}, "one"));
        QPointer<RouteContext> original = routes.current();
        routes.replaceQuery({{"tab", QString("comments")}});
        QCOMPARE(routes.current(), original.data());
        QVERIFY(!routes.canGoBack());
        QVERIFY(routes.navigate("playlist", {}, "two"));
        QVERIFY(!original->active());
        routes.back();
        QCOMPARE(routes.current(), original.data());
        QVERIFY(routes.canGoForward());
        QSignalSpy settings(&routes, &RouteController::settingsRequested);
        routes.navigate("settings");
        QCOMPARE(settings.size(), 1);
        QVERIFY(settings.first()[0].toString().isEmpty());
        QVERIFY(routes.navigate("settings", {{"section", "network"}}));
        QCOMPARE(settings.size(), 2);
        QCOMPARE(settings.last()[0].toString(), QString("network"));
        QCOMPARE(routes.current(), original.data());
        routes.refresh();
        const auto refreshedKey = routes.current()->key();
        QVERIFY(refreshedKey != original->key());
        drain();
        QVERIFY(original.isNull());
        routes.forward();
        routes.back();
        QCOMPARE(routes.current()->key(), refreshedKey);
        routes.navigate("search", {}, "public");
        QPointer<RouteContext> search = routes.current();
        routes.navigate("themes", {}, "theme");
        drain();
        QVERIFY(search.isNull());
        routes.setCachePolicy(false, 20);
        QCOMPARE(routes.mountedCount(), 1);
        routes.shutdown();
        drain();
        QCOMPARE(routes.mountedCount(), 0);
        QVERIFY(!routes.navigate("playlist", {}, "three"));
    }
    void actualLoaderReleasesViewsAndRestoresCachedState()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore preferences(temp.filePath("settings.ini"));
        ShellSettings shell(preferences);
        ThemeStore theme(preferences);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi{api};
        SearchModel search(api);
        RouteController routes;
        routes.registerPage(definition("playlist"));
        routes.setCachePolicy(true, 2);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ShellHarness.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&routes)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        routes.navigate("playlist", {}, "one");
        QPointer<RouteContext> first = routes.current();
        QTRY_VERIFY(probe(root.data(), first));
        QPointer<QObject> firstItem = probe(root.data(), first);
        firstItem->setProperty("visualScroll", 413);
        QTRY_VERIFY(firstItem->property("ticks").toInt() > 0);
        routes.navigate("playlist", {}, "two");
        QTRY_VERIFY(firstItem.isNull());
        QVERIFY(first);
        QCOMPARE(first->viewState()->load("scroll:page-scroll").value("independent").toInt(), 413);
        routes.back();
        QCOMPARE(routes.current(), first.data());
        QTRY_VERIFY(probe(root.data(), first));
        QPointer<QObject> recreated = probe(root.data(), first);
        QTRY_COMPARE(recreated->property("visualScroll").toInt(), 413);
        QTRY_VERIFY(recreated->property("ticks").toInt() > 0);
        routes.navigate("playlist", {}, "two");
        routes.navigate("playlist", {}, "three");
        QTRY_VERIFY(first.isNull());
        QTRY_VERIFY(recreated.isNull());
        QCOMPARE(routes.mountedCount(), 2);
        routes.shutdown();
        drain();
        api.shutdown();
    }
    void routeConstructionSurfaceRetiresWithItsPage()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        RouteController routes;
        auto first = definition("first");
        QFile loadingQml(dir.filePath("Loading.qml"));
        QVERIFY(loadingQml.open(QIODevice::WriteOnly));
        loadingQml.write("import QtQuick\nimport EchoMusic.Controls\n"
                         "EchoSkeleton { required property var routeQuery; animate: false }");
        loadingQml.close();
        first.loadingComponent = QUrl::fromLocalFile(loadingQml.fileName());
        auto second = first;
        second.name = "second";
        second.path = "/second/:id";
        QVERIFY(routes.registerPage(first));
        QVERIFY(routes.registerPage(second));
        QQmlEngine engine;
        QQmlIncubationController incubation;
        engine.setIncubationController(&incubation);
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ShellHarness.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&routes)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(root.data());
        QVERIFY(item);
        QVERIFY(routes.navigate("first", {}, "one"));
        QPointer<QQuickItem> loading;
        QTRY_VERIFY((loading = findVisual(item, "routeLoadingSurface")));
        QVERIFY(loading->isVisible());
        routes.replaceQuery({{"tab", "online"}});
        QVERIFY(loading);
        QCOMPARE(loading->property("routeQuery").toMap().value("tab").toString(), "online");
        QVERIFY(!probe(root.data(), routes.current()));
        // Leaving during incubation destroys the old decorative surface and
        // cancels its unfinished visual tree, rather than retaining a cache.
        QVERIFY(routes.navigate("second", {}, "two"));
        QTRY_VERIFY(!loading);
        QTRY_VERIFY((loading = findVisual(item, "routeLoadingSurface")));
        QVERIFY(loading->isVisible());
        QVERIFY(!probe(root.data(), routes.current()));
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return probe(root.data(), routes.current());
        })());
        QTRY_VERIFY(!loading);
        QPointer<QObject> retired = probe(root.data(), routes.current());
        // A normal cached return restores the original route state. No
        // construction surface remains after the new view is presented.
        routes.back();
        QTRY_VERIFY(!retired);
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return probe(root.data(), routes.current());
        })());
        QTRY_VERIFY(!findVisual(item, "routeLoadingSurface"));
        QCOMPARE(warnings.count(), 0);
        root.reset();
        routes.shutdown();
    }
    void cachedPageConstructionLeavesTheRealSidebarInteractive()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        WindowController windows(prefs, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture account{api};
        SearchModel search(api);
        RouteController routes;
        ShellController shell(prefs, routes);
        auto favorites = definition("favorites");
        favorites.path = "/favorites";
        auto cloud = definition("cloud");
        cloud.path = "/cloud";
        QVERIFY(routes.registerPage(favorites));
        QVERIFY(routes.registerPage(cloud));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&account.library)},
             {"accountController", QVariant::fromValue(&account.controller)},
             {"shellController", QVariant::fromValue(&shell)},
             {"shellSettings", QVariant::fromValue(&settings)},
             {"router", QVariant::fromValue(&routes)},
             {"windowService", QVariant::fromValue(&windows)},
             {"searchService", QVariant::fromValue(&search)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1150, 750);
        QVERIFY(Test::prepareNativeInput(window));
        QQmlIncubationController incubation;
        engine.setIncubationController(&incubation);
        const auto cleanup = qScopeGuard([&] {
            root.reset();
            engine.setIncubationController(nullptr);
            windows.shutdown();
            routes.shutdown();
            api.shutdown();
        });
        const auto finish = [&] {
            return QTest::qWaitFor([&] {
                incubation.incubateFor(5);
                return probe(root.data(), routes.current()) &&
                       incubation.incubatingObjectCount() == 0;
            });
        };
        QVERIFY(routes.navigate("favorites"));
        QVERIFY(finish());
        QPointer<RouteContext> cached = routes.current();
        QPointer<QObject> previous = probe(root.data(), cached);
        previous->setProperty("visualScroll", 413);
        QVERIFY(routes.navigate("cloud"));
        QVERIFY(finish());
        QTRY_VERIFY(!previous);
        routes.back();
        QCOMPARE(routes.current(), cached.data());
        // No database or network is involved: cached QML reconstruction must
        // still yield. Pausing the incubator keeps the page genuinely pending.
        QVERIFY2(!probe(root.data(), cached), "Cached page was rebuilt synchronously");
        QVERIFY(incubation.incubatingObjectCount() > 0);
        auto *target = findVisibleVisual(window->contentItem(), "sidebarMenu-cloud");
        QVERIFY(target && target->isEnabled());
        const auto center = target->mapToScene({target->width() / 2, target->height() / 2});
        QTest::mouseMove(window, center.toPoint());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
        QCOMPARE(routes.current()->name(), "cloud");
        QVERIFY(!probe(root.data(), cached));
        QVERIFY(finish());
        routes.back();
        QVERIFY(finish());
        auto *restored = probe(root.data(), cached);
        QVERIFY(restored);
        QTRY_COMPARE(restored->property("visualScroll").toInt(), 413);
        QCOMPARE(warnings.size(), 0);
    }
    void initialLoadingPresentationDoesNotWaitForData_data()
    {
        QTest::addColumn<bool>("cached");
        QTest::newRow("fresh") << false;
        QTest::newRow("cached-position") << true;
    }
    void initialLoadingPresentationDoesNotWaitForData()
    {
        QFETCH(bool, cached);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        EchoPageStateStore state;
        if (cached)
            QVERIFY(state.save("scroll:page-scroll", {{"group", 413.}, {"independent", 413.}}));
        EchoPagePresentation presentation;
        presentation.begin(true);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
 id: window
 required property var stateStore
 required property EchoPagePresentation readiness
 visible: true; width: 600; height: 400
 Item {
  anchors.fill: parent
  EchoPageState.scope: window.stateStore
  EchoPageState.presentation: window.readiness
  EchoPageScrollContainer {
   objectName: "loadingViewport"
   publicScrollKey: "page-scroll"
   anchors.fill: parent
   dataRecovering: true
   scrollView: body
   Flickable {
    id: body; objectName: "loadingBody"
    anchors.fill: parent; contentWidth: width; contentHeight: 2000
   }
  }
 }
})",
                          QUrl("qrc:/initial-loading-presentation.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"stateStore", QVariant::fromValue(&state)},
             {"readiness", QVariant::fromValue(&presentation)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *viewport = root->findChild<QQuickItem *>("loadingViewport");
        auto *body = root->findChild<QQuickItem *>("loadingBody");
        QVERIFY(viewport && body);
        presentation.finishLoading();
        if (cached) {
            QVERIFY(!presentation.ready());
            QCOMPARE(body->property("contentY").toDouble(), 0.);
        } else
            QTRY_VERIFY_WITH_TIMEOUT(presentation.ready(), 500);
        QVERIFY(viewport->property("dataRecovering").toBool());
        viewport->setProperty("dataRecovering", false);
        QTRY_VERIFY(presentation.ready());
        QTRY_COMPARE(body->property("contentY").toDouble(), cached ? 413. : 0.);
    }
    void restoredRouteWaitsForLayoutBeforeEntry()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore prefs(temp.filePath("settings.ini"));
        ShellSettings shell(prefs);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(true);
        RouteController routes;
        QVERIFY(routes.registerPage(definition("playlist")));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            Window {
                id: testWindow
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 640; height: 360; color: "#202020"
                RouteHost { anchors.fill: parent; router: testWindow.router; settings: testWindow.settings }
            })",
                          QUrl("qrc:/restore-presentation-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&routes)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(routes.navigate("playlist", {{"hold", "yes"}}, "one"));
        auto *context = routes.current();
        QTRY_VERIFY(probe(root.data(), context));
        QPointer<QObject> first = probe(root.data(), context);
        first->setProperty("extentAvailable", true);
        auto *firstLoader = qobject_cast<QQuickItem *>(first.data())->parentItem();
        auto *entry = firstLoader->findChild<QObject *>("routeEntryAnimation");
        QVERIFY(entry);
        QTRY_COMPARE(firstLoader->opacity(), 1.);
        QTRY_VERIFY(!entry->property("running").toBool());
        first->setProperty("visualScroll", 413.);
        QTRY_COMPARE(context->viewState()->load("scroll:page-scroll").value("independent").toInt(),
                     413);
        QVERIFY(routes.navigate("playlist", {}, "two"));
        QTRY_VERIFY(first.isNull());
        routes.back();
        QCOMPARE(routes.current(), context);
        QTRY_VERIFY(probe(root.data(), context));
        auto *page = probe(root.data(), context);
        auto *loader = qobject_cast<QQuickItem *>(page)->parentItem();
        auto *presentation = loader->property("presentation").value<EchoPagePresentation *>();
        QVERIFY(presentation);
        QVERIFY(!presentation->ready());
        QVERIFY(presentation->suppressEntry());
        QCOMPARE(loader->opacity(), 0.);
        QVERIFY(!page->property("sectionRunning").toBool());
        QVERIFY(!page->property("listRunning").toBool());
        // Hold actual extent readiness across rendered frames. Neither an
        // arbitrary delay nor reduced motion may reveal the default position.
        Test::FrameSpy restoredFrames(window);
        window->update();
        QTRY_VERIFY(!restoredFrames.isEmpty());
        const auto blockedFrame = window->grabWindow();
        QVERIFY(!blockedFrame.isNull());
        QCOMPARE(blockedFrame.pixelColor(blockedFrame.width() / 2, blockedFrame.height() / 2),
                 QColor("#202020")); // A genuinely pending extent never retains the old view.
        QCOMPARE(loader->opacity(), 0.);
        window->hide();
        QCOMPARE(loader->opacity(), 0.);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        QCOMPARE(loader->opacity(), 0.);
        bool revealed = false, wrongPosition = false, nestedEntry = false;
        connect(loader, &QQuickItem::opacityChanged, page, [&] {
            if (loader->opacity() <= 0)
                return;
            revealed = true;
            wrongPosition |= qAbs(page->property("visualScroll").toReal() - 413.) > .5;
            nestedEntry |=
                page->property("sectionRunning").toBool() || page->property("listRunning").toBool();
        });
        QVERIFY(QMetaObject::invokeMethod(page, "replaySection"));
        QVERIFY(!page->property("sectionRunning").toBool());
        page->setProperty("extentAvailable", true);
        QTRY_VERIFY(presentation->ready());
        QTRY_VERIFY(revealed);
        QVERIFY(!wrongPosition);
        QVERIFY(!nestedEntry);
        QTRY_VERIFY(!presentation->suppressEntry());
        const auto restoredFrame = window->grabWindow();
        QVERIFY(!restoredFrame.isNull());
        const auto ratio = restoredFrame.height() / qreal(window->height());
        QCOMPARE(restoredFrame.pixelColor(restoredFrame.width() / 2, qRound(5 * ratio)),
                 QColor("#163f65"));
        QCOMPARE(restoredFrame.pixelColor(restoredFrame.width() / 2, qRound(20 * ratio)),
                 QColor("#2878bf"));
        const auto artifacts = qEnvironmentVariable("ECHO_RESTORE_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(blockedFrame.save(artifacts + "/restore-pending.png"));
            QVERIFY(restoredFrame.save(artifacts + "/restore-settled.png"));
        }
        // Actual user/data changes after the main entry still animate.
        QVERIFY(QMetaObject::invokeMethod(page, "replaySection"));
        QTRY_VERIFY(page->property("sectionRunning").toBool());
        QVERIFY(QMetaObject::invokeMethod(page, "insertVisible"));
        QTRY_VERIFY(page->property("listRunning").toBool());
        QVERIFY(routes.navigate("playlist", {}, "two"));
        routes.back();
        QTRY_VERIFY(probe(root.data(), context));
        QPointer<QObject> canceled = probe(root.data(), context);
        QVERIFY(routes.navigate("playlist", {}, "two"));
        QTRY_VERIFY(canceled.isNull());
        routes.back();
        QTRY_VERIFY((page = probe(root.data(), context)));
        loader = qobject_cast<QQuickItem *>(page)->parentItem();
        theme.setMotionEnabled(false);
        QCOMPARE(loader->opacity(), 0.);
        page->setProperty("extentAvailable", true);
        QTRY_COMPARE(loader->opacity(), 1.);
        QCOMPARE(page->property("visualScroll").toInt(), 413);
        QVERIFY(!page->property("sectionRunning").toBool());
        QVERIFY(!page->property("listRunning").toBool());
        theme.setMotionEnabled(true);
        const QVariantMap transition{
            {"pageTransition", QVariantMap{{"mode", "in-out"}, {"durationMs", 80}}}};
        QVERIFY(theme.overrides().put("restore-test", {{"light", transition}, {"dark", transition}},
                                      0, {}));
        QPointer<QObject> displayed = page;
        QVERIFY(routes.navigate("playlist", {}, "two"));
        QTRY_VERIFY(displayed.isNull());
        routes.back();
        QTRY_VERIFY((page = probe(root.data(), context)));
        QPointer<QObject> neverShown = page;
        QCOMPARE(qobject_cast<QQuickItem *>(page)->parentItem()->opacity(), 0.);
        QVERIFY(routes.navigate("playlist", {}, "two"));
        // Custom exit must not reveal the default coordinates of a page that
        // was canceled before its initial recovery completed.
        QTRY_VERIFY(neverShown.isNull());
        routes.back();
        QTRY_VERIFY(probe(root.data(), context));
        // Closing the host during a pending restore also cancels its barrier.
        root.reset();
        routes.shutdown();
        drain();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
    void directRoutesReleaseViewsAndRestoreBeforeReturn_data()
    {
        QTest::addColumn<bool>("cacheEnabled");
        QTest::newRow("cache-on") << true;
        QTest::newRow("cache-off") << false;
    }
    void directRoutesReleaseViewsAndRestoreBeforeReturn()
    {
        QFETCH(bool, cacheEnabled);
        QTemporaryDir temp;
        EchoMusic::SettingsStore prefs(temp.filePath("settings.ini"));
        ShellSettings shell(prefs);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(true);
        RouteController routes;
        routes.setCachePolicy(cacheEnabled, cacheEnabled ? 2 : 0);
        QVERIFY(routes.registerPage(definition("playlist")));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            Window {
                id: testWindow
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 640; height: 360; color: "#202020"
                RouteHost { objectName: "fadeNavigationHost"; anchors.fill: parent; router: testWindow.router; settings: testWindow.settings }
            })",
                          QUrl("qrc:/direct-navigation-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&routes)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *host = root->findChild<QQuickItem *>("fadeNavigationHost");
        QVERIFY(host);
        QSignalSpy ready(host, SIGNAL(pageReady(QString)));
        QSignalSpy finished(host, SIGNAL(entryFinished(QString)));
        QVERIFY(ready.isValid() && finished.isValid());
        QVERIFY(routes.navigate("playlist", {}, "one"));
        QPointer<RouteContext> original = routes.current();
        QTRY_VERIFY(probe(root.data(), original));
        QPointer<QObject> outgoing = probe(root.data(), original);
        auto *loader = qobject_cast<QQuickItem *>(outgoing.data())->parentItem();
        QTRY_COMPARE(loader->opacity(), 1.);
        QVERIFY(loader->property("animateRoute").toBool());
        outgoing->setProperty("visualScroll", 413.);
        QTRY_COMPARE(original->viewState()->load("scroll:page-scroll").value("independent").toInt(),
                     413);
        QVERIFY(routes.navigate("playlist", {{"hold", "yes"}}, "two"));
        QTRY_VERIFY(outgoing.isNull());
        QTRY_VERIFY(probe(root.data(), routes.current()));
        QPointer<QObject> pending = probe(root.data(), routes.current());
        QCOMPARE(qobject_cast<QQuickItem *>(pending.data())->parentItem()->opacity(), 0.);
        // The outgoing page has already released its UI even when the next
        // page genuinely needs asynchronous extents. Only pure state survives.
        if (cacheEnabled) {
            QVERIFY(original);
            QCOMPARE(routes.mountedCount(), 2);
            QCOMPARE(original->viewState()->load("scroll:page-scroll").value("independent").toInt(),
                     413);
        } else {
            QTRY_VERIFY(original.isNull());
            QCOMPARE(routes.mountedCount(), 1);
        }
        const auto finishedBeforeReturn = finished.size();
        routes.back();
        if (cacheEnabled) {
            QCOMPARE(routes.current(), original.data());
            // Warm reconstruction and restore finish inside navigation; no
            // event-loop polling or old view. Input is live during the fade.
            auto *restored = probe(root.data(), original);
            QVERIFY(restored);
            auto *restoredLoader = qobject_cast<QQuickItem *>(restored)->parentItem();
            auto *presentation =
                restoredLoader->property("presentation").value<EchoPagePresentation *>();
            QVERIFY(presentation && presentation->ready());
            QCOMPARE(restored->property("visualScroll").toInt(), 413);
            QVERIFY(restoredLoader->isEnabled());
            QCOMPARE(ready.last().first().toString(), original->instanceId());
            QCOMPARE(finished.size(), finishedBeforeReturn);
            QVERIFY(restoredLoader->opacity() < 1.);
            QVERIFY(!restoredLoader->property("waitingEnter").toBool());
            QVERIFY(!restoredLoader->property("waitingExit").toBool());
            QVERIFY(!restored->property("sectionRunning").toBool());
            QVERIFY(!restored->property("listRunning").toBool());
            QVERIFY(restoredLoader->findChild<QObject *>("routeEntryAnimation")
                        ->property("running")
                        .toBool());
        } else {
            QTRY_VERIFY(probe(root.data(), routes.current()));
            auto *restored = probe(root.data(), routes.current());
            QTRY_COMPARE(qobject_cast<QQuickItem *>(restored)->parentItem()->opacity(), 1.);
            QCOMPARE(restored->property("visualScroll").toInt(), 0);
        }
        QTRY_VERIFY(pending.isNull());
        // Cancel an unfinished page, then disable caching without retaining a
        // temporary transition context beyond the configured cache budget.
        QVERIFY(routes.navigate("playlist", {{"hold", "yes"}}, "three"));
        QTRY_VERIFY(probe(root.data(), routes.current()));
        pending = probe(root.data(), routes.current());
        QVERIFY(routes.navigate("playlist", {}, "four"));
        QTRY_VERIFY(pending.isNull());
        routes.setCachePolicy(false, 0);
        QTRY_COMPARE(routes.mountedCount(), 1);
        QTRY_VERIFY(probe(root.data(), routes.current()));
        theme.setMotionEnabled(false);
        QCOMPARE(qobject_cast<QQuickItem *>(probe(root.data(), routes.current()))
                     ->parentItem()
                     ->opacity(),
                 1.);
        root.reset();
        routes.shutdown();
        drain();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
    void pageSnapshotsAreBoundedAndFollowRouteLifetime()
    {
        RouteController routes;
        QVERIFY(routes.registerPage(definition("playlist")));
        QVERIFY(routes.navigate("playlist", {}, "one"));
        QPointer<EchoPageStateStore> first = routes.current()->viewState();
        QVERIFY(first->save("ui", {{"expanded", true}, {"offset", 413.5}, {"draft", "text"}}));
        QObject object;
        QVERIFY(!first->save("widget", {{"object", QVariant::fromValue(&object)}}));
        QVERIFY(!first->save("oversize", {{"text", QString(65536, 'x')}}));
        QVERIFY(first->load("widget").isEmpty());
        QVERIFY(first->load("oversize").isEmpty());
        {
            QJSEngine script;
            const auto anchor = script.evaluate("({id:'13', delta:-100, flags:[true, 2]})");
            QVERIFY(first->save("script", {{"anchor", QVariant::fromValue(anchor)}}));
            QCOMPARE(first->load("script").value("anchor").metaType().id(),
                     int(QMetaType::QVariantMap));
            const auto callable = script.evaluate("({callback: function() {}})");
            QVERIFY(!first->save("callable", {{"value", QVariant::fromValue(callable)}}));
            const auto cycle = script.evaluate("let cycle = {}; cycle.self = cycle; cycle");
            QVERIFY(!first->save("cycle", {{"value", QVariant::fromValue(cycle)}}));
            auto wrapped = script.newObject();
            QQmlEngine::setObjectOwnership(&object, QQmlEngine::CppOwnership);
            wrapped.setProperty("widget", script.newQObject(&object));
            QVERIFY(!first->save("wrapped", {{"value", QVariant::fromValue(wrapped)}}));
        }
        QCOMPARE(first->load("script").value("anchor").toMap().value("id").toString(),
                 QString("13")); // The script engine has already been destroyed.
        QVERIFY(routes.navigate("playlist", {}, "two"));
        QVERIFY(!first->save("ui", {{"offset", 0}}));
        routes.back();
        QCOMPARE(routes.current()->viewState(), first.data());
        QCOMPARE(first->load("ui").value("offset").toDouble(), 413.5);
        routes.refresh();
        QVERIFY(routes.current()->viewState()->load("ui").isEmpty());
        drain();
        QVERIFY(first.isNull());
        auto *current = routes.current()->viewState();
        for (int i = 0; i < 64; ++i)
            QVERIFY(current->save(QString::number(i), {{"value", i}}));
        QVERIFY(!current->save("65th", {{"value", 65}}));
        QVERIFY(current->save("0", {{"value", 99}}));
        QPointer<EchoPageStateStore> disabled = current;
        QVERIFY(routes.navigate("playlist", {}, "three"));
        routes.setCachePolicy(false, 20);
        drain();
        QVERIFY(disabled.isNull());
        QCOMPARE(routes.mountedCount(), 1);
        QPointer<EchoPageStateStore> accountState = routes.current()->viewState();
        QVERIFY(accountState->save("account", {{"draft", "private"}}));
        routes.invalidateAccountPreservingRoute();
        drain();
        QVERIFY(accountState.isNull());
        QVERIFY(routes.current()->viewState()->load("account").isEmpty());
        routes.shutdown();
        drain();
    }
    void deferredQueryFollowsOnlyItsOriginalLocation()
    {
        RouteController routes;
        QVERIFY(routes.registerPage(definition("first")));
        QVERIFY(routes.registerPage(definition("second")));
        const auto navigateWithPendingQuery = [&](const QString &id) {
            connect(
                &routes, &RouteController::pageActivated, &routes,
                [&](RouteContext *) {
                    routes.replaceQuery({{"tab", "first"}});
                    routes.replaceQuery({{"tab", "last"}});
                },
                Qt::SingleShotConnection);
            QVERIFY(routes.navigate("first", {}, id));
        };
        navigateWithPendingQuery("one");
        QTRY_COMPARE(routes.current()->query().value("tab").toString(), "last");
        navigateWithPendingQuery("two");
        routes.replaceQuery({{"tab", "new"}});
        QCoreApplication::sendPostedEvents(&routes, QEvent::MetaCall);
        QCOMPARE(routes.current()->query().value("tab").toString(), "new");
        navigateWithPendingQuery("three");
        QVERIFY(routes.navigate("second", {}, "four"));
        QCoreApplication::sendPostedEvents(&routes, QEvent::MetaCall);
        QVERIFY(routes.current()->query().isEmpty());
    }
    void accountAndReentrantRefresh()
    {
        RouteController routes;
        routes.registerPage(definition("playlist"));
        QVERIFY(routes.registerPage(
            {"home", "/main/home", QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        routes.registerPage({"search",
                             "/main/search",
                             QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml"),
                             {"tab"},
                             false,
                             false});
        bool queued = false;
        connect(&routes, &RouteController::pageActivated, &routes, [&](RouteContext *) {
            if (!queued) {
                queued = true;
                routes.refresh();
            }
        });
        routes.navigate("playlist", {}, "one");
        const auto before = routes.current()->instanceId();
        QTRY_VERIFY(routes.current()->instanceId() != before);
        QPointer<RouteContext> accountPage = routes.current();
        routes.invalidateAccount();
        QCOMPARE(routes.current()->name(), QString("home"));
        QVERIFY(!routes.canGoBack());
        drain();
        QVERIFY(accountPage.isNull());
    }
    void startupAccountRestorationRetainsLatestLocationWithFreshPages()
    {
        RouteController routes;
        QVERIFY(routes.registerPage(
            {"home", "/main/home", QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        QVERIFY(routes.registerPage(definition("landing")));
        QVERIFY(routes.registerPage(definition("next")));
        QVERIFY(routes.registerPage({"search",
                                     "/main/search",
                                     QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml"),
                                     {},
                                     false,
                                     false}));
        bool queued = false;
        connect(&routes, &RouteController::pageActivated, &routes, [&](RouteContext *page) {
            if (!queued && page->name() == "landing") {
                queued = true;
                routes.invalidateAccountPreservingRoute();
            }
        });
        QVERIFY(routes.navigate("landing", {}, "start"));
        QVERIFY(
            routes.navigate("next", {{"tab", "songs"}}, "chosen")); // Advances during hydration.
        const auto guestPage = routes.current()->instanceId();
        QTRY_VERIFY(routes.current()->instanceId() != guestPage);
        QCOMPARE(routes.current()->name(), QString("next"));
        QCOMPARE(routes.current()->resourceId(), QString("chosen"));
        QCOMPARE(routes.current()->query().value("tab").toString(), QString("songs"));
        QVERIFY(!routes.canGoBack());
        QCOMPARE(routes.mountedCount(), 1);
        // Explicit account switching returns home instead of mounting empty search.
        routes.invalidateAccount();
        QCOMPARE(routes.current()->name(), QString("home"));
        QVERIFY(!routes.canGoBack());
    }
    void loginAndAccountChangesReturnHomeAndEmptySearchRedirects()
    {
        ApiClient api(DeviceIdentity::temporary());
        SearchModel search(api);
        RouteController routes;
        QVERIFY(routes.registerPage(
            {"home", "/main/home", QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        QVERIFY(routes.registerPage(definition("playlist")));
        SearchRouteCoordinator searchRoutes(search, routes, false);
        for (const auto name : {QString("home"), QString("playlist"), QString("search")}) {
            QVERIFY(routes.navigate(name,
                                    name == "search" ? QVariantMap{{"q", "歌曲"}} : QVariantMap{},
                                    name == "playlist" ? "one" : ""));
            QPointer<RouteContext> previous = routes.current();
            routes.invalidateAccount();
            QCOMPARE(routes.current()->name(), QString("home"));
            QVERIFY(!routes.canGoBack());
            QVERIFY(!routes.canGoForward());
            QCOMPARE(routes.mountedCount(), 1);
            drain();
            QVERIFY(previous.isNull());
        }
        for (const auto keyword : {QString{}, QString("  ")}) {
            QVERIFY(routes.navigate("search", {{"q", keyword}}));
            QTRY_COMPARE(routes.current()->name(), QString("home"));
            // Replace the empty route so Back cannot restore a blank page.
            routes.back();
            QCOMPARE(routes.current()->name(), QString("home"));
        }
        QVERIFY(routes.navigate("search", {{"q", "歌曲"}, {"tab", "lyric"}}));
        QCOMPARE(routes.current()->name(), QString("search"));
        QCOMPARE(routes.current()->query().value("q").toString(), QString("歌曲"));
        routes.invalidateAccountPreservingRoute();
        QCOMPARE(routes.current()->name(), QString("search"));
        QCOMPARE(routes.current()->query().value("tab").toString(), QString("lyric"));
        // Removing the only plugin page must use the same nonempty fallback.
        RouteController pluginRoutes;
        QVERIFY(pluginRoutes.registerPage(
            {"home", "/main/home", QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        const auto revision = pluginRoutes.registerPluginPage(
            {"plugin-page", "/plugin-page",
             QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")});
        QVERIFY(revision);
        QVERIFY(pluginRoutes.navigate("plugin-page"));
        QVERIFY(pluginRoutes.unregisterPage("plugin-page", revision));
        QCOMPARE(pluginRoutes.current()->name(), QString("home"));
        QVERIFY(!pluginRoutes.canGoBack());
        pluginRoutes.shutdown();
        routes.shutdown();
        search.shutdown();
        api.shutdown();
    }
    void dynamicHomepageFollowsCurrentFirstShortcut()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        preferences.setValue("sidebar/shortcuts",
                             QStringList{"recommend", "explore", "home", "ranking"});
        ShellSettings settings(preferences);
        auto *layout = settings.sidebarLayout();
        ApiClient api(DeviceIdentity::temporary());
        SearchModel search(api);
        RouteController routes;
        routes.setHomeLayout(layout);
        for (const auto name :
             {QString("home"), QString("explore"), QString("recommend-songs"), QString("ranking")})
            QVERIFY(routes.registerPage(
                {name, "/main/" + name, QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        QVERIFY(routes.registerPage(definition("playlist")));
        SearchRouteCoordinator searchRoutes(search, routes, false);
        // Restored preference keys and route names differ for daily recommendations.
        QCOMPARE(routes.homeRoute(), QString("recommend-songs"));
        QVERIFY(routes.navigateHome());
        QCOMPARE(routes.current()->name(), QString("recommend-songs"));
        QVERIFY(routes.navigate("playlist", {}, "one"));
        layout->moveShortcutBefore("explore", "recommend");
        QCOMPARE(routes.current()->name(), QString("playlist")); // Reordering is not navigation.
        routes.invalidateAccount();
        QCOMPARE(routes.current()->name(), QString("explore"));
        QVERIFY(!routes.canGoBack());
        // Empty search queues its redirect; read the first card when it runs,
        // rather than capturing the route before a newer reorder is committed.
        QVERIFY(routes.navigate("search"));
        layout->moveShortcutBefore("ranking", "explore");
        QTRY_COMPARE(routes.current()->name(), QString("ranking"));
        routes.back();
        QCOMPARE(routes.current()->name(), QString("explore"));
        layout->toggleShortcut("ranking");
        routes.invalidateAccount();
        QCOMPARE(routes.current()->name(), QString("explore"));
        layout->moveShortcutBefore("recommend", "explore");
        QVERIFY(routes.navigate("search", {{"q", "歌曲"}, {"tab", "lyric"}}));
        routes.invalidateAccountPreservingRoute();
        QCOMPARE(routes.current()->name(), QString("search"));
        QCOMPARE(routes.current()->query().value("q").toString(), QString("歌曲"));
        QCOMPARE(routes.current()->query().value("tab").toString(), QString("lyric"));
        routes.invalidateAccount();
        QCOMPARE(routes.current()->name(), QString("recommend-songs"));
        // No stale startup copy: a fresh settings reader restores the saved order.
        preferences.sync();
        EchoMusic::SettingsStore restoredPreferences(directory.filePath("settings.ini"));
        ShellSettings restored(restoredPreferences);
        QCOMPARE(restored.sidebarLayout()->homeRoute(), QString("recommend-songs"));
        RouteController pluginRoutes;
        pluginRoutes.setHomeLayout(layout);
        for (const auto name : {QString("home"), QString("explore"), QString("recommend-songs")})
            QVERIFY(pluginRoutes.registerPage(
                {name, "/main/" + name, QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        const auto revision = pluginRoutes.registerPluginPage(
            {"plugin-page", "/plugin-page",
             QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")});
        QVERIFY(revision);
        QVERIFY(pluginRoutes.navigate("plugin-page"));
        layout->moveShortcutBefore("explore", "recommend");
        QVERIFY(pluginRoutes.unregisterPage("plugin-page", revision));
        QCOMPARE(pluginRoutes.current()->name(), QString("explore"));
        QVERIFY(!pluginRoutes.canGoBack());
        pluginRoutes.shutdown();
        routes.shutdown();
        search.shutdown();
        api.shutdown();
    }
    void preferencesResponsiveZoomAndPalette()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore settings(temp.filePath("preferences.ini"));
        ShellSettings shell(settings);
        QCOMPARE(shell.keepAliveMax(), 20);
        QVERIFY(!shell.searchDefaultEnabled());
        shell.setSearchDefaultEnabled(true);
        ShellSettings searchEnabledAgain(settings);
        QVERIFY(searchEnabledAgain.searchDefaultEnabled());
        QVERIFY(!shell.sidebarCollapsed());
        shell.updateViewport(699);
        QVERIFY(shell.sidebarCollapsed());
        shell.toggleSidebar();
        QVERIFY(!shell.sidebarCollapsed());
        shell.updateViewport(1000);
        QVERIFY(!shell.sidebarCollapsed());
        shell.toggleSidebar();
        shell.updateViewport(999);
        QVERIFY(shell.sidebarCollapsed());
        shell.toggleSidebar();
        QVERIFY(!shell.sidebarCollapsed());
        shell.updateViewport(1000);
        QVERIFY(shell.sidebarCollapsed());
        ShellSettings restoredSidebar(settings);
        QVERIFY(restoredSidebar.sidebarCollapsed());
        shell.resetZoom();
        shell.zoomIn();
        QCOMPARE(shell.uiScale(), 1.05);
        shell.updateWindowSize(500, 500);
        for (int i = 0; i < 10; ++i)
            shell.zoomIn();
        QCOMPARE(shell.uiScale(), 1.25);
        shell.updateWindowSize(1150, 750);
        shell.zoomIn();
        QCOMPARE(shell.uiScale(), 1.30);
        shell.updateWindowSize(500, 500);
        QCOMPARE(shell.uiScale(), 1.25);
        shell.updateWindowSize(1150, 750);
        QCOMPARE(shell.uiScale(), 1.30);
        shell.resetZoom();
        shell.zoomIn();
        shell.zoomOut();
        QCOMPARE(shell.uiScale(), 1.0);
        shell.setKeepAliveMax(1000);
        QCOMPARE(shell.keepAliveMax(), 30);
        shell.setKeepAliveEnabled(false);
        shell.setSearchDefaultEnabled(false);
        ThemeStore theme(settings);
        theme.setMode(ThemeStore::Dark);
        QCOMPARE(theme.main(), QColor("#29292b"));
        theme.adoptSystemScheme(Qt::ColorScheme::Light);
        QVERIFY(theme.dark()); // pinned mode wins
        theme.setMode(ThemeStore::Light);
        QCOMPARE(theme.card(), QColor("#f7f7f7"));
        theme.setMode(ThemeStore::System);
        theme.adoptSystemScheme(Qt::ColorScheme::Dark);
        QVERIFY(theme.dark());
        QCOMPARE(theme.mode(), ThemeStore::System);
        theme.selectSolid(QColor("#7da3ce"));
        QVERIFY(ThemeStore::contrast(theme.text(), theme.main()) >= 7);
        QVERIFY(ThemeStore::contrast(theme.secondaryText(), theme.card()) >= 4.5);
        const auto seed = theme.seedColor();
        theme.selectSolid(QColor("transparent"));
        QCOMPARE(theme.seedColor(), seed);
        theme.setAccent(QColor("#f59e0b"));
        QVERIFY(ThemeStore::contrast(theme.accentText(), theme.panelBackdrop()) >= 4.5);
        QVERIFY(ThemeStore::contrast(theme.floatingAccentText(), theme.elevated()) >= 4.5);
        QVERIFY(ThemeStore::contrast(theme.floatingAccentText(), theme.floatingCard()) >= 4.5);
        QCOMPARE(theme.panelOpacity(), 50);
        QVERIFY(qAbs(theme.panelColor().alphaF() - 0.5) < 0.01);
        theme.setPanelOpacity(-10);
        QCOMPARE(theme.panelOpacity(), 0);
        QCOMPARE(theme.panelBackdrop(), theme.shell());
        theme.setPanelOpacity(140);
        QCOMPARE(theme.panelOpacity(), 100);
        QCOMPARE(theme.panelBackdrop(), theme.main());
        theme.setPanelOpacity(37);
        settings.sync();
        EchoMusic::SettingsStore reopened(temp.filePath("preferences.ini"));
        ShellSettings shellAgain(reopened);
        ThemeStore themeAgain(reopened);
        QCOMPARE(shellAgain.keepAliveMax(), 30);
        QVERIFY(!shellAgain.keepAliveEnabled());
        QVERIFY(!shellAgain.searchDefaultEnabled());
        QCOMPARE(themeAgain.seedColor(), seed);
        QCOMPARE(themeAgain.mode(), ThemeStore::System);
        QCOMPARE(themeAgain.panelOpacity(), 37);
    }
    void realMainShellGeometryAndThemeRoute()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore preferences(temp.filePath("settings.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi{api};
        SearchModel search(api);
        RouteController routes;
        // Exercise production registration/activation across the new module
        // boundary while keeping the formal Main.qml integration test offline.
        SearchRouteCoordinator searchRoutes(search, routes, false);
        routes.registerPage({"themes",
                             "/main/themes",
                             QUrl("qrc:/qt/qml/EchoMusic/Themes/ThemeCenterPage.qml"),
                             {},
                             false,
                             false});
        routes.navigate("search");
        ShellController shellController(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&shellController)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        QVERIFY(Test::prepareNativeInput(window));
        auto *frame = findVisual(window->contentItem(), "shellFrame");
        QVERIFY(frame);
        auto *mainSurface = findVisual(frame, "mainPanelSurface");
        auto *playerSurface = findVisual(frame, "playerPanelSurface");
        QVERIFY(mainSurface && playerSurface);
        theme.setPanelOpacity(37);
        QQuickItem *playerMaterial = nullptr;
        QVERIFY(!findVisual(frame, "themeMainPanelMaterial"));
        QTRY_VERIFY((playerMaterial = findVisual(frame, "themePlayerPanelMaterial")));
        QTRY_COMPARE(playerMaterial->property("color").value<QColor>(), theme.panelColor());
        QVERIFY(qAbs(playerMaterial->property("color").value<QColor>().alphaF() - 0.37) < 0.01);
        QCOMPARE(playerSurface->property("color").value<QColor>(), QColor(Qt::transparent));
        QVERIFY(qAbs(mainSurface->opacity() - 1) < 0.01); // Surface alpha never fades content.
        QVERIFY(qAbs(playerSurface->opacity() - 1) < 0.01);
        QTRY_COMPARE(frame->width(), qreal(window->width()));
        routes.navigate("themes");
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = findVisual(window->contentItem(), "themeCenterPage")));
        QVERIFY(findVisual(page, "themeHeading"));
        QTRY_VERIFY(findVisual(page, "themeCard-echo"));
        QTRY_VERIFY(
            findVisual(findVisual(page, "themeCard-echo"), "themeCardSettingsAction")->isVisible());
        QTRY_COMPARE(page->width(), mainSurface->width());
        shell.zoomIn();
        QTRY_VERIFY(qAbs(frame->width() * shell.uiScale() - window->width()) < 0.01);
        QTRY_COMPARE(qRound(mainSurface->mapToScene(QPointF(mainSurface->width(), 0)).x()),
                     window->width());
        QTRY_COMPARE(playerMaterial->mapToScene(QPointF()), playerSurface->mapToScene(QPointF()));
        QTRY_COMPARE(playerMaterial->size(), playerSurface->size());
        theme.setMode(ThemeStore::Dark);
        auto *background = findVisual(frame, "themeWindowBackground");
        auto *base = findVisual(frame, "themeBaseSurface");
        QVERIFY(background && base);
        QCOMPARE(window->color(), QColor(Qt::transparent));
        QTRY_COMPARE(base->property("color").value<QColor>(), QColor("#171718"));
        theme.setMode(ThemeStore::Light);
        QTRY_COMPARE(base->property("color").value<QColor>(), QColor("#f6f6f6"));
        theme.setTransparency(80);
        QTRY_COMPARE(background->opacity(), 0.2);
        QCOMPARE(mainSurface->opacity(), 1.0);
        QCOMPARE(playerSurface->opacity(), 1.0);
        theme.setTransparency(0);
        // The native macOS application menu uses the window service signal;
        // exercise that production connection, including lazy dialog creation.
        emit windows.settingsRequested(QString{});
        QPointer<QObject> settingsDialog;
        QTRY_VERIFY((settingsDialog = root->findChild<QObject *>("settingsDialog")));
        QTRY_VERIFY(settingsDialog->property("opened").toBool());
        QObject *mode = nullptr;
        QTRY_VERIFY((mode = root->findChild<QObject *>("appearanceMode")));
        QCOMPARE(mode->property("currentIndex").toInt(), 1);
        QCOMPARE(mode->property("currentText").toString(), "浅色");
        auto *modeItem = qobject_cast<QQuickItem *>(mode);
        QVERIFY(modeItem);
        QTRY_COMPARE(modeItem->implicitHeight(), 36.0);
        // The async section can still be incubating after its first control appears.
        QQuickItem *zoomIn = nullptr, *zoomOut = nullptr;
        QTRY_VERIFY((zoomIn = root->findChild<QQuickItem *>("settingsZoomIn")) &&
                    (zoomOut = root->findChild<QQuickItem *>("settingsZoomOut")) &&
                    zoomIn->isVisible() && zoomOut->isVisible());
        QCOMPARE(zoomIn->implicitHeight(), 36.0);
        QTRY_VERIFY(modeItem->mapToScene(QPointF(modeItem->width(), modeItem->height())).x() <=
                    window->width());
        if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
            // Popup.opened precedes layout polish; use rendered coordinates for input.
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
        }
        const auto clickPoint =
            modeItem->mapToScene(QPointF(modeItem->width() / 2, modeItem->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, clickPoint);
        QPointer<QObject> popup = mode->property("popup").value<QObject *>();
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("visible").toBool());
        QVERIFY(settingsDialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_End);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(theme.dark());
        QCOMPARE(mode->property("currentIndex").toInt(), 2);
        QCOMPARE(theme.mode(), ThemeStore::Dark);
        QCOMPARE(routes.current()->name(), QString("themes"));
        QVERIFY(QMetaObject::invokeMethod(settingsDialog, "close"));
        QTRY_VERIFY(settingsDialog.isNull());
        routes.refresh();
        routes.back();
        routes.forward();
        QTRY_VERIFY(findVisual(window->contentItem(), "themeCenterPage"));
        QCOMPARE(warnings.size(), 0);
        routes.shutdown();
        windows.shutdown();
        search.shutdown();
        api.shutdown();
        window->close();
    }
    void moreListsKeepShortLabelsWholeAndLongLabelsBounded()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore preferences(temp.filePath("settings.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accounts{api};
        SearchModel search(api);
        RouteController routes;
        ShellController controller(preferences, routes);
        routes.navigate("profile");
        QObject provider;
        const QString shortKey = "test/more-short", longKey = "test/more-long";
        QHash<ShellActionModel *, ShellActionModel::Handle> shortHandles;
        for (auto *model : {controller.titlebarActions(), controller.playerbarActions()}) {
            for (bool longLabel : {false, true}) {
                ShellActionModel::Contribution entry;
                entry.key = longLabel ? longKey : shortKey;
                entry.id = entry.key;
                entry.title =
                    longLabel ? QStringLiteral(
                                    "较长的菜单名称 Long menu title，用来检查真实可用宽度与边界")
                              : QStringLiteral("注音样式");
                entry.icon = "music";
                entry.enabled = true;
                entry.order = longLabel ? -19 : -20;
                entry.invoke = [] {};
                const auto handle = model->registerAction(provider, entry);
                if (!longLabel)
                    shortHandles.insert(model, handle);
            }
        }
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accounts.library)},
             {"accountController", QVariant::fromValue(&accounts.controller)},
             {"shellController", QVariant::fromValue(&controller)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"router", QVariant::fromValue(&routes)},
             {"windowService", QVariant::fromValue(&windows)},
             {"searchService", QVariant::fromValue(&search)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        const auto cleanup = qScopeGuard([&] {
            routes.shutdown();
            controller.shutdown();
            windows.shutdown();
            root.reset();
        });
        const auto frames = [&] {
            Test::FrameSpy rendered(window);
            window->update();
            return rendered.wait(1000);
        };
        const auto captures = qEnvironmentVariable("ECHO_MORE_LABEL_CAPTURES");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));
        for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (qreal scale : {1., 1.25}) {
                shell.resetZoom();
                while (shell.uiScale() < scale - .001)
                    shell.zoomIn();
                for (int width : {850, 1250}) {
                    window->resize(width, 900);
                    QVERIFY(Test::prepareNativeInput(window));
                    for (const QString kind : {QString("titlebar"), QString("playerbar")}) {
                        QVERIFY(frames());
                        QQuickItem *trigger = nullptr;
                        QTRY_VERIFY((trigger = findVisibleVisual(window->contentItem(),
                                                                 kind + "MoreAction")));
                        const auto point =
                            trigger->mapToScene({trigger->width() / 2, trigger->height() / 2})
                                .toPoint();
                        Test::moveNativePointer(window, point);
                        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
                        QPointer<QObject> menu;
                        QTRY_VERIFY((menu = root->findChild<QObject *>(kind + "MorePopup")));
                        QTRY_VERIFY(menu->property("opened").toBool());
                        QVERIFY(frames());
                        auto *content = menu->property("contentItem").value<QQuickItem *>();
                        QVERIFY(content);
                        QPointer<QQuickItem> shortLabel, longLabel, shortText, longText;
                        const auto resolveLabels = [&] {
                            shortLabel = findVisual(content, kind + "MoreLabel-" + shortKey);
                            longLabel = findVisual(content, kind + "MoreLabel-" + longKey);
                            if (!shortLabel || !longLabel)
                                return false;
                            shortText = shortLabel->property("textItem").value<QQuickItem *>();
                            longText = longLabel->property("textItem").value<QQuickItem *>();
                            return shortText && longText;
                        };
                        QTRY_VERIFY(resolveLabels());
                        auto *actions = kind == "titlebar" ? controller.titlebarActions()
                                                           : controller.playerbarActions();
                        for (const QString title :
                             {QStringLiteral("注音样式"), QStringLiteral("任务中心"),
                              QStringLiteral("EchoMusicNext"), QStringLiteral("下载管理 Downloads"),
                              QStringLiteral("歌词设置 Lyrics")}) {
                            QVERIFY(actions->setPresentation(shortHandles.value(actions), title,
                                                             "music"));
                            QVERIFY(frames());
                            // Presentation changes rebuild the menu's row recipe.
                            // Resolve the live delegate after polish, never retain
                            // a raw text pointer across model notifications.
                            // The text rebinds one polish cycle before the line
                            // metrics follow, so the whole condition - not just
                            // the text - waits for the updated line count.
                            const auto shortWhole = [&] {
                                return resolveLabels() &&
                                       shortText->property("text").toString() == title &&
                                       shortText->property("lineCount").toInt() == 1;
                            };
                            const auto shortDiag = [&] {
                                return QString("kind=%1 title=%2 text=%3 lines=%4 labelW=%5 "
                                               "textW=%6 implicitW=%7 fontPx=%8 menuW=%9")
                                    .arg(kind)
                                    .arg(title)
                                    .arg(shortText ? shortText->property("text").toString()
                                                   : QString())
                                    .arg(shortText ? shortText->property("lineCount").toInt() : -1)
                                    .arg(shortLabel ? shortLabel->width() : -1.)
                                    .arg(shortText ? shortText->width() : -1.)
                                    .arg(shortText ? shortText->property("implicitWidth").toReal()
                                                   : -1.)
                                    .arg(
                                        shortText
                                            ? shortText->property("font").value<QFont>().pixelSize()
                                            : -1)
                                    .arg(menu->property("width").toReal());
                            };
                            QVERIFY2(QTest::qWaitFor(shortWhole, 5000), qPrintable(shortDiag()));
                        }
                        if (kind == "titlebar")
                            QTRY_VERIFY(longText->property("lineCount").toInt() > 1);
                        else {
                            QTRY_COMPARE(longText->property("lineCount").toInt(), 1);
                            QTRY_VERIFY(longLabel->property("truncated").toBool());
                        }
                        QVERIFY(content->mapRectToScene(content->boundingRect())
                                    .contains(longText->mapRectToScene(longText->boundingRect())));
                        for (const auto &key : {shortKey, longKey}) {
                            auto *action = findVisual(content, kind + "MenuAction-" + key);
                            QVERIFY(action);
                            auto *tip = action->findChild<QObject *>("moreActionToolTip");
                            QVERIFY(tip);
                            const auto point =
                                action->mapToScene({action->width() / 2, action->height() / 2})
                                    .toPoint();
                            Test::moveNativePointer(window, point);
                            QTRY_VERIFY(action->property("hovered").toBool());
                            const bool clipped = key == longKey && kind == "playerbar";
                            QTRY_COMPARE(tip->property("requestedVisible").toBool(), clipped);
                            if (clipped) {
                                const auto diagnostic = [&] {
                                    return QString("kind=%1 scale=%2 width=%3 text=%4 requested=%5 "
                                                   "eligible=%6 triggered=%7 dismissed=%8 popup=%9")
                                        .arg(kind)
                                        .arg(scale)
                                        .arg(width)
                                        .arg(tip->property("text").toString())
                                        .arg(tip->property("requestedVisible").toBool())
                                        .arg(tip->property("eligible").toBool())
                                        .arg(tip->property("triggered").toBool())
                                        .arg(tip->property("dismissedUntilHoverEnds").toBool())
                                        .arg(bool(tip->property("popup").value<QObject *>()));
                                };
                                QTRY_VERIFY2(tip->property("visible").toBool(),
                                             qPrintable(diagnostic()));
                            } else {
                                QTest::qWait(550);
                                QVERIFY(!tip->property("popup").value<QObject *>());
                            }
                        }
                        if (mode == ThemeStore::Light && scale == 1. && width == 850) {
                            const QString description = QStringLiteral("打开歌词字体与显示设置");
                            QVERIFY(actions->setInteraction(shortHandles.value(actions),
                                                            description, {}, false));
                            QVERIFY(frames());
                            auto *action = findVisual(content, kind + "MenuAction-" + shortKey);
                            QVERIFY(action);
                            auto *tip = action->findChild<QObject *>("moreActionToolTip");
                            QVERIFY(tip);
                            Test::moveNativePointer(
                                window,
                                action->mapToScene({action->width() / 2, action->height() / 2})
                                    .toPoint());
                            QTRY_VERIFY(tip->property("visible").toBool());
                            QCOMPARE(tip->property("text").toString(), description);
                            QVERIFY(actions->setInteraction(shortHandles.value(actions), {}, {},
                                                            false));
                            QVERIFY(frames());
                        }
                        if (!captures.isEmpty())
                            QVERIFY(window->grabWindow().save(
                                captures + QString("/%1-%2-%3-%4.png")
                                               .arg(kind)
                                               .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                               .arg(scale)
                                               .arg(width)));
                        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
                        QTRY_VERIFY(menu.isNull());
                    }
                }
            }
        }
    }
    void productionPlayerLayoutDragPreviewsAndSettles_data()
    {
        QTest::addColumn<bool>("lyricStyle");
        QTest::newRow("playback-bar-layout") << false;
        QTest::newRow("playback-page-layout") << true;
    }
    void productionPlayerLayoutDragPreviewsAndSettles()
    {
        QFETCH(bool, lyricStyle);
        const int defaultRight = lyricStyle ? 5 : 4;
        // AB loop, accompaniment, wallpaper, cast and (on Windows) taskbar lyrics.
        const int defaultMore =
            4 + int(QOperatingSystemVersion::currentType() == QOperatingSystemVersion::Windows);
        const int baseMore = defaultMore + 1; // Favorite moves into More below.
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ThemeStore theme(preferences);
        RouteController routes;
        ShellController controller(preferences, routes);
        controller.setLyricPageActive(lyricStyle);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Shell
            Window {
                id: host
                width: 1120; height: 760; visible: true
                property real uiScale: 1
                required property ShellActionModel actions
                required property bool lyricStyle
                function openEditor() { owner.open({editing: true}); }
                Flickable {
                    objectName: "underlay"; anchors.fill: parent
                    contentHeight: 3000; contentY: 400
                    Rectangle { width: parent.width; height: 3000; color: "#ddd" }
                }
                Item { id: anchor; x: 540; y: 710; width: 34; height: 34 }
                EchoPopupLoader {
                    id: owner
                    hostItem: host.contentItem
                    sourceComponent: Component {
                        PlayerBarMorePopup { actions: host.actions; anchorItem: anchor; uiScale: host.uiScale; lyricStyle: host.lyricStyle }
                    }
                }
                Component.onCompleted: Qt.callLater(openEditor)
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"actions", QVariant::fromValue(controller.playerbarActions())},
             {"lyricStyle", lyricStyle}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto item = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        const auto capture = [&](QString name) {
            const auto path = qEnvironmentVariable("ECHO_PLAYER_LAYOUT_CAPTURE_DIR");
            if (path.isEmpty())
                return;
            window->update();
            QTest::qWait(16);
            QVERIFY(QDir().mkpath(path));
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(path + "/" + name + ".png"));
        };
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = root->findChild<QObject *>("playerbarMorePopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *underlay = item("underlay");
        auto *scroll = item("playerLayoutScroll");
        auto *outer = scroll ? scroll->property("contentItem").value<QQuickItem *>() : nullptr;
        QVERIFY(underlay && outer);
        // The checkbox above a chip remains a native independent action.
        QQuickItem *badge = nullptr;
        QTRY_VERIFY((badge = item("playerBadgePreference-host/quality")));
        Test::FrameSpy badgeFrame(window);
        window->update();
        QVERIFY(badgeFrame.wait(1000));
        const auto badgesBefore = preferences.value("shell/playerbar/badges");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          badge->mapToScene(badge->boundingRect().center()).toPoint());
        QTRY_VERIFY(preferences.value("shell/playerbar/badges") != badgesBefore);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const double scale : {1.0, 1.25}) {
                window->setProperty("uiScale", scale);
                for (const bool motion : {true, false}) {
                    theme.setMotionEnabled(motion);
                    controller.playerbarActions()->restoreDefaults();
                    QTest::qWait(220);
                    auto *right = item("playerLayoutZone-3");
                    auto *more = item("playerLayoutZone-4");
                    auto *quality = item("playerLayoutChip-host/quality");
                    auto *effect = item("playerLayoutChip-host/effect");
                    QVERIFY(right && more && quality && effect);
                    auto *qualitySlot = quality->parentItem();
                    auto *effectSlot = effect->parentItem();
                    const auto savedOrder = preferences.value("shell/playerbar/order");
                    const auto savedPlacement = preferences.value("shell/playerbar/placements");
                    const auto originalEffect = effectSlot->mapToItem(right, QPointF{}).x();
                    const auto pageY = underlay->property("contentY").toReal();
                    const auto outerY = outer->property("contentY").toReal();
                    const auto start = quality->mapToScene({2, 17}).toPoint();
                    const auto end = right->mapToScene({right->width() - 20, 47}).toPoint();
                    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
                    QTest::mouseMove(window, start + QPoint(10, 0));
                    QTest::mouseMove(window, end);
                    QTest::qWait(40);
                    QCOMPARE(underlay->property("contentY").toReal(), pageY);
                    QCOMPARE(outer->property("contentY").toReal(), outerY);
                    QVERIFY(!outer->property("interactive").toBool());
                    const auto during = effectSlot->mapToItem(right, QPointF{}).x();
                    QVERIFY(during < originalEffect);
                    if (motion)
                        QVERIFY(during > originalEffect - 40);
                    QCOMPARE(preferences.value("shell/playerbar/order"), savedOrder);
                    QCOMPARE(preferences.value("shell/playerbar/placements"), savedPlacement);
                    capture(QString("held-within-%1-%2-%3").arg(int(mode)).arg(scale).arg(motion));
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
                    QTRY_VERIFY(preferences.value("shell/playerbar/order") != savedOrder);
                    QTest::qWait(220);
                    quality = item("playerLayoutChip-host/quality");
                    QVERIFY(quality && quality->parentItem() == qualitySlot);
                    // Cross-zone preview opens an insertion gap before the first
                    // More item without moving the source model or its grab.
                    const auto placement = preferences.value("shell/playerbar/placements");
                    const auto source = quality->mapToScene({2, 17}).toPoint();
                    const auto target = more->mapToScene({5, 47}).toPoint();
                    auto *firstMore = item("playerLayoutChip-host/ab-loop");
                    QVERIFY(firstMore);
                    const auto firstX = firstMore->mapToItem(more, QPointF{}).x();
                    QPointer<QQuickItem> heldSource(quality);
                    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, source);
                    QTest::mouseMove(window, source + QPoint(10, 0));
                    QTest::mouseMove(window, target);
                    QTest::qWait(40);
                    QVERIFY(heldSource);
                    QVERIFY(firstMore->mapToItem(more, QPointF{}).x() > firstX);
                    QVERIFY(item("playerLayoutGap-4"));
                    QCOMPARE(preferences.value("shell/playerbar/placements"), placement);
                    QCOMPARE(right->property("count").toInt(), defaultRight);
                    QCOMPARE(more->property("count").toInt(), defaultMore);
                    capture(QString("held-cross-%1-%2-%3").arg(int(mode)).arg(scale).arg(motion));
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, target);
                    QTRY_COMPARE(more->property("count").toInt(), defaultMore + 1);
                    QTRY_COMPARE(right->property("count").toInt(), defaultRight - 1);
                    capture(
                        QString("landing-cross-%1-%2-%3").arg(int(mode)).arg(scale).arg(motion));
                    QTest::qWait(240);
                    quality = findVisibleVisual(more, "playerLayoutChip-host/quality");
                    QVERIFY(quality);
                    QVERIFY(qAbs(quality->mapToItem(more, QPointF{}).x()) < 0.5);
                    QVERIFY(qAbs(firstMore->mapToItem(more, QPointF{}).x() - 40) < 0.5);
                    QCOMPARE(underlay->property("contentY").toReal(), pageY);
                    QCOMPARE(outer->property("contentY").toReal(), outerY);
                    capture(
                        QString("settled-cross-%1-%2-%3").arg(int(mode)).arg(scale).arg(motion));
                }
            }
        }
        theme.setMotionEnabled(true);
        window->setProperty("uiScale", 1.0);
        controller.playerbarActions()->restoreDefaults();
        QVERIFY(controller.playerbarActions()->moveInPlayerZone("host/favorite",
                                                                ShellActionModel::More));
        QTest::qWait(220);
        auto *left = item("playerLayoutZone-1");
        auto *right = item("playerLayoutZone-3");
        auto *more = item("playerLayoutZone-4");
        auto *quality = item("playerLayoutChip-host/quality");
        QVERIFY(left && right && more && quality);
        QTRY_COMPARE(left->property("count").toInt(), 0);
        const auto placements = preferences.value("shell/playerbar/placements");
        const auto source = quality->mapToScene({2, 17}).toPoint();
        const auto emptyTarget = left->mapToScene({8, 47}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, source);
        QTest::mouseMove(window, source + QPoint(10, 0));
        QTest::mouseMove(window, emptyTarget);
        QTest::qWait(160);
        QVERIFY(item("playerLayoutGap-1"));
        QCOMPARE(left->property("count").toInt(), 0);
        QCOMPARE(preferences.value("shell/playerbar/placements"), placements);
        // Leaving every region and releasing cancels instead of saving the last
        // hovered target; the same source remains available for another drag.
        QTest::mouseMove(window, {20, 20});
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, {20, 20});
        QTest::qWait(200);
        QCOMPARE(preferences.value("shell/playerbar/placements"), placements);
        QCOMPARE(left->property("count").toInt(), 0);
        QVERIFY(item("playerLayoutChip-host/quality") == quality);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, source);
        QTest::mouseMove(window, source + QPoint(10, 0));
        QTest::mouseMove(window, emptyTarget);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, emptyTarget);
        QTRY_COMPARE(left->property("count").toInt(), 1);
        QTest::qWait(220);
        quality = findVisibleVisual(left, "playerLayoutChip-host/quality");
        QVERIFY(quality);
        const auto beforeClose = preferences.value("shell/playerbar/placements");
        const auto closingStart = quality->mapToScene({17, 17}).toPoint();
        const auto closingEnd = more->mapToScene({5, 47}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, closingStart);
        QTest::mouseMove(window, closingStart + QPoint(10, 0));
        QTest::mouseMove(window, closingEnd);
        QTest::qWait(40);
        QVERIFY(item("host/quality"));
        QCOMPARE(warnings.size(), 0);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(popup.isNull());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, closingEnd);
        QCOMPARE(preferences.value("shell/playerbar/placements"), beforeClose);
        QVERIFY(QMetaObject::invokeMethod(root.data(), "openEditor"));
        QTRY_VERIFY((popup = root->findChild<QObject *>("playerbarMorePopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        // A scrolled, virtualized target must use its logical origin for the
        // insertion gap and preserve that viewport when the new row arrives.
        QObject provider;
        for (int i = 0; i < 64; ++i) {
            ShellActionModel::Contribution contribution;
            contribution.key = "test/player-motion/" + QString::number(i);
            contribution.id = contribution.key;
            contribution.title = QStringLiteral("扩展动作 %1").arg(i);
            contribution.icon = "music";
            contribution.invoke = [] {};
            controller.playerbarActions()->registerAction(provider, std::move(contribution));
        }
        more = item("playerLayoutZone-4");
        QVERIFY(more);
        QTRY_COMPARE(more->property("count").toInt(), baseMore + 64);
        more->setProperty("contentX", more->property("originX").toReal() + 400);
        QTest::qWait(40);
        auto *content = more->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        int liveSlots = 0;
        for (auto *child : content->childItems())
            liveSlots += child->objectName().startsWith("playerLayoutSlot-");
        QVERIFY(liveSlots > 0 && liveSlots < 32);
        qInfo() << "Player editor actions" << more->property("count").toInt() << "live slots"
                << liveSlots;
        quality = item("playerLayoutChip-host/quality");
        QVERIFY(quality);
        const auto scrolledStart = quality->mapToScene({17, 17}).toPoint();
        const auto scrolledEnd = more->mapToScene({85, 47}).toPoint();
        const auto scrollPlacement = preferences.value("shell/playerbar/placements");
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, scrolledStart);
        QTest::mouseMove(window, scrolledStart + QPoint(10, 0));
        QTest::mouseMove(window, scrolledEnd);
        QTest::qWait(60);
        auto *gap = item("playerLayoutGap-4");
        QVERIFY(gap);
        QVERIFY2(qAbs(gap->mapToItem(more, QPointF{}).x() - 80) < 0.5,
                 qPrintable(QStringLiteral("gap=%1 contentX=%2 originX=%3 parent=%4")
                                .arg(gap->mapToItem(more, QPointF{}).x())
                                .arg(more->property("contentX").toReal())
                                .arg(more->property("originX").toReal())
                                .arg(gap->parentItem()->objectName())));
        QCOMPARE(preferences.value("shell/playerbar/placements"), scrollPlacement);
        capture("held-scrolled");
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, scrolledEnd);
        QTRY_COMPARE(more->property("count").toInt(), baseMore + 65);
        QTest::qWait(240);
        quality = findVisibleVisual(more, "playerLayoutChip-host/quality");
        QVERIFY(quality);
        QVERIFY(qAbs(quality->mapToItem(more, QPointF{}).x() - 80) < 0.5);
        capture("settled-scrolled");
        const auto beforeHide = preferences.value("shell/playerbar/placements");
        const auto hidingStart = quality->mapToScene({17, 17}).toPoint();
        left = item("playerLayoutZone-1");
        QVERIFY(left);
        const auto hidingEnd = left->mapToScene({8, 47}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, hidingStart);
        QTest::mouseMove(window, hidingStart + QPoint(10, 0));
        QTest::mouseMove(window, hidingEnd);
        window->hide();
        QTest::qWait(40);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, hidingEnd);
        QCOMPARE(preferences.value("shell/playerbar/placements"), beforeHide);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        QCOMPARE(warnings.size(), 0);
    }
    void titlebarMoreUsesWholeRowReorder_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("scale");
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                QTest::newRow(qPrintable(QString("%1-%2").arg(dark).arg(scale))) << dark << scale;
    }
    void titlebarMoreUsesWholeRowReorder()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive titlebar menu input regression");
        QFETCH(bool, dark);
        QFETCH(qreal, scale);
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("prefs.ini"));
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        ShellActionModel actions(preferences, ShellActionModel::Titlebar);
        QObject provider;
        int activations = 0;
        for (int i = 0; i < 7; ++i) {
            ShellActionModel::Contribution action;
            action.key = QString("test/action%1").arg(i);
            action.id = action.key;
            action.title = i == 0 ? QStringLiteral("长标题 Long wrapped menu action ").repeated(3)
                                  : QString("操作 %1").arg(i);
            action.icon = "music";
            action.enabled = i != 0; // Unavailable commands can still be arranged.
            action.order = i;
            action.invoke = [&] { ++activations; };
            actions.registerAction(provider, action);
        }
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Shell
Window {
 id: host; visible: true; width: 1000; height: 800
 required property ShellActionModel actions
 required property real uiScale
 Flickable {
  objectName: "underlay"; anchors.fill: parent
  contentHeight: 3000; contentY: 400
  Rectangle { width: parent.width; height: 3000; color: "#ddd" }
 }
 Item { id: anchor; x: 40; y: 40; width: 32; height: 32 }
 function openMenu() { owner.open(); }
 EchoPopupLoader {
  id: owner; hostItem: host.contentItem
  sourceComponent: Component {
   TitleBarMorePopup { actions: host.actions; anchorItem: anchor; uiScale: host.uiScale }
  }
 }
 Component.onCompleted: Qt.callLater(openMenu)
})",
                          QUrl("qrc:/titlebar-more-input-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"actions", QVariant::fromValue(&actions)}, {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        const auto find = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = root->findChild<QObject *>("titlebarMorePopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        QVERIFY(!popup->property("modal").toBool());
        auto *underlay = find("underlay");
        auto *view = find("titlebarMoreList");
        QPointer<QQuickItem> reorder = find("titlebarMoreReorder");
        QVERIFY(underlay && view && reorder);
        QTRY_COMPARE(view->property("count").toInt(), 7);
        QSignalSpy moves(&actions, &QAbstractItemModel::rowsMoved);
        QSignalSpy requests(reorder, SIGNAL(moveRequested(int, int)));
        for (bool motion : {true, false}) {
            theme.setMotionEnabled(motion);
            actions.restoreDefaults();
            QMetaObject::invokeMethod(view, "forceLayout");
            Test::FrameSpy ready(window);
            window->update();
            QVERIFY(ready.wait(1000));
            auto *first = find("titlebarMenuAction-test/action0");
            auto *third = find("titlebarMenuAction-test/action2");
            QVERIFY(first && third);
            QVERIFY(first->height() > third->height());
            // The action belongs to the shared row's presentation, not its root.
            auto *targetBody = third->parentItem()->parentItem();
            const auto targetY = targetBody->mapToScene(QPointF()).y();
            const auto sourceHeight = first->parentItem()->parentItem()->parentItem()->height();
            const auto expectedShift = (sourceHeight + view->property("spacing").toReal()) * scale;
            const auto saved = preferences.value("shell/titlebar/order");
            const auto position = underlay->property("contentY").toReal();
            const auto press = first->mapToScene(QPointF(90, first->height() / 2)).toPoint();
            const auto end = third->mapToScene(QPointF(90, third->height() / 2)).toPoint();
            moves.clear();
            requests.clear();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, press);
            const auto release = qScopeGuard([&] {
                if (QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
            });
            QTest::mouseMove(window, press + QPoint(0, 16));
            QTest::mouseMove(window, end);
            QTRY_VERIFY(reorder->property("dragging").toBool());
            QTRY_COMPARE(reorder->property("toIndex").toInt(), 2);
            QVERIFY(!view->property("interactive").toBool());
            auto *ghost = find("titlebarMoreDragCard");
            QVERIFY(ghost);
            QCOMPARE(reorder->property("dragHeight").toReal(), sourceHeight);
            if (motion) {
                QTest::qWait(40);
                const auto shift = targetY - targetBody->mapToScene(QPointF()).y();
                QVERIFY2(
                    shift >= 0 && shift <= expectedShift + 1,
                    qPrintable(QString("preview shift %1 / %2").arg(shift).arg(expectedShift)));
            }
            QTRY_VERIFY(qAbs(targetY - targetBody->mapToScene(QPointF()).y() - expectedShift) < 1);
            QCOMPARE(preferences.value("shell/titlebar/order"), saved);
            QCOMPARE(moves.size(), 0);
            QCOMPARE(underlay->property("contentY").toReal(), position);
            const auto captures = qEnvironmentVariable("ECHO_POPUP_REORDER_CAPTURE_DIR");
            if (!captures.isEmpty()) {
                Test::FrameSpy heldFrame(window);
                window->update();
                QVERIFY(heldFrame.wait(1000));
                QVERIFY(QDir().mkpath(captures));
                QVERIFY(window->grabWindow().save(
                    captures + QString("/more-%1-%2-%3.png").arg(dark).arg(scale).arg(motion)));
            }
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
            if (motion)
                QVERIFY(reorder->property("settling").toBool());
            QTRY_VERIFY(!reorder->property("busy").toBool());
            QCOMPARE(actions.data(actions.index(2), ShellActionModel::KeyRole).toString(),
                     QString("test/action0"));
            QCOMPARE(requests.size(), 1);
            QVERIFY(!moves.isEmpty());
            QCOMPARE(activations, 0);
            QCOMPARE(underlay->property("contentY").toReal(), position);
            QVERIFY(!find("titlebarMoreDragCard"));
        }
        // Closing during a held preview cancels both input and persistence.
        theme.setMotionEnabled(true);
        const auto beforeCancel = preferences.value("shell/titlebar/order");
        auto *cancelSource = find("titlebarMenuAction-test/action1");
        auto *cancelTarget = find("titlebarMenuAction-test/action0");
        QVERIFY(cancelSource && cancelTarget);
        const auto cancelStart =
            cancelSource->mapToScene(QPointF(90, cancelSource->height() / 2)).toPoint();
        const auto cancelEnd =
            cancelTarget->mapToScene(QPointF(90, cancelTarget->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, cancelStart);
        QTest::mouseMove(window, cancelStart + QPoint(0, 16));
        QTest::mouseMove(window, cancelEnd);
        QTRY_VERIFY(reorder->property("dragging").toBool());
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, cancelEnd);
        QTRY_VERIFY(popup.isNull() && reorder.isNull());
        QCOMPARE(preferences.value("shell/titlebar/order"), beforeCancel);
        QCOMPARE(activations, 0);
        QVERIFY(QMetaObject::invokeMethod(root.data(), "openMenu"));
        QTRY_VERIFY((popup = root->findChild<QObject *>("titlebarMorePopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY((reorder = find("titlebarMoreReorder")));
        Test::FrameSpy reopened(window);
        window->update();
        QVERIFY(reopened.wait(1000));
        // Pin and normal command remain native, separate actions.
        auto *pin = find("titlebarPin-test/action1");
        QVERIFY(pin);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          pin->mapToScene(pin->boundingRect().center()).toPoint());
        QCOMPARE(actions.data(actions.index(0), ShellActionModel::PreferredRole).toInt(),
                 int(ShellActionModel::Toolbar));
        QVERIFY(!reorder->property("busy").toBool());
        auto *command = find("titlebarMenuAction-test/action1");
        QVERIFY(command);
        Test::FrameSpy pinFrame(window);
        window->update();
        QVERIFY(pinFrame.wait(1000));
        const auto clickPosition =
            command->mapToScene(QPointF(90, command->height() / 2)).toPoint();
        QSignalSpy commandClicks(command, SIGNAL(clicked()));
        QTest::mouseMove(window, clickPosition);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, clickPosition);
        QVERIFY(command->property("pressed").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, clickPosition);
        QCOMPARE(commandClicks.size(), 1);
        QCOMPARE(activations, 1);
        QTRY_VERIFY(popup.isNull());
        QTRY_VERIFY(reorder.isNull());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "openMenu"));
        QTRY_VERIFY((popup = root->findChild<QObject *>("titlebarMorePopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *touchCommand = find("titlebarMenuAction-test/action1");
        QVERIFY(touchCommand);
        Test::FrameSpy touchFrame(window);
        window->update();
        QVERIFY(touchFrame.wait(1000));
        const auto touchPosition =
            touchCommand->mapToScene(QPointF(90, touchCommand->height() / 2)).toPoint();
        auto *device = QTest::createTouchDevice();
        QTest::touchEvent(window, device).press(0, touchPosition, window);
        QTest::touchEvent(window, device).release(0, touchPosition, window);
        QTRY_COMPARE(activations, 2);
        QTRY_VERIFY(popup.isNull());
        QCOMPARE(warnings.size(), 0);
    }
    void layoutPopupsKeepInputInside_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<qreal>("scale");
        for (const auto &kind : {QString("menu"), QString("shortcuts"), QString("more"),
                                 QString("player-layout"), QString("page-layout")})
            for (qreal scale : {1., 1.25})
                QTest::newRow(qPrintable(kind + QString::number(scale))) << kind << scale;
    }
    void layoutPopupsKeepInputInside()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive popup boundary regression");
        QFETCH(QString, kind);
        QFETCH(qreal, scale);
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("prefs.ini"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        SidebarLayoutModel layout(preferences, nullptr);
        const bool playerLayout = kind == "player-layout" || kind == "page-layout";
        ShellActionModel actions(preferences, playerLayout ? ShellActionModel::Playerbar
                                                           : ShellActionModel::Titlebar);
        RouteController router;
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        QByteArray recipe;
        if (playerLayout) {
            recipe = QByteArray("PlayerBarMorePopup { editing: true; actions: host.actions; "
                                "anchorItem: anchor; uiScale: host.uiScale; lyricStyle: ") +
                     (kind == "page-layout" ? "true" : "false") + " }";
        } else if (kind == "menu") {
            recipe = "SidebarLayoutPopup { initialSection: \"library\"; layout: host.layout; "
                     "anchorItem: anchor; uiScale: "
                     "host.uiScale }";
        } else if (kind == "shortcuts") {
            recipe =
                "SidebarLayoutPopup { initialSection: \"shortcuts\"; layout: host.layout; router: "
                "host.router; anchorItem: "
                "anchor; uiScale: host.uiScale }";
        } else {
            recipe = "TitleBarMorePopup { actions: host.actions; anchorItem: anchor; uiScale: "
                     "host.uiScale }";
        }
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Shell
Window {
 id: host; visible: true; width: 1100; height: 750
 required property SidebarLayoutModel layout
 required property ShellActionModel actions
 required property RouteController router
 required property real uiScale
 Flickable { objectName: "underlay"; anchors.fill: parent; contentHeight: 3000; contentY: 400
  Rectangle { width: parent.width; height: 3000; color: "#ddd" }
 }
 Item { id: anchor; x: 30; y: 30; width: 170; height: 30 }
 EchoPopupLoader { id: owner; hostItem: host.contentItem
  sourceComponent: Component { )" +
                              recipe + R"( }
 }
 Component.onCompleted: Qt.callLater(owner.open)
})",
                          QUrl("qrc:/popup-input-boundary-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"layout", QVariant::fromValue(&layout)},
                                                   {"actions", QVariant::fromValue(&actions)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        const auto name = playerLayout          ? "playerbarMorePopup"
                          : kind == "menu"      ? "sidebarLayoutPopup"
                          : kind == "shortcuts" ? "sidebarLayoutPopup"
                                                : "titlebarMorePopup";
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = root->findChild<QObject *>(name)));
        QTRY_VERIFY(popup->property("opened").toBool());
        QVERIFY(!popup->property("modal").toBool());
        auto *underlay = findVisual(window->contentItem(), "underlay");
        auto *background = popup->property("background").value<QQuickItem *>();
        QVERIFY(underlay && background);
        Test::FrameSpy ready(window);
        window->update();
        QVERIFY(ready.wait(1000));
        // The native Pane owns unused padding, header gaps and wheel overflow.
        const auto gap = background->mapToScene(QPointF(3, 3)).toPoint();
        const auto start = underlay->property("contentY").toReal();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, gap);
        QTest::mouseMove(window, gap + QPoint(0, 80), 30);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, gap + QPoint(0, 80));
        QTest::qWait(80);
        QVERIFY(popup && popup->property("opened").toBool());
        QCOMPARE(underlay->property("contentY").toReal(), start);
        QWheelEvent inside(gap, window->mapToGlobal(gap), {}, {0, -120}, Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &inside);
        QTest::qWait(80);
        QCOMPARE(underlay->property("contentY").toReal(), start);
        // Outside the nonmodal panel, wheel input still belongs to the page.
        const QPoint outside(window->width() - 2, 400);
        QWheelEvent wheel(outside, window->mapToGlobal(outside), {}, {0, -120}, Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QTRY_VERIFY(underlay->property("contentY").toReal() > start);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(popup.isNull());
        QCOMPARE(warnings.size(), 0);
    }
    void sidebarMenuDragPreviewsAndLands_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("scale");
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                QTest::newRow(qPrintable(QString("%1-%2").arg(dark).arg(scale))) << dark << scale;
    }
    void sidebarMenuDragPreviewsAndLands()
    {
        QFETCH(bool, dark);
        QFETCH(qreal, scale);
        QTemporaryDir temp;
        SettingsStore preferences(temp.filePath("settings.ini"));
        ShellSettings settings(preferences);
        auto *layout = settings.sidebarLayout();
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Shell
            Window {
                id: host
                required property SidebarLayoutModel layout
                property real uiScale: 1
                width: 1000; height: 800; visible: true
                function openEditor() { owner.open(); }
                Flickable {
                    objectName: "underlay"; anchors.fill: parent
                    contentHeight: 3000; contentY: 400
                    Rectangle { width: parent.width; height: 3000; color: "#ddd" }
                }
                Item { id: anchor; x: 40; y: 50; width: 32; height: 32 }
                EchoPopupLoader {
                    id: owner
                    hostItem: host.contentItem
                    sourceComponent: Component {
                        SidebarLayoutPopup {
                            initialSection: "library"
                            layout: host.layout
                            anchorItem: anchor
                            uiScale: host.uiScale
                        }
                    }
                }
                Component.onCompleted: Qt.callLater(openEditor)
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"layout", QVariant::fromValue(layout)}, {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto find = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = root->findChild<QObject *>("sidebarLayoutPopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        QPointer<QQuickItem> reorder = find("sidebarMenuReorder-library");
        auto *view = find("sidebarEditorItems-library");
        QVERIFY(reorder && view);
        QTRY_COMPARE(view->property("count").toInt(), 3);
        auto *groupPanel = find("sidebarGroupPanel");
        QVERIFY(groupPanel);
        QTRY_VERIFY(qAbs(view->mapToItem(groupPanel, QPointF(0, view->height())).y() -
                         groupPanel->height()) < 1.);
        auto *underlay = find("underlay");
        auto *sections = view;
        QVERIFY(underlay && sections);
        QSignalSpy moves(layout, &QAbstractItemModel::rowsMoved);
        const auto begin = [&](QQuickItem *source, QPoint target) {
            const auto start = source->mapToScene({60, 16}).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(window, start + QPoint(0, 14));
            QTest::mouseMove(window, target);
        };
        const auto capture = [&](const QString &name) {
            const auto path = qEnvironmentVariable("ECHO_SIDEBAR_MENU_DRAG_CAPTURE_DIR");
            if (path.isEmpty())
                return;
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(QDir().mkpath(path));
            QVERIFY(window->grabWindow().save(
                path + QString("/%1-%2-%3.png").arg(dark).arg(scale).arg(name)));
        };
        for (bool motion : {true, false}) {
            theme.setMotionEnabled(motion);
            layout->restoreDefaults();
            QTest::qWait(200);
            moves.clear();
            auto *first = find("sidebarEditorItem-favorites");
            auto *last = find("sidebarEditorItem-history");
            QVERIFY(first && last);
            auto *body = findVisual(last, "reorderRowBody");
            QVERIFY(body);
            const auto initial = body->mapToScene({0, 0}).y();
            const auto rootY = last->y();
            const auto target = last->mapToScene({60, 16}).toPoint();
            const auto order = preferences.value("sidebar/entryOrder");
            const auto backgroundY = underlay->property("contentY").toReal();
            const auto outerY = sections->property("contentY").toReal();
            begin(first, target);
            QTRY_VERIFY(reorder->property("dragging").toBool());
            QCOMPARE(underlay->property("contentY").toReal(), backgroundY);
            QCOMPARE(sections->property("contentY").toReal(), outerY);
            QTRY_COMPARE(reorder->property("toIndex").toInt(), 2);
            QTest::qWait(40);
            const auto displacement = (initial - body->mapToScene({0, 0}).y()) / scale;
            QVERIFY(displacement > 1);
            if (motion)
                QVERIFY(displacement < 43); // Actual intermediate frame, not only final geometry.
            QTRY_VERIFY(qAbs((initial - body->mapToScene({0, 0}).y()) / scale - 43) < .6);
            QCOMPARE(last->y(), rootY); // ListView still owns each root's geometry.
            QCOMPARE(moves.size(), 0);
            QCOMPARE(preferences.value("sidebar/entryOrder"), order);
            auto *ghost = find("sidebarMenuDragCard");
            QVERIFY(ghost);
            QCOMPARE(ghost->property("entryData").toMap().value("key").toString(),
                     QString("favorites"));
            capture(motion ? "held-motion" : "held-reduced");
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, target);
            if (motion) {
                QVERIFY(reorder->property("settling").toBool());
                QCOMPARE(moves.size(), 0);
            }
            QTRY_VERIFY(!reorder->property("busy").toBool());
            QCOMPARE(moves.size(), 1);
            QCOMPARE(underlay->property("contentY").toReal(), backgroundY);
            QCOMPARE(sections->property("contentY").toReal(), outerY);
            QCOMPARE(layout->data(layout->index(2), SidebarLayoutModel::Key).toString(),
                     QString("favorites"));
            QCOMPARE(preferences.value("sidebar/entryOrder").toStringList(),
                     QStringList({"cloud", "history", "favorites"}));
            QVERIFY(!find("sidebarMenuDragCard"));
            capture(motion ? "landed-motion" : "landed-reduced");
        }
        theme.setMotionEnabled(true);
        layout->restoreDefaults();
        QTest::qWait(200);
        moves.clear();
        const auto saved = preferences.value("sidebar/entryOrder");
        auto *first = find("sidebarEditorItem-favorites");
        auto *last = find("sidebarEditorItem-history");
        QVERIFY(first && last);
        auto target = last->mapToScene({60, 16}).toPoint();
        begin(first, target);
        QTRY_VERIFY(reorder->property("dragging").toBool());
        window->hide();
        QTRY_VERIFY(!reorder || !reorder->property("busy").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, target);
        QCOMPARE(moves.size(), 0);
        QCOMPARE(preferences.value("sidebar/entryOrder"), saved);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        if (!popup || !popup->property("opened").toBool()) {
            QVERIFY(QMetaObject::invokeMethod(root.data(), "openEditor"));
            QTRY_VERIFY((popup = root->findChild<QObject *>("sidebarLayoutPopup")));
            QTRY_VERIFY(popup->property("opened").toBool());
        }
        first = find("sidebarEditorItem-favorites");
        last = find("sidebarEditorItem-history");
        reorder = find("sidebarMenuReorder-library");
        QVERIFY(first && last && reorder);
        target = last->mapToScene({60, 16}).toPoint();
        begin(first, target);
        QTRY_VERIFY(reorder->property("dragging").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, target);
        QVERIFY(reorder->property("settling").toBool());
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(popup.isNull());
        QCOMPARE(moves.size(), 0);
        QCOMPARE(preferences.value("sidebar/entryOrder"), saved);
        QVERIFY(QMetaObject::invokeMethod(root.data(), "openEditor"));
        QTRY_VERIFY((popup = root->findChild<QObject *>("sidebarLayoutPopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *eye = find("sidebarVisibility-favorites");
        QVERIFY(eye);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          eye->mapToScene({14, 14}).toPoint());
        QTRY_VERIFY(layout->data(layout->index(0), SidebarLayoutModel::Hidden).toBool());
        QCOMPARE(preferences.value("sidebar/entryOrder"), saved);
        QCOMPARE(moves.size(), 0);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(popup.isNull());
        QCOMPARE(warnings.size(), 0);
    }
    void volumeWheelSupportsMouseAndTouchpad_data()
    {
        QTest::addColumn<bool>("mini");
        QTest::addColumn<qreal>("scale");
        QTest::newRow("playerbar-100") << false << qreal(1);
        QTest::newRow("playerbar-125") << false << qreal(1.25);
        QTest::newRow("mini-100") << true << qreal(1);
        QTest::newRow("mini-125") << true << qreal(1.25);
    }
    void volumeWheelSupportsMouseAndTouchpad()
    {
        QFETCH(bool, mini);
        QFETCH(qreal, scale);
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        ThemeStore theme(settings);
        theme.setMotionEnabled(false);
        RouteController routes;
        ShellController controller(settings, routes);
        controller.attachPlayback(playback);
        WindowController windows(settings, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        QScopedPointer<QObject> root;
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        const auto cleanup = qScopeGuard([&] {
            windows.shutdown();
            root.reset();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            controller.shutdown();
            routes.shutdown();
            playback.shutdown();
            api.shutdown();
            (void)QTest::qWaitFor([&] { return !closed.isEmpty() && !apiClosed.isEmpty(); }, 15000);
        });
        if (mini) {
            auto *floating = windows.floating();
            floating->setMiniScale(scale);
            floating->showMini();
            component.loadUrl(QUrl("qrc:/qt/qml/EchoMusic/Shell/MiniPlayerWindow.qml"));
            root.reset(component.createWithInitialProperties(
                {{"service", QVariant::fromValue(floating)},
                 {"playback", QVariant::fromValue(&playback)}}));
        } else {
            component.setData(R"(
                import QtQuick
                import EchoMusic.Shell
                Window {
                    id: host
                    required property ShellController controller
                    required property RouteController router
                    required property real uiScale
                    property int passedWheels: 0
                    visible: true; width: 1400; height: 160
                    MouseArea {
                        anchors.fill: parent
                        onWheel: event => { host.passedWheels++; event.accepted = true; }
                    }
                    PlayerBar {
                        width: parent.width / host.uiScale
                        height: implicitHeight
                        scale: host.uiScale; transformOrigin: Item.TopLeft
                        controller: host.controller; router: host.router; uiScale: host.uiScale
                    }
                }
            )",
                              QUrl());
            root.reset(component.createWithInitialProperties(
                {{"controller", QVariant::fromValue(&controller)},
                 {"router", QVariant::fromValue(&routes)},
                 {"uiScale", scale}}));
        }
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        QQuickItem *volume = nullptr;
        const QString name = mini ? "miniPlayerVolume" : "playerbar-action-volume";
        QTRY_VERIFY((volume = findVisibleVisual(window->contentItem(), name)));
        Test::moveNativePointer(
            window, volume->mapToScene({volume->width() / 2, volume->height() / 2}).toPoint());
        if (mini)
            QTRY_VERIFY(root->property("showControls").toBool());
        QPointingDevice mouse("volume test mouse", 9001, QInputDevice::DeviceType::Mouse,
                              QPointingDevice::PointerType::Generic,
                              QInputDevice::Capability::Position, 1, 3);
        QPointingDevice touchpad("volume test touchpad", 9002, QInputDevice::DeviceType::TouchPad,
                                 QPointingDevice::PointerType::Finger,
                                 QInputDevice::Capability::Position, 1, 0);
        ulong timestamp = 1000;
        const auto send = [&](const QPointingDevice *device, QPoint pixels, QPoint angles,
                              Qt::ScrollPhase phase = Qt::NoScrollPhase, bool inverted = false) {
            const QPointF point = volume->mapToScene({volume->width() / 2, volume->height() / 2});
            QWheelEvent event(point, window->mapToGlobal(point.toPoint()), pixels, angles,
                              Qt::NoButton, Qt::NoModifier, phase, inverted,
                              Qt::MouseEventNotSynthesized, device);
            event.setTimestamp(timestamp += 16);
            event.setAccepted(false);
            QCoreApplication::sendEvent(window, &event);
        };
        const double step = mini ? 5 : 1;
        playback.setVolume(50);
        const auto initialPassed = root->property("passedWheels").toInt();
        send(&mouse, {}, {0, 120}, Qt::NoScrollPhase);
        QCOMPARE(playback.volume(), 50 + step);
        if (!mini)
            QCOMPARE(root->property("passedWheels").toInt(), initialPassed);
        send(&mouse, {}, {0, -120}, Qt::NoScrollPhase);
        QCOMPARE(playback.volume(), 50.);
        for (int index = 0; index < 8; ++index)
            send(&mouse, {}, {0, 15}, Qt::NoScrollPhase);
        QCOMPARE(playback.volume(), 50 + step);
        playback.setVolume(50);
        send(&touchpad, {}, {}, Qt::ScrollBegin);
        // Both deltas are often present. Pixels must win, without double counting.
        send(&touchpad, {0, 10}, {0, 120}, Qt::ScrollUpdate);
        QCOMPARE(playback.volume(), 50.5);
        // Qt Quick suppresses a zero-angle ScrollUpdate following an accepted
        // native event as its compatibility packet. Do not count that twice.
        send(&touchpad, {0, 10}, {}, Qt::ScrollUpdate);
        QCOMPARE(playback.volume(), 50.5);
        for (int index = 0; index < 10; ++index)
            send(&touchpad, {0, 1}, {0, 2}, Qt::ScrollUpdate);
        QVERIFY2(qAbs(playback.volume() - 51.) < .000001,
                 qPrintable(QString("volume=%1 passed=%2")
                                .arg(playback.volume(), 0, 'g', 16)
                                .arg(root->property("passedWheels").toInt())));
        send(&touchpad, {0, -20}, {0, -40}, Qt::ScrollUpdate);
        QVERIFY(qAbs(playback.volume() - 50.) < .000001);
        send(&touchpad, {}, {}, Qt::ScrollEnd);
        // The same physical upward gesture has opposite deltas when the OS
        // enables natural scrolling. Both must increase this numeric control.
        send(&touchpad, {0, -20}, {0, -40}, Qt::ScrollUpdate, true);
        QCOMPARE(playback.volume(), 51.);
        send(&touchpad, {0, 20}, {0, 40}, Qt::ScrollUpdate, true);
        QCOMPARE(playback.volume(), 50.);
        send(&touchpad, {}, {}, Qt::ScrollEnd);
        send(&touchpad, {0, -10}, {}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50.5);
        send(&touchpad, {0, 10}, {}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50.);
        send(&touchpad, {}, {0, -120}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50 + step);
        send(&touchpad, {}, {0, 120}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50.);
        send(&mouse, {}, {0, -120}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50 + step);
        send(&mouse, {}, {0, 120}, Qt::NoScrollPhase, true);
        QCOMPARE(playback.volume(), 50.);
        // Platforms without scroll phases can also deliver pixel-only input.
        send(&touchpad, {0, 20}, {});
        QCOMPARE(playback.volume(), 51.);
        send(&touchpad, {0, -20}, {});
        QCOMPARE(playback.volume(), 50.);
        const auto before = playback.volume();
        const auto passed = root->property("passedWheels").toInt();
        send(&touchpad, {20, 0}, {0, 120});
        send(&touchpad, {20, 1}, {});
        send(&mouse, {}, {120, 0}, Qt::NoScrollPhase);
        QCOMPARE(playback.volume(), before);
        if (!mini)
            QCOMPARE(root->property("passedWheels").toInt(), passed + 3);
        // Touchpads without pixel deltas use the existing angle convention.
        send(&touchpad, {}, {0, 120});
        QCOMPARE(playback.volume(), before + step);
        playback.setVolume(149.75);
        send(&touchpad, {0, 20}, {});
        QCOMPARE(playback.volume(), 150.);
        playback.setVolume(.25);
        send(&touchpad, {0, -20}, {});
        QCOMPARE(playback.volume(), 0.);
        playback.setVolume(50);
        volume->setEnabled(false);
        send(&touchpad, {0, 20}, {});
        QCOMPARE(playback.volume(), 50.);
        volume->setEnabled(true);
        volume->setVisible(false);
        send(&mouse, {}, {0, 120}, Qt::NoScrollPhase);
        QCOMPARE(playback.volume(), 50.);
        volume->setVisible(true);
        send(&touchpad, {0, 20}, {});
        QCOMPARE(playback.volume(), 51.);
        if (!mini)
            QCOMPARE(volume->property("tooltipText").toString(), QStringLiteral("音量 51%"));
        QVERIFY(!root->findChild<QObject *>("miniPlayerVolumePopup"));
        QSignalSpy popups(&controller, &ShellController::playbackPopupRequested);
        const auto point =
            volume->mapToScene({volume->width() / 2, volume->height() / 2}).toPoint();
        Test::moveNativePointer(window, point);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        if (mini) {
            QObject *popup = nullptr;
            QTRY_VERIFY((popup = root->findChild<QObject *>("miniPlayerVolumePopup")));
            QTRY_VERIFY(popup->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        } else {
            QCOMPARE(popups.size(), 1);
            QCOMPARE(popups.first().first().toString(), QString("volume"));
        }
    }
    void playerSongKeepsFirstArtist_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("scale");
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                QTest::newRow(qPrintable(QString("%1-%2").arg(dark).arg(scale))) << dark << scale;
    }
    void playerSongKeepsFirstArtist()
    {
        QFETCH(bool, dark);
        QFETCH(qreal, scale);
        QTemporaryDir temp;
        SettingsStore preferences(temp.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, preferences, nullptr, temp.filePath("queue.sqlite"));
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        QTRY_VERIFY(!PlaybackServiceTestAccess::restoring(playback));
        PlaybackServiceTestAccess::seedLongArtists(playback);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            import EchoMusic.Playback
            import EchoMusic.Theme
            Window {
                id: host
                required property PlaybackService playback
                property real uiScale: 1
                width: 360; height: 120; visible: true; color: Theme.main
                PlayerSongText {
                    objectName: "songText"
                    x: 20; y: 20; width: 230; height: 28
                    scale: uiScale; transformOrigin: Item.TopLeft
                    playback: host.playback
                }
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"playback", QVariant::fromValue(&playback)}, {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        Test::moveNativePointer(window, {2, 2});
        auto *song = findVisual(window->contentItem(), "songText");
        auto *artists = findVisual(song, "playerbarArtistLinks");
        QVERIFY(song && artists);
        QSignalSpy copies(song, SIGNAL(copyRequested()));
        QSignalSpy requests(song, SIGNAL(artistRequested(QString)));
        QVERIFY(artists->setProperty("textObjectName", "firstArtistText"));
        for (bool lyric : {false, true}) {
            song->setProperty("lyricStyle", lyric);
            for (int width : {230, 180}) {
                song->setWidth(width);
                Test::FrameSpy frames(window);
                window->update();
                QTRY_VERIFY(!frames.isEmpty());
                QCOMPARE(artists->property("visibleCount").toInt(), 1);
                QCOMPARE(artists->property("hiddenCount").toInt(), 1);
                auto *first = findVisual(artists, "artistLink-0");
                QVERIFY(first);
                auto *label = findVisual(first, "firstArtistText");
                auto *counter = findVisual(artists, "artistOverflowButton");
                QVERIFY(first && label && counter);
                QVERIFY(counter->isVisible());
                QVERIFY(label->property("text").toString().startsWith("S"));
                QVERIFY(label->property("text").toString().endsWith(QChar(0x2026)));
                QCOMPARE(counter->property("text").toString(), QString("+1"));
                QVERIFY(first->isEnabled());
                QVERIFY(first->width() < first->implicitWidth());
                if (lyric)
                    QVERIFY(counter->mapToItem(song, {counter->width(), 0}).x() <=
                            song->width() + .01);
                else
                    QVERIFY(counter->mapToItem(song, {counter->width(), 0}).x() -
                                song->property("travel").toReal() <=
                            song->width() + .01);
                const auto image = window->grabWindow();
                QVERIFY(!image.isNull());
                QVERIFY(Test::renderedInkCenter(image, window, first, theme.secondaryText()));
                const auto captures = qEnvironmentVariable("ECHO_ARTIST_CONTEXT_CAPTURE_DIR");
                if (!captures.isEmpty()) {
                    QVERIFY(QDir().mkpath(captures));
                    QVERIFY(image.save(captures + QString("/first-artist-%1-%2-%3-%4.png")
                                                      .arg(dark)
                                                      .arg(scale)
                                                      .arg(lyric)
                                                      .arg(width)));
                }
            }
            auto *title = findVisual(song, "playerbarSongTitle");
            auto *first = findVisual(artists, "artistLink-0");
            auto *counter = findVisual(artists, "artistOverflowButton");
            QVERIFY(title && first && counter);
            const auto firstCenter =
                first->mapToScene({first->width() / 2, first->height() / 2}).toPoint();
            Test::moveNativePointer(window, firstCenter);
            QTRY_COMPARE(window->cursor().shape(), Qt::PointingHandCursor);
            requests.clear();
            const auto copiedBefore = copies.size();
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, firstCenter);
            QTRY_COMPARE(requests.size(), 1);
            QCOMPARE(requests.first().first().toString(), QString("33351"));
            QCOMPARE(copies.size(), copiedBefore);
            if (lyric) {
                const auto titleCenter =
                    title->mapToScene({title->width() / 2, title->height() / 2}).toPoint();
                Test::moveNativePointer(window, titleCenter);
                QTRY_COMPARE(window->cursor().shape(), Qt::PointingHandCursor);
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, titleCenter);
                QTRY_COMPARE(copies.size(), copiedBefore + 1);
                QCOMPARE(requests.size(), 1);
            }
            counter->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(window, Qt::Key_Space);
            QObject *menu = nullptr;
            QTRY_VERIFY((menu = song->findChild<QObject *>("artistOverflowMenu")));
            QTRY_VERIFY(menu->property("opened").toBool());
            auto *entry =
                qobject_cast<QQuickItem *>(menu->findChild<QObject *>("artistOverflowEntry-1"));
            QVERIFY(entry && entry->isEnabled());
            QCOMPARE(entry->property("text").toString(), QString("Benjamin"));
            entry->forceActiveFocus(Qt::TabFocusReason);
            QPointer<QObject> retired = menu;
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_COMPARE(requests.size(), 2);
            QCOMPARE(requests.last().first().toString(), QString("177130"));
            QCOMPARE(copies.size(), copiedBefore + (lyric ? 1 : 0));
            QTRY_VERIFY(retired.isNull());
            if (!lyric) {
                PlaybackServiceTestAccess::seedLongArtists(playback, true);
                theme.setMotionEnabled(true);
                QTRY_VERIFY2_WITH_TIMEOUT(
                    song->property("offset").toReal() > 0,
                    qPrintable(
                        QString("travel=%1 width=%2 artists=%3 title=%4 motion=%5 visible=%6")
                            .arg(song->property("travel").toReal())
                            .arg(song->width())
                            .arg(artists->width())
                            .arg(title->width())
                            .arg(theme.motionEnabled())
                            .arg(song->isVisible())),
                    4000);
                for (int cycle = 0; cycle < 2; ++cycle) {
                    counter->forceActiveFocus(Qt::TabFocusReason);
                    QTest::keyClick(window, Qt::Key_Space);
                    QObject *pausedMenu = nullptr;
                    QTRY_VERIFY((pausedMenu = song->findChild<QObject *>("artistOverflowMenu")));
                    QTRY_VERIFY(pausedMenu->property("opened").toBool());
                    QVERIFY(artists->property("overflowVisible").toBool());
                    const auto frozen = song->property("offset").toReal();
                    QVERIFY(frozen > 0);
                    const auto anchor = counter->mapToScene({0, 0});
                    QTest::qWait(250);
                    QCOMPARE(song->property("offset").toReal(), frozen);
                    QCOMPARE(counter->mapToScene({0, 0}), anchor);
                    QPointer<QObject> pausedRetired = pausedMenu;
                    QTest::keyClick(window, Qt::Key_Escape);
                    QTRY_VERIFY(pausedRetired.isNull());
                    QVERIFY(!artists->property("overflowVisible").toBool());
                    QVERIFY(song->property("offset").toReal() >= frozen);
                    QTRY_VERIFY(song->property("offset").toReal() > frozen);
                }
                theme.setMotionEnabled(false);
                QTRY_COMPARE(song->property("offset").toReal(), 0.);
                PlaybackServiceTestAccess::seedLongArtists(playback);
                Test::moveNativePointer(window, {2, 2});
            }
        }
        song->setProperty("lyricStyle", false);
        auto *title = findVisual(song, "playerbarSongTitle");
        auto *counter = findVisual(artists, "artistOverflowButton");
        QVERIFY(title && counter);
        for (bool tinyOverflow : {false, true}) {
            PlaybackServiceTestAccess::setPlayerTitle(
                playback, tinyOverflow ? QStringLiteral("Wake (Live)")
                                       : QStringLiteral("北京欢迎你 (网友改编)"));
            QVERIFY(Test::settleNativeItem(title));
            const auto artistStart = artists->mapToItem(song, {0, 0}).x();
            // A four-pixel remaining slot used to collapse the names and
            // erase overflow. For the 52% name budget, this second viewport
            // leaves a small real overflow while retaining the +N button.
            song->setWidth(tinyOverflow ? (artistStart - 4) / .48 : artistStart + 4);
            window->setWidth(qCeil(song->width() * scale + 40));
            QVERIFY(Test::settleNativeItem(song));
            QVERIFY(song->property("remainingArtistWidth").toReal() > 0);
            QVERIFY(artists->width() > 4);
            const auto travel = song->property("travel").toReal();
            QVERIFY(travel > 0);
            if (tinyOverflow)
                QVERIFY(travel <= 8);
            theme.setMotionEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(song->property("offset").toReal() > 0, 4000);
            if (tinyOverflow) {
                QVERIFY(counter->isVisible());
                counter->forceActiveFocus(Qt::TabFocusReason);
                QTest::keyClick(window, Qt::Key_Space);
                QObject *menu = nullptr;
                QTRY_VERIFY((menu = song->findChild<QObject *>("artistOverflowMenu")));
                QTRY_VERIFY(menu->property("opened").toBool());
                const auto frozen = song->property("offset").toReal();
                QTest::qWait(100);
                QCOMPARE(song->property("offset").toReal(), frozen);
                QPointer<QObject> retired = menu;
                QTest::keyClick(window, Qt::Key_Escape);
                QTRY_VERIFY(retired.isNull());
                QVERIFY(song->property("offset").toReal() >= frozen);
                QTRY_VERIFY(song->property("offset").toReal() > frozen);
            } else {
                QTRY_VERIFY_WITH_TIMEOUT(song->property("offset").toReal() >= travel - .5, 11000);
                QVERIFY(artists->mapToItem(song, {0, 0}).x() < song->width());
                QVERIFY(counter->mapToItem(song, {counter->width(), 0}).x() <= song->width() + .6);
                const auto captures = qEnvironmentVariable("ECHO_MARQUEE_EDGE_CAPTURES");
                if (!captures.isEmpty()) {
                    QVERIFY(QDir().mkpath(captures));
                    Test::FrameSpy revealed(window);
                    window->update();
                    QTRY_VERIFY(!revealed.isEmpty());
                    QVERIFY(window->grabWindow().save(
                        captures + QString("/revealed-%1-%2.png").arg(dark).arg(scale)));
                }
            }
            theme.setMotionEnabled(false);
            QTRY_COMPARE(song->property("offset").toReal(), 0.);
        }
        QCOMPARE(warnings.size(), 0);
    }
    void playerBarSleepsBetweenWords()
    {
        QTemporaryDir temp;
        SettingsStore preferences(temp.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, preferences, nullptr, temp.filePath("queue.sqlite"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(true);
        QTRY_VERIFY(!PlaybackServiceTestAccess::restoring(playback));
        PlaybackServiceTestAccess::seedPlayerBar(playback);
        const QString first = QStringLiteral("沿着海岸听风吹过");
        const QString last = QStringLiteral("遥远的灯火慢慢亮起来");
        const QJsonArray words{
            QJsonObject{{"text", first}, {"start_ms", 40000}, {"duration_ms", 1500}},
            QJsonObject{{"text", last}, {"start_ms", 42500}, {"duration_ms", 1200}}};
        const QJsonArray lines{QJsonObject{
            {"text", first + last}, {"start_ms", 40000}, {"duration_ms", 5000}, {"words", words}}};
        QVERIFY(playback.lyricText()->replace({{"lines", lines}}, playback.trackId()));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            import EchoMusic.Theme
            PlayerBarLyric {
                width: 100; height: 24
                colors: Theme.colors
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"playback", QVariant::fromValue(&playback)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *ink = root->findChild<QQuickItem *>("playerBarLyricInk");
        QVERIFY(ink);
        auto time = [&] { return ink->property("timeMs").toDouble(); };
        auto scroll = [&] { return ink->property("scrollOffset").toDouble(); };
        QVERIFY(ink->property("overflow").toDouble() > 0);
        playback.lyricText()->setGlobalOffsetMs(-300);
        PlaybackServiceTestAccess::setBarTimeline(playback, 42300, true);
        QVERIFY(root->property("wakeDelay").toDouble() > 0);
        const auto resting = time();
        QVERIFY(qAbs(resting - 42000) < 20);
        const auto position = scroll();
        QTest::qWait(100);
        QCOMPARE(time(), resting);
        QCOMPARE(scroll(), position);
        // No new telemetry. Wake on the next onset and keep moving smoothly.
        QTRY_VERIFY_WITH_TIMEOUT(time() > 42550 && scroll() > position, 1000);
        const auto moving = time();
        QTRY_VERIFY(time() > moving + 30);
        PlaybackServiceTestAccess::setBarTimeline(playback, 44200, true);
        const auto end = time();
        QTest::qWait(100);
        QCOMPARE(time(), end);
        PlaybackServiceTestAccess::setBarTimeline(playback, 41000, true);
        QTRY_VERIFY(time() > 40730 && time() < 41500);
        theme.setMotionEnabled(false);
        QVERIFY(root->property("wakeDelay").toDouble() < 0);
        const auto reduced = time();
        QTest::qWait(80);
        QCOMPARE(time(), reduced);
        QCOMPARE(scroll(), 0.);
    }
    void playerBarGroupsCenter_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("scale");
        QTest::addColumn<int>("fontScale");
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                for (int fontScale : {100, 125})
                    QTest::newRow(
                        qPrintable(QString("%1-%2-font%3").arg(dark).arg(scale).arg(fontScale)))
                        << dark << scale << fontScale;
    }
    void playerBarGroupsCenter()
    {
        QFETCH(bool, dark);
        QFETCH(qreal, scale);
        QFETCH(int, fontScale);
        QTemporaryDir temp;
        SettingsStore preferences(temp.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, preferences, nullptr, temp.filePath("queue.sqlite"));
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        theme.setGlobalFontSizeScale(fontScale);
        RouteController routes;
        ShellController controller(preferences, routes);
        controller.attachPlayback(playback);
        QTRY_VERIFY(!PlaybackServiceTestAccess::restoring(playback));
        PlaybackServiceTestAccess::seedPlayerBar(playback);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            import EchoMusic.Theme
            Window {
                id: host
                required property ShellController controller
                required property RouteController router
                property real uiScale: 1
                width: 1100; height: 160; visible: true
                color: Theme.player
                PlayerBar {
                    objectName: "alignmentPlayerBar"
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width / host.uiScale
                    height: implicitHeight
                    scale: host.uiScale
                    transformOrigin: Item.Left
                    controller: host.controller
                    router: host.router
                    uiScale: host.uiScale
                }
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"controller", QVariant::fromValue(&controller)},
                                                   {"router", QVariant::fromValue(&routes)},
                                                   {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        Test::moveNativePointer(window, {2, 2});
        auto find = [&](const QString &name) { return findVisual(window->contentItem(), name); };
        auto *bar = find("alignmentPlayerBar");
        auto *leading = find("playerbarLeftArea");
        auto *center = find("playerbarCenterArea");
        auto *trailing = find("playerbarRightArea");
        auto *song = find("playerbarSongText");
        auto *title = find("playerbarSongTitle");
        auto *left = find("playerbarLeftActions");
        auto *transport = find("playerbarCenterActions");
        auto *progress = find("playerbarProgressRow");
        QVERIFY(bar && leading && center && trailing && song && title && left && transport &&
                progress);
        auto *edge = find("playerbarEdgeProgress");
        QVERIFY(edge && edge != progress && edge->property("edgeToEdge").toBool());
        for (int width : {500, 1100}) {
            window->setWidth(width);
            auto *active = width == 500 ? edge : progress;
            auto *hidden = width == 500 ? progress : edge;
            QTRY_VERIFY(active->isVisible() && !hidden->isVisible());
            QTRY_COMPARE(active->property("playback").value<PlaybackService *>(), &playback);
            QVERIFY(!hidden->property("playback").value<PlaybackService *>());
            auto *slider = findVisual(active, "playbackSeekSlider");
            QVERIFY(slider);
            QTRY_COMPARE(slider->property("value").toDouble(), playback.positionMs());
        }
        auto centerY = [&](QQuickItem *item) {
            return item->mapToItem(bar, {0, item->height() / 2}).y();
        };
        for (int width : {900, 1400}) {
            window->setWidth(width);
            // Each region is centered as a group, with independent internal rows.
            for (auto *group : {leading, center, trailing}) {
                // Evaluated at failure time: the row layout can drift between
                // the first probe and the wait timeout.
                QVERIFY2(
                    QTest::qWaitFor(
                        [&] {
                            return qAbs(centerY(group) - bar->height() / 2) * scale <=
                                   1. / window->devicePixelRatio() + .01;
                        },
                        5000),
                    qPrintable(QString("group=%1 center=%2 barHalf=%3 gy=%4 row1H=%5 row1IH=%6")
                                   .arg(group->objectName())
                                   .arg(centerY(group))
                                   .arg(bar->height() / 2)
                                   .arg(group->y())
                                   .arg(group->parentItem() ? group->parentItem()->height() : -1)
                                   .arg(group->parentItem() ? group->parentItem()->implicitHeight()
                                                            : -1)));
            }
            QTRY_VERIFY(centerY(transport) > centerY(song) + 2);
            QTRY_VERIFY(centerY(progress) > centerY(left) + 2);
            QTRY_VERIFY(qAbs(transport->mapToItem(center, {0, 0}).y()) < .01);
            QTRY_VERIFY(qAbs(progress->mapToItem(center, {0, progress->height()}).y() -
                             center->height()) < .01);
            QQuickItem *pause = nullptr, *add = nullptr, *pauseVisual = nullptr,
                       *pauseGlyph = nullptr, *addGlyph = nullptr;
            QTRY_VERIFY((pause = find("playerbar-action-play-toggle")) &&
                        (add = find("playerbar-action-favorite")));
            QTRY_VERIFY((pauseVisual = findVisual(pause, "playPausePauseIcon")) &&
                        (pauseGlyph = findVisual(pauseVisual, "iconImage")) &&
                        (addGlyph = findVisual(add, "iconImage")) &&
                        pauseGlyph->property("status").toInt() == 1 &&
                        addGlyph->property("status").toInt() == 1);
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            const auto directory = qEnvironmentVariable("ECHO_PLAYERBAR_ALIGNMENT_CAPTURE_DIR");
            if (!directory.isEmpty()) {
                QVERIFY(QDir().mkpath(directory));
                QVERIFY(image.save(directory + QString("/bar-%1-%2-font%3-%4.png")
                                                   .arg(dark)
                                                   .arg(scale)
                                                   .arg(fontScale)
                                                   .arg(width)));
            }
            const auto titleInk = Test::renderedInkCenter(image, window, title, theme.text());
            const auto iconInk = [&](QQuickItem *glyph, QQuickItem *button) {
                const auto foreground = button->property("visualForeground").value<QColor>();
                const auto background = theme.player();
                qreal alpha = foreground.alphaF();
                for (auto *item = glyph; item && item != bar; item = item->parentItem())
                    alpha *= item->opacity();
                const auto painted = QColor::fromRgbF(
                    foreground.redF() * alpha + background.redF() * (1 - alpha),
                    foreground.greenF() * alpha + background.greenF() * (1 - alpha),
                    foreground.blueF() * alpha + background.blueF() * (1 - alpha));
                return Test::renderedInkCenter(image, window, glyph, painted);
            };
            const auto pauseInk = iconInk(pauseGlyph, pause);
            const auto addInk = iconInk(addGlyph, add);
            QVERIFY2(
                titleInk && pauseInk && addInk,
                qPrintable(
                    QString("ink title=%1 pause=%2 left=%3 background=%4 rendered=%5 foreground=%6")
                        .arg(bool(titleInk))
                        .arg(bool(pauseInk))
                        .arg(bool(addInk))
                        .arg(theme.player().name())
                        .arg(image.pixelColor(0, 0).name())
                        .arg(pause->property("visualForeground")
                                 .value<QColor>()
                                 .name(QColor::HexArgb))));
            // The allowance is one device pixel, independent of application zoom.
            const qreal pixel = qreal(window->width()) / image.width();
            QVERIFY2(qAbs(*titleInk - title->mapToScene({0, title->height() / 2}).y()) <=
                         pixel + .01,
                     qPrintable(QString("title=%1 pause=%2 pixel=%3 width=%4")
                                    .arg(*titleInk)
                                    .arg(*pauseInk)
                                    .arg(pixel)
                                    .arg(width)));
            auto *slider = findVisual(progress, "playbackSeekSlider");
            QVERIFY(slider);
            QVERIFY(qAbs(*pauseInk - transport->mapToScene({0, transport->height() / 2}).y()) <=
                    pixel + .01);
            QVERIFY(qAbs(*addInk - left->mapToScene({0, left->height() / 2}).y()) <= pixel + .01);
            QVERIFY(qAbs(slider->mapToScene({0, slider->height() / 2}).y() -
                         progress->mapToScene({0, progress->height() / 2}).y()) <= pixel + .01);
        }
        // Only the metadata row changes. Preserve the action strip and all
        // album/artist controls while the clock is projected on the same line.
        const auto actionsRect = left->mapRectToScene(left->boundingRect());
        const QString lyric = QStringLiteral("沿着海岸听风吹过 遥远的灯火慢慢亮起来");
        const QJsonArray lines{
            QJsonObject{
                {"text", lyric},
                {"start_ms", 40000},
                {"duration_ms", 4000},
                {"words", QJsonArray{QJsonObject{
                              {"text", lyric}, {"start_ms", 40000}, {"duration_ms", 4000}}}}},
            QJsonObject{{"text", "远方传来歌声"},
                        {"start_ms", 49000},
                        {"duration_ms", 3000},
                        {"words", QJsonArray{}}}};
        QVERIFY(playback.lyricText()->replace({{"lines", lines}}, playback.trackId()));
        QVERIFY(!find("playerBarLyricInk"));
        theme.setMotionEnabled(true);
        playback.lyricText()->setPlayerBarLyrics(true);
        QPointer<QQuickItem> ink;
        QTRY_VERIFY((ink = find("playerBarLyricInk")) &&
                    (ink->isVisible() || find("playerBarLyricPlain")));
        QCOMPARE(ink->property("text").toString(), lyric);
        const auto firstTime = ink->property("timeMs").toDouble();
        QTRY_VERIFY(ink->property("timeMs").toDouble() > firstTime + 30);
        QCOMPARE(left->mapRectToScene(left->boundingRect()), actionsRect);
        if (const auto dir = qEnvironmentVariable("ECHO_PLAYERBAR_ALIGNMENT_CAPTURE_DIR");
            !dir.isEmpty())
            QVERIFY(window->grabWindow().save(
                dir + QString("/lyric-%1-%2-font%3.png").arg(dark).arg(scale).arg(fontScale)));
        PlaybackServiceTestAccess::setBarTimeline(playback, 43800, true);
        QTRY_VERIFY(ink->property("scrollOffset").toDouble() > 0);
        Test::moveNativePointer(window, song->mapToScene({15, 10}).toPoint());
        QTRY_VERIFY(ink.isNull());
        QVERIFY(!song->property("showingLyric").toBool());
        Test::moveNativePointer(window, {2, 2});
        QTRY_VERIFY((ink = find("playerBarLyricInk")));
        PlaybackServiceTestAccess::setBarTimeline(playback, 46000, true);
        QTRY_VERIFY(!song->property("showingLyric").toBool());
        PlaybackServiceTestAccess::setBarTimeline(playback, 50000, true);
        QTRY_COMPARE(ink->property("text").toString(), QStringLiteral("远方传来歌声"));
        PlaybackServiceTestAccess::setBarTimeline(playback, 42000, false);
        QTRY_VERIFY(ink.isNull());
        theme.setMotionEnabled(false);
        PlaybackServiceTestAccess::setBarTimeline(playback, 42000, true);
        QTRY_VERIFY((ink = find("playerBarLyricInk")));
        QCOMPARE(ink->property("playedColor"), ink->property("unplayedColor"));
        bar->setProperty("lyricStyle", true);
        QTRY_VERIFY(ink.isNull());
        QTRY_COMPARE(song->y(), 4.);
        QTRY_COMPARE(left->y(), 28.);
        QTRY_COMPARE(transport->y(), 0.);
        QVERIFY(!progress->isVisible());
        QVERIFY(!progress->property("playback").value<PlaybackService *>());
        QCOMPARE(edge->property("playback").value<PlaybackService *>(), &playback);
        QVERIFY(routes.registerPage({"artist-detail", "/main/artist/:id",
                                     QUrl("qrc:/qt/qml/EchoMusic/ShellTests/ProbePage.qml")}));
        QSignalSpy metadataOpened(bar, SIGNAL(metadataPageOpened()));
        PlaybackServiceTestAccess::seedLongArtists(playback);
        song->setWidth(180);
        Test::FrameSpy artistFrames(window);
        window->update();
        QTRY_VERIFY(!artistFrames.isEmpty());
        auto *artistLinks = findVisual(song, "playerbarArtistLinks");
        auto *artistOverflow = findVisual(artistLinks, "artistOverflowButton");
        QVERIFY(artistOverflow && artistOverflow->isVisible());
        artistOverflow->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Space);
        QObject *artistMenu = nullptr;
        QTRY_VERIFY((artistMenu = song->findChild<QObject *>("artistOverflowMenu")));
        QTRY_VERIFY(artistMenu->property("opened").toBool());
        auto *artistEntry =
            qobject_cast<QQuickItem *>(artistMenu->findChild<QObject *>("artistOverflowEntry-1"));
        QVERIFY(artistEntry && artistEntry->isEnabled());
        artistEntry->forceActiveFocus(Qt::TabFocusReason);
        QPointer<QObject> retiredArtistMenu = artistMenu;
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(metadataOpened.size(), 1);
        QVERIFY(routes.current());
        QCOMPARE(routes.current()->name(), QString("artist-detail"));
        QCOMPARE(routes.current()->resourceId(), QString("177130"));
        QTRY_VERIFY(retiredArtistMenu.isNull());
        QCOMPARE(warnings.size(), 0);
        playback.shutdown();
        controller.shutdown();
    }
    void productionTitlebarPinningTasksAndVirtualization()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore preferences(temp.filePath("settings.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        shell.setMotionEnabled(false);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi{api};
        SearchModel search(api);
        RouteController routes;
        SearchRouteCoordinator searchRoutes(search, routes, false);
        ShellController controller(preferences, routes);
        routes.navigate("search");
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&controller)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"router", QVariant::fromValue(&routes)},
             {"windowService", QVariant::fromValue(&windows)},
             {"searchService", QVariant::fromValue(&search)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1150, 750);
        QVERIFY(Test::prepareNativeInput(window));
        auto item = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        auto click = [&](QQuickItem *target) {
            QVERIFY(Test::prepareNativeInput(window));
            // Popup.opened/property changes precede layout polish. Derive input
            // coordinates only after the production window renders that state.
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            QTest::mouseClick(
                window, Qt::LeftButton, Qt::NoModifier,
                target->mapToScene({target->width() / 2, target->height() / 2}).toPoint());
        };
        const auto capture = [&](const QString &name) {
            const auto directory = qEnvironmentVariable("ECHO_SHELL_CAPTURE_DIR");
            if (directory.isEmpty())
                return;
            QVERIFY(Test::prepareNativeInput(window));
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(QDir().mkpath(directory));
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(directory + "/" + name + ".png"));
        };
        QTRY_VERIFY(item("playerbarProgressRow"));
        auto *playerBar = item("playerbar");
        auto *playerCenter = item("playerbarCenterArea");
        auto *progressRow = item("playerbarProgressRow");
        QVERIFY(playerBar && playerCenter && progressRow);
        // Check the production geometry, including the unequal implicit size
        // policies of a nested RowLayout and a plain Item on the two sides.
        for (const int width : {900, 1150, 1600}) {
            window->resize(width, 750);
            QTRY_VERIFY(
                qAbs(playerCenter->mapToItem(playerBar, {playerCenter->width() / 2, 0}).x() -
                     playerBar->width() / 2) < 0.6);
            QTRY_VERIFY(progressRow->width() >= qMin(playerCenter->width(), 480.0) - 8.5);
            QTRY_VERIFY(qAbs(progressRow->mapToItem(playerBar, {progressRow->width() / 2, 0}).x() -
                             playerBar->width() / 2) < 0.6);
        }
        window->resize(1150, 750);
        QQuickItem *playButton = nullptr, *playGlyph = nullptr;
        QTRY_VERIFY((playButton = item("playerbar-action-play-toggle")));
        QTRY_VERIFY((playGlyph = findVisual(playButton, "iconImage")));
        QTRY_COMPARE(playGlyph->property("status").toInt(), 1); // Asynchronous image is Ready.
        capture("playerbar-centered");
        auto *more = item("titlebarMoreAction");
        QVERIFY(more);
        auto *toolbar = findVisual(window->contentItem(), "titlebarToolbar");
        QVERIFY(toolbar);
        QTRY_COMPARE(toolbar->property("count").toInt(), 2);
        QQuickItem *taskIcon = nullptr;
        QTRY_VERIFY((taskIcon = item("shellDragPointer-host/tasks")));
        Test::moveNativePointer(
            window,
            taskIcon->mapToScene({taskIcon->width() / 2, taskIcon->height() / 2}).toPoint());
        QTRY_COMPARE(taskIcon->property("cursorShape").toInt(), int(Qt::ArrowCursor));
        QTRY_COMPARE(window->cursor().shape(), Qt::ArrowCursor);
        QQuickItem *taskButton = item("titlebar-action-tasks");
        QVERIFY(taskButton);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QTRY_VERIFY(taskButton->property("hovered").toBool());
            QTRY_COMPARE(taskButton->property("foreground").value<QColor>(), theme.text());
            QVERIFY(taskButton->property("foreground").value<QColor>() != theme.accentText());
        }
        // Reordering starts even in the button padding, without a business
        // activation or native caption move; native button clicks still work.
        QQuickItem *recognizeButton = item("titlebar-action-recognize");
        QVERIFY(recognizeButton);
        QQuickItem *taskHandle = findVisual(taskButton, "shellDragHandle-host/tasks");
        QVERIFY(taskHandle);
        QSignalSpy taskClicks(taskButton, SIGNAL(clicked()));
        auto *caption = item("titlebarWindowDragArea");
        QVERIFY(caption);
        QSignalSpy captionMoves(caption, SIGNAL(moveRequested()));
        auto *titlebar = item("shellTitleBar");
        QVERIFY(titlebar);
        // Include the padding above/below controls: it used to fall through to
        // the entire-bar caption even when the icon itself was protected.
        for (auto *target : {taskButton, recognizeButton, item("titlebarBackAction"), more}) {
            QVERIFY(target);
            for (const qreal y : {1.0, titlebar->height() - 1}) {
                const auto center = target->mapToItem(titlebar, target->boundingRect().center());
                const auto start = titlebar->mapToScene({center.x(), y}).toPoint();
                QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
                QTest::mouseMove(window, start + QPoint(24, 0));
                QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(24, 0));
                QCOMPARE(captionMoves.size(), 0);
            }
        }
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa") {
            auto *guard = item("titlebarInputGuard");
            QVERIFY(guard);
            QSignalSpy nativePresses(guard, SIGNAL(pressedChanged()));
            QVERIFY(nativePresses.isValid());
            for (const qreal y : {1.0, titlebar->height() - 1}) {
                const auto center =
                    taskButton->mapToItem(titlebar, taskButton->boundingRect().center());
                const auto start = titlebar->mapToScene({center.x(), y}).toPoint();
                const auto original = window->position();
                const auto delivered = nativePresses.size();
                Test::postNativeLeftMouse(window, start, QEvent::MouseButtonPress);
                Test::postNativeLeftMouse(window, start + QPoint(24, 0), QEvent::MouseMove);
                Test::postNativeLeftMouse(window, start + QPoint(24, 0),
                                          QEvent::MouseButtonRelease);
                QTRY_VERIFY(nativePresses.size() >= delivered + 2);
                QCOMPARE(window->position(), original);
                QCOMPARE(captionMoves.size(), 0);
            }
        }
#endif
        for (const bool motion : {true, false}) {
            theme.setMotionEnabled(motion);
            shell.setMotionEnabled(motion);
            for (const bool zoomed : {false, true}) {
                shell.resetZoom();
                if (zoomed)
                    for (int step = 0; step < 5; ++step)
                        shell.zoomIn();
                // At 1.25 the zoom-scaled sidebar and window actions consume a
                // 1150-wide window's whole toolbar budget, and production moves
                // every action into More (capacity 0) - its own contract, not a
                // bug. The zoomed leg verifies the DRAG gesture under zoom, so
                // give the toolbar room to keep its actions first.
                window->resize(zoomed ? 1400 : 1150, 750);
                QVERIFY(Test::prepareNativeInput(window));
                QTest::qWait(250);
                // The zoom changes the shell scale, and the toolbar pools the
                // delegates that no longer fit. Pooling hides the instance
                // without destroying it, so re-resolving by objectName restores
                // the live instance before every gesture; pressing the stale
                // coordinates of a pooled button would hit empty caption area.
                taskButton = findVisual(window->contentItem(), "titlebar-action-tasks");
                recognizeButton = findVisual(window->contentItem(), "titlebar-action-recognize");
                QVERIFY(taskButton && recognizeButton);
                taskHandle = findVisual(taskButton, "shellDragHandle-host/tasks");
                QVERIFY(taskHandle);
                const auto buttonsReady = [&] {
                    return taskButton->isVisible() && recognizeButton->isVisible();
                };
                QVERIFY2(QTest::qWaitFor(buttonsReady, 5000),
                         qPrintable(
                             QString("zoom=%1 pending=%2 windowW=%3 pooled=%4 visible=%5 x=%6 y=%7")
                                 .arg(shell.uiScale())
                                 .arg(root->property("startupPending").toBool())
                                 .arg(window->width())
                                 .arg(taskButton->property("pooled").toBool())
                                 .arg(taskButton->isVisible())
                                 .arg(taskButton->x())
                                 .arg(taskButton->y())));
                for (const bool before : {true, false}) {
                    const auto oldX = taskButton->x();
                    const auto savedOrder = preferences.value("shell/titlebar/order");
                    const auto normalPosition = window->position();
                    const auto start =
                        taskButton->mapToScene({2, taskButton->height() / 2}).toPoint();
                    const auto destination =
                        recognizeButton
                            ->mapToScene({recognizeButton->width() * (before ? 0.25 : 0.75),
                                          recognizeButton->height() / 2})
                            .toPoint();
                    Test::moveNativePointer(window, start);
                    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
                    const auto pressChild = window->contentItem()->childAt(start.x(), start.y());
                    QVERIFY2(
                        taskButton->property("pressed").toBool(),
                        qPrintable(QString("hovered=%1 enabled=%2 pooled=%3 childAt=%4")
                                       .arg(taskButton->property("hovered").toBool())
                                       .arg(taskButton->isEnabled())
                                       .arg(taskButton->property("pooled").toBool())
                                       .arg(pressChild ? pressChild->objectName() : QString())));
                    QTest::mouseMove(window, start + QPoint(0, 8));
                    QTest::mouseMove(window, destination);
                    QTRY_VERIFY(taskHandle->property("dragging").toBool());
                    // Verify the actual exchange while the mouse is still down,
                    // rather than mistaking a post-release transition for preview.
                    QTest::qWait(45);
                    if (motion) {
                        const auto duringX = taskButton->x();
                        QVERIFY2(before ? duringX < oldX && duringX > 0
                                        : duringX > oldX && duringX < 38,
                                 qPrintable(QString("held preview before=%1 old=%2 during=%3")
                                                .arg(before)
                                                .arg(oldX)
                                                .arg(duringX)));
                    }
                    // The zoom transitions churn toolbar capacity, which can
                    // leave a pooled handle's invisible ghost behind; pick the
                    // LIVE drag ghost, not the first name match.
                    auto *ghost = findVisibleVisual(window->contentItem(), "host/tasks");
                    QVERIFY2(ghost && ghost->isVisible(),
                             qPrintable(QString("motion=%1 zoomed=%2 before=%3 resourceActive=%4 "
                                                "armed=%5 dragging=%6")
                                            .arg(motion)
                                            .arg(zoomed)
                                            .arg(before)
                                            .arg(taskHandle->property("resourceActive").toBool())
                                            .arg(taskHandle->property("gestureArmed").toBool())
                                            .arg(taskHandle->property("dragging").toBool())));
                    QVERIFY(QLineF(ghost->mapToScene(ghost->boundingRect().center()), destination)
                                .length() < 2);
                    QCOMPARE(preferences.value("shell/titlebar/order"), savedOrder);
                    QCOMPARE(captionMoves.size(), 0);
                    QVERIFY(!taskButton->property("pressed").toBool());
                    QCOMPARE(window->position(), normalPosition);
                    capture(
                        QString("titlebar-held-swap-%1-%2-%3").arg(motion).arg(zoomed).arg(before));
                    QTRY_COMPARE(taskButton->x(), before ? 0.0 : 38.0);
                    QCOMPARE(preferences.value("shell/titlebar/order"), savedOrder);
                    // Keeping the pointer still after the source moves must not
                    // cause the preview to oscillate back under its own handler.
                    QTest::qWait(80);
                    QCOMPARE(taskButton->x(), before ? 0.0 : 38.0);
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, destination);
                    QTRY_VERIFY(!taskHandle->property("dragging").toBool());
                    QTRY_VERIFY(preferences.value("shell/titlebar/order") != savedOrder);
                    QCOMPARE(taskClicks.count(), 0);
                    QTRY_COMPARE(taskButton->x(), before ? 0.0 : 38.0);
                    QTest::qWait(50); // Settle the displaced peer before the reverse gesture.
                    QVERIFY(!window->mouseGrabberItem());
                }
            }
        }
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa")
            qInfo() << "Native input policy" << Test::nativeWindowInputPolicy(window);
        if (QGuiApplication::platformName() == "cocoa")
            QVERIFY(!Test::nativeWindowInputPolicy(window).value("movable").toBool());
#endif
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa") {
            qInfo() << "System mouse posting" << Test::systemMousePostingAvailable();
            if (Test::systemMousePostingAvailable()) {
                theme.setMotionEnabled(true);
                shell.resetZoom();
                QTest::qWait(200);
                for (int round = 0; round < 40; ++round) {
                    const auto original = window->position();
                    const auto start =
                        taskButton
                            ->mapToGlobal({round % 3 == 0   ? 2.0
                                           : round % 3 == 1 ? taskButton->width() / 2
                                                            : taskButton->width() - 2,
                                           taskButton->height() / 2})
                            .toPoint();
                    const auto end = toolbar
                                         ->mapToGlobal({round % 2 ? toolbar->width() - 12 : 8.0,
                                                        toolbar->height() / 2})
                                         .toPoint();
                    QCursor::setPos(start);
                    std::atomic_bool done = false;
                    std::thread native([&] {
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        Test::postSystemLeftMouse(start, QEvent::MouseButtonPress);
                        std::this_thread::sleep_for(std::chrono::milliseconds(25));
                        Test::postSystemLeftMouse(start + QPoint(0, 8), QEvent::MouseMove);
                        for (int step = 1; step <= 4; ++step) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(15));
                            Test::postSystemLeftMouse(start + (end - start) * step / 4,
                                                      QEvent::MouseMove);
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(15));
                        Test::postSystemLeftMouse(end, QEvent::MouseButtonRelease);
                        done = true;
                    });
                    const auto join = qScopeGuard([&] { native.join(); });
                    QTRY_VERIFY(done.load());
                    QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
                    QCOMPARE(window->position(), original);
                    QCOMPARE(captionMoves.size(), 0);
                    QCOMPARE(taskClicks.size(), 0);
                    QVERIFY(!Test::nativeWindowInputPolicy(window).value("movable").toBool());
                    QVERIFY(!taskHandle->property("dragging").toBool());
                }
                QVERIFY(Test::prepareNativeInput(window));
                QVERIFY(Test::settleNativeItem(caption));
                QTRY_VERIFY(!window->mouseGrabberItem());
                Test::moveNativePointer(
                    window, caption->mapToScene(caption->boundingRect().center()).toPoint());
                QVERIFY(Test::nativeWindowInputPolicy(window).value("underCursor").toBool());
                QSignalSpy nativeCaptionPresses(caption, SIGNAL(pressedChanged()));
                const auto original = window->position();
                const auto start = caption->mapToGlobal(caption->boundingRect().center()).toPoint();
                const auto end = start + QPoint(30, 20);
                std::atomic_bool done = false;
                std::thread native([&] {
                    Test::postSystemLeftMouse(start, QEvent::MouseButtonPress);
                    std::this_thread::sleep_for(std::chrono::milliseconds(40));
                    for (int step = 1; step <= 6; ++step) {
                        Test::postSystemLeftMouse(start + (end - start) * step / 6,
                                                  QEvent::MouseMove);
                        std::this_thread::sleep_for(std::chrono::milliseconds(25));
                    }
                    Test::postSystemLeftMouse(end, QEvent::MouseButtonRelease);
                    done = true;
                });
                const auto join = qScopeGuard([&] { native.join(); });
                QTRY_VERIFY(done.load());
                QVERIFY2(nativeCaptionPresses.size() >= 2,
                         "The system caption drag must deliver its native press and release");
                QTRY_VERIFY(window->position() != original);
                QTRY_COMPARE(captionMoves.size(), 1);
                QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
                QVERIFY(!Test::nativeWindowInputPolicy(window).value("movable").toBool());
                QVERIFY(!windows.startSystemMove()); // No held native left button.
                QVERIFY(!Test::nativeWindowInputPolicy(window).value("movable").toBool());
                window->setPosition(original);
                captionMoves.clear();
            }
        }
#endif
        // A second drag can begin before the previous animation and queued
        // commit finish. Do not settle the view between these gestures. The
        // stress runs at the baseline geometry: at 1.25 the toolbar budget of
        // a 1150-wide window drops to zero and production pools every action,
        // which is the covered virtualization contract, not a drag target.
        theme.setMotionEnabled(true);
        shell.resetZoom();
        window->resize(1150, 750);
        QVERIFY(Test::prepareNativeInput(window));
        for (int round = 0; round < 80; ++round) {
            const auto rect = taskButton->mapRectToItem(toolbar, taskButton->boundingRect());
            QVERIFY2(rect.left() >= -0.5 && rect.right() <= toolbar->width() + 0.5,
                     qPrintable(QString("round=%1 rect=%2,%3 contentX=%4 captionX=%5")
                                    .arg(round)
                                    .arg(rect.left())
                                    .arg(rect.right())
                                    .arg(toolbar->property("contentX").toReal())
                                    .arg(caption->x())));
            // The stress presses while the previous commit still animates, so
            // the button may slide away between mapToScene and delivery. Retry
            // with fresh coordinates; a miss releases on the spot (a bare
            // caption click moves nothing) instead of dragging the wrong item.
            QPoint start;
            for (int attempt = 0; attempt < 5; ++attempt) {
                start = taskButton
                            ->mapToScene({round % 3 == 0   ? 2.0
                                          : round % 3 == 1 ? taskButton->width() / 2
                                                           : taskButton->width() - 2,
                                          taskButton->height() / 2})
                            .toPoint();
                QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
                if (taskButton->property("pressed").toBool())
                    break;
                QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start);
                QTest::qWait(30);
            }
            QVERIFY2(taskButton->property("pressed").toBool(),
                     qPrintable(QString("re-press round=%1 start=%2,%3")
                                    .arg(round)
                                    .arg(start.x())
                                    .arg(start.y())));
            const auto end =
                toolbar
                    ->mapToScene({round % 2 ? toolbar->width() - 12 : 8.0, toolbar->height() / 2})
                    .toPoint();
            QTest::mouseMove(window, start + QPoint(0, 8));
            QTest::mouseMove(window, end);
            QVERIFY2(taskHandle->property("dragging").toBool(),
                     qPrintable(QString("re-drag round=%1").arg(round)));
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
            QCOMPARE(captionMoves.size(), 0);
            QVERIFY(!window->mouseGrabberItem());
            if (round % 4)
                QTest::qWait(round % 4 == 1 ? 1 : round % 4 == 2 ? 16 : 45);
        }
        QTest::qWait(250);
        controller.titlebarActions()->moveAfter("host/tasks", "host/recognize",
                                                ShellActionModel::Toolbar);
        QVERIFY(QMetaObject::invokeMethod(toolbar, "positionViewAtBeginning"));
        QTest::qWait(250);
        const auto visualTaskX = [&] { return taskButton->mapToItem(toolbar, QPointF{}).x(); };
        QTRY_COMPARE(visualTaskX(), 38.0);
        shell.resetZoom();
        // Back to the baseline window: the following legs pin, cancel and
        // shift against the production default geometry.
        window->resize(1150, 750);
        QVERIFY(Test::prepareNativeInput(window));
        // resetZoom() changes toolbar capacity and may pool delegates; resolve
        // the live instances again before the cancel/pin/shift legs.
        QTRY_VERIFY(
            (taskButton = findVisibleVisual(window->contentItem(), "titlebar-action-tasks")));
        QTRY_VERIFY((recognizeButton =
                         findVisibleVisual(window->contentItem(), "titlebar-action-recognize")));
        QTRY_VERIFY((taskHandle = findVisual(taskButton, "shellDragHandle-host/tasks")));
        // Cancelling a held preview restores the view without saving anything.
        const auto beforeCancel = preferences.value("shell/titlebar/order");
        const auto cancelStart = taskButton->mapToScene({2, taskButton->height() / 2}).toPoint();
        const auto cancelEnd =
            recognizeButton->mapToScene({8, recognizeButton->height() / 2}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, cancelStart);
        QTest::mouseMove(window, cancelStart + QPoint(0, 8));
        QTest::mouseMove(window, cancelEnd);
        QTRY_VERIFY(taskHandle->property("dragging").toBool());
        QTRY_COMPARE(visualTaskX(), 0.0);
        window->hide();
        QTRY_VERIFY(!taskHandle->property("dragging").toBool());
        QCOMPARE(preferences.value("shell/titlebar/order"), beforeCancel);
        QTRY_COMPARE(visualTaskX(), 38.0);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, cancelEnd);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        // Hiding or disabling motion settles a transition already in flight.
        theme.setMotionEnabled(true);
        QVERIFY(
            controller.titlebarActions()->shiftAction("host/tasks", -1, ShellActionModel::Toolbar));
        QTest::qWait(45);
        window->hide();
        QTRY_COMPARE(visualTaskX(), 0.0);
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(
            controller.titlebarActions()->shiftAction("host/tasks", 1, ShellActionModel::Toolbar));
        QTest::qWait(40);
        theme.setMotionEnabled(false);
        QTRY_COMPARE(visualTaskX(), 38.0);
        shell.setMotionEnabled(false);
        theme.setMotionEnabled(true);
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa")
            QVERIFY(!Test::nativeWindowInputPolicy(window).value("movable").toBool());
#endif
        click(more);
        QPointer<QObject> menu = root->findChild<QObject *>("titlebarMorePopup");
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("width").toReal(), 280.0);
        auto *list = item("titlebarMoreList");
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 6);
        auto *pin = item("titlebarPin-host/tasks");
        QVERIFY(pin);
        // Real popup text must align with the drag icon's center after font
        // fallback; checking the Label rectangle alone missed this regression.
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const bool zoomed : {false, true}) {
                shell.resetZoom();
                if (zoomed)
                    for (int step = 0; step < 5; ++step)
                        shell.zoomIn();
                QTest::qWait(100);
                auto *label = item("titlebarMoreLabel-host/tasks");
                auto *action = item("titlebarMenuAction-host/tasks");
                QVERIFY(label && action);
                auto *box = label->property("textBox").value<QQuickItem *>();
                auto *handle =
                    findVisual(action->parentItem()->parentItem(), "shellDragHandle-host/tasks");
                QVERIFY(box && handle);
                const auto image = window->grabWindow();
                QVERIFY(!image.isNull());
                const auto ratio = image.width() / qreal(window->width());
                const auto rect =
                    box->mapRectToScene(QRectF(0, -2, box->width(), box->height() + 4));
                const auto pixels = QRectF(rect.topLeft() * ratio, rect.size() * ratio)
                                        .toAlignedRect()
                                        .intersected(image.rect());
                const auto foreground = label->property("color").value<QColor>();
                int top = image.height(), bottom = -1;
                for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                    for (int x = pixels.left(); x <= pixels.right(); ++x) {
                        const auto pixel = image.pixelColor(x, y);
                        if (qAbs(pixel.red() - foreground.red()) +
                                qAbs(pixel.green() - foreground.green()) +
                                qAbs(pixel.blue() - foreground.blue()) <
                            80) {
                            top = std::min(top, y);
                            bottom = std::max(bottom, y);
                        }
                    }
                QVERIFY(bottom >= top);
                const auto center = handle->mapToScene(QPointF(0, handle->height() / 2)).y();
                QVERIFY(qAbs((top + bottom + 1) / (2 * ratio) - center) <= shell.uiScale());
                capture(QString("titlebar-more-aligned-%1-%2").arg(int(mode)).arg(shell.uiScale()));
                QPointer<QQuickItem> keptPin(pin), keptAction(action);
                const auto height = menu->property("height").toReal();
                for (int i = 0; i < 10; ++i) {
                    const auto glyph = pin->property("glyph").toString();
                    click(pin);
                    QVERIFY(keptPin && keptAction);
                    QCOMPARE(item("titlebarPin-host/tasks"), keptPin.data());
                    QCOMPARE(pin->property("glyph").toString(),
                             glyph == "pin" ? QString("pinned") : QString("pin"));
                    QVERIFY(menu && menu->property("opened").toBool());
                    QCOMPARE(menu->property("height").toReal(), height);
                }
                action->forceActiveFocus(Qt::TabFocusReason);
                QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
                QTest::qWait(20);
                QVERIFY(keptAction && keptPin);
                QTest::keyClick(window, Qt::Key_Up, Qt::AltModifier);
                QTest::qWait(20);
                QVERIFY(keptAction && keptPin);
            }
        }
        shell.resetZoom();
        capture("titlebar-more");
        click(pin); // Unpin the command; it remains accessible in More.
        QTRY_COMPARE(toolbar->property("count").toInt(), 1);
        auto *taskCommand = item("titlebarMenuAction-host/tasks");
        QVERIFY(taskCommand);
        click(taskCommand);
        QPointer<QObject> taskDialog = root->findChild<QObject *>("taskCenterDialog");
        QVERIFY(taskDialog);
        QTRY_VERIFY((taskDialog = root->findChild<QObject *>("taskCenterDialog")));
        QTRY_VERIFY(taskDialog->property("opened").toBool());
        auto *taskClose = item("taskCenterClose");
        QVERIFY(taskClose);
        QTRY_COMPARE(taskClose->size(), QSizeF(32, 32));
        const auto taskScale = taskDialog->property("uiScale").toReal();
        QTRY_VERIFY(qAbs(taskClose->mapToScene(QPointF(32, 0)).x() -
                         (taskDialog->property("x").toReal() +
                          (taskDialog->property("width").toReal() - 24) * taskScale)) < 0.5);
        QTRY_VERIFY(menu.isNull());
        auto *empty = item("taskCenterEmpty");
        QVERIFY(empty);
        QVERIFY(empty->isVisible());
        auto *emptyTitle = findVisual(empty, "taskCenterEmptyTitle");
        QVERIFY(emptyTitle);
        QCOMPARE(emptyTitle->property("text").toString(), QString("暂无任务"));
        capture("task-center-empty");
        // Native focus may change while asynchronous popup transitions complete.
        QVERIFY(Test::prepareNativeInput(window));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(taskDialog.isNull());
        click(more);
        QTRY_VERIFY((menu = root->findChild<QObject *>("titlebarMorePopup")));
        QTRY_VERIFY(menu->property("opened").toBool());
        list = item("titlebarMoreList");
        QVERIFY(list);
        auto *reset = item("restoreTitlebarLayout");
        QVERIFY(reset);
        QPointer<QQuickItem> resetPin = item("titlebarPin-host/tasks");
        click(reset);
        QVERIFY(resetPin);
        QCOMPARE(item("titlebarPin-host/tasks"), resetPin.data());
        QTRY_COMPARE(toolbar->property("count").toInt(), 2);
        // Ancestor geometry changes update the same open popup, without a guessed offset.
        shell.zoomIn();
        shell.toggleSidebar();
        QTRY_VERIFY(qAbs(menu->property("scale").toReal() - shell.uiScale()) < 0.001);
        auto *menuContent = menu->property("contentItem").value<QQuickItem *>();
        QVERIFY(menuContent);
        QTRY_VERIFY2(qAbs(menuContent->mapToScene({menuContent->width(), 0}).x() +
                          8 * shell.uiScale() - more->mapToScene({more->width(), 0}).x()) < 2,
                     "Popup must follow the moving trigger through zoom/collapse");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(menu.isNull());
        shell.resetZoom();
        shell.toggleSidebar();
        QObject playerProvider;
        int qualityCalls = 0;
        const auto quality = controller.bindPlayerAction(playerProvider, ShellController::Quality,
                                                         [&] { ++qualityCalls; });
        QVERIFY(controller.playerbarActions()->setState(quality, true, true, false, "HD"));
        auto *playerMore = item("playerbarMoreAction");
        QVERIFY(playerMore);
        click(playerMore);
        QPointer<QObject> playerMenu = root->findChild<QObject *>("playerbarMorePopup");
        QVERIFY(playerMenu);
        QTRY_VERIFY(playerMenu->property("opened").toBool());
        auto *edit = item("editPlayerbarLayout");
        QVERIFY(edit);
        click(edit);
        QTRY_VERIFY(playerMenu->property("editing").toBool());
        QTRY_COMPARE(playerMenu->property("width").toReal(), 860.0);
        auto *rightZone = item("playerLayoutZone-3"), *moreZone = item("playerLayoutZone-4");
        QVERIFY(rightZone && moreZone);
        QTRY_COMPARE(rightZone->property("count").toInt(),
                     4); // Saved placement includes an overflowing Queue.
        // AB loop, accompaniment, wallpaper and cast are enabled in More by default.
        // Windows also registers the taskbar lyrics action.
#ifdef Q_OS_WIN
        constexpr int moreCount = 5;
#else
        constexpr int moreCount = 4;
#endif
        QTRY_COMPARE(moreZone->property("count").toInt(), moreCount);
        capture("playerbar-editor");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const bool zoomed : {false, true}) {
                theme.setMode(mode);
                shell.resetZoom();
                if (zoomed)
                    for (int step = 0; step < 5; ++step)
                        shell.zoomIn();
                QTest::qWait(100);
                QPointer<QQuickItem> keptBadge = item("playerBadgePreference-host/quality");
                QPointer<QQuickItem> keptPlay = item("playerLayoutChip-host/play-toggle");
                QVERIFY(keptBadge && keptPlay);
                const auto height = playerMenu->property("height").toReal();
                for (int i = 0; i < 10; ++i) {
                    const auto before =
                        keptBadge->parentItem()->parentItem()->property("badgePreferred").toBool();
                    click(keptBadge);
                    QVERIFY(keptBadge && keptPlay);
                    QCOMPARE(preferences.value("shell/playerbar/badges")
                                 .toMap()
                                 .value("host/quality")
                                 .toBool(),
                             !before);
                    QVERIFY(playerMenu && playerMenu->property("opened").toBool());
                    QCOMPARE(playerMenu->property("height").toReal(), height);
                }
                keptPlay->forceActiveFocus(Qt::TabFocusReason);
                QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
                QTest::qWait(20);
                QVERIFY(keptPlay && keptBadge);
                QTest::keyClick(window, Qt::Key_Up, Qt::AltModifier);
                QTest::qWait(20);
                QVERIFY(keptPlay && keptBadge);
                auto *restore = item("restorePlayerbarLayout");
                QVERIFY(restore);
                click(restore);
                QVERIFY(keptPlay && keptBadge);
                QCOMPARE(item("playerLayoutChip-host/play-toggle"), keptPlay.data());
            }
        shell.resetZoom();
        QTRY_COMPARE(playerMenu->property("width").toReal(), 860.0);
        QTRY_COMPARE(playerMenu->property("scale").toReal(), 1.);
        auto *qualityChip = item("playerLayoutChip-host/quality");
        QVERIFY(qualityChip);
        Test::FrameSpy editorFrames(window);
        window->update();
        QTRY_VERIFY(!editorFrames.isEmpty());
        QVERIFY(Test::settleNativeItem(qualityChip));
        QVERIFY(Test::settleNativeItem(moreZone));
        const auto dragStart = qualityChip->mapToScene({2, 17}).toPoint();
        const auto dragEnd = moreZone->mapToScene({5, 47}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragStart);
        QTest::mouseMove(window, dragStart + QPoint(10, 0), 20);
        QTest::mouseMove(window, dragStart + QPoint(20, 0), 20);
        QTRY_VERIFY(item("host/quality")); // Real Drag source is active before crossing zones.
        // The ghost must escape the per-zone ListView/ScrollView clips while the
        // pointer travels between targets; only the drop used to be visible.
        auto *dragGhost = item("host/quality");
        QVERIFY(dragGhost && dragGhost->isVisible());
        QCOMPARE(dragGhost->parentItem(), item("playerLayoutBoard"));
        QTest::mouseMove(window, dragEnd, 40);
        QVERIFY(dragGhost->isVisible());
        QTRY_VERIFY(item("playerLayoutGap-4") && item("playerLayoutGap-4")->isVisible());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragEnd);
        QTRY_COMPARE(moreZone->property("count").toInt(), moreCount + 1);
        QTRY_COMPARE(rightZone->property("count").toInt(), 3);
        // The departing Right view may pool its old quality delegate. Select
        // the actual destination's control rather than that retained QObject.
        QQuickItem *badge = nullptr;
        QTRY_VERIFY((badge = findVisibleVisual(moreZone, "playerBadgePreference-host/quality")));
        auto *checkBox = badge->property("contentItem").value<QQuickItem *>();
        QVERIFY(checkBox);
        QTRY_COMPARE(checkBox->size(), QSizeF(14, 14));
        // Native row insertion publishes count before its new delegate polishes.
        QTRY_VERIFY(badge->mapToItem(moreZone, {0, 0}).y() >= 0);
        QTRY_VERIFY(badge->mapToItem(moreZone, {0, badge->height()}).y() <= moreZone->height());
        capture("playerbar-editor-moved");
        click(badge);
        QVERIFY(
            !preferences.value("shell/playerbar/badges").toMap().value("host/quality").toBool());
        auto *back = item("returnPlayerbarFunctions");
        QVERIFY(back);
        click(back);
        QTRY_VERIFY(!playerMenu->property("editing").toBool());
        // Returning from the editor switches the production ListView projection;
        // editing=false can precede instantiation of its visible delegates.
        QQuickItem *qualityMenu = nullptr;
        QTRY_VERIFY((qualityMenu = item("playerbarMenuAction-host/quality")));
        click(qualityMenu);
        QCOMPARE(qualityCalls, 1);
        QTRY_VERIFY(playerMenu.isNull());
        QObject provider;
        QElapsedTimer elapsed;
        elapsed.start();
        for (int i = 0; i < 1000; ++i) {
            ShellActionModel::Contribution contribution;
            contribution.key = "plugin/perf/" + QString::number(i);
            contribution.id = QString::number(i);
            contribution.title = "扩展动作 " + QString::number(i);
            contribution.icon = "music";
            contribution.invoke = [] {};
            controller.titlebarActions()->registerAction(provider, std::move(contribution));
        }
        click(more);
        QTRY_VERIFY((menu = root->findChild<QObject *>("titlebarMorePopup")));
        QTRY_VERIFY(menu->property("opened").toBool());
        list = item("titlebarMoreList");
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 1006);
        const auto countNamed = [&](const QString &name) {
            std::function<int(QQuickItem *)> walk = [&](QQuickItem *node) {
                int count = node->objectName() == name;
                for (auto *child : node->childItems())
                    count += walk(child);
                return count;
            };
            return walk(window->contentItem());
        };
        QTRY_VERIFY(countNamed("titlebarMoreRow") > 0);
        QVERIFY(countNamed("titlebarMoreRow") < 30);
        auto *virtualHandle = findVisibleVisual(list, "shellDragHandle-host/tasks");
        QVERIFY(virtualHandle);
        // The menu owns the vertical gesture and snapshot across delegate reuse.
        auto *reorder = item("titlebarMoreReorder");
        QVERIFY(reorder && Test::settleNativeItem(virtualHandle));
        const auto virtualStart = virtualHandle->mapToScene({10, 10}).toPoint();
        const auto savedOrder = preferences.value("shell/titlebar/order");
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, virtualStart);
        QTest::mouseMove(window, virtualStart + QPoint(0, 16), 20);
        QTest::mouseMove(window, virtualStart + QPoint(0, 45), 20);
        QTRY_VERIFY(reorder->property("dragging").toBool());
        QTRY_VERIFY(item("titlebarMoreDragCard"));
        QTRY_COMPARE(window->cursor().shape(), Qt::ArrowCursor);
        list->setProperty("contentY", list->property("contentHeight").toReal() - list->height());
        QTRY_VERIFY(list->property("atYEnd").toBool());
        QTRY_VERIFY(reorder->property("dragging").toBool());
        QVERIFY(countNamed("titlebarMoreRow") < 30);
        // Return to the original slot. The pooled delegate must not commit
        // another action under the same pointer.
        list->setProperty("contentY", list->property("originY"));
        QTRY_VERIFY(list->property("atYBeginning").toBool());
        QTRY_VERIFY(item("shellDragHandle-host/tasks"));
        QVERIFY(Test::settleNativeItem(list));
        QTest::mouseMove(window, virtualStart);
        QTRY_COMPARE(reorder->property("toIndex"), reorder->property("fromIndex"));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, virtualStart);
        QTRY_VERIFY(!reorder->property("busy").toBool());
        QTRY_VERIFY(!item("titlebarMoreDragCard"));
        QCOMPARE(preferences.value("shell/titlebar/order"), savedOrder);
        QCoreApplication::processEvents();
        QVERIFY(countNamed("titlebarMoreRow") < 30);
        qInfo() << "Production titlebar menu: 1006 actions, live delegates"
                << countNamed("titlebarMoreRow") << "registration + open + scroll ms"
                << elapsed.elapsed();
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(menu.isNull());
        QVERIFY(!item("titlebarMoreList"));
        TaskCenterModel::Registration registration;
        registration.id = "large";
        registration.priority = 100;
        registration.content.name = "导入任务";
        registration.content.percent = 42;
        int taskActionCalls = 0;
        registration.content.actions.push_back({"result", "查看本次导入结果", TaskAction::Ghost,
                                                true, true, [&] { ++taskActionCalls; }});
        registration.content.actions.push_back(
            {"cancel", "取消当前任务", TaskAction::Primary, true, false, [] {}});
        registration.content.actions.push_back(
            {"report", "查看完整导入报告", TaskAction::Danger, true, false, [] {}});
        for (int i = 0; i < 5000; ++i)
            registration.content.items.push_back(
                {QString::number(i), "条目 " + QString::number(i), "说明", {}, "等待", {}});
        const auto handle = controller.tasks()->registerTask(provider, registration);
        for (int i = 0; i < 999; ++i) {
            TaskCenterModel::Registration next;
            next.id = "task/" + QString::number(i);
            next.content.name = "后台任务 " + QString::number(i);
            controller.tasks()->registerTask(provider, next);
        }
        QVERIFY(controller.titlebarActions()->activate("host/tasks"));
        QTRY_VERIFY((taskDialog = root->findChild<QObject *>("taskCenterDialog")));
        QTRY_VERIFY(taskDialog->property("opened").toBool());
        QPointer<QQuickItem> tasks = item("taskCenterList");
        QVERIFY(tasks);
        QQuickItem *detailsToggle = nullptr;
        QTRY_VERIFY((detailsToggle = item("taskDetailsToggle-large")));
        click(detailsToggle);
        QQuickItem *details = nullptr;
        QTRY_VERIFY((details = item("taskCenterDetails")));
        QTRY_VERIFY(details->isVisible());
        QTRY_VERIFY(tasks->height() > 200);
        QCOMPARE(taskDialog->property("width").toReal(), 600.0);
        auto *taskScrollBar = item("taskCenterScrollBar");
        QVERIFY(taskScrollBar);
        QTRY_COMPARE(taskScrollBar->x() + taskScrollBar->width(),
                     taskDialog->property("width").toReal());
        QPointer<QQuickItem> closedDetails = details;
        QPointer<QQuickItem> closedTask = findVisual(tasks, "taskCenterEntry");
        QVERIFY(closedTask);
        auto *taskAction = item("taskAction-large//result");
        QVERIFY(taskAction);
        QVERIFY(taskAction->width() > 30 && taskAction->height() == 36);
        auto *cancelAction = item("taskAction-large//cancel"),
             *reportAction = item("taskAction-large//report");
        auto *actionRow = item("taskActionRow-large");
        QVERIFY(cancelAction && reportAction && actionRow);
        QTRY_COMPARE(cancelAction->y(), taskAction->y());
        QTRY_COMPARE(cancelAction->x() - taskAction->x() - taskAction->width(), 8.0);
        QTRY_COMPARE(reportAction->y(), cancelAction->y());
        QTRY_COMPARE(reportAction->x() - cancelAction->x() - cancelAction->width(), 8.0);
        QTRY_COMPARE(reportAction->x() + reportAction->width(), actionRow->width());
        auto *taskName = item("taskName-large");
        QVERIFY(taskName);
        QCOMPARE(taskName->property("textItem").value<QObject *>()->property("textFormat").toInt(),
                 0); // PlainText, as in source interpolation.
        capture("task-center");
        // Compact windows wrap actions while keeping every button within the task row.
        const auto normalWidth = window->width();
        window->setWidth(500);
        for (int i = 0; i < 5; ++i)
            shell.zoomIn();
        QCOMPARE(shell.uiScale(), 1.25);
        QTRY_VERIFY(taskDialog->property("width").toReal() < 500);
        QTRY_COMPARE(reportAction->y() - cancelAction->y() - cancelAction->height(), 8.0);
        QTRY_COMPARE(cancelAction->x() + cancelAction->width(), actionRow->width());
        QTRY_COMPARE(reportAction->x() + reportAction->width(), actionRow->width());
        capture("task-center-compact");
        window->setWidth(normalWidth);
        shell.resetZoom();
        QTRY_COMPARE(taskDialog->property("width").toReal(), 600.0);
        QTRY_COMPARE(reportAction->y(), cancelAction->y());
        click(taskAction);
        QTRY_COMPARE(taskActionCalls, 1);
        QTRY_VERIFY(taskDialog.isNull());
        QTRY_VERIFY(closedDetails.isNull()); // Closing really releases nested delegates.
        QTRY_VERIFY(closedTask.isNull());
        QVERIFY(controller.titlebarActions()->activate("host/tasks"));
        QTRY_VERIFY((taskDialog = root->findChild<QObject *>("taskCenterDialog")));
        QTRY_VERIFY(taskDialog->property("opened").toBool());
        QCOMPARE(controller.tasks()->index(0, 0).data(TaskCenterModel::IdRole).toString(),
                 QString("large"));
        tasks = item("taskCenterList");
        QVERIFY(tasks);
        QQuickItem *reopenedTask = nullptr;
        QTRY_VERIFY((reopenedTask = findVisual(tasks, "taskCenterEntry")));
        QTRY_COMPARE(reopenedTask->property("taskId").toString(), QString("large"));
        capture("task-center-reopened");
        QTRY_VERIFY((detailsToggle = item("taskDetailsToggle-large")));
        click(detailsToggle);
        QTRY_VERIFY((details = item("taskCenterDetails")));
        QTRY_VERIFY(details->isVisible());
        QTRY_VERIFY(countNamed("taskCenterEntry") > 0);
        QVERIFY(countNamed("taskCenterEntry") < 30);
        QVERIFY(countNamed("taskCenterDetailRow") < 40);
        const auto detailY = details->property("contentY").toReal();
        controller.tasks()->updateProgress(handle, 83, "正在导入");
        QCoreApplication::processEvents();
        QCOMPARE(details->property("contentY").toReal(), detailY);
        tasks->setProperty("contentY", tasks->property("contentHeight").toReal() - tasks->height());
        QCoreApplication::processEvents();
        QVERIFY(countNamed("taskCenterEntry") < 30);
        qInfo() << "Production task dialog: 1000 tasks / 5000 details, live task/detail delegates"
                << countNamed("taskCenterEntry") << countNamed("taskCenterDetailRow");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(taskDialog.isNull());
        QTRY_VERIFY(tasks.isNull());
        QCOMPARE(warnings.size(), 0);
        controller.shutdown();
        routes.shutdown();
        windows.shutdown();
        search.shutdown();
        api.shutdown();
        window->close();
    }
    void boundedCacheAndHistoryUnderRepeatedNavigation()
    {
        RouteController routes;
        routes.registerPage(definition("playlist"));
        routes.setCachePolicy(true, 30);
        QElapsedTimer elapsed;
        elapsed.start();
        for (int i = 0; i < 1000; ++i) {
            QVERIFY(routes.navigate("playlist", {}, QString::number(i)));
            routes.refresh();
            drain();
            QVERIFY(routes.mountedCount() <= 30);
            QVERIFY(routes.findChildren<RouteContext *>(Qt::FindDirectChildrenOnly).size() <= 30);
        }
        int backSteps = 0;
        while (routes.canGoBack()) {
            routes.back();
            ++backSteps;
        }
        QCOMPARE(backSteps, 127);
        qInfo() << "1000 navigate+refresh cycles, cache <= 30, history <= 128:" << elapsed.elapsed()
                << "ms (controller only; not a rendering benchmark)";
        routes.shutdown();
        drain();
    }
    void conceptShortcutsPreserveTheConfiguredHome()
    {
        QTemporaryDir directory;
        SettingsStore prefs(directory.filePath("prefs.ini"));
        prefs.setValue("sidebar/shortcuts", QStringList{"free-listen", "home", "discover-flow"});
        SidebarLayoutModel layout(prefs, nullptr);
        const auto shortcuts = layout.shortcuts();
        QCOMPARE(shortcuts.size(), 2);
        QCOMPARE(shortcuts.first().toMap()["route"].toString(), QString("discover-flow"));
        QCOMPARE(shortcuts.first().toMap()["title"].toString(), QString("概念免费听"));
        QCOMPARE(layout.homeRoute(), QString("discover-flow"));
        QCOMPARE(prefs.value("sidebar/shortcuts").toStringList(),
                 (QStringList{"discover-flow", "home"}));
        bool foundNewSong = false;
        for (const auto &candidate : layout.shortcutCatalog()) {
            QVERIFY(candidate.toMap()["key"] != "free-listen");
            if (candidate.toMap()["key"] == "new-song")
                foundNewSong = true;
        }
        QVERIFY(foundNewSong);
    }
    void defaultPluginSidebarSectionUsesMyPluginsTitle()
    {
        QTemporaryDir directory;
        SettingsStore prefs(directory.filePath("prefs.ini"));
        SidebarLayoutModel layout(prefs, nullptr);
        QObject owner;
        QVERIFY(
            layout.registerPluginEntry({"sample:plugin", {{"title", "示例插件"}}, false, &owner}));
        QString pluginSectionTitle;
        for (const auto &section : layout.sections()) {
            const auto map = section.toMap();
            if (map.value("key").toString() == "plugins")
                pluginSectionTitle = map.value("title").toString();
        }
        QCOMPARE(pluginSectionTitle, QString("我的插件"));
    }
    void shortcutPickerUsesOneContinuousScroll_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        QTest::newRow("light-100") << false << 1.;
        QTest::newRow("dark-100") << true << 1.;
        QTest::newRow("light-125") << false << 1.25;
        QTest::newRow("dark-125") << true << 1.25;
    }
    void shortcutPickerUsesOneContinuousScroll()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive popup scrolling regression");
        QFETCH(bool, dark);
        QFETCH(double, scale);
        QTemporaryDir directory;
        SettingsStore preferences(directory.filePath("prefs.ini"));
        ThemeStore theme(preferences);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        SidebarLayoutModel layout(preferences, nullptr);
        RouteController router;
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
Window {
 id: host; visible: true; width: 1000; height: 680
 required property SidebarLayoutModel layout
 required property RouteController router
 required property real uiScale
 Item { id: rail; width: 190; height: parent.height }
 SidebarLayoutPopup { initialSection: "shortcuts";
  id: picker; layout: host.layout; router: host.router
  anchorItem: rail; uiScale: host.uiScale
  Component.onCompleted: open()
 }
})",
                          QUrl("qrc:/shortcut-single-scroll-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"layout", QVariant::fromValue(&layout)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QQuickItem *view = nullptr;
        QTRY_VERIFY((view = findVisual(window->contentItem(), "shortcutPickerView")));
        QTRY_VERIFY(view->height() > 100);
        QTRY_VERIFY(view->property("contentHeight").toReal() > view->height());
        const auto capture = [&](const QString &phase) {
            const auto output = qEnvironmentVariable("ECHO_SHORTCUT_SCROLL_ARTIFACTS");
            if (output.isEmpty())
                return;
            QVERIFY(QDir().mkpath(output));
            QImage frame;
            QTRY_VERIFY(!(frame = window->grabWindow()).isNull());
            QVERIFY(frame.save(
                output +
                QString("/%1-%2-%3.png").arg(dark ? "dark" : "light").arg(scale).arg(phase)));
        };
        capture("top");
        int flickables = 0, bars = 0;
        QList<QQuickItem *> pending{view};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            flickables += item->inherits("QQuickFlickable");
            bars += item->inherits("QQuickScrollBar");
            pending.append(item->childItems());
        }
        QCOMPARE(flickables, 1);
        bars = 0;
        pending = {window->contentItem()};
        while (!pending.isEmpty()) {
            auto *child = pending.takeLast();
            bars += child->inherits("QQuickScrollBar") &&
                    child->property("view").value<QQuickItem *>() == view;
            pending.append(child->childItems());
        }
        QCOMPARE(bars, 1);
        QQuickItem *candidate = nullptr;
        QTRY_VERIFY((candidate = findVisual(window->contentItem(), "shortcutCandidate-new-song")));
        QVERIFY(!candidate->contains(QPointF(1, 1)));
        QVERIFY(candidate->contains(candidate->boundingRect().center()));
        auto *artists = findVisual(window->contentItem(), "shortcutArtistsHeading");
        QVERIFY(artists);
        const auto before = artists->mapToScene(QPointF()).y();
        const auto start = view->property("contentY").toReal();
        const auto position = candidate->mapToScene(candidate->boundingRect().center());
        QWheelEvent wheel(position, window->mapToGlobal(position.toPoint()), {}, QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QTRY_VERIFY(view->property("contentY").toReal() > start);
        QVERIFY(artists->mapToScene(QPointF()).y() < before);
        // One native viewport reaches the last category; no inner list traps input.
        QVERIFY(QMetaObject::invokeMethod(view, "positionViewAtEnd"));
        auto *recent = findVisual(window->contentItem(), "shortcutPlaylistsHeading");
        QVERIFY(recent);
        QTRY_VERIFY(recent->mapToItem(view, QPointF()).y() >= 0);
        QVERIFY(recent->mapToItem(view, QPointF()).y() < view->height());
        capture("bottom");
        QVERIFY(QMetaObject::invokeMethod(view, "positionViewAtBeginning"));
        QQuickItem *toggle = nullptr;
        QTRY_VERIFY(
            (toggle = findVisual(window->contentItem(), "shortcutCandidateToggle-new-song")));
        const auto hasExplore = [&] {
            for (const auto &entry : layout.shortcuts())
                if (entry.toMap()["key"] == "new-song")
                    return true;
            return false;
        };
        const auto pinned = hasExplore();
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(hasExplore(), !pinned);
        QCOMPARE(warnings.size(), 0);
    }
    void sidebarVisibilityKeepsEditorStable()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("window.ini"));
        ThemeStore theme(preferences);
        ShellSettings shell(preferences);
        WindowController windows(preferences, false);
        ApiClient api(DeviceIdentity::temporary());
        Test::AccountUiFixture accountUi(api);
        QStringList covers;
        for (int i = 0; i < 2; ++i) {
            QImage image(48, 48, QImage::Format_RGB32);
            image.fill(i ? QColor("#2476d8") : QColor("#dc3656"));
            const auto path = directory.filePath(QString("playlist-%1.png").arg(i));
            QVERIFY(image.save(path));
            covers.append(QUrl::fromLocalFile(path).toString());
        }
        UserPlaylistModelTestAccess::pinned(accountUi.playlists, covers);
        SearchModel search(api);
        RouteController routes;
        SearchRouteCoordinator searchRoutes(search, routes, false);
        routes.navigate("search");
        ShellController commands(preferences, routes);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, QUrl("qrc:/qt/qml/EchoMusic/App/Main.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"libraryController", QVariant::fromValue(&accountUi.library)},
             {"accountController", QVariant::fromValue(&accountUi.controller)},
             {"shellController", QVariant::fromValue(&commands)},
             {"searchService", QVariant::fromValue(&search)},
             {"router", QVariant::fromValue(&routes)},
             {"shellSettings", QVariant::fromValue(&shell)},
             {"windowService", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        windows.attach(window);
        window->resize(1250, 900);
        QVERIFY(Test::prepareNativeInput(window));
        const bool rendersCoverMasks =
            window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;
        qInfo() << "sidebar_editor_graphics" << QGuiApplication::platformName()
                << window->rendererInterface()->graphicsApi();
        const auto item = [&](const QString &name) {
            return findVisibleVisual(window->contentItem(), name);
        };
        const auto click = [&](QQuickItem *target) {
            const auto point = target->mapToScene(target->boundingRect().center()).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        };
        const auto nativePopups = [&](bool includeHints = false) {
            QSet<QObject *> visited;
            QList<QObject *> found;
            const auto visit = [&](auto &&self, QObject *object) -> void {
                if (!object || visited.contains(object))
                    return;
                visited.insert(object);
                if (object->inherits("QQuickPopup") && (includeHints || !isToolTip(object)))
                    found.append(object);
                for (auto *child : object->children())
                    self(self, child);
                if (auto *visual = qobject_cast<QQuickItem *>(object))
                    for (auto *child : visual->childItems())
                        self(self, child);
            };
            visit(visit, root.data());
            return found;
        };
        Test::FrameSpy initialFrame(window);
        window->update();
        QTRY_VERIFY(!initialFrame.isEmpty());
        QCOMPARE(nativePopups().size(), 0);
        int replaced = 0;
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const bool zoom : {false, true}) {
                theme.setMode(mode);
                shell.resetZoom();
                if (zoom)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                QTest::qWait(100);
                auto *trigger = item("sidebarLayoutTrigger");
                QVERIFY(trigger);
                click(trigger);
                QTRY_COMPARE(nativePopups().size(), 1);
                QPointer<QObject> popup = nativePopups().first();
                QTRY_VERIFY(popup && popup->property("opened").toBool());
                click(findVisual(popup->property("contentItem").value<QQuickItem *>(), "tab-2"));
                QVERIFY(item("sidebarDefaultPlaylist-playlist:created:default"));
                QVERIFY(!item("sidebarEditorGroups"));
                QVERIFY(!item("sidebarVisibility-library"));
                QVERIFY(!item("sidebarMenuReorder-playlists"));
                for (int i = 0; i < 2; ++i) {
                    auto *row = item(i ? "sidebarDefaultPlaylist-playlist:created:liked"
                                       : "sidebarDefaultPlaylist-playlist:created:default");
                    QVERIFY(row);
                    auto *cover = findVisual(row, "sidebarEditorEntryCover");
                    QVERIFY(cover && cover->property("resourceActive").toBool());
                    QCOMPARE(cover->property("source").toUrl(), QUrl(covers[i]));
                    QTRY_VERIFY(cover->property("hasArtwork").toBool());
                    const auto renderedColor = [&] {
                        window->update();
                        const auto frame = window->grabWindow();
                        const auto center = cover->mapToScene(cover->boundingRect().center());
                        return frame.pixelColor(
                            qRound(center.x() * frame.width() / window->width()),
                            qRound(center.y() * frame.height() / window->height()));
                    };
                    // Software has no ShaderEffect cover mask; native RHI runs
                    // additionally verify pixels after decoding reaches the GPU.
                    if (rendersCoverMasks)
                        QTRY_COMPARE(renderedColor(), i ? QColor("#2476d8") : QColor("#dc3656"));
                }
                const auto captureDir = qEnvironmentVariable("ECHO_SIDEBAR_EDITOR_CAPTURE_DIR");
                QVERIFY(
                    Test::settleNativeItem(popup->property("background").value<QQuickItem *>()));
                if (!captureDir.isEmpty() && rendersCoverMasks) {
                    QVERIFY(QDir().mkpath(captureDir));
                    auto *background = popup->property("background").value<QQuickItem *>();
                    QVERIFY(background);
                    const auto bounds = background->mapRectToScene(background->boundingRect());
                    const auto frame = window->grabWindow();
                    const auto sx = qreal(frame.width()) / window->width();
                    const auto sy = qreal(frame.height()) / window->height();
                    QVERIFY(
                        frame
                            .copy(QRectF(bounds.x() * sx, bounds.y() * sy, bounds.width() * sx,
                                         bounds.height() * sy)
                                      .toAlignedRect())
                            .save(captureDir + QString("/editor-%1-%2.png")
                                                   .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                                   .arg(shell.uiScale())));
                }
                const auto rect = [&] {
                    return QRectF(popup->property("x").toReal(), popup->property("y").toReal(),
                                  popup->property("width").toReal(),
                                  popup->property("height").toReal());
                };
                const auto start = rect();
                qreal minHeight = start.height(), maxHeight = start.height();
                int extraPopups = 0, samples = 0;
                const auto watch = connect(window, &QQuickWindow::afterAnimating, this, [&] {
                    if (!popup || !popup->property("opened").toBool())
                        return;
                    ++samples;
                    minHeight = qMin(minHeight, rect().height());
                    maxHeight = qMax(maxHeight, rect().height());
                    if (nativePopups().size() != 1)
                        ++extraPopups;
                });
                for (const auto *name : {"sidebarVisibility-playlist:created:default",
                                         "sidebarVisibility-playlist:created:liked"}) {
                    qInfo() << "visibility_control" << name;
                    for (int i = 0; i < 20; ++i) {
                        QPointer<QQuickItem> button = item(QString::fromLatin1(name));
                        QVERIFY(button);
                        const auto before = button->property("glyph").toString();
                        QVERIFY(Test::settleNativeItem(button));
                        QSignalSpy clicked(button, SIGNAL(clicked()));
                        click(button);
                        QVERIFY2(
                            clicked.size() == 1,
                            qPrintable(QString("%1 step %2 clicked=%3 at %4,%5")
                                           .arg(name)
                                           .arg(i)
                                           .arg(clicked.size())
                                           .arg(button ? button->mapToScene({0, 0}).x() : -1)
                                           .arg(button ? button->mapToScene({0, 0}).y() : -1)));
                        QTest::qWait(i % 2 ? 8 : 20);
                        replaced += button.isNull();
                        QVERIFY(popup && popup->property("opened").toBool());
                        QVERIFY(item(QString::fromLatin1(name)));
                        QTRY_COMPARE(item(QString::fromLatin1(name))->property("glyph").toString(),
                                     before == "eye"       ? QString("eye-off")
                                     : before == "eye-off" ? QString("eye")
                                     : before == "minus"   ? QString("plus")
                                                           : QString("minus"));
                    }
                }
                // Pure icon controls may show their required hint after a fresh hover.
                // The business editor itself must remain a single stable instance.
                QTest::qWait(600);
                disconnect(watch);
                qInfo() << "sidebar_visibility" << mode << shell.uiScale() << "frames" << samples
                        << "height-range" << minHeight << maxHeight << "extra-popups" << extraPopups
                        << "replaced-buttons" << replaced;
                QCOMPARE(extraPopups, 0);
                QCOMPARE(maxHeight, minHeight);
                QCOMPARE(rect(), start);
                QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                QTRY_VERIFY(!popup);
                QTRY_COMPARE(nativePopups(true).size(), 0);
            }
        QCOMPARE(replaced, 0);
        QCOMPARE(warnings.size(), 0);
        routes.shutdown();
        windows.shutdown();
        search.shutdown();
        api.shutdown();
        window->close();
    }
    void contentFullscreenPreservesHostStateAndHiddenExit()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("window.ini"));
        WindowController windows(preferences, false);
        QQuickWindow window;
        windows.attach(&window);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QSignalSpy exitRequested(&windows, &WindowController::contentFullscreenExitRequested);
        connect(&windows, &WindowController::contentFullscreenExitRequested, this,
                [&windows](QObject *owner) { windows.endContentFullscreen(owner); });
        for (bool maximized : {false, true}) {
            if (maximized)
                window.showMaximized();
            else
                window.showNormal();
            QTRY_COMPARE(windows.maximized(), maximized);
            QObject owner;
            windows.beginContentFullscreen(&owner);
            QTRY_VERIFY(windows.fullscreen());
            const auto before = exitRequested.size();
            windows.toggleFullscreen();
            QCOMPARE(exitRequested.size(), before + 1);
            QCOMPARE(exitRequested.last().first().value<QObject *>(), &owner);
            QTRY_VERIFY(!windows.fullscreen());
            QTRY_COMPARE(windows.maximized(), maximized);
            QVERIFY(window.isVisible());

            // Application fullscreen remains when its nested MV layer retires.
            windows.toggleFullscreen();
            QTRY_VERIFY(windows.fullscreen());
            windows.beginContentFullscreen(&owner);
            windows.toggleFullscreen();
            QVERIFY(windows.fullscreen());
            windows.toggleFullscreen();
            QTRY_VERIFY(!windows.fullscreen());
            QTRY_COMPARE(windows.maximized(), maximized);

            windows.beginContentFullscreen(&owner);
            window.hide();
            windows.endContentFullscreen(&owner);
            QVERIFY(!window.isVisible());
            QVERIFY(!windows.fullscreen());
            QCOMPARE(windows.maximized(), maximized);
            windows.showWindow();
            QCOMPARE(windows.maximized(), maximized);

            windows.beginContentFullscreen(&owner);
            windows.toggleVisibility();
            QVERIFY(windows.background());
            QVERIFY(!window.isVisible());
            windows.endContentFullscreen(&owner);
            windows.showWindow();
            QVERIFY(window.isVisible());
            QVERIFY(!windows.fullscreen());
            QCOMPARE(windows.maximized(), maximized);

            windows.beginContentFullscreen(&owner);
            windows.minimize();
            QVERIFY(windows.fullscreen());
            windows.endContentFullscreen(&owner);
            QVERIFY(!windows.fullscreen());
            QVERIFY(window.windowStates().testFlag(Qt::WindowMinimized));
            QCOMPARE(windows.maximized(), maximized);
            windows.showWindow();
            QVERIFY(window.isVisible());
            QVERIFY(!windows.fullscreen());
            QCOMPARE(windows.maximized(), maximized);

            auto *retired = new QObject;
            windows.beginContentFullscreen(retired);
            delete retired;
            QTRY_VERIFY(!windows.fullscreen());
            QCOMPARE(windows.maximized(), maximized);

            // A window-manager exit already completed outside this overlay is
            // authoritative; retiring content must not force maximize again.
            windows.beginContentFullscreen(&owner);
            window.setWindowState(Qt::WindowNoState);
            windows.endContentFullscreen(&owner);
            QVERIFY(!windows.fullscreen());
            QVERIFY(!windows.maximized());
        }
        windows.shutdown();
    }
    void disconnectedAndSmallDisplays()
    {
        const QRect portrait(1920, 0, 864, 1496);
        const QRect landscape(0, 0, 1920, 1040);
        QCOMPARE(WindowController::restoreBounds({}, {portrait}, portrait),
                 QRect(1920, 373, 864, 750));
        QCOMPARE(WindowController::restoreBounds({2040, 80, 1150, 750}, {portrait}, portrait),
                 QRect(1920, 80, 864, 750));
        QCOMPARE(WindowController::restoreBounds({1820, 80, 1150, 750}, {landscape, portrait},
                                                 landscape),
                 QRect(1920, 80, 864, 750));
        QCOMPARE(WindowController::restoreBounds({-5, -15, 421, 380}, {landscape}, landscape),
                 QRect(0, 0, 500, 500));
        const QRect tiny(-480, 30, 480, 430);
        QCOMPARE(WindowController::restoreBounds({}, {tiny}, tiny), tiny);
        const QRect split(400, 40, 500, 640);
        QCOMPARE(WindowController::restoreBounds(split, {landscape}, landscape), split);
        const QRect small(0, 0, 800, 600);
        const auto recovered =
            WindowController::restoreBounds(QRect(4000, 4000, 1150, 750), {small}, small);
        QCOMPARE(recovered, QRect(0, 0, 800, 600));
        const QRect primary(0, 0, 1920, 1080), secondary(-1920, 0, 1920, 1080);
        const QRect saved(-1800, 120, 1150, 750);
        QCOMPARE(WindowController::restoreBounds(saved, {primary, secondary}, primary), saved);
        const auto disconnected = WindowController::restoreBounds(QRect(4000, 0, 1150, 750),
                                                                  {primary, secondary}, primary);
        QVERIFY(primary.contains(disconnected));
    }
};
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ShellTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "ShellTest.moc"
