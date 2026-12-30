#include "DesktopPagesTest.h"
#include "../../../services/platform/WindowCaption.h"
#include "DesktopPagesTestFixture.h"
#include "FloatingWindowTest.h"
#include "WallpaperController.h"
#include "LyricLine.h"
#include <QFontInfo>
#include <QQmlIncubationController>
#include <QStyleHints>
#include <QScreen>
#include "ShortcutActions.h"

#ifdef Q_OS_MACOS
QVariantMap nativeMacApplicationPresentation();
QVariantMap nativeFloatingAppearance(QWindow *);
QVariantMap nativeMacComposition(QWindow *, qint64);
namespace EchoMusic
{
void configureMacFloating(QQuickWindow *, bool, bool);
}
#endif

void DesktopPagesTest::miniScaleAndMenuUseProductionSurfaces()
{
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.auxiliary.reset();
        session.root.reset();
        session.window = nullptr;
        session.windows.shutdown();
    });
    auto *floating = session.windows.floating();
    floating->showMini();
    QPointer<QQuickWindow> mini;
    QTRY_VERIFY((mini = floating->miniWindow()));
    QVERIFY(Test::prepareNativeInput(mini));
    ShortcutService shortcuts(session.preferences, false);
    shortcuts.attach(session.window);
    shortcuts.attachMini(mini);
    ShortcutActions shortcutActions(shortcuts, playback, session.shell, session.windows,
                                    session.commands);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto captures = qEnvironmentVariable("ECHO_MINI_UI_CAPTURES");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    auto *owner = mini->findChild<QObject *>("miniPlayerLyricMenuOwner");
    QVERIFY(owner);
    QVERIFY(!owner->property("item").value<QObject *>());
    for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (qreal scale : {1., 1.25}) {
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            QTRY_COMPARE(floating->miniScale(), scale);
            floating->setPanel("");
            QTRY_COMPARE(mini->height(), qRound(64 * scale));
            mini->setWidth(qRound(480 * scale));
            QCOMPARE(mini->minimumWidth(), qRound(360 * scale));
            QCOMPARE(mini->maximumWidth(), qRound(560 * scale));
            for (bool up : {false, true}) {
                floating->setPanel("");
                QTRY_COMPARE(mini->height(), qRound(64 * scale));
                const auto area = mini->screen()->availableGeometry();
                mini->setPosition(area.x() + 80,
                                  up ? area.bottom() - qRound(80 * scale) : area.y() + 80);
                floating->setPanel("lyric");
                QTRY_COMPARE(mini->height(), qRound(360 * scale));
                QCOMPARE(mini->width(), qRound(480 * scale));
                QCOMPARE(floating->expandsUp(), up);
                floating->mini()->setAlwaysOnTop(up);
                QVERIFY(Test::prepareNativeInput(mini));
                if (QGuiApplication::platformName() == "offscreen")
                    mini->requestActivate();
                QTRY_VERIFY(mini->isActive());
                const int volume = playback.volume();
                QTest::keyClick(mini, Qt::Key_Up, Qt::ControlModifier);
                QTRY_COMPARE(playback.volume(), volume + 5);
                QTest::keyClick(mini, Qt::Key_Down, Qt::ControlModifier);
                QTRY_COMPARE(playback.volume(), volume);
                auto *scene = visual(mini->contentItem(), "miniPlayerCard");
                QVERIFY(scene);
                QCOMPARE(scene->scale(), scale);
                QJsonArray lyrics{QJsonObject{{"text", "等待前一行 Lyrics"},
                                              {"start_ms", 0},
                                              {"duration_ms", 1000},
                                              {"words", QJsonArray{}}},
                                  QJsonObject{{"text", "下一行 Lyrics"},
                                              {"start_ms", 18000},
                                              {"duration_ms", 2000},
                                              {"words", QJsonArray{}}}};
                QVERIFY(playback.lyricText()->replace({{"lines", lyrics}}, "mini-ui-presentation"));
                PlaybackServiceTestAccess::position(playback, 7000);
                auto *viewport = visual(mini->contentItem(), "miniLyricViewport");
                QVERIFY(viewport);
                QQuickItem *dots = nullptr;
                QTRY_VERIFY((dots = visual(viewport, "lyricInterludeDots")) && dots->isVisible());
                QTRY_VERIFY(qAbs(dots->mapToScene({dots->width() / 2, 0}).x() -
                                 viewport->mapToScene({viewport->width() / 2, 0}).x()) < .1);
                auto *button = visual(mini->contentItem(), "miniPlayerLyricMenuAction");
                QVERIFY(button);
                auto *collapse = visual(mini->contentItem(), "miniPlayerCollapsePanelAction");
                QVERIFY(collapse && collapse->isVisible());
                QCOMPARE(collapse->property("glyph").toString(),
                         up ? QString("chevron-down") : QString("chevron-up"));
                for (const auto name :
                     {"miniPlayerTranslationAction", "miniPlayerRomanizationAction",
                      "miniPlayerLyricMenuAction", "miniPlayerLyricSettingsAction"}) {
                    auto *action = visual(mini->contentItem(), name);
                    QVERIFY(action && action->isVisible());
                }
                Test::FrameSpy rendered(mini);
                mini->update();
                QVERIFY(rendered.wait(1000));
                PlaybackServiceTestAccess::position(playback, 8000, false);
                QTRY_VERIFY(dots->opacity() > .1);
                if (!captures.isEmpty())
                    QVERIFY(mini->grabWindow().save(
                        captures + QString("/mini-%1-%2-%3.png")
                                       .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                       .arg(scale)
                                       .arg(up ? "up" : "down")));
                playback.lyricText()->setRomanizationAsRuby(true);
                const auto point =
                    button->mapToScene({button->width() / 2, button->height() / 2}).toPoint();
                Test::moveNativePointer(mini, point);
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, point);
                QPointer<QObject> menu;
                QTRY_VERIFY((menu = owner->property("item").value<QObject *>()));
                QTRY_VERIFY(menu->property("opened").toBool());
                // A persistent Menu trigger must collapse the native window
                // without immediately opening a new menu on the same click.
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, point);
                QTRY_VERIFY(menu.isNull());
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, point);
                QTRY_VERIFY((menu = owner->property("item").value<QObject *>()));
                QTRY_VERIFY(menu->property("opened").toBool());
                QCOMPARE(menu->property("uiScale").toReal(), scale);
                QVERIFY(menu->property("width").toReal() >= 180 * scale);
                auto *content = menu->property("contentItem").value<QQuickItem *>();
                QVERIFY(content);
                auto *check = visual(content, "menuEntryCheck");
                QVERIFY(check && check->isVisible());
                auto *entry = check->parentItem();
                QTRY_VERIFY(entry->height() <= 36 * scale + .1);
                auto *body = entry->property("contentItem").value<QQuickItem *>();
                QVERIFY(body);
                QVERIFY(body->mapRectToScene(body->boundingRect()).right() <
                        check->mapRectToScene(check->boundingRect()).left());
                auto *popupWindow = content->window();
                QVERIFY(popupWindow && popupWindow != mini);
                Test::FrameSpy popupFrame(popupWindow);
                popupWindow->update();
                QVERIFY(popupFrame.wait(1000));
                const auto image = popupWindow->grabWindow();
                QVERIFY(!image.isNull());
                if (!captures.isEmpty())
                    QVERIFY(
                        image.save(captures + QString("/menu-%1-%2-%3.png")
                                                  .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                                  .arg(scale)
                                                  .arg(up ? "up" : "down")));
                for (const auto p :
                     {QPoint(0, 0), QPoint(image.width() - 1, 0), QPoint(0, image.height() - 1),
                      QPoint(image.width() - 1, image.height() - 1)})
                    QVERIFY2(image.pixelColor(p).alpha() < 50,
                             "Native menu corners must remain transparent");
                const auto pick =
                    entry->mapToScene({entry->width() / 2, entry->height() / 2}).toPoint();
                Test::moveNativePointer(popupWindow, pick);
                QTest::mouseClick(popupWindow, Qt::LeftButton, Qt::NoModifier, pick);
                QTRY_VERIFY(!playback.lyricText()->romanizationAsRuby());
                QTRY_VERIFY(menu.isNull());
                auto *volumeOwner = mini->findChild<QObject *>("miniPlayerVolumePopupOwner");
                auto *volumeButton = visual(mini->contentItem(), "miniPlayerVolume");
                QVERIFY(volumeOwner && volumeButton);
                const auto volumePoint =
                    volumeButton
                        ->mapToScene({volumeButton->width() / 2, volumeButton->height() / 2})
                        .toPoint();
                Test::moveNativePointer(mini, volumePoint);
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, volumePoint);
                QPointer<QObject> volumePopup;
                QTRY_VERIFY((volumePopup = volumeOwner->property("item").value<QObject *>()));
                QTRY_VERIFY(volumePopup->property("opened").toBool());
                QCOMPARE(volumePopup->property("width").toReal(), 320 * scale);
                auto *volumeContent = volumePopup->property("contentItem").value<QQuickItem *>();
                auto *slider = visual(volumeContent, "playbackVolumeSlider");
                QVERIFY(slider);
                const auto sliderBounds = slider->mapRectToScene(slider->boundingRect());
                QVERIFY(QRectF(QPointF(), volumeContent->window()->size()).contains(sliderBounds));
                if (!captures.isEmpty())
                    QVERIFY(volumeContent->window()->grabWindow().save(
                        captures + QString("/volume-%1-%2-%3.png")
                                       .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                       .arg(scale)
                                       .arg(up ? "up" : "down")));
                QVERIFY(QMetaObject::invokeMethod(volumePopup, "close"));
                QTRY_VERIFY(volumePopup.isNull());
                auto *lines = visual(viewport, "playbackLyricList");
                QVERIFY(lines);
                for (const int delta : {-12000, 12000}) {
                    QWheelEvent wheel({}, {}, {}, {0, delta}, Qt::NoButton, Qt::NoModifier,
                                      Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(lines, &wheel);
                    QTRY_VERIFY(!lines->property("following").toBool());
                    auto *row = visual(lines, delta < 0 ? "lyricTextRow1" : "lyricTextRow0");
                    QVERIFY(row && row->isVisible());
                    QTRY_VERIFY(row->mapRectToItem(lines, row->boundingRect())
                                    .intersects(lines->boundingRect()));
                }
                // Switching away from lyrics hides its complete toolbar and
                // destroys any open lyric menu, while keeping collapse usable.
                QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
                QTRY_VERIFY((menu = owner->property("item").value<QObject *>()));
                floating->setPanel("queue");
                QTRY_VERIFY(menu.isNull());
                for (const auto name :
                     {"miniPlayerTranslationAction", "miniPlayerRomanizationAction",
                      "miniPlayerLyricMenuAction", "miniPlayerLyricSettingsAction"}) {
                    auto *action = visual(mini->contentItem(), name);
                    QVERIFY(action && !action->isVisible());
                }
                QVERIFY(collapse->isVisible());
                QCOMPARE(collapse->property("glyph").toString(),
                         up ? QString("chevron-down") : QString("chevron-up"));
                if (!captures.isEmpty()) {
                    Test::FrameSpy queueFrame(mini);
                    mini->update();
                    QVERIFY(queueFrame.wait(1000));
                    QVERIFY(mini->grabWindow().save(
                        captures + QString("/queue-%1-%2-%3.png")
                                       .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                       .arg(scale)
                                       .arg(up ? "up" : "down")));
                }
                QVERIFY(QMetaObject::invokeMethod(collapse, "clicked"));
                QTRY_VERIFY(floating->panel().isEmpty());
                QTRY_COMPARE(mini->height(), qRound(64 * scale));
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::miniQueueRendersAndScrolls()
{
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    PlaybackTracks tracks;
    for (int i = 0; i < 1000; ++i) {
        PlaybackTrack track;
        track.id = QString::number(i + 1);
        track.localPath = QStringLiteral("/ui-test/mini-queue-%1.wav").arg(i);
        track.title = QStringLiteral("Mini 歌曲 Title %1").arg(i);
        track.artist = QStringLiteral("歌手 Artist %1").arg(i);
        tracks.append(track);
    }
    playback.appendTracks(tracks);
    playback.queue()->setCurrent(0);
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto cleanup = qScopeGuard([&session] {
        session.windows.shutdown();
        session.root.reset();
    });
    auto *floating = session.windows.floating();
    floating->showMini();
    QQmlComponent component(&session.engine,
                            QUrl("qrc:/qt/qml/EchoMusic/Shell/MiniPlayerWindow.qml"));
    session.root.reset(
        component.createWithInitialProperties({{"service", QVariant::fromValue(floating)},
                                               {"playback", QVariant::fromValue(&playback)}}));
    QVERIFY2(session.root, qPrintable(component.errorString()));
    auto *mini = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(mini);
    QVERIFY(Test::prepareNativeInput(mini));
    const auto captures = qEnvironmentVariable("ECHO_MINI_QUEUE_CAPTURES");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    auto *list = visual(mini->contentItem(), "miniPlayerQueue");
    QVERIFY(list);
    const auto frame = [&] {
        Test::FrameSpy rendered(mini);
        mini->update();
        return rendered.wait(1000);
    };
    for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (int width : {360, 560}) {
            mini->setWidth(width);
            for (bool up : {false, true}) {
                floating->setPanel("");
                QTRY_COMPARE(mini->height(), 64);
                const auto area = mini->screen()->availableGeometry();
                mini->setPosition(area.x() + 80, up ? area.bottom() - 80 : area.y() + 80);
                floating->setPanel("queue");
                QTRY_COMPARE(mini->height(), 360);
                QTRY_COMPARE(floating->expandsUp(), up);
                QTRY_COMPARE(list->property("count").toInt(), 1000);
                QVERIFY(frame());
                // A ListView can report count/contentHeight even when every delegate fails.
                auto rows = visualAll(list, "miniPlayerQueueRow");
                QVERIFY(!rows.isEmpty());
                QVERIFY(rows.size() < 24);
                list->setProperty("contentY", 0.);
                QVERIFY(frame());
                QQuickItem *row = nullptr;
                QVERIFY(QMetaObject::invokeMethod(list, "itemAtIndex",
                                                  Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0)));
                QVERIFY(row);
                auto *first = visual(row, "miniPlayerQueueTitle");
                QVERIFY(first && first->isVisible());
                QVERIFY(first->width() > 100 && first->height() > 0);
                QTRY_COMPARE(first->property("text").toString(), tracks[0].title);
                QVERIFY(row->property("isCurrent").toBool());
                playback.queue()->setCurrent(1);
                QTRY_VERIFY(!row->property("isCurrent").toBool());
                QCOMPARE(first->property("text").toString(), tracks[0].title);
                playback.queue()->setCurrent(0);
                const auto point = list->mapToScene({list->width() / 2, list->height() / 2});
                QWheelEvent wheel(point, mini->mapToGlobal(point.toPoint()), QPoint(),
                                  QPoint(0, -480), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                                  false);
                QCoreApplication::sendEvent(mini, &wheel);
                QTRY_VERIFY(list->property("contentY").toReal() > 0);
                QVERIFY(frame());
                QVERIFY(!visualAll(list, "miniPlayerQueueTitle").isEmpty());
                if (!captures.isEmpty())
                    QVERIFY(mini->grabWindow().save(
                        captures + QStringLiteral("/mini-queue-%1-%2-%3.png")
                                       .arg(mode == ThemeStore::Dark ? "dark" : "light")
                                       .arg(width)
                                       .arg(up ? "up" : "down")));
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::nativeInputPreparationSurvivesWindowRetirement_data()
{
    QTest::addColumn<bool>("exposed");
    QTest::newRow("waiting-for-exposure") << false;
    QTest::newRow("waiting-for-activation") << true;
}

void DesktopPagesTest::nativeInputPreparationSurvivesWindowRetirement()
{
    QFETCH(bool, exposed);
    if (QGuiApplication::platformName() == "offscreen")
        QSKIP("Requires the native exposure/activation wait");
    QPointer<QWindow> window = new QWindow;
    const auto cleanup = qScopeGuard([&] { delete window.data(); });
    if (exposed) {
        window->setFlag(Qt::WindowDoesNotAcceptFocus);
        window->resize(120, 80);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(!window->isActive());
    }
    // Popup owners can retire their window while input preparation processes
    // queued events, during either exposure or activation waits.
    QTimer::singleShot(0, window, [window] { delete window.data(); });
    QVERIFY(!Test::prepareNativeInput(window));
    QVERIFY(window.isNull());
}

void DesktopPagesTest::miniVolumeDismissesAcrossHost_data()
{
    QTest::addColumn<bool>("pinned");
    QTest::newRow("unpinned") << false;
    QTest::newRow("pinned") << true;
}

void DesktopPagesTest::miniVolumeDismissesAcrossHost()
{
    QFETCH(bool, pinned);
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    session.theme.attachToEngine(session.engine);
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    auto *floating = session.windows.floating();
    floating->mini()->setAlwaysOnTop(pinned);
    floating->showMini();
    QQmlComponent component(&session.engine,
                            QUrl("qrc:/qt/qml/EchoMusic/Shell/MiniPlayerWindow.qml"));
    session.root.reset(
        component.createWithInitialProperties({{"service", QVariant::fromValue(floating)},
                                               {"playback", QVariant::fromValue(&playback)}}));
    QVERIFY2(session.root, qPrintable(component.errorString()));
    auto *mini = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(mini);
    QVERIFY(Test::prepareNativeInput(mini));
    auto *volume = visual(mini->contentItem(), "miniPlayerVolume");
    QVERIFY(volume);
    auto *owner = mini->findChild<QObject *>("miniPlayerVolumePopupOwner");
    QVERIFY(owner);
    bool activationLost = false;
    const auto activationConnection = connect(
        qGuiApp, &QGuiApplication::applicationStateChanged, mini,
        [&](Qt::ApplicationState state) { activationLost |= state != Qt::ApplicationActive; });
    const auto disconnectActivation = qScopeGuard([&] { disconnect(activationConnection); });
    for (const QString panel : {QString(), QString("lyric"), QString("queue")}) {
        floating->setPanel(panel);
        QTRY_COMPARE(mini->height(), panel.isEmpty() ? 64 : 360);
        // Include the resize handles, ordinary controls, and the expanded card.
        for (int target = 0; target < 5; ++target) {
            QVERIFY(!owner->property("item").value<QObject *>());
            Test::FrameSpy hostFrames(mini);
            mini->update();
            QTRY_VERIFY(!hostFrames.isEmpty());
            QVERIFY(volume->isVisible() && volume->width() > 0);
            const auto volumePoint =
                volume->mapToScene({volume->width() / 2, volume->height() / 2}).toPoint();
#ifdef Q_OS_MACOS
            const auto beforeOpening = QGuiApplication::platformName() == "cocoa"
                                           ? nativeMacApplicationPresentation()
                                           : QVariantMap();
#endif
            activationLost = false;
            Test::moveNativePointer(mini, volumePoint);
            QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, volumePoint);
            QPointer<QObject> popup;
            QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
            QTRY_VERIFY(popup->property("opened").toBool());
            QVERIFY(!popup->property("modal").toBool());
            auto *content = popup->property("contentItem").value<QQuickItem *>();
            QVERIFY(content && content->window());
            auto *popupWindow = content->window();
            QCOMPARE(popupWindow->modality(), Qt::NonModal);
            Test::FrameSpy frames(popupWindow);
            popupWindow->update();
            QTRY_VERIFY(!frames.isEmpty());
            // Do not reactivate Mini after opening: doing so would conceal the
            // reported activation handoff to another application.
#ifdef Q_OS_MACOS
            if (QGuiApplication::platformName() == "cocoa") {
                const auto state = nativeMacApplicationPresentation();
                QCOMPARE(state.value("active"), beforeOpening.value("active"));
                QCOMPARE(state.value("frontmostPid"), beforeOpening.value("frontmostPid"));
                if (beforeOpening.value("active").toBool())
                    QVERIFY(!activationLost);
            }
#endif
            if (panel.isEmpty() && target == 0) {
                auto *slider = visual(content, "playbackVolumeSlider");
                auto *mute = visual(content, "playbackVolumeMute");
                QVERIFY(slider && mute);
                QTest::mouseClick(
                    popupWindow, Qt::LeftButton, Qt::NoModifier,
                    slider->mapToScene({slider->width() * .8, slider->height() / 2}).toPoint());
                QTRY_VERIFY(playback.volume() > 70);
                const auto mutePoint =
                    mute->mapToScene({mute->width() / 2, mute->height() / 2}).toPoint();
                QTest::mouseClick(popupWindow, Qt::LeftButton, Qt::NoModifier, mutePoint);
                QTRY_COMPARE(playback.volume(), 0.);
                QTest::mouseClick(popupWindow, Qt::LeftButton, Qt::NoModifier, mutePoint);
                QTRY_VERIFY(playback.volume() > 70);
            }
            const QPoint point = target == 0   ? QPoint(2, 30)
                                 : target == 1 ? QPoint(mini->width() - 2, 30)
                                 : target == 2 ? volumePoint
                                               : QPoint(mini->width() / 2, mini->height() / 2);
            const auto bounds = mini->geometry();
            if (target == 4) {
                QTest::keyClick(popupWindow, Qt::Key_Escape);
            } else {
                Test::moveNativePointer(mini, point);
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, point);
            }
            QTRY_VERIFY(popup.isNull());
            QCOMPARE(mini->geometry(), bounds);
            QCOMPARE(floating->panel(), panel);
        }
    }
}

namespace EchoMusic
{
class DomainAffinityTestAccess
{
public:
    static void connectTo(DomainAffinity *service, const PlaybackNetwork::Identity &identity)
    {
        service->m_reader = [identity] { return identity; };
    }
};
} // namespace EchoMusic

void DesktopPagesTest::playbackFallbackControlsUseProductionUi_data()
{
    QTest::addColumn<bool>("multiple");
    QTest::newRow("single-network") << false;
    QTest::newRow("multiple-networks") << true;
}

void DesktopPagesTest::playbackFallbackControlsUseProductionUi()
{
    QFETCH(bool, multiple);
    Session session;
    session.initialRoute = "search";
    // Synthetic quality selections do not have playback authorization. Keep
    // their network errors out of subsequent settings interactions and captures.
    session.api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
        return std::function<void()>([] {});
    });
    const PlaybackNetwork::Identity home{QString(64, 'c'), "客厅 Wi-Fi"};
    const PlaybackNetwork::Identity studio{QString(64, 'b'), "Studio 5G"};
    QVariantMap names{{home.key, home.name}};
    QVariantMap scoresByNetwork{
        {home.key, QVariantMap{{"fs.youthandroid2.kugou.com", QVariantMap{{"score", 1}}}}}};
    if (multiple) {
        scoresByNetwork.first() =
            QVariantMap{{"audio.example", QVariantMap{{"score", 25}, {"failures", 1}}},
                        {"media.example", QVariantMap{{"score", 7}, {"failures", 0}}}};
        QVariantMap many;
        for (int i = 0; i < 30; ++i)
            many[QString("cdn-%1.example").arg(i)] = QVariantMap{{"score", i}};
        scoresByNetwork[studio.key] = many;
        names[studio.key] = studio.name;
    }
    session.preferences.setValue("playback/domainScores", scoresByNetwork);
    session.preferences.setValue("playback/domainNetworkNames", names);
    PlaybackService playback(session.api, session.preferences);
    auto *affinity = playback.domainAffinity();
    DomainAffinityTestAccess::connectTo(affinity, home);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.window->resize(1250, 900);
    auto *settings = session.root->findChild<QObject *>("settingsDialogOwner");
    auto *quality = session.root->findChild<QObject *>("playbackOptionsPopupOwner");
    QVERIFY(settings && quality);
    QVERIFY(!settings->property("item").value<QObject *>());
    QVERIFY(!quality->property("item").value<QObject *>());
    const auto captures = qEnvironmentVariable("ECHO_SOURCE_UI_CAPTURES");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    QVERIFY(!playback.preferences()->mvAudioFallbackEnabled());
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const int zoom : {100, 125}) {
            const bool initialMvFallback = playback.preferences()->mvAudioFallbackEnabled();
            session.shell.resetZoom();
            for (int z = 100; z < zoom; z += 5)
                session.shell.zoomIn();
            QVERIFY(QMetaObject::invokeMethod(
                settings, "open", Q_ARG(QVariant, (QVariantMap{{"initialSection", "playback"}}))));
            QPointer<QObject> dialog = settings->property("item").value<QObject *>();
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *sectionLoader = visual(session.window->contentItem(), "settingsSectionLoader");
            QVERIFY(sectionLoader);
            QTRY_COMPARE_WITH_TIMEOUT(sectionLoader->property("status").toInt(), 1, 15000);
            QQuickItem *toggle = nullptr;
            QTRY_VERIFY(
                (toggle = visual(session.window->contentItem(), "settingsMvAudioFallback")));
            QTRY_VERIFY(toggle->width() > 0 && toggle->isVisible());
            auto *viewport = visual(session.window->contentItem(), "settingsContentViewport");
            QVERIFY(viewport);
            auto *remember = visual(session.window->contentItem(), "settingsRememberProgress");
            QVERIFY(remember && remember->isVisible());
            QVERIFY(!remember->property("checked").toBool());
            QTest::mouseClick(
                session.window, Qt::LeftButton, Qt::NoModifier,
                remember->mapToScene({remember->width() / 2, remember->height() / 2}).toPoint());
            QTRY_VERIFY(playback.preferences()->rememberProgress());
            QVERIFY(!playback.preferences()->autoPlayOnLaunch());
            QVERIFY(session.preferences.value("playback/rememberProgress").toBool());
            auto *locate = visual(viewport, "settingsResumeAutoPlay");
            auto *cards = visual(viewport, "settingsResumeCards");
            auto *hint = visual(viewport, "settingsResume-hint");
            auto *seconds = visual(viewport, "settingsResumeSeconds");
            QVERIFY(locate && cards && hint && seconds);
            QTRY_VERIFY(locate->isVisible() && cards->isVisible() && hint->isVisible() &&
                        seconds->isVisible() && seconds->height() > 0);
            const auto reveal = [&](QQuickItem *item) {
                const auto y = item->mapToItem(viewport, {0, 0}).y();
                viewport->setProperty("contentY",
                                      qBound(0.,
                                             viewport->property("contentY").toReal() + y +
                                                 item->height() - viewport->height() + 20,
                                             qMax(0., viewport->property("contentHeight").toReal() -
                                                          viewport->height())));
            };
            const auto clickOption = [&](QQuickItem *item) {
                reveal(item);
                QTest::mouseClick(
                    session.window, Qt::LeftButton, Qt::NoModifier,
                    item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
            };
            QCOMPARE(seconds->property("value").toInt(), 10);
            QCOMPARE(seconds->property("from").toInt(), 3);
            QCOMPARE(seconds->property("to").toInt(), 60);
            QVERIFY(Test::settleNativeItem(seconds));
            reveal(seconds);
            QTRY_VERIFY(seconds->mapToItem(viewport, {0, seconds->height()}).y() <=
                        viewport->height());
            if (!captures.isEmpty()) {
                Test::FrameSpy frame(session.window);
                session.window->update();
                QTRY_VERIFY(!frame.isEmpty());
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/remember-progress-%1-%2.png").arg(int(mode)).arg(zoom)));
            }
            clickOption(hint);
            QTRY_VERIFY(!seconds->isVisible());
            clickOption(hint);
            QTRY_VERIFY(seconds->isVisible());
            clickOption(cards);
            QTRY_VERIFY(!hint->isVisible() && !seconds->isVisible());
            QVERIFY(locate->isVisible());
            clickOption(locate);
            QTRY_VERIFY(playback.preferences()->resumeOptions().value("autoPlay").toBool());
            QVERIFY(!playback.preferences()->autoPlayOnLaunch());
            clickOption(locate);
            clickOption(cards);
            QTRY_VERIFY(seconds->isVisible());
            viewport->setProperty("contentY", 0.);
            playback.preferences()->setRememberProgress(false);
            QTRY_VERIFY(!remember->property("checked").toBool());
            QTRY_VERIFY(!cards->isVisible() && !locate->isVisible() && !seconds->isVisible());
            auto *fade = visual(session.window->contentItem(), "playbackVolumeFadeSwitch");
            auto *fadeDuration =
                visual(session.window->contentItem(), "playbackVolumeFadeDuration");
            QVERIFY(fade && fadeDuration);
            QCOMPARE(fadeDuration->property("from").toInt(), 0);
            QCOMPARE(fadeDuration->property("to").toInt(), 3000);
            QCOMPARE(fadeDuration->property("stepSize").toInt(), 50);
            QCOMPARE(playback.preferences()->volumeFadeMs(), 400);
            QVERIFY(!playback.preferences()->volumeFade());
            QVERIFY(!fade->property("checked").toBool());
            QVERIFY(!fadeDuration->isVisible());
            const auto fadeLocal = fade->mapToItem(viewport, {0, 0});
            viewport->setProperty("contentY",
                                  qMax(0., fadeLocal.y() + viewport->property("contentY").toReal() -
                                               viewport->height() / 2));
            QVERIFY(Test::prepareNativeInput(session.window));
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                              fade->mapToScene({fade->width() / 2, fade->height() / 2}).toPoint());
            QTRY_VERIFY(playback.preferences()->volumeFade());
            QTRY_VERIFY(fadeDuration->isVisible());
            fadeDuration->forceActiveFocus();
            QTRY_VERIFY(fadeDuration->hasActiveFocus());
            for (int step = 0; step < 8; ++step)
                QTest::keyClick(session.window, Qt::Key_Left);
            QTRY_COMPARE(playback.preferences()->volumeFadeMs(), 0);
            for (int step = 0; step < 5; ++step)
                QTest::keyClick(session.window, Qt::Key_Right);
            QTRY_COMPARE(playback.preferences()->volumeFadeMs(), 250);
            QTRY_COMPARE(fadeDuration->property("value").toInt(), 250);
            QCOMPARE(session.preferences.value("playback/volumeFadeMs").toInt(), 250);
            for (int step = 0; step < 5; ++step)
                QTest::keyClick(session.window, Qt::Key_Left);
            QTRY_COMPARE(fadeDuration->property("value").toInt(), 0);
            const auto sliderLocal = fadeDuration->mapToItem(viewport, {0, 0});
            viewport->setProperty("contentY",
                                  qBound(0.,
                                         sliderLocal.y() + viewport->property("contentY").toReal() -
                                             viewport->height() / 2,
                                         qMax(0., viewport->property("contentHeight").toReal() -
                                                      viewport->height())));
            const auto trackY = fadeDuration->property("topPadding").toReal() +
                                fadeDuration->property("availableHeight").toReal() / 2;
            QTest::mouseClick(
                session.window, Qt::LeftButton, Qt::NoModifier,
                fadeDuration->mapToScene({fadeDuration->width() * .37, trackY}).toPoint());
            QTRY_VERIFY(playback.preferences()->volumeFadeMs() > 0);
            QCOMPARE(playback.preferences()->volumeFadeMs() % 50, 0);
            playback.preferences()->setVolumeFadeMs(400);
            QCOMPARE(session.preferences.value("playback/volumeFade").toBool(), true);
            playback.preferences()->setVolumeFade(false);
            QTRY_VERIFY(!fadeDuration->isVisible());

            Test::FrameSpy frames(session.window);
            session.window->update();
            QTRY_VERIFY(!frames.isEmpty());
            QCOMPARE(toggle->property("checked").toBool(), initialMvFallback);
            QVERIFY(Test::prepareNativeInput(session.window));
            QTRY_VERIFY([&] {
                const auto local = toggle->mapToItem(viewport, {0, 0});
                const auto maximum =
                    qMax(0., viewport->property("contentHeight").toReal() - viewport->height());
                viewport->setProperty("contentY",
                                      qBound(0.,
                                             local.y() + viewport->property("contentY").toReal() -
                                                 viewport->height() / 2,
                                             maximum));
                const auto current = toggle->mapToItem(viewport, {0, 0});
                return current.y() >= 0 && current.y() + toggle->height() <= viewport->height();
            }());
            QTest::mouseClick(
                session.window, Qt::LeftButton, Qt::NoModifier,
                toggle->mapToScene({toggle->width() / 2, toggle->height() / 2}).toPoint());
            QTRY_COMPARE(playback.preferences()->mvAudioFallbackEnabled(), !initialMvFallback);
            QCOMPARE(session.preferences.value("playback/mvAudioFallbackEnabled").toBool(),
                     !initialMvFallback);
            if (!captures.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/settings-%1-%2.png").arg(int(mode)).arg(zoom)));
            auto *scoresButton = visual(viewport, "domainAffinityScoresButton");
            auto *owner = dialog->findChild<QObject *>("domainAffinityScoresOwner");
            QVERIFY(scoresButton && owner);
            QVERIFY(!owner->property("item").value<QObject *>());
            clickOption(scoresButton);
            QPointer<QObject> scores = owner->property("item").value<QObject *>();
            QVERIFY(scores);
            QTRY_VERIFY(scores->property("opened").toBool());
            auto *content = session.window->contentItem();
            QQuickItem *connected = nullptr;
            QTRY_VERIFY((connected = visual(content, "domainAffinityConnected")));
            QTRY_VERIFY(connected->isVisible());
            QQuickItem *domains = nullptr;
            QTRY_VERIFY((domains = visual(content, "domainAffinityDomains")));
            QTRY_COMPARE(domains->property("count").toInt(), multiple ? 2 : 1);
            QTRY_VERIFY(domains->height() > 0 && domains->height() < (multiple ? 160 : 80));
            auto *selector = visual(content, "domainAffinityNetworkSelect");
            auto *networkLabel = visual(content, "domainAffinityNetworkLabel");
            QVERIFY(selector && networkLabel);
            QCOMPARE(selector->isVisible(), multiple);
            QCOMPARE(networkLabel->isVisible(), !multiple);
            QCOMPARE(networkLabel->property("text").toString(), home.name);
            QCOMPARE(selector->property("displayText").toString(), home.name);
            auto *failure = visual(domains, "domainAffinityFailures");
            QVERIFY(failure);
            QCOMPARE(failure->isVisible(), multiple);
            if (multiple)
                QCOMPARE(failure->property("text").toString(), QString("上次播放失败"));
            else
                QVERIFY(failure->property("text").toString().isEmpty());
            if (!captures.isEmpty()) {
                Test::FrameSpy draw(session.window);
                session.window->update();
                QTRY_VERIFY(!draw.isEmpty());
                QVERIFY(session.window->grabWindow().save(captures +
                                                          QString("/domains-%1-%2-%3.png")
                                                              .arg(multiple ? "multi" : "single")
                                                              .arg(int(mode))
                                                              .arg(zoom)));
            }
            if (multiple) {
                QVERIFY(!selector->property("popup").value<QObject *>());
                QTest::mouseClick(
                    session.window, Qt::LeftButton, Qt::NoModifier,
                    selector->mapToScene({selector->width() / 2, selector->height() / 2})
                        .toPoint());
                QPointer<QObject> options;
                QTRY_VERIFY((options = selector->property("popup").value<QObject *>()));
                QTRY_VERIFY(options->property("opened").toBool());
                QQuickItem *currentOption = nullptr;
                QTRY_VERIFY((currentOption = visual(content, "selectOption-1")));
                QCOMPARE(currentOption->property("text").toString(), home.name + "（已连接）");
                if (!captures.isEmpty()) {
                    Test::FrameSpy draw(session.window);
                    session.window->update();
                    QTRY_VERIFY(!draw.isEmpty());
                    QVERIFY(session.window->grabWindow().save(captures + "/domains-options.png"));
                }
                QVERIFY(QMetaObject::invokeMethod(selector, "choose", Q_ARG(int, 0)));
                QTRY_VERIFY(options.isNull());
                QTRY_COMPARE(domains->property("count").toInt(), 30);
                QVERIFY(!connected->isVisible());
                QCOMPARE(selector->property("displayText").toString(), studio.name);
                QTRY_VERIFY(domains->property("contentHeight").toReal() > domains->height());
                QVERIFY(QMetaObject::invokeMethod(domains, "positionViewAtEnd"));
                QTRY_VERIFY(domains->property("contentY").toReal() > 0);
                QVERIFY(QMetaObject::invokeMethod(selector, "choose", Q_ARG(int, 1)));
                QTRY_COMPARE(domains->property("count").toInt(), 2);
                QTRY_VERIFY(domains->height() > 0 && domains->height() < 160);
                DomainAffinityTestAccess::connectTo(affinity, studio);
                affinity->refreshNetwork();
                QTRY_COMPARE(selector->property("displayText").toString(), studio.name);
                QVERIFY(connected->isVisible());
                DomainAffinityTestAccess::connectTo(affinity, {});
                affinity->refreshNetwork();
                QTRY_VERIFY(!connected->isVisible());
                DomainAffinityTestAccess::connectTo(affinity, home);
                affinity->refreshNetwork();
                QTRY_COMPARE(domains->property("count").toInt(), 2);
                QTRY_VERIFY(connected->isVisible());
            }
            const auto press = [&](const char *name) {
                QQuickItem *item = nullptr;
                QTRY_VERIFY((item = visual(content, name)) && item->isVisible() &&
                            item->width() > 0);
                QTest::mouseClick(
                    session.window, Qt::LeftButton, Qt::NoModifier,
                    item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
            };
            auto *resetOwner = scores->findChild<QObject *>("domainAffinityResetOwner");
            QVERIFY(resetOwner && !resetOwner->property("item").value<QObject *>());
            press("domainAffinityReset");
            QPointer<QObject> prompt = resetOwner->property("item").value<QObject *>();
            QVERIFY(prompt);
            QTRY_VERIFY(prompt->property("opened").toBool());
            QCOMPARE(playback.domainAffinity()->networks().size(), scoresByNetwork.size());
            if (mode == ThemeStore::Dark && zoom == 125) {
                press("domainAffinityConfirm");
                QTRY_VERIFY(playback.domainAffinity()->networks().isEmpty());
                QTRY_VERIFY(visual(content, "domainAffinityEmpty") &&
                            visual(content, "domainAffinityEmpty")->isVisible());
            } else {
                QVERIFY(QMetaObject::invokeMethod(prompt, "close"));
            }
            QTRY_VERIFY(prompt.isNull());
            if (playback.domainAffinity()->networks().isEmpty()) {
                QTRY_VERIFY(!visual(content, "domainAffinityReset"));
                QTRY_VERIFY(connected->isVisible());
                QCOMPARE(networkLabel->property("text").toString(), home.name);
                if (!captures.isEmpty()) {
                    Test::FrameSpy draw(session.window);
                    session.window->update();
                    QTRY_VERIFY(!draw.isEmpty());
                    QVERIFY(session.window->grabWindow().save(captures + "/domains-empty.png"));
                }
            }
            QVERIFY(QMetaObject::invokeMethod(scores, "close"));
            QTRY_VERIFY(scores.isNull());
            auto *affinitySwitch = visual(viewport, "domainAffinitySwitch");
            auto *guideOwner = dialog->findChild<QObject *>("domainAffinityGuideOwner");
            QVERIFY(affinitySwitch && guideOwner);
            QVERIFY(!guideOwner->property("item").value<QObject *>());
#ifdef Q_OS_MACOS
            QVERIFY(!affinitySwitch->property("checked").toBool());
            if (playback.domainAffinity()->permission() != "authorized") {
                clickOption(affinitySwitch);
                QPointer<QObject> guide = guideOwner->property("item").value<QObject *>();
                QVERIFY(guide);
                QTRY_VERIFY(guide->property("opened").toBool());
                QVERIFY(!affinitySwitch->property("checked").toBool());
                QVERIFY(!playback.domainAffinity()->enabled());
                QVERIFY(QMetaObject::invokeMethod(guide, "close"));
                QTRY_VERIFY(guide.isNull());
            }
#else
            QVERIFY(affinitySwitch->property("checked").toBool());
            clickOption(affinitySwitch);
            QTRY_VERIFY(!playback.domainAffinity()->enabled());
            clickOption(affinitySwitch);
            QTRY_VERIFY(playback.domainAffinity()->enabled());
#endif
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
            playback.preferences()->setMvAudioFallbackEnabled(true);
            for (const auto &kind : {QString("cloud"), QString("mv")}) {
                PlaybackServiceTestAccess::sourcePresentation(playback, kind);
                QVERIFY(QMetaObject::invokeMethod(
                    quality, "open", Q_ARG(QVariant, (QVariantMap{{"kind", "quality"}}))));
                QPointer<QObject> popup = quality->property("item").value<QObject *>();
                QVERIFY(popup);
                QTRY_VERIFY(popup->property("opened").toBool());
                QQuickItem *cloud = nullptr;
                QTRY_VERIFY(
                    (cloud = visual(session.window->contentItem(), "playbackOption-cloud")));
                QVERIFY(cloud->isVisible());
                QCOMPARE(cloud->property("selected").toBool(), kind == "cloud");
                QVERIFY(playback.sourceNotice().contains(kind == "mv" ? "MV" : "云盘"));
                if (!captures.isEmpty()) {
                    Test::FrameSpy redraw(session.window);
                    session.window->update();
                    QTRY_VERIFY(!redraw.isEmpty());
                    QVERIFY(session.window->grabWindow().save(
                        captures + QString("/%1-%2-%3.png").arg(kind).arg(int(mode)).arg(zoom)));
                }
                QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                QTRY_VERIFY(popup.isNull());
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::rubyLyricsShareNativeRenderingOnFloatingSurfaces()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto path = session.directory.filePath("ruby-native.wav");
    QVERIFY(writeFloatingTestWave(path));
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    playback.setVolume(0);
    playback.playTracks({track}, 0, "Ruby", "ruby-native");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.lyricState() != "loading", 15000);
    playback.lyricText()->setWantRomanization(true);
    playback.lyricText()->setRomanizationAsRuby(true);
    QJsonArray rows;
    for (int row = 0; row < 80; ++row) {
        QJsonArray words;
        QString original, reading;
        const int count = row % 2 ? 8 : 3;
        for (int word = 0; word < count; ++word) {
            original += QStringLiteral("音乐");
            reading += "yin yue ";
            words.append(QJsonObject{{"text", QStringLiteral("音乐")},
                                     {"start_ms", row * 1800 + word * 1800 / count},
                                     {"duration_ms", 1800 / count}});
        }
        rows.append(QJsonObject{{"text", original},
                                {"romanization", reading},
                                {"words", words},
                                {"start_ms", row * 1800},
                                {"duration_ms", 1800}});
    }
    QVERIFY(playback.lyricText()->replace({{"lines", rows}}, track.id));
    auto *floating = session.windows.floating();
    floating->setDesktopEnabled(true);
    QPointer<QQuickWindow> desktop;
    QTRY_VERIFY(([&] {
        for (auto *window : QGuiApplication::topLevelWindows())
            if (window->objectName() == "desktopLyricWindow")
                desktop = qobject_cast<QQuickWindow *>(window);
        return desktop != nullptr;
    })());
    const auto renderers = [](QQuickWindow *window) {
        QList<LyricLine *> found;
        const auto visit = [&](auto &&self, QQuickItem *item) -> void {
            if (auto *line = qobject_cast<LyricLine *>(item); line && !line->rubyText().isEmpty())
                found.append(line);
            for (auto *child : item->childItems())
                self(self, child);
        };
        visit(visit, window->contentItem());
        return found;
    };
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    for (const bool mini : {false, true}) {
        if (mini) {
            floating->showMini();
            floating->setPanel("lyric");
            QTRY_VERIFY(floating->miniWindow());
        }
        auto *window = mini ? floating->miniWindow() : desktop.data();
        QPointer<LyricLine> ink;
        QTRY_VERIFY(([&] {
            for (auto *line : renderers(window))
                if (line->current() && line->timeMs() >= 0 && line->textureUploads() > 0) {
                    ink = line;
                    return true;
                }
            return false;
        })());
        const auto revision = ink->maskRevision(), uploads = ink->textureUploads();
        const auto time = ink->timeMs();
        QTRY_VERIFY(ink && ink->timeMs() > time + 100);
        QCOMPARE(ink->maskRevision(), revision);
        QCOMPARE(ink->textureUploads(), uploads);
        QVERIFY(ink->rubyFont().pixelSize() > QFontInfo(ink->font()).pixelSize() * .7);
        if (!capture.isEmpty()) {
            QDir().mkpath(capture);
            QVERIFY(window->grabWindow().save(capture +
                                              (mini ? "/mini-ruby.png" : "/desktop-ruby.png")));
        }
    }
    auto *viewport = visual(floating->miniWindow()->contentItem(), "miniLyricViewport");
    QVERIFY(viewport);
    QSignalSpy reports(&playback, &PlaybackService::positionChanged);
    QSignalSpy scrolls(viewport, SIGNAL(scrollRequested(double, double, bool)));
    QVERIFY(scrolls.isValid());
    const auto index = viewport->property("focusLine").toInt();
    QTest::qWait(3800);
    QVERIFY(reports.count() >= 8);
    QVERIFY(viewport->property("focusLine").toInt() > index);
    QVERIFY(!scrolls.isEmpty());
    QVERIFY2(std::all_of(scrolls.cbegin(), scrolls.cend(),
                         [](const QList<QVariant> &event) { return event[2].toBool(); }),
             "Real Ruby line advances must retain animated scrolling through virtual reflow");
    QPointer<QQuickWindow> mini = floating->miniWindow();
    floating->showMain();
    QTRY_VERIFY(mini.isNull());
    floating->setDesktopEnabled(false);
    QTRY_VERIFY(desktop.isNull());
    QVERIFY(warnings.isEmpty());
}

void DesktopPagesTest::floatingLyricsFollowRealAudioAndStopMotionOnPause()
{
    Session session;
    session.theme.setMotionEnabled(true);
    session.theme.setMode(ThemeStore::Light);
    session.theme.setAccent(QColor("#db4a28"));
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    const auto path = session.directory.filePath("floating-motion.wav");
    QVERIFY(writeFloatingTestWave(path));
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    track.title = QStringLiteral("晚风里的旋律");
    track.artist = QStringLiteral("EchoMusicNext 原生播放验证");
    track.durationMs = 16000;
    playback.setVolume(0);
    playback.playTracks({track}, 0, "Native motion", "floating-motion");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
    QTRY_VERIFY(playback.lyricState() != "loading");
    QJsonArray rows;
    const QStringList lyrics{
        QStringLiteral("让音乐留在身边"),      QStringLiteral("像晚风 轻轻掠过心间"),
        QStringLiteral("每一刻 都清晰可见"),   QStringLiteral("下一句 温柔地浮现"),
        QStringLiteral("暂停后 停在这一瞬间"), QStringLiteral("随着旋律 继续向前")};
    for (int i = 0; i < lyrics.size(); ++i) {
        QJsonArray words;
        if (i < 3) {
            const auto split = lyrics[i].size() / 2;
            words.append(QJsonObject{{"text", lyrics[i].left(split)},
                                     {"start_ms", i * 1500 + 120},
                                     {"duration_ms", 580}});
            words.append(QJsonObject{{"text", lyrics[i].mid(split)},
                                     {"start_ms", i * 1500 + 700},
                                     {"duration_ms", 800}});
        }
        rows.append(QJsonObject{{"text", lyrics[i]},
                                {"start_ms", i * 1500},
                                {"duration_ms", 1500},
                                {"words", words},
                                {"translation", "Let the music stay with you"},
                                {"romanization", "rang yin yue liu zai shen bian"}});
    }
    QVERIFY(playback.lyricText()->replace({{"offset_ms", 350}, {"lines", rows}}, track.id));
    auto *floating = session.windows.floating();
    floating->setDesktopEnabled(true);
    QQuickWindow *desktop = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == "desktopLyricWindow")
                desktop = qobject_cast<QQuickWindow *>(candidate);
        return desktop != nullptr;
    })());
    auto *viewport = visual(desktop->contentItem(), "desktopLyricViewport");
    QVERIFY(viewport);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    auto *probe = new FloatingFrameProbe(desktop);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("arrival").toReal() > .15, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->property("arrival").toReal() < .15, 1500);
    QVERIFY(playback.playing());
    auto *content = visual(desktop->contentItem(), "desktopCurrentLyricContent");
    QVERIFY(content);
    auto *lineMotion = content->findChild<QObject *>("appleMusicLineMotion");
    QVERIFY(lineMotion);
    auto *ink = qobject_cast<LyricLine *>(visual(content, "desktopLyricInk"));
    QVERIFY(ink && ink->animateWords());
    QVERIFY(!ink->words().isEmpty());
    // Native audio reports positions at 250ms intervals. The exact same shaped
    // row must continue sampling between reports, without new glyph masks.
    bool continuous = false;
    for (int sample = 0; sample < 30 && !continuous; ++sample) {
        const auto position = playback.positionMs();
        const auto index = viewport->property("currentIndex").toInt();
        const auto time = ink->timeMs();
        const auto masks = ink->maskRevision();
        QTest::qWait(25);
        continuous = position == playback.positionMs() &&
                     index == viewport->property("currentIndex").toInt() && ink->timeMs() > time &&
                     ink->maskRevision() == masks;
    }
    QVERIFY(continuous);
    const auto before = playback.positionMs();
    floating->toggleMini();
    QTRY_VERIFY(floating->miniActive());
    floating->setPanel("lyric");
    QTest::qWait(350);
    auto *mini = floating->miniWindow();
    QVERIFY(mini);
    auto *miniViewport = visual(mini->contentItem(), "miniLyricViewport");
    QVERIFY(miniViewport);
    QTRY_VERIFY(([&] {
        int ready = 0;
        for (int index = 0; index < lyrics.size(); ++index) {
            auto *row = visual(miniViewport, "lyricTextRow" + QString::number(index));
            if (row && row->isVisible() && row->width() > 0 && row->height() > 0)
                ++ready;
        }
        return ready >= 2;
    })());
    int clearRows = 0;
    for (int rowIndex = 0; rowIndex < lyrics.size(); ++rowIndex) {
        auto *row = visual(miniViewport, "lyricTextRow" + QString::number(rowIndex));
        if (!row || !row->isVisible())
            continue;
        auto *motion = row->findChild<QObject *>("appleMusicLineMotion");
        QVERIFY(motion);
        QCOMPARE(motion->property("blur").toReal(), 0.);
        auto *background = visual(row, "lyricRowBackground");
        QVERIFY(background);
        QCOMPARE(background->x(), 12.);
        QCOMPARE(background->width(), row->width() - 24.);
        ++clearRows;
    }
    QVERIFY(clearRows >= 2);
    QVERIFY(miniViewport->property("pauseMotionWithPlayback").toBool());
    QCOMPARE(miniViewport->property("textColor").value<QColor>(), QColor(Qt::black));
    floating->mini()->setPlayedColor("#ff00aa");
    QTRY_COMPARE(miniViewport->property("textColor").value<QColor>(), QColor("#ff00aa"));
    floating->mini()->setPlayedColor("");
    QTRY_COMPARE(miniViewport->property("textColor").value<QColor>(), QColor(Qt::black));
    QCOMPARE(miniViewport->property("unplayedColor").value<QColor>(),
             QColor::fromRgbF(0, 0, 0, .2));
    floating->mini()->setSecondaryColor("#d9a020");
    QTRY_COMPARE(miniViewport->property("secondaryColor").value<QColor>(), QColor("#d9a020"));
    QCOMPARE(miniViewport->property("textColor").value<QColor>(), QColor(Qt::black));
    floating->mini()->setSecondaryFollowCoverColor(true);
    QTRY_COMPARE(miniViewport->property("secondaryColor").value<QColor>(),
                 session.theme.lyricAccent(playback.coverColor()));
    floating->mini()->setSecondaryFollowCoverColor(false);
    floating->mini()->setSecondaryColor("");
    floating->mini()->setUnplayedColor("#26a4ff");
    QTRY_COMPARE(miniViewport->property("unplayedColor").value<QColor>(), QColor("#26a4ff"));
    floating->mini()->setUnplayedColor("");
    if (!qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR").isEmpty()) {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == "miniPlayerWindow")
                QVERIFY(qobject_cast<QQuickWindow *>(candidate)->grabWindow().save(
                    qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR") + "/mini-real-audio.png"));
    }
    QVERIFY(playback.playing());
    QVERIFY(playback.positionMs() > before);
    playback.pause();
    QTRY_VERIFY(!playback.playing());
    QTRY_VERIFY(!lineMotion->property("running").toBool());
    QVERIFY(!ink->animateWords());
    QTRY_VERIFY(qAbs(viewport->property("arrival").toReal()) < .001);
    // A final engine telemetry sample can arrive after the pause command.
    QTest::qWait(300);
    const auto miniTime = miniViewport->property("renderTime").toReal();
    const auto paused = viewport->property("renderTime").toReal();
    QTest::qWait(100);
    QVERIFY(qAbs(viewport->property("renderTime").toReal() - paused) < 1);
    QVERIFY(qAbs(miniViewport->property("renderTime").toReal() - miniTime) < 1);
    QQmlComponent settingsComponent(
        &session.engine, QUrl("qrc:/qt/qml/EchoMusic/Settings/MiniLyricSettingsSection.qml"));
    std::unique_ptr<QObject> settingsPreview(settingsComponent.createWithInitialProperties(
        {{"windowService", QVariant::fromValue(&session.windows)},
         {"playback", QVariant::fromValue(&playback)}}));
    QVERIFY2(settingsPreview, qPrintable(settingsComponent.errorString()));
    auto *settingsItem = qobject_cast<QQuickItem *>(settingsPreview.get());
    QVERIFY(settingsItem);
    settingsItem->setWidth(600);
    settingsItem->setParentItem(session.window->contentItem());
    auto *colorPreview = visual(settingsItem, "miniLyricColors");
    QVERIFY(colorPreview);
    // Inspect the small native surface itself in both palettes and zooms,
    // with an intentionally saturated application accent that must not tint ink.
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        const auto tone = mode == ThemeStore::Dark ? 1. : 0.;
        QTRY_COMPARE(miniViewport->property("textColor").value<QColor>(),
                     QColor::fromRgbF(tone, tone, tone));
        QTRY_COMPARE(miniViewport->property("unplayedColor").value<QColor>(),
                     QColor::fromRgbF(tone, tone, tone, .2));
        QTRY_COMPARE(colorPreview->property("playedColor").value<QColor>(),
                     miniViewport->property("textColor").value<QColor>());
        QTRY_COMPARE(colorPreview->property("unplayedColor").value<QColor>(),
                     miniViewport->property("unplayedColor").value<QColor>());
        for (const auto scale : {1., 1.25}) {
            session.shell.resetZoom();
            if (scale > 1)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            QTRY_VERIFY(qAbs(floating->miniScale() - scale) < .001);
            QTest::qWait(200);
            const auto directory = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
            if (!directory.isEmpty())
                QVERIFY(mini->grabWindow().save(
                    directory + QString("/mini-clear-%1-%2.png").arg(int(mode)).arg(scale)));
        }
    }
    session.shell.resetZoom();
    // This preview lives on the hidden main window while Mini is visible;
    // finish its async control contents without relying on main-window frames.
    QTRY_VERIFY(([&] {
        auto *controller = session.engine.incubationController();
        if (!controller)
            return true;
        controller->incubateFor(5);
        return controller->incubatingObjectCount() == 0;
    })());
    settingsPreview.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(Test::prepareNativeInput(mini));
    QTRY_COMPARE(mini->contentItem()->width(), qreal(mini->width()));
    auto *moveArea = visual(mini->contentItem(), "miniWindowMoveArea");
    QVERIFY(moveArea);
    QSignalSpy sought(&playback, &PlaybackService::seekCompleted);
    qint64 landed = -1;
    connect(&playback, &PlaybackService::seekCompleted, &playback,
            [&] { landed = playback.positionMs(); });
    for (const auto rowIndex : {1, 3}) {
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        auto *row = visual(miniViewport, "lyricTextRow" + QString::number(rowIndex));
        QVERIFY(row);
        const auto point = row->mapToScene({row->width() / 2, row->height() / 2}).toPoint();
        QVERIFY(QRect(QPoint(), mini->size()).contains(point));
        QVERIFY(!moveArea->mapRectToScene(moveArea->boundingRect()).contains(point));
        Test::moveNativePointer(mini, point);
        sought.clear();
        landed = -1;
        QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, point);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 30);
        QCOMPARE(sought.count(), 0);
        if (rowIndex == 1) {
            const auto directory = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
            if (!directory.isEmpty())
                QVERIFY(mini->grabWindow().save(directory + "/mini-highlight-insets.png"));
        }
        QTest::mouseDClick(mini, Qt::LeftButton, Qt::NoModifier, point, 10);
        QTRY_COMPARE(sought.count(), 1);
        const qint64 sourceTime = rowIndex == 1 ? 1620 : 4500;
        QVERIFY2(qAbs(landed - sourceTime) < 60,
                 qPrintable(QString("Mini row %1 landed %2, expected %3")
                                .arg(rowIndex)
                                .arg(landed)
                                .arg(sourceTime)));
        QTRY_VERIFY(playback.playing());
    }
    floating->showMain();
    session.theme.setMotionEnabled(false);
    playback.play();
    QTRY_VERIFY(playback.playing());
    playback.seek(6000);
    QTRY_VERIFY(playback.positionMs() >= 5900);
    QTRY_VERIFY(qAbs(viewport->property("arrival").toReal()) < .001);
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(desktop->grabWindow().save(capture + "/desktop-real-audio.png"));
    if (qEnvironmentVariableIntValue("ECHO_FLOATING_PERF"))
        qInfo() << "floating-audio-render frames=" << probe->frames()
                << "max-sync-ms=" << probe->maximumSyncMs()
                << "max-render-record-ms=" << probe->maximumMs() << "rss-kib=" << floatingRssKiB();
    floating->desktop()->setLayout("vertical");
    QTRY_VERIFY(visual(desktop->contentItem(), "desktopVerticalLyricInk"));
    auto *verticalInk = visual(desktop->contentItem(), "desktopVerticalLyricInk");
    QVERIFY(!verticalInk->property("animateWords").toBool());
    QCOMPARE(viewport->property("vertical").toBool(), true);
    desktop->hide();
    QTRY_VERIFY(!viewport->property("resourceActive").toBool());
    QTRY_VERIFY(!lineMotion->property("running").toBool());
    desktop->show();
    QTRY_VERIFY(viewport->property("resourceActive").toBool());
    QTRY_VERIFY(qAbs(viewport->property("arrival").toReal()) < .001);
    floating->setDesktopEnabled(false);
    playback.stop();
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::desktopLyricsKeepRenderingUnderTranslucentOcclusion_data()
{
    QTest::addColumn<bool>("pinned");
    QTest::addColumn<bool>("locked");
    for (bool pinned : {false, true})
        for (bool locked : {false, true})
            QTest::newRow(qPrintable(QString("pinned-%1-locked-%2").arg(pinned).arg(locked)))
                << pinned << locked;
}

