#include "PluginRuntimeTest.h"
#include "PluginRuntimeEcosystemFixture.h"
#include "PluginRuntimePlaybackFixture.h"
#include "EchoPluginAppearance.h"
#include "EchoPluginCoverStream.h"
#include <QMediaPlayer>
#include <QVideoSink>
#include <QVideoFrame>

namespace EchoMusic
{
class PluginCoverStreamTestAccess
{
public:
    static QMediaPlayer *player(EchoPluginCoverStream &stream)
    {
        return stream.m_player.get();
    }
};
class DynamicCoverControllerTestAccess
{
public:
    static void present(DynamicCoverController &controller, const QStringList &urls)
    {
        controller.m_clip.urls = urls;
        controller.m_index = 0;
        controller.publish();
    }
    static int surfaces(const DynamicCoverController &controller)
    {
        return controller.m_surfaces.size();
    }
};
} // namespace EchoMusic
void PluginRuntimeTest::pluginDynamicCoverPresentation()
{
    Host host;
    const auto skin = package(host.temporary.path(), R"(
        export function activate(c) {
            c.ui.lyricsPage.registerSkin({id:'video',title:'Video',component:'Skin.qml'});
        }
    )",
                              {"playback.dynamicCover"}, {"lyricsPage"});
    write(skin + "/Skin.qml", R"(
        import QtQuick
        import EchoMusic.PluginSdk
        import EchoMusic.Theme
        Item {
            id: skin
            required property EchoPluginViewContext page
            required property EchoPluginContext plugin
            required property AppearanceConfiguration configuration
            EchoPluginDynamicCover {
                objectName: "artwork"; width: 128; height: 128
                view: skin.page; radius: 20
            }
            EchoPluginDynamicCover {
                objectName: "other"; x: 140; width: 64; height: 64
                view: skin.page; visible: false
            }
        }
    )");
    host.runtime.importDirectory(skin);
    QTRY_VERIFY(!host.runtime.loading());
    auto *scope = host.runtime.context(host.installation());
    QVERIFY(scope);
    auto *controller = host.playback.dynamicCover();
    controller->setNetworkPreferences(nullptr);
    auto count = [controller] { return DynamicCoverControllerTestAccess::surfaces(*controller); };
    host.theme.setMotionEnabled(true);
    auto *prefs = host.playback.lyricAppearance();
    prefs->setDynamicAlbumCover(false);
    QImage poster(256, 256, QImage::Format_RGB32);
    poster.fill(QColor("#234467"));
    const auto posterPath = host.temporary.filePath("poster.png");
    QVERIFY(poster.save(posterPath));
    PlaybackTrack track;
    track.id = "dynamic-cover";
    track.cover = QUrl::fromLocalFile(posterPath).toString();
    PlaybackServiceTestAccess::favoriteTrack(host.playback, track);
    PlaybackServiceTestAccess::playing(host.playback, true);
    QVERIFY(scope->appearance()->useSkin("video"));
    auto window = ecosystemWindow(host, R"(
        import QtQuick
        import EchoMusic.Theme
        Window {
            visible: true; width: 240; height: 160; color: "#cc33ff"
            AppearanceHost {
                anchors.fill: parent
                entry: Theme.store.extensions.skin
                placement: "playback"
                resourceActive: true
            }
        }
    )");
    auto *quick = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(quick);
    QQuickItem *art = nullptr;
    QTRY_VERIFY((art = ecosystemVisual(quick->contentItem(), "artwork")));
    QPointer<QQuickItem> other = ecosystemVisual(quick->contentItem(), "other");
    QVERIFY(art && other);
    QVERIFY(art->metaObject()->indexOfProperty("source") == -1);
    QVERIFY(art->metaObject()->indexOfProperty("playback") == -1);
    QTRY_VERIFY(art->property("live").toBool());
    QCOMPARE(count(), 0);
    const auto center = [quick] {
        const auto image = quick->grabWindow();
        const int pixel = qRound(64 * image.devicePixelRatio());
        return image.isNull() ? QColor() : image.pixelColor(pixel, pixel);
    };
    const bool native = quick->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;
    if (native)
        QTRY_COMPARE(center(), QColor("#234467"));
    prefs->setDynamicAlbumCover(true);
    QTRY_COMPARE(count(), 1);
    QVERIFY(!art->property("ready").toBool());
    const auto path = QFINDTESTDATA("../../fixtures/network/silent-video-test.mp4");
    QVERIFY(!path.isEmpty());
    const auto clip = QUrl::fromLocalFile(path).toString();
    const auto bad = QUrl::fromLocalFile(host.temporary.path() + "/missing.mp4").toString();
    DynamicCoverControllerTestAccess::present(*controller, {bad, clip});
    QTRY_COMPARE(controller->source(), QUrl(clip));
    QTRY_VERIFY(art->property("ready").toBool());
    auto *stream = art->findChild<EchoPluginCoverStream *>();
    QVERIFY(stream && stream->sink() && stream->sink()->videoFrame().isValid());
    auto *player = PluginCoverStreamTestAccess::player(*stream);
    QVERIFY(player && !player->audioOutput());
    QCOMPARE(player->loops(), QMediaPlayer::Infinite);
    if (native) {
        QTRY_VERIFY(center() != QColor("#234467"));
        QVERIFY(center() != QColor("#cc33ff"));
        QCOMPARE(quick->grabWindow().pixelColor(1, 1), QColor("#cc33ff"));
    }
    QPointer<QMediaPlayer> guard = player;
    other->setVisible(true);
    QTRY_COMPARE(count(), 2);
    QTRY_VERIFY(other->property("ready").toBool());
    // A late decoder failure must not retire the other surface's identical URL.
    emit player->errorOccurred(QMediaPlayer::ResourceError, "retiring player");
    art->setVisible(false);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QCOMPARE(controller->source(), QUrl(clip));
    QTRY_VERIFY(guard.isNull());
    QCOMPARE(count(), 1);
    QVERIFY(other->property("ready").toBool());
    host.theme.setMotionEnabled(false);
    QTRY_COMPARE(count(), 0);
    QVERIFY(!other->property("ready").toBool());
    host.theme.setMotionEnabled(true);
    QTRY_COMPARE(count(), 1);
    PlaybackServiceTestAccess::playing(host.playback, false);
    QTRY_COMPARE(count(), 0);
    PlaybackServiceTestAccess::playing(host.playback, true);
    QTRY_COMPARE(count(), 1);
    window->setProperty("visible", false);
    QTRY_COMPARE(count(), 0);
    QTRY_VERIFY(other.isNull());
    window->setProperty("visible", true);
    QTRY_COMPARE(count(), 1);
    // AppearanceHost recreates the entire skin when the window reopens.
    QPointer<QQuickItem> restored = ecosystemVisual(quick->contentItem(), "artwork");
    QVERIFY(restored);
    DynamicCoverControllerTestAccess::present(*controller, {clip});
    QTRY_VERIFY(restored && restored->property("ready").toBool());
    DynamicCoverControllerTestAccess::present(*controller, {bad});
    QTRY_VERIFY(controller->source().isEmpty());
    QTRY_VERIFY(restored && !restored->property("ready").toBool());
    if (native)
        QTRY_COMPARE(center(), QColor("#234467"));
    prefs->setDynamicAlbumCover(false);
    QTRY_COMPARE(count(), 0);
    prefs->setDynamicAlbumCover(true);
    QTRY_COMPARE(count(), 1);
    if (QGuiApplication::platformName() == "offscreen") {
        quick->setVisibility(QWindow::Minimized);
        QTRY_COMPARE(count(), 0);
        quick->setVisibility(QWindow::Windowed);
        QTRY_COMPARE(count(), 1);
    }
    DynamicCoverControllerTestAccess::present(*controller, {clip});
    QPointer<QQuickItem> current = ecosystemVisual(quick->contentItem(), "artwork");
    QTRY_VERIFY(current && current->property("ready").toBool());
    host.api.advanceSession();
    QTRY_COMPARE(count(), 0);
    window.reset();
    QTRY_VERIFY(!host.runtime.loading());
    QVERIFY(host.runtime.setEnabled(host.installation(), false));
    QTRY_VERIFY(!host.runtime.loading());
    QCOMPARE(count(), 0);
}
