#include "desktop/DesktopPagesTest.h"
#include "desktop/DesktopPagesTestFixture.h"
#include <QNetworkProxyFactory>
#include <QApplication>

void DesktopPagesTest::initTestCase()
{
    m_initialProxy = QNetworkProxy::applicationProxy();
    m_initialFont = QGuiApplication::font();
    m_initialSystemProxy = QNetworkProxyFactory::usesSystemConfiguration();
    qInfo() << "Fixture proxy baseline type" << m_initialProxy.type() << "uses system configuration"
            << m_initialSystemProxy;
}
void DesktopPagesTest::cleanup()
{
    // A NetworkPreferences fixture installs a process-owned proxy factory.
    // Its router is already destroyed here; never leak that dead endpoint to
    // a later engine, including across QtTest data rows.
    QNetworkProxyFactory::setApplicationProxyFactory(nullptr);
    QNetworkProxy::setApplicationProxy(m_initialProxy);
    QNetworkProxyFactory::setUseSystemConfiguration(m_initialSystemProxy);
    if (QGuiApplication::font() != m_initialFont)
        QGuiApplication::setFont(m_initialFont);
    // Retired popup windows and native commands may require queued delivery
    // before their DeferredDelete. Finish those turns before the next fixture.
    for (int turn = 0; turn < 2; ++turn) {
        QCoreApplication::processEvents(QEventLoop::AllEvents);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

void DesktopPagesTest::desktopLyricToggleDiscardsDepartingSubtitles()
{
    Session session;
    session.theme.setMotionEnabled(true);
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&] {
        session.router.shutdown();
        session.commands.shutdown();
        session.windows.shutdown();
        session.root.reset();
        session.window = nullptr;
    });

    const auto path = session.directory.filePath("desktop-subtitle-transition.wav");
    QVERIFY(writeFloatingTestWave(path));
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    playback.setVolume(0);
    playback.playTracks({track}, 0, "Desktop subtitle transition", "desktop-subtitle-transition");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.lyricState() != "loading", 15000);

    playback.lyricText()->setRomanizationAsRuby(false);
    playback.lyricText()->setWantRomanization(true);
    playback.lyricText()->setWantTranslation(true);
    const QJsonArray rows{QJsonObject{{"text", QStringLiteral("无助与冰冻的眼睛")},
                                      {"start_ms", 0},
                                      {"duration_ms", 10000},
                                      {"romanization", "mou zo yu bing dong dik an zing"}},
                          QJsonObject{{"text", QStringLiteral("下一句")},
                                      {"start_ms", 10000},
                                      {"duration_ms", 6000},
                                      {"translation", "Next line"}}};
    QVERIFY(playback.lyricText()->replace({{"lines", rows}}, track.id));
    QPointer<QQuickWindow> desktop;
    session.windows.floating()->setDesktopEnabled(true);
    QTRY_VERIFY(([&] {
        for (auto *window : QGuiApplication::topLevelWindows())
            if (window->objectName() == "desktopLyricWindow")
                desktop = qobject_cast<QQuickWindow *>(window);
        return desktop != nullptr;
    })());
    auto *viewport = visual(desktop->contentItem(), "desktopLyricViewport");
    QVERIFY(viewport);
    QCOMPARE(viewport->property("currentIndex").toInt(), 0);
    QCOMPARE(viewport->property("secondary").toString(),
             QString("mou zo yu bing dong dik an zing"));

    // Step the production viewport over the next line synchronously so the
    // departing frame is still present when the preference changes.
    QVERIFY(viewport->setProperty("renderTime", 11000.0));
    QCOMPARE(viewport->property("currentIndex").toInt(), 1);
    QVERIFY(viewport->property("arrival").toReal() > 0);
    playback.lyricText()->setWantRomanization(false);
    QCOMPARE(viewport->property("arrival").toReal(), 0.);
    QCOMPARE(viewport->property("secondary").toString(), QString("Next line"));
}

int main(int argc, char **argv)
{
    initializeNetworkEnvironment();
    // Match the production entry point for translucent secondary windows.
    QQuickWindow::setDefaultAlphaBuffer(true);
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("EchoMusicTests");
    QCoreApplication::setApplicationName("DesktopPages");
    configureUiTypography();
    QQuickStyle::setStyle("Basic");
    DesktopPagesTest test;
    return QTest::qExec(&test, argc, argv);
}