void DesktopPagesTest::desktopLyricsKeepRenderingUnderTranslucentOcclusion()
{
    if (!qEnvironmentVariableIntValue("ECHO_NATIVE_DESKTOP_REFRESH") ||
        QGuiApplication::platformName() == "offscreen" ||
        QGuiApplication::platformName() == "minimal")
        QSKIP("Opt in with ECHO_NATIVE_DESKTOP_REFRESH=1 on the real target QPA");
    if (QGuiApplication::platformName().startsWith("wayland"))
        QSKIP("Wayland overlap requires compositor-confirmed manual placement; no global "
              "positioning proof");
    QFETCH(bool, pinned);
    QFETCH(bool, locked);
    Session session(true);
    PlaybackService playback(session.api, session.preferences, nullptr,
                             session.directory.filePath("playback.sqlite"));
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
    const auto path = session.directory.filePath("desktop-occlusion.wav");
    QVERIFY(writeFloatingTestWave(path));
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    track.title = "Desktop lyric native refresh";
    track.durationMs = 16000;
    playback.setVolume(0);
    playback.playTracks({track}, 0, "Native refresh", "desktop-refresh");
    QTRY_VERIFY2_WITH_TIMEOUT(playback.playing(), qPrintable(playback.errorMessage()), 15000);
    QJsonArray rows;
    for (int i = 0; i < 16; ++i)
        rows.append(QJsonObject{
            {"text", QString("透明遮挡 歌词 %1").arg(i)},
            {"start_ms", i * 1000},
            {"duration_ms", 1000},
            {"words",
             QJsonArray{
                 QJsonObject{{"text", "透明遮挡 "}, {"start_ms", i * 1000}, {"duration_ms", 500}},
                 QJsonObject{{"text", QString("歌词 %1").arg(i)},
                             {"start_ms", i * 1000 + 500},
                             {"duration_ms", 500}}}}});
    QVERIFY(playback.lyrics()->replace({{"lines", rows}}));
    auto *floating = session.windows.floating();
    floating->desktop()->setAlwaysOnTop(pinned);
    floating->setLocked(locked);
    floating->setDesktopEnabled(true);
    QQuickWindow *desktop = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == "desktopLyricWindow")
                desktop = qobject_cast<QQuickWindow *>(candidate);
        return desktop != nullptr;
    })());
    QTRY_VERIFY(desktop->isExposed());
    auto *viewport = visual(desktop->contentItem(), "desktopLyricViewport");
    QVERIFY(viewport);
    auto *probe = new FloatingFrameProbe(desktop);
    Test::FrameSpy swapped(desktop);
    QTRY_VERIFY(probe->frames() > 3);
#ifdef Q_OS_MACOS
    const auto mainNumber =
        nativeWindowAppearance(session.window).value("windowNumber").toLongLong();
#endif
    session.window->hide();
    // Use a peer surface above the lyric even in pinned mode. No timer or
    // grabWindow() may force frames during the measured occlusion interval.
    QQuickWindow cover;
    cover.setFlags(Qt::Tool | Qt::FramelessWindowHint |
                   (pinned ? Qt::WindowStaysOnTopHint : Qt::WindowFlags{}));
    cover.setColor(QColor("#88405060"));
    cover.setGeometry(desktop->geometry());
    cover.show();
#ifdef Q_OS_MACOS
    configureMacFloating(&cover, pinned, false);
#endif
    cover.raise();
    QTRY_VERIFY(cover.isExposed());
    QVERIFY(!desktop->isActive());
#ifdef Q_OS_MACOS
    const auto desktopState = nativeFloatingAppearance(desktop);
    QVERIFY(!nativeFloatingAppearance(&cover).value("opaque").toBool());
    // Qt visible changes before AppKit's native hide transition is retired.
    // Measure only once our own main window has left the compositor's list.
    QTRY_VERIFY(!nativeMacComposition(&cover, mainNumber).value("hostOnScreen").toBool());
    QTRY_VERIFY(nativeMacComposition(&cover, desktopState.value("windowNumber").toLongLong())
                    .value("aboveHost")
                    .toBool());
    QTRY_VERIFY(nativeFloatingAppearance(desktop).value("occlusionVisible").toBool());
#endif
    QTRY_VERIFY(desktop->isExposed());
    const auto frames = probe->frames();
    const auto swaps = swapped.size();
    const auto time = viewport->property("renderTime").toReal();
    QTest::qWait(800);
    const auto rendered = probe->frames() - frames;
    QVERIFY2(rendered > 3, "Visible lyrics stopped rendering beneath a translucent peer");
    QVERIFY(swapped.size() > swaps + 3);
    QVERIFY(viewport->property("renderTime").toReal() > time + 300);
    qInfo() << "desktop translucent occlusion" << QGuiApplication::platformName()
            << "pinned=" << pinned << "locked=" << locked << "frames=" << rendered
            << "swaps=" << swapped.size() - swaps
            << "timeline-ms=" << viewport->property("renderTime").toReal() - time;
#ifdef Q_OS_MACOS
    QVERIFY2(desktop->isExposed(),
             qPrintable(
                 QJsonDocument::fromVariant(
                     nativeMacComposition(&cover, desktopState.value("windowNumber").toLongLong()))
                     .toJson(QJsonDocument::Compact)));
#else
    QVERIFY(desktop->isExposed());
#endif
    // Captures follow the passive measurement; they are visual evidence only.
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(desktop->grabWindow().save(
            capture + QString("/desktop-occlusion-%1-%2.png").arg(pinned).arg(locked)));
    }
    cover.hide();
    if (!pinned) {
        // The reported scenario uses the real translucent main shell. Exercise
        // its ordinary-alpha and native-frost paths in addition to the peer.
        session.window->setPosition(desktop->position() - QPoint(120, 100));
        session.theme.setTransparency(50);
        for (bool frosted : {false, true}) {
            if (frosted && !session.windows.supportsWindowFrost())
                continue;
            session.theme.setWindowFrosted(frosted);
            session.windows.setAppearance(frosted, false, 50);
            QVERIFY2(session.windows.appearanceError().isEmpty(),
                     qPrintable(session.windows.appearanceError()));
            session.window->show();
            QVERIFY(Test::prepareNativeInput(session.window));
#ifdef Q_OS_MACOS
            const auto mainState = nativeWindowAppearance(session.window);
            QCOMPARE(mainState.value("applicationBackdropCount").toInt(), frosted ? 1 : 0);
            QCOMPARE(mainState.value("backgroundAlpha").toDouble(), 0.);
            QTRY_VERIFY(nativeMacComposition(session.window,
                                             desktopState.value("windowNumber").toLongLong())
                            .value("aboveHost")
                            .toBool());
#endif
            const auto mainFrames = probe->frames();
            const auto mainSwaps = swapped.size();
            QTest::qWait(600);
            const auto mainRendered = probe->frames() - mainFrames;
#ifdef Q_OS_MACOS
            qInfo() << "desktop main native state" << "frosted=" << frosted
                    << "main-opaque=" << mainState.value("opaque") << "desktop-occlusion-visible="
                    << nativeFloatingAppearance(desktop).value("occlusionVisible")
                    << "desktop-exposed=" << desktop->isExposed();
#endif
            QVERIFY2(mainRendered > 3,
                     "Lyrics stopped rendering beneath the production main shell");
            QVERIFY(swapped.size() > mainSwaps + 3);
            qInfo() << "desktop production main occlusion" << "frosted=" << frosted
                    << "locked=" << locked << "frames=" << mainRendered
                    << "swaps=" << swapped.size() - mainSwaps;
        }
        session.window->hide();
    }
    desktop->hide();
    QTRY_VERIFY(!viewport->property("resourceActive").toBool());
    QTest::qWait(180);
    const auto hiddenFrames = probe->frames();
    QTest::qWait(250);
    QVERIFY(probe->frames() - hiddenFrames <= 1);
    desktop->show();
    QTRY_VERIFY(desktop->isExposed());
    QTRY_VERIFY(viewport->property("resourceActive").toBool());
    QTRY_VERIFY(probe->frames() > hiddenFrames + 3);
    QVERIFY(qAbs(viewport->property("renderTime").toReal() - playback.positionMs()) < 350);
    playback.pause();
    QTRY_VERIFY(!playback.playing());
    QTest::qWait(350);
    const auto paused = viewport->property("renderTime").toReal();
    QTest::qWait(150);
    QVERIFY(qAbs(viewport->property("renderTime").toReal() - paused) < 1);
    floating->setDesktopEnabled(false);
    playback.stop();
}

void DesktopPagesTest::miniProgressVolumeBackdropFavoriteAndDesktopBadge_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void DesktopPagesTest::miniProgressVolumeBackdropFavoriteAndDesktopBadge()
{
    QFETCH(bool, dark);
    Session session;
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    session.theme.setMotionEnabled(false);
    session.theme.setAccent(QColor("#0088ff"));
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    // The offscreen screen clamps the restored window to 800 wide; with the
    // sidebar open the player bar then keeps only two of the four right-side
    // actions, pooling desktop-lyric into More before the test can reach it.
    session.window->resize(1150, 750);
    QVERIFY(session.settleScene());
    const auto path = session.directory.filePath("mini-controls.wav");
    QVERIFY(writeFloatingTestWave(path));
    QImage art(800, 800, QImage::Format_RGB32);
    art.fill(Qt::red);
    const auto artPath = session.directory.filePath("mini-cover.png");
    QVERIFY(art.save(artPath));
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    track.title = QStringLiteral("半壶纱.mp3 Mini 原生交互与长标题回归");
    track.artist = QStringLiteral("刘珂矣 Artist 字体回退与长名称回归");
    track.durationMs = 16000;
    track.cover = QUrl::fromLocalFile(artPath).toString();
    playback.setVolume(0);
    playback.playTracks({track}, 0, "Mini controls", "mini-controls");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
    playback.pause();
    QTRY_VERIFY(!playback.playing());
    auto *floating = session.windows.floating();
    QQuickItem *desktopAction = nullptr;
    QTRY_VERIFY(
        (desktopAction = visual(session.window->contentItem(), "playerbar-action-desktop-lyric")));
    QPointer<QQuickItem> badge = visual(desktopAction, "actionBadge");
    QVERIFY(badge);
    QTRY_COMPARE(badge->property("count").toString(), QString("OFF"));
    floating->setDesktopEnabled(true);
    QTRY_COMPARE(badge->property("count").toString(), QString("ON"));
    QVERIFY(badge->isVisible());
    QVERIFY(desktopAction->property("actionActive").toBool());
    QVERIFY(session.commands.playerbarActions()->setBadgeVisible("host/desktop-lyric", false));
    QTRY_VERIFY(badge.isNull());
    QVERIFY(session.commands.playerbarActions()->setBadgeVisible("host/desktop-lyric", true));
    QTRY_VERIFY((badge = visual(desktopAction, "actionBadge")) && badge->isVisible());
    QCOMPARE(badge->property("count").toString(), QString("ON"));
    QCOMPARE(badge->mapToItem(desktopAction, QPointF()).x(),
             desktopAction->width() - badge->width() * .65);

    floating->setDesktopEnabled(false);
    floating->toggleMini();
    QQuickWindow *mini = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == "miniPlayerWindow")
                mini = qobject_cast<QQuickWindow *>(candidate);
        return mini != nullptr;
    })());
    QVERIFY(Test::prepareNativeInput(mini));
    QCOMPARE(mini->minimumWidth(), 360);
    QCOMPARE(mini->maximumWidth(), 560);
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == "cocoa") {
        QCOMPARE(nativeFloatingAppearance(mini).value("minimumContentWidth").toInt(), 360);
        QCOMPARE(nativeFloatingAppearance(mini).value("maximumContentWidth").toInt(), 560);
    }
#endif
    if (QGuiApplication::platformName() == "cocoa") {
        const auto dragWidth = [&](Qt::Edge edge, int delta) {
            auto *handle =
                visual(mini->contentItem(), "miniPlayerResize-" + QString::number(int(edge)));
            QVERIFY(handle);
            const auto start = handle->mapToScene({2, 24}).toPoint();
            const auto endGlobal = mini->mapToGlobal(start) + QPoint(delta, 0);
            Test::moveNativePointer(mini, start);
            QTest::mousePress(mini, Qt::LeftButton, Qt::NoModifier, start);
            Test::moveNativePointer(mini, mini->mapFromGlobal(endGlobal));
            QTest::mouseRelease(mini, Qt::LeftButton, Qt::NoModifier,
                                mini->mapFromGlobal(endGlobal));
        };
        dragWidth(Qt::RightEdge, 300);
        QTRY_COMPARE(mini->width(), 560);
        dragWidth(Qt::RightEdge, -400);
        QTRY_COMPARE(mini->width(), 360);
        const auto right = mini->geometry().right();
        dragWidth(Qt::LeftEdge, -300);
        QTRY_COMPARE(mini->width(), 560);
        QCOMPARE(mini->geometry().right(), right);
        dragWidth(Qt::LeftEdge, 400);
        QTRY_COMPARE(mini->width(), 360);
        QCOMPARE(mini->geometry().right(), right);
        QCOMPARE(mini->height(), 64);
    }
    mini->setWidth(480);
    Test::FrameSpy resizedFrame(mini);
    mini->update();
    QTRY_VERIFY(!resizedFrame.isEmpty());
    QTRY_COMPARE(mini->width(), 480);
    auto *controls = visual(mini->contentItem(), "miniPlayerControls");
    auto *progress = visual(mini->contentItem(), "miniPlayerProgress");
    QVERIFY(controls && progress);
    Test::moveNativePointer(mini, {-12, -12});
    QTRY_VERIFY(!mini->property("showControls").toBool());
    auto *metadata = visual(mini->contentItem(), "miniPlayerMetadata");
    auto *title = visual(mini->contentItem(), "miniPlayerTitle");
    auto *artist = visual(mini->contentItem(), "miniPlayerArtist");
    QVERIFY(metadata && title && artist);
    for (int width : {360, 560}) {
        mini->setWidth(width);
        Test::FrameSpy frame(mini);
        mini->update();
        QTRY_VERIFY(!frame.isEmpty());
        QCOMPARE(metadata->height(), 34.);
        QCOMPARE(title->height(), 18.);
        QCOMPARE(artist->height(), 15.);
        QCOMPARE(title->property("font").value<QFont>().pixelSize(), 13);
        QCOMPARE(artist->property("font").value<QFont>().pixelSize(), 11);
        const auto image = mini->grabWindow();
        const qreal ratio = image.width() / qreal(mini->width());
        const auto rowBounds = artist->mapRectToScene(artist->boundingRect());
        const auto trackTop = progress->mapToScene({0, 6}).y();
        // Include the gap: fallback ink overflowing its line box must be
        // detected too. Stop before the rail's antialiased top edge.
        const auto pixels = QRectF(rowBounds.topLeft() * ratio,
                                   QSizeF(rowBounds.width(), trackTop - rowBounds.y() - 1) * ratio)
                                .toAlignedRect()
                                .intersected(image.rect());
        const auto base = session.theme.elevated();
        int inkBottom = -1;
        for (int y = pixels.top(); y <= pixels.bottom(); ++y)
            for (int x = pixels.left(); x <= pixels.right(); ++x) {
                const auto p = image.pixelColor(x, y);
                if (std::max({qAbs(p.red() - base.red()), qAbs(p.green() - base.green()),
                              qAbs(p.blue() - base.blue())}) > 25)
                    inkBottom = qMax(inkBottom, y);
            }
        QVERIFY(inkBottom >= 0);
        QVERIFY2(trackTop - inkBottom / ratio >= 4., "Artist ink must clear the progress rail");
        const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
        if (!capture.isEmpty())
            QVERIFY(image.save(
                capture +
                QString("/mini-metadata-%1-%2.png").arg(dark ? "dark" : "light").arg(width)));
    }
    mini->setWidth(480);
    Test::FrameSpy metadataFrame(mini);
    mini->update();
    QTRY_VERIFY(!metadataFrame.isEmpty());
    auto *seek = visual(progress, "playbackSeekSlider");
    QVERIFY(seek);
    QCOMPARE(mini->height(), 64);
    QCOMPARE(progress->x(), 91.);
    QCOMPARE(progress->y(), 43.);
    QVERIFY(progress->y() + progress->height() <= 59.);
    const auto scrub = [&] {
        const auto start = seek->mapToScene({seek->width() * .2, seek->height() / 2}).toPoint();
        const auto end = seek->mapToScene({seek->width() * .7, seek->height() / 2}).toPoint();
        Test::moveNativePointer(mini, start);
        QTest::mousePress(mini, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(mini, end);
        QTest::mouseRelease(mini, Qt::LeftButton, Qt::NoModifier, end);
    };
    scrub();
    QTRY_VERIFY2_WITH_TIMEOUT(
        playback.positionMs() > 9000 && playback.positionMs() < 12500,
        qPrintable(QString("position=%1 width=%2 progressWidth=%3 sliderWidth=%4 pressed=%5")
                       .arg(playback.positionMs())
                       .arg(mini->width())
                       .arg(progress->width())
                       .arg(seek->width())
                       .arg(seek->property("pressed").toBool())),
        5000);
    QCOMPARE(mini->height(), 64);
    auto *favorite = visual(mini->contentItem(), "miniPlayerFavorite");
    QVERIFY(favorite);
    PlaybackLibraryActionsTestAccess::favorite(*playback.libraryActions(), playback.currentTrack(),
                                               true);
    QTRY_COMPARE(favorite->property("foreground").value<QColor>(), QColor("#ef4444"));
    Test::moveNativePointer(mini, favorite->mapToScene({12, 15}).toPoint());
    QTRY_COMPARE(favorite->property("foreground").value<QColor>(), QColor("#ef4444"));
    auto *volume = visual(mini->contentItem(), "miniPlayerVolume");
    QPointer<QObject> popup;
    QVERIFY(volume);
    QVERIFY(!mini->findChild<QObject *>("miniPlayerVolumePopup"));
    QPointer<QQuickItem> popupContent, volumeSlider, mute;
    QPointer<QQuickWindow> popupWindow;
    const auto volumeOpened = [&] {
        popup = mini->findChild<QObject *>("miniPlayerVolumePopup");
        if (!popup || !popup->property("opened").toBool())
            return false;
        popupContent = popup->property("contentItem").value<QQuickItem *>();
        volumeSlider = visual(popupContent, "playbackVolumeSlider");
        mute = visual(popupContent, "playbackVolumeMute");
        popupWindow = volumeSlider ? volumeSlider->window() : nullptr;
        return volumeSlider && mute && popupWindow;
    };
    playback.setVolume(50);
    const auto click = [&](QQuickWindow *window, QQuickItem *item) {
        const QPointer<QQuickWindow> targetWindow(window);
        const QPointer<QQuickItem> target(item);
        QVERIFY(target && targetWindow);
        // Activate the host before opening a popup. Reactivating its temporary
        // native window can dismiss it while the input helper processes events.
        if (window == mini)
            QVERIFY(Test::prepareNativeInput(targetWindow));
        else
            QTRY_VERIFY(targetWindow && targetWindow->isExposed());
        QVERIFY(target && targetWindow);
        QVERIFY(Test::settleNativeItem(target));
        QVERIFY(target && targetWindow);
        const auto p = target->mapToScene({target->width() / 2, target->height() / 2}).toPoint();
        QVERIFY(QRectF(QPointF(), QSizeF(targetWindow->size())).contains(p));
        Test::moveNativePointer(targetWindow, p);
        QVERIFY(target && targetWindow);
        QTest::mouseClick(targetWindow, Qt::LeftButton, Qt::NoModifier, p);
    };
    Test::moveNativePointer(mini, volume->mapToScene({12, 15}).toPoint());
    QTest::qWait(80);
    QVERIFY(popup.isNull());
    click(mini, volume);
    QTRY_VERIFY(volumeOpened());
    QCOMPARE(playback.volume(), 50.);
    QCOMPARE(mini->height(), 64);
    QVERIFY(popup->property("height").toReal() > 150.);
    QCOMPARE(popup->property("width").toReal(), 320.);

    QVERIFY(volumeSlider && mute);
    QCOMPARE(volumeSlider->property("orientation").toInt(), int(Qt::Horizontal));
    popupWindow = volumeSlider->window();
    QVERIFY(popupWindow);
    QCOMPARE(popupWindow->modality(), Qt::NonModal);
    if (QGuiApplication::platformName() != "offscreen") {
        QVERIFY(popupWindow != mini);
        QTRY_VERIFY(QTest::qWaitForWindowExposed(popupWindow));
        QVERIFY(popupWindow->screen()->availableGeometry().contains(popupWindow->geometry()));
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa") {
            for (bool pinned : {true, false, true}) {
                floating->mini()->setAlwaysOnTop(pinned);
                if (popup) {
                    QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                    QTRY_VERIFY(popup.isNull());
                }
                click(mini, volume);
                QTRY_VERIFY(volumeOpened());
                popupWindow = volumeSlider->window();
                QVERIFY(popupWindow);
                QCOMPARE(popupWindow->modality(), Qt::NonModal);
                QCOMPARE(popupWindow->transientParent(), mini);
                mini->raise();
                const auto hostNumber =
                    nativeFloatingAppearance(mini).value("windowNumber").toLongLong();
                QTRY_VERIFY(nativeFloatingAppearance(popupWindow).value("level").toLongLong() >
                            nativeFloatingAppearance(mini).value("level").toLongLong());
                QTRY_VERIFY(
                    nativeMacComposition(popupWindow, hostNumber).value("aboveHost").toBool());
                QCOMPARE(nativeFloatingAppearance(popupWindow).value("allApplications").toBool(),
                         pinned);
                if (!pinned)
                    QVERIFY(nativeFloatingAppearance(popupWindow).value("level").toLongLong() <
                            1000);
                Test::moveNativePointer(mini, {16, 55});
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, {16, 55});
                QTRY_VERIFY(popup.isNull());
            }
            click(mini, volume);
            QTRY_VERIFY(volumeOpened());
            popupWindow = volumeSlider->window();
            QVERIFY(popupWindow);
            QCOMPARE(popupWindow->modality(), Qt::NonModal);
        }
#endif
    }
    const auto volumePoint =
        volumeSlider->mapToScene({volumeSlider->width() * .8, volumeSlider->height() / 2})
            .toPoint();
    Test::moveNativePointer(popupWindow, volumePoint);
    QTest::mouseClick(popupWindow, Qt::LeftButton, Qt::NoModifier, volumePoint);
    QTRY_VERIFY(playback.volume() > 70);
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(popupWindow->grabWindow().save(
            capture + (dark ? "/mini-volume-dark.png" : "/mini-volume-light.png")));
    click(popupWindow, mute);
    QTRY_COMPARE(playback.volume(), 0.);
    click(popupWindow, mute);
    QTRY_VERIFY(playback.volume() > 70);
    Test::moveNativePointer(mini, {16, 55});
    QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, {16, 55});
    QTRY_VERIFY(popup.isNull());
    click(mini, volume);
    QTRY_VERIFY(volumeOpened());
    mini->showMinimized();
    QTRY_VERIFY(popup.isNull());
    mini->showNormal();
    QVERIFY(Test::prepareNativeInput(mini));
    const auto originalPosition = mini->position();
    const auto area = mini->screen()->availableGeometry();
    mini->setPosition(area.left() + 80, area.top() + 4);
    click(mini, volume);
    QTRY_VERIFY(volumeOpened());
    QTRY_VERIFY(!popup->property("placedAbove").toBool());
    popupWindow = volumeSlider->window();
    QVERIFY(popupWindow);
    QTest::keyClick(popupWindow, Qt::Key_Escape);
    QTRY_VERIFY(popup.isNull());
    mini->setPosition(area.left() + 80, area.bottom() - 70);
    click(mini, volume);
    QTRY_VERIFY(volumeOpened());
    QTRY_VERIFY(popup->property("placedAbove").toBool());
    popupWindow = volumeSlider->window();
    QVERIFY(popupWindow);
    QTest::keyClick(popupWindow, Qt::Key_Escape);
    QTRY_VERIFY(popup.isNull());
    mini->setPosition(originalPosition);
    auto *desktopButton = visual(mini->contentItem(), "miniPlayerDesktopLyric");
    QVERIFY(desktopButton);
    click(mini, desktopButton);
    QTRY_VERIFY(floating->desktopEnabled());
    QTRY_COMPARE(badge->property("count").toString(), QString("ON"));
    click(mini, desktopButton);
    QTRY_COMPARE(badge->property("count").toString(), QString("OFF"));
    floating->setPanel("lyric");
    QTRY_COMPARE(mini->height(), 360);
    QCOMPARE(mini->width(), 480);
    mini->setWidth(560);
    QTRY_COMPARE(mini->width(), 560);
    playback.seek(2000);
    QTRY_VERIFY(playback.positionMs() >= 1900 && playback.positionMs() < 3000);
    scrub();
    QTRY_VERIFY(playback.positionMs() > 9000 && playback.positionMs() < 12500);
    auto *menuAction = visual(mini->contentItem(), "miniPlayerLyricMenuAction");
    QVERIFY(menuAction);
    QVERIFY(!mini->findChild<QObject *>("miniPlayerLyricMenu"));
    click(mini, menuAction);
    QPointer<QObject> menu;
    QTRY_VERIFY((menu = mini->findChild<QObject *>("miniPlayerLyricMenu")));
    QTRY_VERIFY(menu->property("opened").toBool());
    auto *menuContent = menu->property("contentItem").value<QQuickItem *>();
    QVERIFY(menuContent && menuContent->window());
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == "cocoa") {
        auto *menuWindow = menuContent->window();
        QCOMPARE(menuWindow->transientParent(), mini);
        const auto hostNumber = nativeFloatingAppearance(mini).value("windowNumber").toLongLong();
        QTRY_VERIFY(nativeMacComposition(menuWindow, hostNumber).value("aboveHost").toBool());
    }
#endif
    QTest::keyClick(menuContent->window(), Qt::Key_Escape);
    QTRY_VERIFY(menu.isNull());
    QQuickItem *backdrop = nullptr;
    QTRY_VERIFY((backdrop = visual(mini->contentItem(), "miniLyricBackdrop")));
    auto *backdropImage = visual(backdrop, "miniLyricBackdropCover");
    QVERIFY(backdropImage);
    QTRY_COMPARE(backdropImage->property("status").toInt(), 1);
    if (mini->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        QTRY_VERIFY(visual(backdrop, "miniLyricBackdropComposite"));
        const auto image = mini->grabWindow();
        const auto ratio = image.width() / qreal(mini->width());
        const auto point = backdrop->mapToScene({2, 80});
        const auto edge = image.pixelColor(qRound(point.x() * ratio), qRound(point.y() * ratio));
        const auto center =
            image.pixelColor(qRound((point.x() + 18) * ratio), qRound(point.y() * ratio));
        QVERIFY(qAbs(edge.red() - center.red()) <= 2 && qAbs(edge.green() - center.green()) <= 2);
        const auto base = session.theme.elevated();
        const auto coverAlpha = .22 * (1 - (.84 + .11 * 80 / backdrop->height()));
        QVERIFY(qAbs(edge.green() - qRound(base.green() * (1 - coverAlpha))) <= 3);
        const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
        if (!capture.isEmpty())
            QVERIFY(image.save(capture + (dark ? "/mini-fixed-expanded-dark.png"
                                               : "/mini-fixed-expanded-light.png")));
    }
    floating->mini()->setBackgroundBlur(false);
    QTRY_VERIFY(!visual(mini->contentItem(), "miniLyricBackdrop"));
    floating->mini()->setBackgroundBlur(true);
    QTRY_VERIFY(visual(mini->contentItem(), "miniLyricBackdrop"));
    floating->setPanel("");
    QTRY_COMPARE(mini->height(), 64);
    QCOMPARE(mini->width(), 560);
    QTRY_VERIFY(!visual(mini->contentItem(), "miniLyricBackdrop"));
    click(mini, volume);
    QTRY_VERIFY(volumeOpened());
    QPointer<QObject> popupGuard = popup;
    QPointer<QQuickWindow> popupWindowGuard = volumeSlider->window();
    floating->showMain();
    QTRY_VERIFY(popupGuard.isNull());
    QTRY_VERIFY(popupWindowGuard.isNull() || !popupWindowGuard->isVisible());
    floating->toggleMini();
    mini = nullptr;
    QTRY_VERIFY(([&] {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == "miniPlayerWindow")
                mini = qobject_cast<QQuickWindow *>(candidate);
        return mini != nullptr;
    })());
    QTRY_COMPARE(mini->width(), 560);
    floating->showMain();
    playback.stop();
}

void DesktopPagesTest::floatingPreferencesAndFilteredTimelineKeepIdentity()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("floating.ini"));
    FloatingLyricPreferences desktop(settings, true), mini(settings, false);
    QCOMPARE(desktop.alignment(), QString("both"));
    // Real QWindow logical geometry round-trips, including odd sizes at
    // fractional QT_SCALE_FACTOR. Native mouse/DPI transitions remain a
    // separate Windows device check; setPosition is not a drag simulation.
    const auto geometryArea = QGuiApplication::primaryScreen()->availableGeometry();
    const QRect expected(geometryArea.topLeft() + QPoint(16, 16), QSize(321, 147));
    settings.setValue("floating/desktop/geometry", expected);
    for (int cycle = 0; cycle < 24; ++cycle) {
        QQuickWindow window;
        window.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        FloatingPlayerController controller(settings, true);
        controller.setDesktopEnabled(true);
        controller.attachDesktop(&window);
        QCoreApplication::processEvents();
        QCOMPARE(window.size(), expected.size());
        for (int step = 0; step < 40; ++step) {
            window.setPosition(expected.topLeft() + QPoint(step % 9, step % 7));
            QCoreApplication::processEvents();
            QCOMPARE(window.size(), expected.size());
        }
        window.setPosition(expected.topLeft());
        controller.setLocked(true);
        controller.setLocked(false);
        QCOMPARE(window.size(), expected.size());
        controller.shutdown();
        controller.attachDesktop(nullptr);
        QCOMPARE(settings.value("floating/desktop/geometry").toRect(), expected);
    }
    QCOMPARE(mini.fontSize(), 14);
    mini.setFontSize(99);
    QCOMPARE(mini.fontSize(), 22);
    mini.setFontWeight(900);
    QCOMPARE(mini.fontWeight(), 780);
    mini.setAlignment("both");
    QCOMPARE(mini.alignment(), QString("center"));
    mini.setFollowCoverColor(true);
    mini.setPlayedColor("#FF00AA");
    mini.setSecondaryColor("#27b8cd");
    mini.setSecondaryFollowCoverColor(true);
    FloatingLyricPreferences restored(settings, false);
    QCOMPARE(restored.playedColor(), QString("#ff00aa"));
    QCOMPARE(restored.secondaryColor(), QString("#27b8cd"));
    QVERIFY(restored.secondaryFollowCoverColor());
    QVERIFY(restored.followCoverColor());
    restored.resetColors();
    QCOMPARE(restored.playedColor(), QString());
    QVERIFY(restored.secondaryColor().isEmpty());
    QVERIFY(!restored.secondaryFollowCoverColor());
    QVERIFY(!restored.followCoverColor());
    LyricModel model(nullptr);
    QJsonArray rows;
    for (int i = 0; i < 4; ++i)
        rows.append(QJsonObject{
            {"text", i == 1 ? QStringLiteral("作词：测试") : QStringLiteral("歌词 %1").arg(i)},
            {"start_ms", i * 1000},
            {"duration_ms", 1000},
            {"words", QJsonArray{}}});
    QVERIFY(model.replace({{"lines", rows}}));
    model.setFilter(true, QStringLiteral("^作词"));
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.indexAt(1500), 1);
    QCOMPARE(model.visibleIndex(1), 0);
    QCOMPARE(model.nextVisible(0), 2);
    QCOMPARE(model.startAt(2), 2000);
    QVERIFY(model.lineAt(1).value("filtered").toBool());
    model.setFilter(true, "[");
    QVERIFY(!model.lineAt(1).value("filtered").toBool());
    const QJsonArray words{
        QJsonObject{{"text", QStringLiteral("你好")}, {"start_ms", 0}, {"duration_ms", 1000}},
        QJsonObject{{"text", " world"}, {"start_ms", 1000}, {"duration_ms", 1000}}};
    QVERIFY(model.replace({{"lines", QJsonArray{QJsonObject{{"text", QStringLiteral("你好 world")},
                                                            {"start_ms", 0},
                                                            {"duration_ms", 2000},
                                                            {"words", words},
                                                            {"romanization", "ni hao world"}}}}}));
    const auto ruby = model.rubyAt(0);
    QCOMPARE(ruby.size(), 2);
    QCOMPARE(ruby.first().toMap().value("start_ms").toLongLong(), 0);
    QCOMPARE(ruby.last().toMap().value("start_ms").toLongLong(), 1000);
    QVERIFY(!model.verticalAt(0).isEmpty());
    const QRect area(0, 0, 1200, 800);
    QVERIFY(FloatingPlayerController::chooseUp({400, 700, 360, 64}, area));
    QVERIFY(!FloatingPlayerController::chooseUp({400, 100, 360, 64}, area));
    QVERIFY(area.contains(
        FloatingPlayerController::fitBounds({5000, 5000, 360, 64}, {area}, area, {360, 64})));
}

void DesktopPagesTest::desktopLyricToolbarOverflow()
{
    const auto originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([&] { Test::setNativePointerPosition(originalCursor); });
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto cleanup = qScopeGuard([&session] {
        session.windows.shutdown();
        session.root.reset();
    });
    const auto title = QStringLiteral("星光落在河岸上 A very long song name for the desktop");
    const auto artist = QStringLiteral("夜航乐队 Artist");
    PlaybackServiceTestAccess::trackPresentation(playback, title, artist);
    const QJsonArray lines{QJsonObject{{"text", "星光落在河岸上"},
                                       {"start_ms", 0},
                                       {"duration_ms", 20000},
                                       {"translation", "Starlight"},
                                       {"romanization", "xing guang"},
                                       {"words", QJsonArray{}}}};
    auto *lyrics = playback.lyricText();
    QVERIFY(lyrics->replace({{"lines", lines}}, "toolbar-regression"));
    auto *floating = session.windows.floating();
    floating->setDesktopEnabled(true);
    QQmlComponent component(&session.engine,
                            QUrl("qrc:/qt/qml/EchoMusic/Shell/DesktopLyricWindow.qml"));
    session.root.reset(
        component.createWithInitialProperties({{"service", QVariant::fromValue(floating)},
                                               {"playback", QVariant::fromValue(&playback)}}));
    QVERIFY2(session.root, qPrintable(component.errorString()));
    auto *desktop = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(desktop);
    desktop->setGeometry(36, 350, 720, 170);
    floating->desktop()->setAlwaysOnTop(true);
    QVERIFY(QTest::qWaitForWindowExposed(desktop));
    const auto item = [&](const QString &name) {
        return visual(desktop->contentItem(), "desktopLyric" + name);
    };
    auto *bar = item("Toolbar");
    auto *more = item("More");
    auto *song = item("Title");
    auto *play = item("Play");
    auto *owner = desktop->findChild<QObject *>("desktopLyricMoreOwner");
    QVERIFY(bar && more && song && play && owner);
    const auto menu = [&]() { return owner->property("item").value<QObject *>(); };
    const auto click = [](QQuickItem *button) {
        QVERIFY(button && button->isVisible() && button->isEnabled());
        const auto point = button->mapToScene(button->boundingRect().center()).toPoint();
        QTest::mouseClick(button->window(), Qt::LeftButton, Qt::NoModifier, point);
    };
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    const auto save = [&](QQuickWindow *window, const QString &name) {
        return capture.isEmpty() || window->grabWindow().save(capture + "/" + name + ".png");
    };
    const auto checkLayout = [&](int size, bool vertical) {
        desktop->resize(vertical ? QSize(180, size) : QSize(size, 170));
        // A queued frameSwapped may still describe the previous Cocoa size.
        // Inspect the scene after rendering the requested client area.
        QTRY_COMPARE(bar->property("extent").toInt(), size);
        QTRY_COMPARE(desktop->grabWindow().size(),
                     desktop->size() * desktop->effectiveDevicePixelRatio());
        const auto bounds = [&](QQuickItem *control) {
            return control->mapRectToScene(control->boundingRect());
        };
        QList<QRectF> occupied;
        for (auto name : {"Title", "Offsets", "Transport", "WindowActions"}) {
            auto *control = item(name);
            QVERIFY(control);
            if (!control->isVisible())
                continue;
            const auto rect = bounds(control);
            QVERIFY2(desktop->contentItem()->boundingRect().contains(rect), name);
            for (auto other : occupied)
                QVERIFY2(!other.intersects(rect),
                         qPrintable(QString("%1 %2 %3 vs %4")
                                        .arg(size)
                                        .arg(name)
                                        .arg(QDebug::toString(other), QDebug::toString(rect))));
            occupied.append(rect);
        }
        if (size >= 180)
            QVERIFY(qAbs((vertical ? bounds(play).center().y() : bounds(play).center().x()) -
                         size / 2.) <= 1);
        QVERIFY(play->isVisible());
    };
    Test::moveNativePointer(desktop, {40, 25});
    QTRY_VERIFY(bar->isEnabled());
    QVERIFY(!menu());
    auto *settings = item("Settings");
    QVERIFY(settings);
    auto translated = lines.at(0).toObject();
    translated.remove("romanization");
    auto plain = translated;
    plain.remove("translation");
    const auto checkStableActions = [&](int size, bool vertical) {
        checkLayout(size, vertical);
        const bool inlineSettings = size >= (vertical ? 510 : 514);
        auto *trigger = inlineSettings ? settings : more;
        const auto position = trigger->mapToScene({0, 0});
        const auto verifyTrigger = [&] {
            checkLayout(size, vertical);
            QCOMPARE(settings->isVisible(), inlineSettings);
            QCOMPARE(more->isVisible(), !inlineSettings);
            QCOMPARE(trigger->mapToScene({0, 0}), position);
        };
        verifyTrigger();
        lyrics->clear();
        verifyTrigger();
        QVERIFY(lyrics->replace({{"lines", QJsonArray{plain}}}, "plain"));
        verifyTrigger();
        QVERIFY(lyrics->replace({{"lines", QJsonArray{translated}}}, "translation-only"));
        verifyTrigger();
        QVERIFY(lyrics->replace({{"lines", lines}}, "toolbar-regression"));
        verifyTrigger();
    };
    for (int size : {420, 454, 513, 514, 540, 587, 588})
        checkStableActions(size, false);
    for (int size :
         {720, 588, 587, 520, 454, 420, 360, 320, 280, 270, 269, 240, 180, 120, 100, 80}) {
        checkLayout(size, false);
        if (size >= 360)
            QVERIFY(song->isVisible() && song->width() >= 48);
        if (size == 360 || size == 454) {
            QVERIFY(more->isVisible() && item("Lock")->isVisible() && item("Close")->isVisible());
            QVERIFY(item("Previous")->isVisible() && item("Next")->isVisible());
            QVERIFY(save(desktop, QString("desktop-%1").arg(size)));
        }
    }
    for (int size : {360, 80}) {
        session.theme.setMode(size == 360 ? ThemeStore::Light : ThemeStore::Dark);
        lyrics->setWantTranslation(true);
        lyrics->setWantRomanization(true);
        checkLayout(size, false);
        Test::moveNativePointer(desktop, more->mapToScene({15, 15}).toPoint());
        QTRY_VERIFY(bar->isEnabled());
        click(more);
        QTRY_VERIFY(menu() && menu()->property("opened").toBool());
        QPointer<QObject> popup = menu();
        auto *content = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(content && content->window() && content->window() != desktop);
        auto entry = [&](const QString &name) {
            return visual(content, "desktopLyricMenu" + name);
        };
        QTRY_VERIFY(entry("Plus") && entry("Plus")->isVisible());
        QVERIFY(entry("Settings")->isVisible() && !settings->isVisible());
        QTRY_VERIFY(entry("OffsetLabel")->width() >= entry("OffsetLabel")->implicitWidth());
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa")
            QTRY_VERIFY(nativeFloatingAppearance(content->window()).value("level").toLongLong() >
                        nativeFloatingAppearance(desktop).value("level").toLongLong());
#endif
        QVERIFY(entry("Track")->isVisible() == (size == 80));
        if (size == 80) {
            QCOMPARE(entry("Track")->property("text").toString(), title + " - " + artist);
            QVERIFY(entry("Close")->isVisible() && entry("Lock")->isVisible());
        }
        auto *last = entry(size == 360 ? "Settings" : "Close");
        QTRY_VERIFY(last->mapToScene({0, last->height()}).y() <= content->window()->height());
        QTRY_COMPARE(content->window()->grabWindow().size(),
                     content->window()->size() * content->window()->effectiveDevicePixelRatio());
        QVERIFY(save(content->window(), QString("menu-%1").arg(size)));
        const bool translation = lyrics->wantTranslation();
        click(entry("Translation"));
        QTRY_COMPARE(lyrics->wantTranslation(), !translation);
        QVERIFY(lyrics->wantRomanization());
        click(entry("Plus"));
        click(entry("Plus"));
        QTRY_COMPARE(lyrics->trackOffsetMs(), 2 * qRound(lyrics->offsetStep() * 1000));
        QVERIFY(save(content->window(), QString("adjusted-%1").arg(size)));
        click(entry("TranslationSwitch"));
        QTRY_COMPARE(lyrics->wantTranslation(), translation);
        click(entry("Reset"));
        QTRY_COMPARE(lyrics->trackOffsetMs(), 0);
        if (size == 360)
            click(more);
        else
            desktop->resize(720, 170);
        QTRY_VERIFY(!menu() && !popup);
    }
    floating->desktop()->setLayout("vertical");
    for (int size : {454, 509, 510})
        checkStableActions(size, true);
    for (int size : {600, 454, 360, 240, 180, 120, 80})
        checkLayout(size, true);
    QVERIFY(more->isVisible());
    floating->desktop()->setLayout("horizontal");
    checkLayout(720, false);
    QVERIFY(!more->isVisible() && song->isVisible() && item("Offsets")->isVisible());
    const auto position = item("Offset-1")->mapToScene({0, 0});
    lyrics->adjustTrackOffset(1);
    checkLayout(720, false);
    QCOMPARE(item("Offset-1")->mapToScene({0, 0}), position);
    lyrics->resetTrackOffset();
    QVERIFY(lyrics->replace({{"lines", QJsonArray{translated}}}, "translation-only"));
    checkLayout(454, false);
    QVERIFY(song->isVisible() && item("Text-translation")->isVisible());
    QVERIFY(!item("Text-romanization")->isVisible());
    lyrics->clear();
    checkLayout(360, false);
    QVERIFY(!item("TextToggles")->isVisible() && !item("Offsets")->isVisible());
    QVERIFY(more->isVisible() && song->isVisible());
    QVERIFY(warnings.isEmpty());
}

void DesktopPagesTest::desktopLyricsMatchSourceChromeAndHoverUnlock()
{
    if (QGuiApplication::platformName() == "offscreen")
        QSKIP("Requires native global cursor and transparent window pixels");
    const auto originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([&] { Test::setNativePointerPosition(originalCursor); });
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    playback.lyricText()->setWantTranslation(false);
    playback.lyricText()->setWantRomanization(false);
    const QJsonArray rows{QJsonObject{{"text", QStringLiteral("这盛世每一天")},
                                      {"start_ms", 0},
                                      {"duration_ms", 20000},
                                      {"translation", "Peace and ordinary days"},
                                      {"romanization", "zhe sheng shi mei yi tian"},
                                      {"words", QJsonArray{}}},
                          QJsonObject{{"text", QStringLiteral("山河无恙 烟火寻常")},
                                      {"start_ms", 20000},
                                      {"duration_ms", 20000},
                                      {"words", QJsonArray{}}}};
    QVERIFY(playback.lyrics()->replace({{"lines", rows}}));
    const auto findWindow = [](const QString &name) -> QQuickWindow * {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == name)
                return qobject_cast<QQuickWindow *>(candidate);
        return nullptr;
    };
    auto *floating = session.windows.floating();
    floating->setLocked(false);
    floating->setDesktopEnabled(true);
    QTRY_VERIFY(findWindow("desktopLyricWindow"));
    auto *desktop = findWindow("desktopLyricWindow");
    desktop->setGeometry(session.window->x() + 80, session.window->y() + 120, 720, 220);
    QTRY_VERIFY(QTest::qWaitForWindowExposed(desktop));
    auto *panel = visual(desktop->contentItem(), "desktopLyricPanel");
    auto *toolbar = visual(desktop->contentItem(), "desktopLyricToolbar");
    auto *viewport = visual(desktop->contentItem(), "desktopLyricViewport");
    auto *lock = visual(desktop->contentItem(), "desktopLyricLock");
    QVERIFY(panel && toolbar && viewport && lock);
    auto *overflow = visual(desktop->contentItem(), "desktopLyricMore");
    QVERIFY(overflow);
    QTRY_VERIFY(!overflow->isVisible());
    auto *source = visual(desktop->contentItem(), "desktopLyricSource");
    auto *settings = visual(desktop->contentItem(), "desktopLyricSettings");
    auto *translation = visual(desktop->contentItem(), "desktopLyricText-translation");
    auto *romanization = visual(desktop->contentItem(), "desktopLyricText-romanization");
    QVERIFY(source && settings && translation && romanization);
    const auto iconsReady = [](auto &&self, QQuickItem *item) -> bool {
        if (!item->isVisible())
            return true;
        if (item->objectName() == "iconImage" && item->property("status").toInt() != 1)
            return false;
        for (auto *child : item->childItems())
            if (!self(self, child))
                return false;
        return true;
    };
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    const auto save = [&](QQuickWindow *window, const QString &name) {
        return capture.isEmpty() || window->grabWindow().save(capture + "/" + name + ".png");
    };
    const auto prepareDesktop = [&] {
    // This tool must remain above the main window without accepting
    // keyboard focus. Raising the main window would obscure its input.
#ifdef Q_OS_MACOS
        Test::activateTestApplication();
#endif
        desktop->raise();
        return QTest::qWaitForWindowExposed(desktop);
    };
    const auto click = [&](QQuickItem *item) {
        QVERIFY(prepareDesktop());
        Test::FrameSpy frame(desktop);
        desktop->requestUpdate();
        QTRY_VERIFY(!frame.isEmpty());
        const auto point = item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
        Test::moveNativePointer(desktop, point);
        QTRY_VERIFY(item->isEnabled());
        QSignalSpy clicked(item, SIGNAL(clicked()));
        QTest::mouseClick(desktop, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(clicked.size(), 1);
    };
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        const auto suffix = mode == ThemeStore::Light ? "light" : "dark";
        QVERIFY(prepareDesktop());
        Test::moveNativePointer(desktop, {-40, -40});
        QTRY_COMPARE(toolbar->opacity(), 0.);
        QTRY_COMPARE(panel->property("color").value<QColor>().alpha(), 0);
        QVERIFY(save(desktop, QString("desktop-rest-%1").arg(suffix)));
        Test::moveNativePointer(desktop, {360, 100});
        QTRY_COMPARE(toolbar->opacity(), 1.);
        QTRY_VERIFY(iconsReady(iconsReady, toolbar));
        QTRY_COMPARE(panel->property("color").value<QColor>(), QColor("#99000000"));
        QCOMPARE(toolbar->x(), 12.);
        QCOMPARE(toolbar->y(), 12.);
        QCOMPARE(viewport->x(), 24.);
        QCOMPARE(viewport->y(), 64.);
        QCOMPARE(lock->property("foreground").value<QColor>(), QColor("white"));
        QCOMPARE(lock->property("glyph").toString(), QString("lock"));
        QVERIFY(source->isVisible() && settings->isVisible());
        QVERIFY(translation->isVisible() && romanization->isVisible());
        QVERIFY(source->mapToScene({0, 0}).x() < translation->mapToScene({0, 0}).x());
        QVERIFY(romanization->mapToScene({0, 0}).x() < settings->mapToScene({0, 0}).x());
        QVERIFY(settings->mapToScene({0, 0}).x() < lock->mapToScene({0, 0}).x());
        auto *lockImage = visual(lock, "iconImage");
        QVERIFY(lockImage);
        QTRY_COMPARE(lockImage->property("status").toInt(), 1);
        Test::moveNativePointer(desktop, translation->mapToScene({16, 16}).toPoint());
        click(translation);
        QTRY_VERIFY(playback.lyricText()->wantTranslation());
        click(translation);
        QTRY_VERIFY(!playback.lyricText()->wantTranslation());
        Test::moveNativePointer(desktop, romanization->mapToScene({16, 16}).toPoint());
        click(romanization);
        QTRY_VERIFY(playback.lyricText()->wantRomanization());
        click(romanization);
        QTRY_VERIFY(!playback.lyricText()->wantRomanization());
        Test::moveNativePointer(desktop, {360, 100});
        auto image = desktop->grabWindow();
        QVERIFY(!image.isNull());
        const auto lockBounds = lock->mapRectToScene({0, 0, lock->width(), lock->height()});
        const auto ratio = image.width() / qreal(desktop->width());
        const auto lockPixels =
            image.copy(QRectF(lockBounds.topLeft() * ratio, lockBounds.size() * ratio).toRect());
        int lockInk = 0;
        for (int y = 0; y < lockPixels.height(); ++y)
            for (int x = 0; x < lockPixels.width(); ++x) {
                const auto ink = lockPixels.pixelColor(x, y);
                lockInk +=
                    ink.alpha() > 220 && ink.red() > 220 && ink.green() > 220 && ink.blue() > 220;
            }
        QVERIFY(lockInk > 20);
        auto background = image.pixelColor(image.width() / 2, image.height() - 12);
        QVERIFY2(background.red() < 3 && background.green() < 3 && background.blue() < 3,
                 qPrintable(background.name(QColor::HexArgb)));
        QVERIFY(qAbs(background.alpha() - 153) <= 2);
        QVERIFY(save(desktop, QString("desktop-hover-%1").arg(suffix)));
#ifdef Q_OS_MACOS
        QVERIFY(!nativeFloatingAppearance(desktop).value("titled").toBool());
        QVERIFY(!nativeFloatingAppearance(desktop).value("opaque").toBool());
#endif
        Test::moveNativePointer(desktop, {-40, -40});
        QTRY_VERIFY(!desktop->geometry().contains(QCursor::pos()));
        floating->setLocked(true);
        QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
        QPointer<QQuickWindow> unlock = findWindow("desktopLyricUnlockWindow");
        QTRY_VERIFY(!unlock->isVisible());
        QVERIFY(!floating->unlockVisible());
        QVERIFY(desktop->flags().testFlag(Qt::WindowTransparentForInput));
        Test::moveNativePointer(desktop, {360, 100});
        QTRY_VERIFY(desktop->geometry().contains(QCursor::pos()));
        QTRY_VERIFY(unlock->isVisible());
        QTRY_VERIFY(floating->unlockVisible());
        QCOMPARE(toolbar->opacity(), 0.);
        QCOMPARE(panel->property("color").value<QColor>().alpha(), 0);
        QTRY_COMPARE(unlock->geometry().topLeft(),
                     desktop->mapToGlobal(lock->mapToScene({0, 0}).toPoint()));
        QCOMPARE(unlock->size(), lock->size().toSize());
        QVERIFY(!unlock->flags().testFlag(Qt::WindowTransparentForInput));
        auto *button = visual(unlock->contentItem(), "desktopLyricUnlock");
        QVERIFY(button);
        QCOMPARE(button->property("foreground").value<QColor>(), QColor("white"));
        image = unlock->grabWindow();
        background = image.pixelColor(image.width() / 2, image.height() - 4);
        QVERIFY(background.red() < 3 && background.green() < 3 && background.blue() < 3);
        QVERIFY(qAbs(background.alpha() - 115) <= 2);
        int whitePixels = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const auto ink = image.pixelColor(x, y);
                whitePixels +=
                    ink.alpha() > 220 && ink.red() > 220 && ink.green() > 220 && ink.blue() > 220;
            }
        QVERIFY(whitePixels > 20);
        QVERIFY(save(unlock, QString("unlock-%1").arg(suffix)));
        QVERIFY(save(desktop, QString("desktop-locked-%1").arg(suffix)));
        Test::moveNativePointer(desktop, {-40, -40});
        QTRY_VERIFY(!desktop->geometry().contains(QCursor::pos()));
        QTRY_VERIFY(!unlock->isVisible());
        // Revealing/hiding must reuse the tiny window, not remount the lyric viewport.
        QCOMPARE(unlock.data(), findWindow("desktopLyricUnlockWindow"));
        Test::moveNativePointer(desktop, {360, 100});
        QTRY_VERIFY(desktop->geometry().contains(QCursor::pos()));
        QTRY_VERIFY(unlock->isVisible());
        floating->desktop()->setShowUnlockButton(false);
        QTRY_VERIFY(unlock.isNull());
        QVERIFY(!floating->unlockAvailable());
        floating->desktop()->setShowUnlockButton(true);
        QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
        unlock = findWindow("desktopLyricUnlockWindow");
        QTRY_VERIFY(unlock->isVisible());
        desktop->hide();
        QTRY_VERIFY(!unlock->isVisible());
        desktop->show();
        QTRY_VERIFY(unlock->isVisible());
        // The lock and escape control share geometry, also after a layout switch.
        floating->desktop()->setLayout("vertical");
        desktop->resize(240, 600);
        Test::moveNativePointer(desktop, {80, 100});
        QTRY_VERIFY(desktop->geometry().contains(QCursor::pos()));
        QTRY_VERIFY(unlock->isVisible());
        QTRY_COMPARE(unlock->geometry().topLeft(),
                     desktop->mapToGlobal(lock->mapToScene({0, 0}).toPoint()));
        QVERIFY(viewport->x() + viewport->width() < toolbar->x());
        for (const auto &name : {QString("desktopLyricOffsets"), QString("desktopLyricTransport"),
                                 QString("desktopLyricWindowActions")}) {
            auto *group = visual(desktop->contentItem(), name);
            QVERIFY(group);
            QTRY_VERIFY(qAbs(group->mapToScene({group->width() / 2, 0}).x() -
                             (toolbar->x() + toolbar->width() / 2)) < 1);
        }
        QVERIFY(save(desktop, QString("desktop-vertical-locked-%1").arg(suffix)));
        floating->setLocked(false);
        QTRY_VERIFY(unlock.isNull());
        Test::moveNativePointer(desktop, {80, 100});
        QTRY_COMPARE(toolbar->opacity(), 1.);
        QTRY_VERIFY(iconsReady(iconsReady, toolbar));
        QVERIFY(save(desktop, QString("desktop-vertical-hover-%1").arg(suffix)));
        floating->desktop()->setLayout("horizontal");
        desktop->resize(720, 220);
        // Let the native resize and GridLayout polish finish before using
        // the separate unlock window's geometry from the vertical layout.
        QTRY_VERIFY(toolbar->width() > toolbar->height());
        Test::moveNativePointer(desktop, {360, 100});
        floating->setLocked(true);
        QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
        unlock = findWindow("desktopLyricUnlockWindow");
        QTRY_VERIFY(unlock->isVisible());
        QTRY_COMPARE(unlock->geometry().topLeft(),
                     desktop->mapToGlobal(lock->mapToScene({0, 0}).toPoint()));
        QTRY_VERIFY(QRect(QPoint(), desktop->size())
                        .contains(desktop->mapFromGlobal(unlock->mapToGlobal(QPoint(16, 16)))));
        Test::moveNativePointer(unlock, {16, 16});
        QTest::mouseClick(unlock, Qt::LeftButton, Qt::NoModifier, {16, 16});
        QTRY_VERIFY(!floating->locked());
        QTRY_VERIFY(unlock.isNull());
        QVERIFY(!desktop->flags().testFlag(Qt::WindowTransparentForInput));
        QVERIFY(prepareDesktop());
        // QtTest's synthetic click retires the separate unlock window; route
        // the stationary cursor's next hover to the newly exposed tool.
        Test::moveNativePointer(desktop, desktop->mapFromGlobal(QCursor::pos()));
        QTRY_COMPARE(toolbar->opacity(), 1.);
    }
    floating->setLocked(true);
    floating->setDesktopEnabled(false);
    QTRY_VERIFY(!findWindow("desktopLyricUnlockWindow"));
    QTRY_VERIFY(!findWindow("desktopLyricWindow"));
    QVERIFY(!floating->unlockAvailable());
    QVERIFY(!floating->unlockVisible());
}

void DesktopPagesTest::desktopLyricWindowShowsWhileMainHidden()
{
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.auxiliary.reset();
        // Let unloaded auxiliary windows release QML bindings before the local player dies.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        session.window = nullptr;
    });
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    // Desktop lyrics are an independent desktop surface: the main window may
    // sit hidden (tray/background) while they are enabled. Enabling them must
    // therefore show the lyric window immediately, without waiting for the
    // main window to become visible; the explicit transientParent: null keeps
    // Qt Quick from installing an automatic transient parent that could tie
    // the show to the main window.
    session.window->hide();
    auto *floating = session.windows.floating();
    floating->setDesktopEnabled(true);
    const auto findWindow = [](const QString &name) -> QQuickWindow * {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == name)
                return qobject_cast<QQuickWindow *>(candidate);
        return nullptr;
    };
    QTRY_VERIFY(findWindow("desktopLyricWindow"));
    QTRY_VERIFY(findWindow("desktopLyricWindow")->isVisible());
    QVERIFY(!findWindow("desktopLyricWindow")->transientParent());
    auto *wallpaper = session.windows.wallpaper();
    QVERIFY(!wallpaper->enabled());
    QCOMPARE(wallpaper->options()["follow"], QVariant(1));
    QCOMPARE(wallpaper->options()["dim"].toInt(), 0);
    {
        WallpaperController prefs(session.preferences, true);
        QCOMPARE(prefs.frameRates(59.94), (QList<int>{15, 24, 30, 60, 0}));
        QCOMPARE(prefs.frameRates(75), prefs.frameRates(60));
        QCOMPARE(prefs.frameRates(0), (QList<int>{15, 24, 30, 60, 90, 120, 0}));
        QCOMPARE(prefs.effectiveFps(120, 59.94), 60);
        QCOMPARE(prefs.effectiveFps(120, 120), 120);
        QCOMPARE(prefs.effectiveFps(0, 60), 0);
        QCOMPARE(prefs.effectiveFps(60, 50), 30);
        prefs.configureDisplay("test-a", true, 0);
        prefs.configureDisplay("test-b", false, 24);
        prefs.setOption("dim", 35);
        QCOMPARE(prefs.options()["follow"], QVariant(1));
        prefs.setOption("follow", 0);
        WallpaperController restored(session.preferences, true);
        QCOMPARE(restored.displays(), prefs.displays());
        QCOMPARE(restored.displays()["test-a"].toMap()["fps"], QVariant(0));
        QCOMPARE(restored.options()["dim"].toInt(), 35);
        QCOMPARE(restored.options()["follow"], QVariant(0));
        if (restored.available()) {
            QQmlComponent settings(
                &session.engine,
                QUrl("qrc:/qt/qml/EchoMusic/Settings/WallpaperSettingsSection.qml"));
            QScopedPointer<QObject> panel(settings.createWithInitialProperties(
                {{"controller", QVariant::fromValue(&restored)}, {"width", 720}}));
            QVERIFY2(panel, qPrintable(settings.errorString()));
            auto *section = qobject_cast<QQuickItem *>(panel.data());
            QVERIFY(section);
            restored.setEnabled(true);
            QPointer<QQuickItem> output;
            QTRY_VERIFY((output = visual(section, "wallpaperFps")));
            const auto *screen = QGuiApplication::screens().first();
            const auto key = restored.displayKey(screen->name(), screen->serialNumber(),
                                                 screen->manufacturer(), screen->model());
            const auto hz = screen->refreshRate();
            QCOMPARE(restored.refreshRates().value(key).toReal(), hz);
            const auto choices = restored.frameRates(hz);
            restored.configureDisplay(key, true, 120);
            QTRY_COMPARE(output->property("currentText").toString(),
                         QString("%1 FPS").arg(restored.effectiveFps(120, hz)));
            QCOMPARE(restored.displays()[key].toMap()["fps"].toInt(), 120);
            const int unlimited = int(choices.indexOf(0));
            QVERIFY(QMetaObject::invokeMethod(output, "choose", Q_ARG(int, unlimited)));
            QTRY_COMPARE(output->property("currentText").toString(), QStringLiteral("不限制"));
            restored.setEnabled(false);
            QTRY_VERIFY(!visual(section, "wallpaperFps"));
            restored.setEnabled(true);
            QTRY_VERIFY((output = visual(section, "wallpaperFps")));
            QTRY_COMPARE(output->property("currentText").toString(), QStringLiteral("不限制"));
            QVERIFY(QMetaObject::invokeMethod(output, "choose", Q_ARG(int, 2)));
            QTRY_COMPARE(output->property("currentText").toString(), QStringLiteral("30 FPS"));
            QCOMPARE(playback.lyricAppearance()->backgroundFps(), 60);
            const auto dimLabel = QStringLiteral("背景压暗（%）");
            QTRY_VERIFY(visualText(section, dimLabel));
            restored.setOption("follow", 1);
            QTRY_VERIFY(!visualText(section, dimLabel));
            QVERIFY(!visualText(section, QStringLiteral("浮尘数量")));
            restored.setOption("follow", 0);
            QTRY_VERIFY(visualText(section, dimLabel));
        }
    }
    if (wallpaper->available() && QGuiApplication::platformName() == "cocoa") {
        wallpaper->setEnabled(true);
        QTRY_VERIFY(findWindow("lyricWallpaper"));
        QPointer<QQuickWindow> wall = findWindow("lyricWallpaper");
        QTRY_VERIFY(wall->isVisible());
        QVERIFY(!wall->transientParent());
        QVERIFY(wall->flags().testFlag(Qt::WindowTransparentForInput));
        QCOMPARE(wall->geometry(), wall->screen()->geometry());
#ifdef Q_OS_MACOS
        const auto native = nativeFloatingAppearance(wall);
        QVERIFY(native["ignoresMouseEvents"].toBool());
        QVERIFY(native["allSpaces"].toBool());
        QVERIFY(native["level"].toLongLong() < 0);
        QVERIFY(!native["hidesOnDeactivate"].toBool());
#endif
        QVERIFY(findWindow("desktopLyricWindow")->isVisible());
        QCOMPARE(wall->property("fps").toInt(),
                 wallpaper->effectiveFps(60, wall->screen()->refreshRate()));
        QCOMPARE(wall->property("follow"), QVariant(true));
        wallpaper->setOption("follow", 0);
        const auto key =
            wall->property("surfaceKey").toString().sliced(QString("wallpaper:").size());
        QPointer<QQuickItem> dim = visual(wall->contentItem(), "wallpaperDim");
        QVERIFY(dim);
        QCOMPARE(dim->opacity(), 0.);
        QTRY_VERIFY(wall && wall->isExposed());
        const auto cornerAlpha = [&wall] {
            const auto image = wall->grabWindow();
            return image.isNull() ? -1 : image.pixelColor(4, 4).alpha();
        };
        QCOMPARE(cornerAlpha(), 0);
        wallpaper->setOption("dim", 35);
        QCOMPARE(dim->opacity(), .35);
        QVERIFY(qAbs(cornerAlpha() - 89) <= 2);
        const auto path = session.directory.filePath("wall-motion.wav");
        QVERIFY(writeFloatingTestWave(path));
        PlaybackTrack song;
        song.id = path;
        song.localPath = path;
        song.durationMs = 16000;
        song.title = QStringLiteral("壁纸时钟验证");
        QImage art(128, 128, QImage::Format_RGB32);
        art.fill(Qt::darkCyan);
        const auto cover = session.directory.filePath("wall-motion.png");
        QVERIFY(art.save(cover));
        song.cover = QUrl::fromLocalFile(cover).toString();
        playback.setVolume(0);
        playback.playTracks({song}, 0, "Wallpaper", "wall-clock");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
        QTRY_VERIFY(playback.lyricState() != "loading");
        const QJsonArray lines{QJsonObject{{"text", "晚风轻轻吹过"},
                                           {"start_ms", 0},
                                           {"duration_ms", 6000},
                                           {"words", QJsonArray{}}},
                               QJsonObject{{"text", "让音乐留在身边"},
                                           {"start_ms", 6000},
                                           {"duration_ms", 6000},
                                           {"words", QJsonArray{}}}};
        QVERIFY(playback.lyricText()->replace({{"offset_ms", 0}, {"lines", lines}}, song.id));
        QVERIFY(wall);
        QTRY_VERIFY_WITH_TIMEOUT(wall && wall->property("renderTime").toDouble() > 100, 5000);
        const auto start = wall->property("renderTime").toDouble();
        QTRY_VERIFY(wall->property("renderTime").toDouble() > start + 100);
        playback.lyricAppearance()->setBackgroundStyle("sand");
        playback.lyricAppearance()->setBackgroundFps(30);
        session.theme.setMotionEnabled(true);
        wallpaper->setOption("dust", 5);
        wallpaper->setOption("follow", 1);
        const auto dustTime = wall->property("elapsed");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(wall && dim);
        QCOMPARE(dim->opacity(), 0.);
        QPointer<QQuickItem> surface;
        QTRY_VERIFY((surface = visual(wall->contentItem(), "playbackBackgroundSurface")));
        QTRY_VERIFY(surface->property("phase").toReal() > 0);
        for (const int fps : {60, 30, 0}) {
            wallpaper->configureDisplay(key, true, fps);
            QCOMPARE(wall->property("fps").toInt(),
                     wallpaper->effectiveFps(fps, wall->screen()->refreshRate()));
            QCOMPARE(playback.lyricAppearance()->backgroundFps(), 30);
            QSignalSpy updates(wall, SIGNAL(renderTimeChanged()));
            QSignalSpy frames(surface, SIGNAL(phaseChanged()));
            QElapsedTimer timer;
            QEventLoop loop;
            QTimer::singleShot(1200, Qt::PreciseTimer, &loop, &QEventLoop::quit);
            timer.start();
            loop.exec();
            QVERIFY(wall && surface);
            const auto rate = updates.count() * 1000. / timer.elapsed();
            qInfo() << "Wallpaper limit" << fps << "updates/sec" << rate << "phase changes"
                    << frames.count();
            QVERIFY(rate > 0);
            QVERIFY(!fps || rate <= fps + 2);
            QCOMPARE(frames.count(), updates.count());
        }
        QCOMPARE(wall->property("elapsed"), dustTime);
        wallpaper->setOption("follow", 0);
        QCOMPARE(dim->opacity(), .35);
        QTRY_VERIFY(wall->property("elapsed").toDouble() > dustTime.toDouble());
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        QTRY_VERIFY(!wall->property("running").toBool());
        const auto paused = wall->property("renderTime").toDouble();
        QTest::qWait(400);
        QCOMPARE(wall->property("renderTime").toDouble(), paused);
        playback.seek(6200);
        QTRY_VERIFY(qAbs(wall->property("renderTime").toDouble() - 6200) < 200);
        wallpaper->setOption("follow", 1);
        QTest::qWait(100);
        wallpaper->setOption("hidePaused", 1);
        QTRY_VERIFY(!findWindow("lyricWallpaper"));
        wallpaper->setOption("hidePaused", 0);
        QTRY_VERIFY(findWindow("lyricWallpaper"));
        wallpaper->setEnabled(false);
        QTRY_VERIFY(!findWindow("lyricWallpaper"));
        wallpaper->setEnabled(true);
        QTRY_VERIFY(findWindow("lyricWallpaper"));
    }
    floating->setDesktopEnabled(false);
    QTRY_VERIFY(!findWindow("desktopLyricWindow"));
    if (QGuiApplication::platformName() == "offscreen") {
        // Exercise the QML lifetime without mounting a native taskbar. Unload
        // in the creation turn, before the viewport can consume its first update.
        QObject *taskbar = nullptr;
        for (auto *child : session.auxiliary->children())
            if (child->property("windowSource").toUrl().fileName() == "TaskbarLyricWindow.qml")
                taskbar = child;
        QVERIFY(taskbar);
        for (int pass = 0; pass < 2; ++pass) {
            QVERIFY(taskbar->setProperty("requested", true));
            QVERIFY(findWindow("taskbarLyricWindow"));
            QVERIFY(taskbar->setProperty("requested", false));
            QTRY_VERIFY(!findWindow("taskbarLyricWindow"));
            floating->setDesktopEnabled(true);
            QTRY_VERIFY(findWindow("desktopLyricWindow"));
            floating->setLocked(true);
            if (floating->unlockAvailable())
                QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
            floating->setLocked(false);
            QTRY_VERIFY(!findWindow("desktopLyricUnlockWindow"));
            floating->setDesktopEnabled(false);
            QTRY_VERIFY(!findWindow("desktopLyricWindow"));
            floating->showMini();
            QTRY_VERIFY(findWindow("miniPlayerWindow"));
            floating->leaveMini();
            QTRY_VERIFY(!findWindow("miniPlayerWindow"));
        }
    }
    session.window->show();
    QVERIFY(warnings.isEmpty());
}

void DesktopPagesTest::floatingWindowsIgnoreMainWindowMinimize()
{
    if (QGuiApplication::platformName() != "windows")
        QSKIP("Requires the windows platform to reproduce native owner propagation");
    const auto originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([&] { Test::setNativePointerPosition(originalCursor); });
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    const auto findWindow = [](const QString &name) -> QQuickWindow * {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == name)
                return qobject_cast<QQuickWindow *>(candidate);
        return nullptr;
    };
    // A window declared inside the main window receives an automatic
    // transient parent when its component completes, and the first show turns
    // that parent into the Win32 owner: Windows then hides and restores the
    // owned tool window together with the main window. attachDesktop clears
    // the transient parent afterwards in Component.onCompleted, but that only
    // ever reaches the Qt-level property - the native owner persists until
    // the next show - so the QML windows must opt out before their first show
    // with an explicit transientParent: null.
    auto *floating = session.windows.floating();
    floating->setLocked(false);
    floating->setDesktopEnabled(true);
    QTRY_VERIFY(findWindow("desktopLyricWindow"));
    QPointer<QQuickWindow> desktop = findWindow("desktopLyricWindow");
    QVERIFY(QTest::qWaitForWindowExposed(desktop));
    floating->setLocked(true);
    QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
    Test::moveNativePointer(desktop.data(), {360, 100});
    QTRY_VERIFY(floating->unlockVisible());
    QPointer<QQuickWindow> unlock = findWindow("desktopLyricUnlockWindow");
    QVERIFY(unlock && unlock->isVisible());
    Test::verifyFloatingWindowsAcrossMinimize(*session.window, {desktop.data(), unlock.data()});
    if (QTest::currentTestFailed())
        return;
    // The mini player replaces a hidden main window, so it cannot observe the
    // minimize propagation; still verify it is not owned either.
    Test::moveNativePointer(desktop.data(), {-40, -40});
    floating->setLocked(false);
    QTRY_VERIFY(unlock.isNull());
    floating->showMini();
    QTRY_VERIFY(floating->miniWindow());
    QTRY_VERIFY(floating->miniWindow()->isVisible());
    QVERIFY(!floating->miniWindow()->transientParent());
#ifdef Q_OS_WIN
    QVERIFY(GetWindowLongPtrW(reinterpret_cast<HWND>(floating->miniWindow()->winId()),
                              GWLP_HWNDPARENT) == 0);
#endif
    QPointer<QQuickWindow> mini = floating->miniWindow();
    floating->showMain();
    QTRY_VERIFY(mini.isNull());
    floating->setDesktopEnabled(false);
    QTRY_VERIFY(desktop.isNull());
    QVERIFY(warnings.isEmpty());
}

void DesktopPagesTest::nativeFloatingWindowsShareStateAndReleaseAcrossCycles()
{
    const auto originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([&] { Test::setNativePointerPosition(originalCursor); });
    Session session;
    session.theme.setMotionEnabled(false);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QJsonArray rows;
    const bool measure = qEnvironmentVariableIntValue("ECHO_FLOATING_PERF");
    const auto initialRss = measure ? floatingRssKiB() : 0;
    const int rowCount = measure ? 10000 : 150;
    for (int i = 0; i < rowCount; ++i)
        rows.append(QJsonObject{{"text", QStringLiteral("夜色温柔 让音乐留在身边 %1").arg(i)},
                                {"start_ms", i * 1000},
                                {"duration_ms", 1000},
                                {"words", QJsonArray{}},
                                {"translation", "Stay close to the music"},
                                {"romanization", "ye se wen rou"}});
    QVERIFY(playback.lyrics()->replace({{"lines", rows}}));
    const auto findWindow = [](const QString &name) -> QQuickWindow * {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (candidate->objectName() == name)
                return qobject_cast<QQuickWindow *>(candidate);
        return nullptr;
    };
    auto *floating = session.windows.floating();
    const auto capture = qEnvironmentVariable("ECHO_FLOATING_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (int cycle = 0; cycle < (measure ? 8 : 3); ++cycle) {
        floating->setDesktopEnabled(true);
        QTRY_VERIFY(findWindow("desktopLyricWindow"));
        QPointer<QQuickWindow> desktop = findWindow("desktopLyricWindow");
        QTRY_VERIFY(desktop->isVisible());
        QVERIFY(!desktop->transientParent());
        auto *viewport = visual(desktop->contentItem(), "desktopLyricViewport");
        QVERIFY(viewport);
        if (cycle == 0) {
            playback.lyricText()->setWantTranslation(false);
            playback.lyricText()->setWantRomanization(false);
            auto *overflow = visual(desktop->contentItem(), "desktopLyricMore");
            QVERIFY(overflow);
            QTRY_VERIFY(!overflow->isVisible());
            for (const auto &name :
                 {QString("desktopLyricSource"), QString("desktopLyricSettings"),
                  QString("desktopLyricOffset--1"), QString("desktopLyricOffset-1")}) {
                auto *button = visual(desktop->contentItem(), name);
                QVERIFY(button && button->isVisible());
                auto *icon = visual(button, "iconImage");
                QVERIFY(icon);
                QTRY_COMPARE(icon->property("status").toInt(), 1);
            }
            auto *translation = visual(desktop->contentItem(), "desktopLyricText-translation");
            auto *romanization = visual(desktop->contentItem(), "desktopLyricText-romanization");
            QVERIFY(translation && translation->isVisible());
            QVERIFY(romanization && romanization->isVisible());
            Test::moveNativePointer(desktop, translation->mapToScene({16, 16}).toPoint());
            QTRY_VERIFY(translation->isEnabled());
            QTest::mouseClick(desktop, Qt::LeftButton, Qt::NoModifier,
                              translation->mapToScene({16, 16}).toPoint());
            QTRY_VERIFY(playback.lyricText()->wantTranslation());
            QTest::mouseClick(desktop, Qt::LeftButton, Qt::NoModifier,
                              translation->mapToScene({16, 16}).toPoint());
            QTRY_VERIFY(!playback.lyricText()->wantTranslation());
            QTest::mouseClick(desktop, Qt::LeftButton, Qt::NoModifier,
                              romanization->mapToScene({16, 16}).toPoint());
            QTRY_VERIFY(playback.lyricText()->wantRomanization());
            QTest::mouseClick(desktop, Qt::LeftButton, Qt::NoModifier,
                              romanization->mapToScene({16, 16}).toPoint());
            QTRY_VERIFY(!playback.lyricText()->wantRomanization());
            auto *transport = visual(desktop->contentItem(), "desktopLyricTransport");
            auto *actions = visual(desktop->contentItem(), "desktopLyricWindowActions");
            QVERIFY(transport && actions);
            QTRY_VERIFY(transport->width() > 90 && actions->width() > 90);
            QTRY_VERIFY(qAbs(transport->mapToScene({transport->width() / 2, 0}).x() -
                             desktop->width() / 2.) < 1);
            QTRY_VERIFY(
                qAbs(actions->mapToScene({actions->width(), 0}).x() - (desktop->width() - 12)) < 1);
            auto *title = visual(desktop->contentItem(), "desktopLyricTitle");
            QVERIFY(title);
            PlaybackServiceTestAccess::trackPresentation(
                playback,
                QStringLiteral("这是很长的曲目信息 Long title does not shift playback controls"),
                "Artist");
            for (const int width : {720, 420, 360, 280, 240}) {
                desktop->resize(width, 200);
                QTRY_VERIFY(
                    qAbs(transport->mapToScene({transport->width() / 2, 0}).x() - width / 2.) < 1);
                QTRY_VERIFY(actions->mapToScene({0, 0}).x() >=
                            transport->mapToScene({transport->width(), 0}).x() + 6);
            }
            desktop->resize(720, 200);
            for (const auto size : {QSize(720, 140), QSize(720, 220), QSize(720, 360)}) {
                desktop->resize(size);
                QTRY_COMPARE(viewport->property("fontSize").toInt(), size.height() == 140   ? 20
                                                                     : size.height() == 220 ? 48
                                                                                            : 96);
                QCOMPARE(desktop->size(), size);
            }
            playback.lyricText()->setWantTranslation(true);
            playback.lyricText()->setWantRomanization(true);
            QTRY_COMPARE(viewport->property("fontSize").toInt(), 67);
            floating->desktop()->setLayout("vertical");
            desktop->resize(320, 600);
            QTRY_COMPARE(viewport->property("fontSize").toInt(), 42);
            desktop->resize(520, 600);
            QTRY_COMPARE(viewport->property("fontSize").toInt(), 64);
            floating->desktop()->setLayout("horizontal");
            desktop->resize(80, 100);
            auto *more = visual(desktop->contentItem(), "desktopLyricMore");
            QVERIFY(more);
            QTRY_VERIFY(more->isVisible() && more->mapToScene({0, 0}).x() >= 6 &&
                        more->mapToScene({more->width(), 0}).x() <= 74);
            desktop->resize(720, 200);
            QCoreApplication::processEvents();
            // Font/content changes must never write a new native size.
            QCOMPARE(desktop->size(), QSize(720, 200));
        }
        viewport->setProperty("renderTime", 1500);
        QTRY_COMPARE(viewport->property("currentIndex").toInt(), 1);
        QTest::qWait(80);
        if (!capture.isEmpty() && cycle == 0) {
            Test::moveNativePointer(desktop, {180, 22});
            auto *toolbar = visual(desktop->contentItem(), "desktopLyricToolbar");
            QVERIFY(toolbar);
            QTRY_VERIFY(toolbar->opacity() > .95);
            QVERIFY(desktop->grabWindow().save(capture + "/desktop-light.png"));
        }
        playback.lyricText()->setWantRomanization(true);
        playback.lyricText()->setRomanizationAsRuby(true);
        QTest::qWait(50);
        if (!capture.isEmpty() && cycle == 0)
            QVERIFY(desktop->grabWindow().save(capture + "/desktop-ruby.png"));
        floating->desktop()->setLayout("vertical");
        desktop->resize(200, 600);
        QTest::qWait(80);
        if (!capture.isEmpty() && cycle == 0)
            QVERIFY(desktop->grabWindow().save(capture + "/desktop-vertical.png"));
        floating->desktop()->setLayout("horizontal");
        desktop->resize(720, 200);
        floating->setLocked(true);
        QTRY_VERIFY(desktop->flags().testFlag(Qt::WindowTransparentForInput));
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa") {
            QTRY_VERIFY(nativeFloatingAppearance(desktop).value("ignoresMouseEvents").toBool());
            QVERIFY(nativeFloatingAppearance(desktop).value("allSpaces").toBool());
            QVERIFY(nativeFloatingAppearance(desktop).value("fullscreenAuxiliary").toBool());
            QVERIFY(!nativeFloatingAppearance(desktop).value("hidesOnDeactivate").toBool());
        }
#endif
        QTRY_VERIFY(findWindow("desktopLyricUnlockWindow"));
        floating->setLocked(false);
        QTRY_VERIFY(!desktop->flags().testFlag(Qt::WindowTransparentForInput));
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa") {
            QTRY_VERIFY(!nativeFloatingAppearance(desktop).value("ignoresMouseEvents").toBool());
        }
#endif
        QTRY_VERIFY(!findWindow("desktopLyricUnlockWindow"));
        floating->setDesktopEnabled(false);
        QTRY_VERIFY(desktop.isNull());
        floating->toggleMini();
        QTRY_VERIFY(findWindow("miniPlayerWindow"));
        QPointer<QQuickWindow> mini = findWindow("miniPlayerWindow");
        QTRY_VERIFY(!session.window->isVisible());
        QCOMPARE(mini->size(), QSize(360, 64));
        auto *controls = visual(mini->contentItem(), "miniPlayerControls");
        QVERIFY(controls);
        const auto area = mini->screen()->availableGeometry();
        mini->setPosition(area.x() + 80, area.y() + 80);
        if (cycle == 0) {
            QVERIFY(Test::prepareNativeInput(mini));
            auto *pin = visual(mini->contentItem(), "miniPlayerPin");
            QVERIFY(pin);
            Test::moveNativePointer(mini, {-30, -30});
            QTRY_VERIFY(!mini->property("showControls").toBool());
            QTRY_VERIFY(pin->isVisible() && pin->opacity() == 1 && pin->width() >= 24 &&
                        pin->height() >= 30);
            QCOMPARE(pin->property("checked").toBool(), floating->mini()->alwaysOnTop());
            if (!capture.isEmpty())
                QVERIFY(mini->grabWindow().save(capture + "/mini-pin-rest.png"));
            const auto clickPin = [&] {
                const auto center =
                    pin->mapToScene({pin->width() / 2, pin->height() / 2}).toPoint();
                QTest::mouseClick(mini, Qt::LeftButton, Qt::NoModifier, center);
            };
            const bool initialPin = floating->mini()->alwaysOnTop();
            clickPin();
            QTRY_COMPARE(floating->mini()->alwaysOnTop(), !initialPin);
            QTRY_COMPARE(pin->property("checked").toBool(), !initialPin);
            QTRY_COMPARE(mini->flags().testFlag(Qt::WindowStaysOnTopHint), !initialPin);
            clickPin();
            QTRY_COMPARE(floating->mini()->alwaysOnTop(), initialPin);
            QTRY_COMPARE(pin->property("checked").toBool(), initialPin);
            QTRY_COMPARE(mini->flags().testFlag(Qt::WindowStaysOnTopHint), initialPin);
        }
        const auto before = mini->position() + controls->mapToScene({0, 0}).toPoint();
        floating->setPanel("lyric");
        QTRY_COMPARE(mini->height(), 360);
        QTRY_VERIFY(!floating->expandsUp());
        QTRY_VERIFY((mini->position() + controls->mapToScene({0, 0}).toPoint() - before)
                        .manhattanLength() <= 1);
        QTest::qWait(80);
        const auto countInk = [](auto &&self, QQuickItem *item) -> int {
            int count = item->inherits("EchoMusic::LyricLine") ? 1 : 0;
            for (auto *child : item->childItems())
                count += self(self, child);
            return count;
        };
        const int mounted = countInk(countInk, mini->contentItem());
        QVERIFY(mounted > 0 && mounted < 100);
        if (measure)
            qInfo() << "floating-mini-cycle=" << cycle << "model-rows=" << rowCount
                    << "mounted-lyric-renderers=" << mounted << "rss-kib=" << floatingRssKiB();
        if (!capture.isEmpty() && cycle == 0)
            QVERIFY(mini->grabWindow().save(capture + "/mini-lyrics.png"));
        floating->setPanel("queue");
        QTRY_VERIFY(visual(mini->contentItem(), "miniPlayerQueue")->isVisible());
        floating->setPanel("");
        QTRY_COMPARE(mini->height(), 64);
        mini->setPosition(area.x() + 80, area.bottom() - 90);
        const auto lower = mini->position() + controls->mapToScene({0, 0}).toPoint();
        floating->setPanel("lyric");
        QTRY_VERIFY(floating->expandsUp());
        QTRY_VERIFY(
            (mini->position() + controls->mapToScene({0, 0}).toPoint() - lower).manhattanLength() <=
            1);
        floating->showMain();
        QTRY_VERIFY(mini.isNull());
        QTRY_VERIFY(session.window->isVisible());
    }
    QTest::qWait(150);
    if (measure)
        qInfo() << "floating-closed model-rows=" << rowCount << "initial-rss-kib=" << initialRss
                << "closed-rss-kib=" << floatingRssKiB();
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::nativePlaybackSurvivesRepeatedAppearanceUpdates()
{
#ifndef Q_OS_MACOS
    QSKIP("macOS appearance scheduling regression");
#endif
    Session session;
    const auto path = session.directory.filePath("appearance-silence.wav");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    constexpr quint32 bytes = 48000 * 4 * 30;
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + bytes);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
           << quint16(4) << quint16(16);
    stream.writeRawData("data", 4);
    stream << bytes;
    const QByteArray silence(bytes, '\0');
    QCOMPARE(stream.writeRawData(silence.constData(), silence.size()), silence.size());
    file.close();
    // Exercise the real FFmpeg/filter/CoreAudio bridge in the same process
    // as production QML, without account writes or a simulated audio clock.
    AudioEngine audio;
    QSignalSpy events(&audio, &AudioEngine::eventReceived), closed(&audio, &AudioEngine::closed);
    const auto contains = [&](const QString &kind) {
        for (const auto &event : events)
            if (event.front().toJsonObject().value("event").toString() == kind)
                return true;
        return false;
    };
    const auto position = [&] {
        for (auto it = events.crbegin(); it != events.crend(); ++it) {
            const auto event = it->front().toJsonObject();
            if (event.value("event").toString() == "time-update")
                return event.value("time").toDouble();
        }
        return 0.0;
    };
    const auto underruns = [&] {
        for (auto it = events.crbegin(); it != events.crend(); ++it) {
            const auto event = it->front().toJsonObject();
            if (event.value("event").toString() == "audio-output-stats")
                return event.value("output_stats").toObject().value("underruns").toDouble(-1);
        }
        return -1.0;
    };
    QVERIFY(session.create());
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_VERIFY_WITH_TIMEOUT(contains("ready"), 15000);
    audio.load(path, 91);
    QTRY_VERIFY_WITH_TIMEOUT(contains("file-loaded"), 15000);
    audio.command(AudioEngine::Play);
    QTRY_VERIFY_WITH_TIMEOUT(position() > 0.5 && underruns() >= 0, 5000);
    const auto initialPosition = position(), initialUnderruns = underruns();
    QElapsedTimer elapsed;
    elapsed.start();
    for (int i = 0; i < 32; ++i) {
        session.theme.setMode(i % 2 ? ThemeStore::Light : ThemeStore::Dark);
        session.window->update();
        QTest::qWait(100);
    }
    QTRY_VERIFY_WITH_TIMEOUT(position() > initialPosition + 2.5, 5000);
    QCOMPARE(underruns(), initialUnderruns);
    qInfo() << "32 production appearance updates; audio seconds advanced"
            << position() - initialPosition << "elapsed ms" << elapsed.elapsed()
            << "output underruns before/after" << initialUnderruns << underruns();
    audio.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::productionHeaderWindowActionsStayAtRightEdge()
{
    Session session;
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.shell.setMotionEnabled(false);
    session.window->setMinimumWidth(480);
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *header = visual(session.window->contentItem(), "shellTitleBar");
    auto *actions = visual(header, "titlebarWindowActions");
    auto *more = visual(header, "titlebarMoreAction");
    // 弹层按需创建：经真实入口所有者触发后再取实例，关闭后整体释放。
    auto *pageOwner = session.root->findChild<QObject *>("playbackPageOwner");
    QVERIFY(header && actions && more && pageOwner);
    QPointer<QObject> page;
    auto *fullscreen = visual(actions, "windowFullscreenAction");
    auto *caption = visual(actions, "windowCaptionControls");
    auto *maximize = visual(caption, "windowMaximizeAction");
    auto *close = visual(caption, "windowCloseAction");
    QVERIFY(fullscreen && caption && maximize && close);
    QCOMPARE(caption->property("snapLayouts").toBool(), session.windows.snapLayouts());
    QVERIFY(caption->setProperty("snapLayouts", false));
    QCOMPARE(maximize->property("tooltipText").toString(), maximize->property("text").toString());
    QVERIFY(!maximize->property("tooltipText").toString().isEmpty());
    // Use the production overlay and real registered caption even on offscreen Qt.
    QVERIFY(caption->setProperty("snapLayouts", true));
    QVERIFY(maximize->property("tooltipText").toString().isEmpty());
    const auto snapHit = [&](QQuickItem *button) {
        return WindowCaption::hitsMaximize(session.window,
                                           button->mapToScene(button->boundingRect().center()));
    };
    QCOMPARE(actions->property("nativeCaption").toBool(), session.windows.macOS());
    QCOMPARE(caption->isVisible(), !session.windows.macOS());
    QCOMPARE(fullscreen->isVisible(), !session.windows.macOS());
    // Exercise both presentation policies on the host platform. Window manager
    // behavior is still checked separately on actual Windows/X11/Wayland.
    const auto capture = qEnvironmentVariable("ECHO_HEADER_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool nativeCaption : {true, false}) {
            actions->setProperty("nativeCaption", nativeCaption);
            for (int zoom : {0, 5}) {
                session.shell.resetZoom();
                for (int step = 0; step < zoom; ++step)
                    session.shell.zoomIn();
                for (int width : {500, 1150, 1600}) {
                    session.window->resize(width, 750);
                    QTRY_VERIFY(qAbs(actions->width() - actions->implicitWidth()) < .6);
                    QTRY_VERIFY(qAbs(actions->mapToItem(header, {actions->width(), 0}).x() -
                                     (header->width() - 12)) < .6);
                    if (more->isVisible())
                        QTRY_VERIFY(qAbs(actions->x() - (more->x() + more->width()) - 12) < .6);
                    if (!nativeCaption) {
                        QVERIFY(caption->isVisible());
                        QTRY_COMPARE(close->size(), QSizeF(34, 34));
                        QTRY_VERIFY(snapHit(maximize));
                        QVERIFY(!snapHit(close));
                        const auto sceneRect = close->mapRectToScene(close->boundingRect());
                        QVERIFY(qAbs(sceneRect.width() - 34 * session.shell.uiScale()) < .6);
                        QVERIFY(qAbs(sceneRect.height() - 34 * session.shell.uiScale()) < .6);
                        QTRY_VERIFY(qAbs(close->mapToItem(header, {34, 17}).x() -
                                         (header->width() - 12)) < .6);
                        // Narrow headers move search to a second row below the caption.
                        QTRY_VERIFY(qAbs(close->mapToItem(header, {17, 17}).y() -
                                         header->property("captionHeight").toReal() / 2) < .6);
                    }
                }
            }
            session.shell.resetZoom();
            session.window->resize(1150, 750);
            QVERIFY(QMetaObject::invokeMethod(pageOwner, "open",
                                              Q_ARG(QVariant, QVariant(QVariantMap{}))));
            page = pageOwner->property("item").value<QObject *>();
            QTRY_VERIFY(page && page->property("opened").toBool());
            QQuickItem *overlayActions = nullptr;
            QTRY_VERIFY(
                (overlayActions = visual(session.window->contentItem(), "playbackWindowActions")));
            overlayActions->setProperty("nativeCaption", nativeCaption);
            auto *loader = visual(session.window->contentItem(), "playbackWindowActionsLoader");
            QVERIFY(loader);
            QTRY_COMPARE(overlayActions->width(), nativeCaption ? 0. : 148.);
            QVERIFY(!overlayActions->property("showMiniPlayer").toBool());
            QVERIFY(!visual(overlayActions, "windowMiniPlayerAction")->isVisible());
            QVERIFY(actions->property("showMiniPlayer").toBool());
            auto *overlayClose = visual(overlayActions, "windowCloseAction");
            QVERIFY(overlayClose);
            QCOMPARE(overlayClose->isVisible(), !nativeCaption);
            QCOMPARE(overlayClose->property("colors"), page->property("colors"));
            for (int zoom : {0, 5}) {
                session.shell.resetZoom();
                for (int step = 0; step < zoom; ++step)
                    session.shell.zoomIn();
                for (int width : {500, 1150, 1600}) {
                    session.window->resize(width, 750);
                    QTRY_VERIFY(qAbs(loader->mapToScene({loader->width(), 0}).x() -
                                     (session.window->width() - 12 * session.shell.uiScale())) <
                                .6);
                    if (!nativeCaption) {
                        for (const auto *name : {"windowFullscreenAction", "windowMinimizeAction",
                                                 "windowMaximizeAction", "windowCloseAction"}) {
                            auto *button = visual(overlayActions, name);
                            QVERIFY(button && button->isVisible());
                            const auto rect = button->mapRectToScene(button->boundingRect());
                            QVERIFY(qAbs(rect.width() - 34 * session.shell.uiScale()) < .6);
                            QVERIFY(qAbs(rect.height() - 34 * session.shell.uiScale()) < .6);
                            QVERIFY(qAbs(rect.center().y() - 23 * session.shell.uiScale()) < .6);
                        }
                    }
                }
                if (!capture.isEmpty()) {
                    session.window->resize(1150, 750);
                    Test::FrameSpy frames(session.window);
                    session.window->update();
                    QTRY_VERIFY(!frames.isEmpty());
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/playback-%1-%2-%3.png")
                                      .arg(mode == ThemeStore::Dark ? "dark" : "light",
                                           nativeCaption ? "native" : "custom",
                                           zoom ? "125" : "100")));
                }
            }
            session.shell.resetZoom();
            QMetaObject::invokeMethod(page, "close");
            QTRY_VERIFY(page.isNull());
            if (!capture.isEmpty()) {
                QTest::qWait(150);
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/main-%1-%2.png")
                                  .arg(mode == ThemeStore::Dark ? "dark" : "light",
                                       nativeCaption ? "native" : "custom")));
            }
        }
    }
    actions->setProperty("nativeCaption", false);
    session.shell.setShowFullscreenButton(false);
    QTRY_VERIFY(!fullscreen->isVisible());
    QVERIFY(caption->isVisible());
    QCOMPARE(session.preferences.value("interface/showFullscreenButton").toBool(), false);
    ShellSettings reloaded(session.preferences);
    QVERIFY(!reloaded.showFullscreenButton());
    session.shell.setShowFullscreenButton(true);
    QTRY_VERIFY(fullscreen->isVisible());
    session.window->resize(1150, 750);
    auto *blockedInput = actions->property("background").value<QQuickItem *>();
    auto *mini = visual(actions, "windowMiniPlayerAction");
    // Mini 已是可用入口；保留原断言意图——按钮间的间隔按压必须被
    // WindowActionGroup 背景吞掉，不得穿透到窗口拖动层。
    QVERIFY(blockedInput && mini);
    QTest::qWait(100);
    const auto gap = actions->mapToScene({36, 17}).toPoint();
    QTest::mousePress(session.window, Qt::RightButton, Qt::NoModifier, gap);
    QVERIFY(blockedInput->property("pressed").toBool());
    QTest::mouseRelease(session.window, Qt::RightButton, Qt::NoModifier, gap);
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier,
                      actions->mapToScene({36, 17}).toPoint());
    QVERIFY(blockedInput->property("pressed").toBool());
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier,
                        actions->mapToScene({36, 17}).toPoint());
    QTest::mouseDClick(session.window, Qt::LeftButton, Qt::NoModifier,
                       actions->mapToScene({36, 17}).toPoint());
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier,
                        actions->mapToScene({36, 17}).toPoint());
    QVERIFY(!session.windows.maximized());
    auto click = [&](QQuickItem *button) {
        QVERIFY(Test::prepareNativeInput(session.window));
        Test::FrameSpy frames(session.window);
        session.window->update();
        QTRY_VERIFY(!frames.isEmpty());
        const bool togglesFullscreen = button->objectName() == "windowFullscreenAction";
        const bool expectedFullscreen = !session.windows.fullscreen();
#ifdef Q_OS_MACOS
        // Observe before clicking: Qt state changes before AppKit's Spaces
        // transition finishes, so the inverse action must wait for did-exit
        // or did-enter rather than racing a still-running native transition.
        if (QGuiApplication::platformName() == "cocoa")
            nativeWindowAppearance(session.window);
#endif
        QSignalSpy clicked(button, SIGNAL(clicked()));
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                          button->mapToScene({17, 17}).toPoint());
        QCOMPARE(clicked.count(), 1);
        if (togglesFullscreen) {
            QTRY_COMPARE(session.windows.fullscreen(), expectedFullscreen);
#ifdef Q_OS_MACOS
            if (QGuiApplication::platformName() == "cocoa")
                QTRY_COMPARE_WITH_TIMEOUT(
                    nativeWindowAppearance(session.window).value("fullscreenSettled").toString(),
                    expectedFullscreen ? QString("full") : QString("normal"), 10000);
#endif
        }
    };
    auto *toasts = session.commands.toasts();
    toasts->show("窗口提示", ToastService::Info, 0);
    auto *card = visual(session.window->contentItem(), "toastCard");
    QVERIFY(card && card->isVisible());
    QVERIFY(snapHit(maximize));
    toasts->dismiss(toasts->noticeId());
    QTRY_VERIFY(!card->isVisible());
    QVERIFY(snapHit(maximize));
    auto settings = session.openOwnedPopup("settingsDialogOwner");
    QVERIFY(settings);
    QVERIFY(!snapHit(maximize));
    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    QTRY_VERIFY(settings.isNull());
    QTRY_VERIFY(snapHit(maximize));
    click(maximize);
    QTRY_VERIFY(session.windows.maximized());
    QTRY_COMPARE(maximize->property("glyph").toString(), QString("copy"));
    QTRY_VERIFY(snapHit(maximize));
    click(maximize);
    QTRY_VERIFY(!session.windows.maximized());
    QTRY_COMPARE(maximize->property("glyph").toString(), QString("square"));
    QTRY_VERIFY(snapHit(maximize));
    click(fullscreen);
    QTRY_VERIFY(session.windows.fullscreen());
    QTRY_VERIFY(!caption->isVisible());
    QVERIFY(!snapHit(maximize));
    QVERIFY(fullscreen->isVisible());
    click(fullscreen);
    QTRY_VERIFY(!session.windows.fullscreen());
    QTRY_VERIFY(caption->isVisible());
    click(maximize);
    QTRY_VERIFY(session.windows.maximized());
    click(fullscreen);
    QTRY_VERIFY(session.windows.fullscreen());
    click(fullscreen);
    QTRY_VERIFY(session.windows.maximized());
    click(maximize);
    QTRY_VERIFY(!session.windows.maximized());
    QVERIFY(QMetaObject::invokeMethod(pageOwner, "open", Q_ARG(QVariant, QVariant(QVariantMap{}))));
    page = pageOwner->property("item").value<QObject *>();
    QTRY_VERIFY(page && page->property("opened").toBool());
    auto *overlayActions = visual(session.window->contentItem(), "playbackWindowActions");
    QVERIFY(overlayActions);
    overlayActions->setProperty("nativeCaption", false);
    auto *overlayFullscreen = visual(overlayActions, "windowFullscreenAction");
    auto *overlayCaption = visual(overlayActions, "windowCaptionControls");
    QVERIFY(overlayFullscreen && overlayCaption);
    QCOMPARE(overlayCaption->property("snapLayouts").toBool(), session.windows.snapLayouts());
    QVERIFY(overlayCaption->setProperty("snapLayouts", true));
    auto *overlayMaximize = visual(overlayCaption, "windowMaximizeAction");
    QVERIFY(overlayMaximize);
    QTRY_VERIFY(snapHit(overlayMaximize));
    click(overlayFullscreen);
    QTRY_VERIFY(session.windows.fullscreen());
    QTRY_VERIFY(!overlayCaption->isVisible());
    QVERIFY(!snapHit(overlayMaximize));
    click(overlayFullscreen);
    QTRY_VERIFY(!session.windows.fullscreen());
    QTRY_VERIFY(overlayCaption->isVisible());
    QTRY_VERIFY(snapHit(overlayMaximize));
    QMetaObject::invokeMethod(page, "close");
    QTRY_VERIFY(page.isNull());
    QTRY_VERIFY(snapHit(maximize));
    if (!session.windows.macOS()) {
        QTest::keyClick(session.window, Qt::Key_F11);
        QTRY_VERIFY(session.windows.fullscreen());
        QTest::keyClick(session.window, Qt::Key_F11);
        QTRY_VERIFY(!session.windows.fullscreen());
    }
    auto *minimize = visual(actions, "windowMinimizeAction");
    QVERIFY(minimize);
    click(minimize);
    QTRY_COMPARE(session.window->windowState(), Qt::WindowMinimized);
    session.windows.showWindow();
    QVERIFY(Test::prepareNativeInput(session.window));
    QTRY_COMPARE(session.window->windowState(), Qt::WindowNoState);
    Test::FrameSpy frames(session.window);
    session.window->update();
    QTRY_VERIFY(!frames.isEmpty());
    QTest::mouseMove(session.window, close->mapToScene({17, 17}).toPoint());
    QTRY_VERIFY(close->property("hovered").toBool());
    QTRY_COMPARE(close->property("foreground").value<QColor>(), QColor("#ffffff"));
    auto *closeBackground = close->property("background").value<QQuickItem *>();
    QVERIFY(closeBackground);
    QCOMPARE(closeBackground->property("color").value<QColor>(), QColor("#c42b1c"));
    session.windows.setCloseToTray(false);
    QSignalSpy closeClicked(close, SIGNAL(clicked()));
    // The application shutdown coordinator owns retirement after this request.
    // This isolated session has no ShutdownWiring.
    QSignalSpy quitRequested(&session.windows, SIGNAL(quitRequested()));
    click(close);
    QTRY_COMPARE(closeClicked.size(), 1);
    QTRY_COMPARE(quitRequested.size(), 1);
    QVERIFY(session.window->isVisible());
    QCOMPARE(warnings.size(), 0);
}
