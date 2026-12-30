#include "CatalogRead.h"
#include "DelegateInstances.h"
#include "PlaybackRepository_p.h"
#include "SongCatalogModel.h"
#include "ArtistDirectorySliceModel.h"
#include "DiscoveryService.h"
#include "ExploreService.h"
#include "DiscoveryRouteCoordinator.h"
#include "PlaybackService.h"
#include "PortraitController.h"
#include "PlaybackRepository.h"
#include "AccountService.h"
#include "RouteController.h"
#include "ShellSettings.h"
#include "RenderedInk.h"
#include "ThemeStore.h"
#include "NetworkPreferences.h"
#include "SessionDatabase.h"
#include "SongMetadataService.h"
#include "NativeWindow.h"
#include <iostream>
#include <memory>
#include <algorithm>
#include <cmath>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QAbstractItemModelTester>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QQuickItem>
#include <QQuickImageProvider>
#include <QMutex>
#include <QMutexLocker>
#include "SettingsStore.h"
#include <QStandardItemModel>
#include <QSignalSpy>
#include <QStyleHints>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class ApiClientTestAccess
{
public:
    static QJsonObject query(const ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).request["query"].toObject();
    }
};
class PlaybackServiceTestAccess
{
public:
    static void hold(PlaybackService &playback)
    {
        playback.m_ready = false;
    }
    static void currentTrack(PlaybackService &playback, const PlaybackTrack &track)
    {
        playback.m_track = track;
    }
};
class SongCatalogStorageTestAccess
{
public:
    static bool hasStore(const SongCatalogModel &model)
    {
        return bool(model.m_store);
    }
    static auto statistics(const SongCatalogModel &model)
    {
        return model.m_hotViews.statistics();
    }
    static bool metadataActive(const SongCatalogModel &model)
    {
        return model.m_metadataActive;
    }
    static void raceUnchangedMetadataWithViewRead(SongCatalogModel &model)
    {
        model.m_pendingMetadata.insert(0);
        model.flushMetadata();
        model.data(model.index(0), SongCatalogModel::Title);
        model.flushViewReads();
    }
};
class ExploreServiceTestAccess
{
public:
    static void complete(ExploreService &s, ExploreService::Part part, const QJsonValue &data,
                         quint64 id = 70001)
    {
        s.beginSnapshot(part);
        s.m_pending.insert(id, {part, s.m_api.sessionRevision()});
        s.accept(id, data.isArray() ? QJsonDocument(data.toArray()).toJson()
                                    : QJsonDocument(data.toObject()).toJson());
    }
    static void pending(ExploreService &s, ExploreService::Part part, quint64 id)
    {
        s.m_states[part] = ExploreService::Loading;
        s.beginSnapshot(part);
        s.m_pending.insert(id, {part, s.m_api.sessionRevision()});
    }
    static void retired(ExploreService &s, quint64 id, const QJsonObject &data)
    {
        s.accept(id, QJsonDocument(data).toJson());
    }
    static int state(const ExploreService &s, ExploreService::Part part)
    {
        return s.m_states[part];
    }
};
class PortraitControllerTestAccess
{
public:
    static void present(PortraitController &gallery, const QUrl &source)
    {
        gallery.setActive(true);
        gallery.m_urls = {source.toString()};
        gallery.m_index = 0;
        gallery.publish();
    }
};
class DiscoveryServiceTestAccess
{
public:
    static void scenes(DiscoveryService &service, const QJsonArray &scenes)
    {
        service.m_scenes = scenes.toVariantList();
        service.m_scenesLoaded = true;
    }
    static RecommendationFeed *stream(DiscoveryService &s, const QString &key)
    {
        return s.m_feeds.value(key);
    }
    static quint64 cardRequest(const DiscoveryService &s, const QString &key)
    {
        for (auto it = s.m_cardPending.cbegin(); it != s.m_cardPending.cend(); ++it)
            if (it->first && it->first->key() == key)
                return it.key();
        return 0;
    }
    static void completeCard(DiscoveryService &s, quint64 id, const QJsonObject &data)
    {
        QVERIFY(s.acceptCard(id, QJsonDocument(data).toJson()));
    }
    static void occupyCardRequests(DiscoveryService &s)
    {
        s.m_networkEnabled = true;
        s.m_activePage = "home";
        s.m_styleGroups = QJsonArray{QJsonObject{{"child", QJsonArray{QJsonObject{{"id", "tag"}}}}}}
                              .toVariantList();
        for (int i = 0; i < 3; ++i)
            s.m_cardPending.insert(90000 + i,
                                   {s.m_recommendationCards.find(QString::number(3004 + i)),
                                    s.m_api.sessionRevision()});
    }
    static auto itemStatistics(const RecommendationItemsModel &model)
    {
        return model.m_hot.statistics();
    }
    static bool itemCached(const RecommendationItemsModel &model, int row)
    {
        return bool(model.m_hot.peek(row));
    }
    static bool itemPersisted(const RecommendationItemsModel &model)
    {
        return model.m_store && model.m_store->persisted(model.m_source);
    }

    static void complete(DiscoveryService &s, DiscoveryService::Part part, const QJsonValue &data,
                         quint64 id = 12345)
    {
        s.beginSnapshot(part);
        s.m_pending.insert(id, {part, s.m_api.sessionRevision()});
        s.succeeded(id, QJsonDocument(data.isArray() ? QJsonDocument(data.toArray())
                                                     : QJsonDocument(data.toObject()))
                            .toJson());
    }
    static void pending(DiscoveryService &s, DiscoveryService::Part part, quint64 id,
                        bool notify = false)
    {
        s.m_states[part] = DiscoveryService::Loading;
        s.beginSnapshot(part);
        s.m_pending.insert(id, {part, s.m_api.sessionRevision()});
        if (notify)
            emit s.changed();
    }
    static void fail(DiscoveryService &s, DiscoveryService::Part part, quint64 id)
    {
        pending(s, part, id);
        s.failed(id, QStringLiteral("内容加载失败"));
    }
    // DiscoverFlow keeps replace vs. append distinct across the async boundary;
    // these mirror the page's bottom-preload request and its failure path.
    static void completeAppend(DiscoveryService &s, DiscoveryService::Part part,
                               const QJsonValue &data, quint64 id = 12345)
    {
        s.m_pending.insert(id, {part, s.m_api.sessionRevision(), true});
        s.succeeded(id, QJsonDocument(data.isArray() ? QJsonDocument(data.toArray())
                                                     : QJsonDocument(data.toObject()))
                            .toJson());
    }
    static void failAppend(DiscoveryService &s, DiscoveryService::Part part, quint64 id)
    {
        s.m_states[part] = DiscoveryService::Loading;
        s.m_pending.insert(id, {part, s.m_api.sessionRevision(), true});
        s.failed(id, QStringLiteral("内容加载失败"));
    }
    static void retired(DiscoveryService &s, quint64 id, const QJsonObject &data)
    {
        s.succeeded(id, QJsonDocument(data).toJson());
    }
    static quint64 request(const DiscoveryService &s, DiscoveryService::Part part)
    {
        for (auto it = s.m_pending.cbegin(); it != s.m_pending.cend(); ++it)
            if (it->part == part)
                return it.key();
        return 0;
    }
    static bool hasPending(DiscoveryService &s)
    {
        return !s.m_pending.isEmpty();
    }
    static void seedDetailPresentation(DiscoveryService &s, bool description, bool optional)
    {
        s.m_dailySubtitle = QStringLiteral("为你量身定制的每日歌单 Daily");
        s.m_dailyDate = optional ? QStringLiteral("2026-10-16") : QString{};
        s.m_selectedRank = 1;
        s.m_rankTotal = optional ? 200 : 1;
        s.m_ranks = {QVariantMap{
            {"id", 1},
            {"title", "名品堂 Ranking"},
            {"description",
             description ? QStringLiteral("酷狗音乐平台评选出最具影响力的歌曲排行榜。 ").repeated(8)
                         : QString{}},
            {"update_frequency", optional ? "每年年底" : ""},
            {"published_at", optional ? "2025-12-30 18:00:33" : ""}}};
        for (auto part : {DiscoveryService::Daily, DiscoveryService::RankTop,
                          DiscoveryService::RankCatalog, DiscoveryService::RankSongs})
            s.m_states[part] = DiscoveryService::Ready;
        s.m_dailySongs.replaceSongs({domainSongForPresentation()});
        s.m_rankSongs.replaceSongs({domainSongForPresentation()});
        emit s.changed();
    }

private:
    static QJsonObject domainSongForPresentation()
    {
        return {{"id", "1"},
                {"title", "歌曲 Song"},
                {"hash", QString(32, '1')},
                {"duration_ms", 180000},
                {"artists", QJsonArray{}}};
    }
};
} // namespace EchoMusic
// Canonical-domain inputs exercise Qt presentation only, never an invented HTTP
// success. The optional native/live test below exercises actual wire conversion.
QJsonObject domainSong(int id, const QString &title = "中文 Song")
{
    return {{"id", QString::number(id)},
            {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
            {"title", title},
            {"album_id", "960399"},
            {"album_title", "Album 专辑"},
            {"cover_url", ""},
            {"duration_ms", 180000 + id},
            {"privilege", 10},
            {"artists", QJsonArray{QJsonObject{{"id", 1}, {"name", "Artist 歌手"}}}},
            {"metadata",
             QJsonObject{{"payment_type", 3},
                         {"originality_code", 1},
                         {"audio_id", 120},
                         {"source_file_name", "Artist 歌手 - 中文 Song (Live).mp3"},
                         {"videos", QJsonArray{}},
                         {"resources",
                          QJsonArray{QJsonObject{{"quality", "flac"},
                                                 {"hash", "0123456789ABCDEF0123456789ABCDEF"}}}},
                         {"rights", QJsonObject{{"quality_map", QJsonObject{{"attr0", 32}}}}}}}};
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
QString previewPresentationError(QQuickItem *root)
{
    QList<QQuickItem *> pending{root};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() != "homeSongCard" || !item->property("resourceActive").toBool())
            continue;
        auto *model = item->property("collection").value<SongCatalogModel *>();
        const auto row = item->property("index").toInt();
        const auto expected = model->data(model->index(row), SongCatalogModel::Title).toString();
        const auto roleTitle = item->property("title").toString();
        const auto value = item->property("entry");
        const auto entry = value.metaType() == QMetaType::fromType<QJSValue>()
                               ? value.value<QJSValue>().toVariant().toMap()
                               : value.toMap();
        if (expected.isEmpty() || roleTitle != expected ||
            entry.value("title").toString() != expected)
            return QString("row %1: sourceReady=%2 roleMatches=%3 entryMatches=%4 title=%5 "
                           "expected=%6 idMatches=%7")
                .arg(row)
                .arg(!expected.isEmpty())
                .arg(roleTitle == expected)
                .arg(entry.value("title").toString() == expected)
                .arg(roleTitle, expected)
                .arg(item->property("resourceId").toString() ==
                     model->data(model->index(row), SongCatalogModel::ResourceId).toString());
        if (item->property("presentationMode").toInt() == 0) {
            auto *info = findVisual(item, "recommendationSongInfo");
            auto *title = findVisual(item, "recommendationSongTitle");
            auto *artist = findVisual(item, "recommendationSongArtist");
            if (!info || !title || !artist || info->opacity() == 0 ||
                title->property("text").toString() != expected.simplified() ||
                artist->property("text").toString() !=
                    item->property("artistText").toString().simplified())
                return QString("row %1: song text has not been presented").arg(row);
        }
    }
    return {};
}
QObject *findVisualOwnerObject(QQuickItem *root, const QString &name)
{
    if (auto *found = root->findChild<QObject *>(name))
        return found;
    for (auto *child : root->childItems())
        if (auto *found = findVisualOwnerObject(child, name))
            return found;
    return nullptr;
}
int countVisual(QQuickItem *root, const QString &name)
{
    int count = root->objectName() == name ? 1 : 0;
    for (auto *child : root->childItems())
        count += countVisual(child, name);
    return count;
}
class ArtistImageRequests final : public QQuickImageProvider
{
public:
    ArtistImageRequests() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        const QMutexLocker lock(&m_mutex);
        m_requested.insert(id);
        *size = QSize(32, 32);
        QImage image(*size, QImage::Format_ARGB32_Premultiplied);
        image.fill(QColor("#75b9a5"));
        return image;
    }
    QSet<QString> requested()
    {
        const QMutexLocker lock(&m_mutex);
        return m_requested;
    }

private:
    QMutex m_mutex;
    QSet<QString> m_requested;
};
class DiscoveryTest : public QObject
{
    Q_OBJECT
private slots:
    void roundedCardsKeepStationaryHitAreas()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Local pointer regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(true);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Discovery
            Window {
                visible: true; width: 500; height: 400
                HomeFeatureCard {
                    x: 20; y: 20; width: 320; objectName: "feature"
                    label: "Test"; description: "Card"; emblem: "music"
                }
                PersonalFmVinyl { x: 20; y: 150; objectName: "disc" }
            })",
                          QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        for (const auto &name : {QStringLiteral("feature"), QStringLiteral("disc")}) {
            auto *card = findVisual(window->contentItem(), name);
            QVERIFY(card);
            QTest::mouseMove(window, QPoint(450, 350));
            auto *background = card->property("background").value<QQuickItem *>();
            QVERIFY(background);
            const auto origin = card->mapToScene(QPointF());
            const auto top = background->mapToScene(QPointF());
            const auto inset = name == "disc" ? 20. : 1.;
            const auto corner = (origin + QPointF(inset, inset)).toPoint();
            QTest::mouseMove(window, corner);
            QVERIFY(!card->property("hovered").toBool());
            QTest::mouseMove(window,
                             (origin + QPointF(card->width() / 2, card->height() - 1)).toPoint());
            QTRY_COMPARE(background->mapToScene(QPointF()),
                         top - QPointF(0, name == "disc" ? 2 : 1));
            QCOMPARE(card->mapToScene(QPointF()), origin);
            QTest::mouseMove(window, corner);
            QTRY_VERIFY(!card->property("hovered").toBool());
            QTRY_COMPARE(background->mapToScene(QPointF()), top);
        }
        QVERIFY(warnings.isEmpty());
    }

    void discoverFlowFollowsAutomaticTrackAfterColdRead()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback); // Exercise the queue without audio or network.
        SessionDatabase cache(dir.filePath("session"));
        DiscoveryService service(api, playback, account);
        auto *model = service.discoverFlow();
        model->enableSessionStorage(cache);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        QVERIFY(router.navigate("discover-flow"));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Shell
            Window {
                id: host; visible: true; width: 850; height: 600
                flags: Qt.Window | Qt.WindowDoesNotAcceptFocus
                required property RouteController router
                required property ShellSettings settings
                RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
            })",
                          QUrl("qrc:/discover-flow-auto.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = findVisual(window->contentItem(), "discoverFlowPage")));
        PlaybackTracks tracks;
        for (int id = 1; id <= 8; ++id) {
            auto song = domainSong(id, QString("歌曲 %1").arg(id));
            QImage cover(128, 128, QImage::Format_RGB32);
            cover.fill(QColor::fromHsv(id * 40, 200, 220));
            const auto path = dir.filePath(QString("%1.png").arg(id));
            QVERIFY(cover.save(path));
            song["cover_url"] = QUrl::fromLocalFile(path).toString();
            tracks.append(PlaybackTrack::fromDomain(song));
        }
        const auto lateCover = tracks[4].cover;
        tracks[4].cover.clear();
        playback.playTracks(tracks, 0, "概念免费听", DiscoverQueueController::queueKey());
        QTRY_COMPARE(model->count(), tracks.size());
        QTRY_VERIFY(model->storageReady());
        QTRY_COMPARE(page->property("artworkUrl").toString(), tracks[0].cover);
        auto *backdrop = findVisual(page, "discoverFlowBackdrop");
        QVERIFY(backdrop);
        QTRY_COMPARE(backdrop->property("currentSlot").toInt(), 0);
        // Only the first row was on screen when the source committed to SQLite.
        QCOMPARE(SongCatalogStorageTestAccess::statistics(*model).entries, 1);
        QSignalSpy artworkChanges(page, SIGNAL(artworkUrlChanged()));
        playback.next(true);
        QTRY_COMPARE(page->property("currentId").toString(), tracks[1].id);
        QTRY_COMPARE(page->property("artworkUrl").toString(), tracks[1].cover);
        QCOMPARE(artworkChanges.size(), 1); // No intermediate empty URL.
        QVERIFY(model->data(model->index(1), SongCatalogModel::PresentationReady).toBool());
        QTRY_COMPARE(findVisual(page, "discoverFlowTitle")->property("text").toString(),
                     tracks[1].title);
        QTRY_COMPARE(backdrop->property("imageCount").toInt(), 1);
        QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("source").toUrl(),
                     QUrl(tracks[1].cover));
        QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
        if (QGuiApplication::platformName() != "offscreen") {
            // The middle of the upper half is outside the header, top fade and bottom scrim.
            const auto expected = QImage(QUrl(tracks[1].cover).toLocalFile()).pixelColor(0, 0);
            const auto secondCoverVisible = [&] {
                const auto frame = window->grabWindow();
                if (frame.isNull())
                    return false;
                const auto pixel = frame.pixelColor(frame.width() / 2, frame.height() / 3);
                return qAbs(pixel.red() - expected.red()) <= 3 &&
                       qAbs(pixel.green() - expected.green()) <= 3 &&
                       qAbs(pixel.blue() - expected.blue()) <= 3;
            };
            QTRY_VERIFY(secondCoverVisible());
        }
        QVERIFY(QMetaObject::invokeMethod(page, "goNext"));
        QTRY_COMPARE(playback.trackId(), tracks[2].id);
        QTRY_COMPARE(page->property("artworkUrl").toString(), tracks[2].cover);
        window->hide();
        QTRY_COMPARE(backdrop->property("imageCount").toInt(), 0);
        QTRY_COMPARE(SongCatalogStorageTestAccess::statistics(*model).entries, 0);
        playback.next(true);
        QTRY_COMPARE(playback.trackId(), tracks[3].id);
        window->show();
        QTRY_COMPARE(page->property("artworkUrl").toString(), tracks[3].cover);
        QTRY_VERIFY(findVisual(page, "discoverFlowArtwork"));
        QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
        playback.next(true);
        QTRY_COMPARE(page->property("currentId").toString(), tracks[4].id);
        QTRY_COMPARE(backdrop->property("imageCount").toInt(), 0);
        model->applyPresentations({QJsonObject{{"id", tracks[4].id}, {"cover_url", lateCover}}});
        QTRY_COMPARE(page->property("artworkUrl").toString(), lateCover);
        QTRY_VERIFY(findVisual(page, "discoverFlowArtwork"));
        QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        QSignalSpy closed(&cache, &SessionDatabase::closed);
        cache.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }

    void discoverFlowSourceLayout_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<qreal>("zoom");
        QTest::newRow("wide") << QSize(1200, 700) << 1.;
        QTest::newRow("normal") << QSize(850, 600) << 1.;
        QTest::newRow("narrow") << QSize(590, 600) << 1.;
        QTest::newRow("short") << QSize(850, 400) << 1.;
        QTest::newRow("narrow-short") << QSize(590, 400) << 1.;
        QTest::newRow("scaled-container") << QSize(740, 520) << 1.25;
    }
    void discoverFlowSourceLayout()
    {
        QFETCH(QSize, size);
        QFETCH(qreal, zoom);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        if (zoom > 1.)
            for (int i = 0; i < 5; ++i)
                shell.zoomIn();
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs);
        RouteController router;
        DiscoveryService service(api, playback, account);
        DiscoveryRouteCoordinator routes(service, router, false);
        QVERIFY(router.navigate("discover-flow"));
        auto song = domainSong(101);
        QImage artwork(800, 800, QImage::Format_RGB32);
        artwork.fill(QColor("#75b9a5"));
        const auto cover = dir.filePath("cover.png");
        QVERIFY(artwork.save(cover));
        song["cover_url"] = QUrl::fromLocalFile(cover).toString();
        song["title"] = QStringLiteral("概念免费听视觉对照 Discover Flow");
        song["album_title"] = QStringLiteral("专辑 Album");
        service.discoverFlow()->replaceSongs({song, domainSong(102)});
        DiscoveryServiceTestAccess::completeAppend(service, DiscoveryService::DiscoverFlow,
                                                   QJsonObject{{"items", QJsonArray{}}});
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 property color desktopColor: "#e4e0d4"
 property bool desktopVisible: true
 color: "transparent"
 visible: true; width: 850; height: 600
 Rectangle { anchors.fill: parent; color: window.desktopColor; visible: window.desktopVisible }
 ThemeBackground { anchors.fill: parent; baseColor: Theme.main; opacity: 1 - Theme.store.transparency / 100 }
 Item {
  width: parent.width / window.settings.uiScale
  height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/discover-flow-source-layout.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->resize(size);
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_VERIFY(findVisual(window->contentItem(), "discoverFlowPage"));
        auto *page = findVisual(window->contentItem(), "discoverFlowPage");
        auto *stage = findVisual(page, "discoverFlowStage");
        auto *actions = findVisual(page, "discoverFlowActions");
        auto *title = findVisual(page, "discoverFlowTitle");
        auto *artist = findVisual(page, "discoverFlowArtist");
        QVERIFY(stage && actions && title && artist);
        QTRY_VERIFY(findVisual(page, "discoverFlowArtwork"));
        QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
        // A different track's playback gallery must never supply discovery
        // artwork or acquire a discovery-owned activation lease.
        QImage portrait(800, 800, QImage::Format_RGB32);
        portrait.fill(QColor("#db517e"));
        const auto portraitPath = dir.filePath("other-track-portrait.png");
        QVERIFY(portrait.save(portraitPath));
        const auto portraitUrl = QUrl::fromLocalFile(portraitPath);
        auto *gallery = playback.portraits();
        PortraitControllerTestAccess::present(*gallery, portraitUrl);
        gallery->setActive(false);
        QCOMPARE(gallery->source(), QUrl());
        PortraitControllerTestAccess::present(*gallery, portraitUrl);
        auto *background = findVisual(page, "discoverFlowBackdrop");
        QVERIFY(background);
        QCOMPARE(background->property("source").toUrl(), QUrl::fromLocalFile(cover));
        auto *quality = findVisual(page, "discoverFlowQuality");
        QVERIFY(quality);
        QCOMPARE(quality->property("text").toString(), "SQ");
        const auto artifacts = qEnvironmentVariable("ECHO_FLOW_ARTIFACTS");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QTest::qWait(100);
            const auto image = window->grabWindow();
            if (!artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QVERIFY(
                    image.save(artifacts + QString("/%1-%2.png")
                                               .arg(QTest::currentDataTag())
                                               .arg(mode == ThemeStore::Light ? "light" : "dark")));
            }
            const bool narrow = page->width() <= 600, shortPage = page->height() <= 420;
            const qreal bottom = shortPage ? 28 : narrow ? 32 : 40;
            const qreal top = shortPage ? 68 : narrow ? 76 : 88;
            const auto actionBottom = actions->mapToItem(page, {0, actions->height()}).y();
            qInfo() << "FLOW" << page->size() << "action bottom" << actionBottom << "expected"
                    << page->height() - bottom;
            QVERIFY(qAbs(actionBottom - (page->height() - bottom)) < .01);
            QCOMPARE(stage->y(), top);
            QCOMPARE(stage->x(), narrow ? 18. : 24.);
            QCOMPARE(actions->property("spacing").toReal(), shortPage ? 6. : 12.);
            QCOMPARE(title->property("font").value<QFont>().pixelSize(),
                     narrow || shortPage ? 24 : 32);
            QCOMPARE(artist->property("font").value<QFont>().pixelSize(), narrow ? 14 : 16);
            auto *info = findVisual(page, "discoverFlowInfo");
            QVERIFY(info);
            QVERIFY(info->width() <= 680);
            auto *content = findVisual(info, "discoverFlowInfoContent");
            QVERIFY(content);
            // mapToItem passes through Qt's float scene transform. Keep the
            // allowance below one ten-thousandth of a logical pixel.
            QVERIFY(qAbs(content->mapToItem(page, {0, content->height()}).y() -
                         (page->height() - bottom)) < .0001);
            auto *next = findVisual(page, "discoverFlowNext");
            auto *play = findVisual(page, "discoverFlowPlay");
            QVERIFY(next && play);
            QCOMPARE(next->size(), QSizeF(36, 36));
            QCOMPARE(play->size(), QSizeF(52, 52));
            // A uniform source isolates the top entrance and adjusted scrim from cover
            // content. Probe the stage gap, away from all foreground glyphs.
            if (QGuiApplication::platformName() != "offscreen") {
                const auto ratio = image.width() / qreal(window->width());
                const auto x = (page->width() - (narrow ? 80 : 100)) * zoom;
                const auto mask = [](qreal t) {
                    const QList<QPointF> stops{{0, 0},   {.05, .10}, {.12, .45}, {.20, .82},
                                               {.28, 1}, {.58, 1},   {1, 1}};
                    for (int i = 1; i < stops.size(); ++i)
                        if (t <= stops[i].x()) {
                            const auto a = stops[i - 1], b = stops[i];
                            return a.y() + (b.y() - a.y()) * (t - a.x()) / (b.x() - a.x());
                        }
                    return 0.;
                };
                QList<qreal> ys;
                for (const auto t : {0., .025, .05, .085, .12, .16, .20, .24, .28, .58})
                    ys.append(t * page->height());
                for (const auto distance : {460., 350., 300., 240., 120., 20.})
                    if (page->height() > distance)
                        ys.append(page->height() - distance);
                const QColor coverColor("#75b9a5"), base = theme.main();
                for (const auto y : ys) {
                    const int py = qBound(0, qRound(y * zoom * ratio), image.height() - 1);
                    const auto logicalY = (py + .5) / (zoom * ratio);
                    const auto distance = page->height() - logicalY;
                    const auto scrim = distance >= 300   ? 0.
                                       : distance >= 120 ? .45 * (300 - distance) / 180
                                                         : .45 + .33 * (120 - distance) / 120;
                    const auto alpha = mask(logicalY / page->height()) * (1 - scrim);
                    // The scene trigger occupies the former top-right sample strip.
                    const auto sampleX = logicalY < 76 ? page->width() * .5 * zoom : x;
                    const auto pixel = image.pixelColor(qRound(sampleX * ratio), py);
                    for (int channel = 0; channel < 3; ++channel) {
                        const auto c = [channel](const QColor &color) {
                            return channel == 0   ? color.red()
                                   : channel == 1 ? color.green()
                                                  : color.blue();
                        };
                        const auto expected = qRound(c(base) * (1 - alpha) + c(coverColor) * alpha);
                        QVERIFY2(
                            qAbs(c(pixel) - expected) <= 3,
                            qPrintable(QString("source alpha y=%1 channel=%2 actual=%3 expected=%4")
                                           .arg(logicalY)
                                           .arg(channel)
                                           .arg(c(pixel))
                                           .arg(expected)));
                    }
                }
                // Both media and scrim must leave the shell's rounded bottom
                // corners clear. Check actual pixels at each scale and theme,
                // including the inside of the arc, rather than just a radius property.
                for (const bool right : {false, true}) {
                    const int edgeX = right ? image.width() - 2 : 1;
                    const auto outside = image.pixelColor(edgeX, image.height() - 2);
                    QVERIFY(qAbs(outside.red() - base.red()) <= 3);
                    QVERIFY(qAbs(outside.green() - base.green()) <= 3);
                    QVERIFY(qAbs(outside.blue() - base.blue()) <= 3);
                    const int insideX = qRound((right ? page->width() - 10 : 10) * zoom * ratio);
                    const auto inside = image.pixelColor(insideX, image.height() - 2);
                    QVERIFY(qAbs(inside.green() - base.green()) > 8);
                }
            }
        }
        if (QString(QTest::currentDataTag()) == "normal" || zoom > 1.) {
            for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                theme.setMode(mode);
                for (const int transparency : {25, 65, 100}) {
                    theme.setTransparency(transparency);
                    const qreal strength = 1 - transparency / 100.;
                    if (strength > 0) {
                        QTRY_COMPARE(background->property("imageCount").toInt(), 1);
                        QTRY_COMPARE(
                            findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
                    } else
                        QTRY_COMPARE(background->property("imageCount").toInt(), 0);
                    for (const auto desktop : {QColor("#e4e0d4"), QColor("#242738")}) {
                        root->setProperty("desktopVisible", true);
                        root->setProperty("desktopColor", desktop);
                        const auto frame = window->grabWindow();
                        QVERIFY(!frame.isNull());
                        if (!artifacts.isEmpty())
                            QVERIFY(frame.save(artifacts + QString("/transparent-%1-%2-%3-%4.png")
                                                               .arg(QTest::currentDataTag())
                                                               .arg(int(mode))
                                                               .arg(transparency)
                                                               .arg(desktop.lightness() > 128
                                                                        ? "light-backdrop"
                                                                        : "dark-backdrop")));
                        if (QGuiApplication::platformName() == "offscreen")
                            continue;
                        const auto ratio = frame.width() / qreal(window->width());
                        const auto channel = [](QColor color, int c) {
                            return c == 0 ? color.redF() : c == 1 ? color.greenF() : color.blueF();
                        };
                        for (const qreal fraction : {.085, .58, .96}) {
                            const int py = qRound(page->height() * fraction * zoom * ratio);
                            const auto y = (py + .5) / (zoom * ratio);
                            const auto top =
                                fraction < .12 ? .10 + .35 * (y / page->height() - .05) / .07 : 1.;
                            const auto p = qBound(
                                0., 1 - (page->height() - y) / qMin(300., page->height()), 1.);
                            const auto shade = p < .6 ? .45 * p / .6 : .45 + .33 * (p - .6) / .4;
                            const auto coverage = strength * (top * (1 - shade) + shade);
                            const auto sampleX = y < 76 ? page->width() * .5 : page->width() - 100;
                            const auto pixel = frame.pixelColor(qRound(sampleX * zoom * ratio), py);
                            for (int c = 0; c < 3; ++c) {
                                const auto base = strength * channel(theme.main(), c) +
                                                  (1 - strength) * channel(desktop, c);
                                const auto media =
                                    strength * (top * (1 - shade) * channel(QColor("#75b9a5"), c) +
                                                shade * channel(theme.main(), c));
                                const auto expected = media + (1 - coverage) * base;
                                QVERIFY2(
                                    qAbs(channel(pixel, c) - expected) <= 4. / 255,
                                    qPrintable(
                                        QString(
                                            "transparent=%1 y=%2 channel=%3 actual=%4 expected=%5")
                                            .arg(transparency)
                                            .arg(y)
                                            .arg(c)
                                            .arg(channel(pixel, c))
                                            .arg(expected)));
                            }
                        }
                    }
                    // Read the native RGBA target itself, independently of any
                    // wallpaper. Business text and controls must stay opaque.
                    root->setProperty("desktopVisible", false);
                    if (QGuiApplication::platformName() != "offscreen") {
                        const auto frame = window->grabWindow();
                        const auto ratio = frame.width() / qreal(window->width());
                        const auto pixel =
                            frame.pixelColor(qRound((page->width() - 100) * zoom * ratio),
                                             qRound(page->height() * .4 * zoom * ratio));
                        QVERIFY(qAbs(pixel.alphaF() - (2 * strength - strength * strength)) <=
                                3. / 255);
                        for (const auto &name : {"discoverFlowTitle", "discoverFlowPlay"}) {
                            auto *item = findVisual(page, name);
                            QVERIFY(item);
                            const auto rect = item->mapRectToScene(item->boundingRect());
                            const auto region =
                                frame.copy(QRectF(rect.topLeft() * ratio, rect.size() * ratio)
                                               .toAlignedRect());
                            int peakAlpha = 0;
                            for (int y = 0; y < region.height(); ++y)
                                for (int x = 0; x < region.width(); ++x)
                                    peakAlpha = qMax(peakAlpha, region.pixelColor(x, y).alpha());
                            QVERIFY(peakAlpha >= 250);
                        }
                    }
                }
            }
            root->setProperty("desktopVisible", true);
            theme.setTransparency(0);
            QTRY_COMPARE(background->property("imageCount").toInt(), 1);
            QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
        }
        if (QString(QTest::currentDataTag()) == "normal") {
            auto *backdrop = findVisual(page, "discoverFlowBackdrop");
            auto *info = findVisual(page, "discoverFlowInfo");
            QVERIFY(backdrop && info);
            QCOMPARE(backdrop->property("imageCount").toInt(), 1);
            // A patterned cover verifies the UV crop against object-position
            // 35%, independently of the preceding uniform alpha probes.
            QImage bands(800, 800, QImage::Format_RGB32);
            for (int y = 0; y < bands.height(); ++y)
                for (int x = 0; x < bands.width(); ++x)
                    bands.setPixelColor(x, y, QColor(y * 255 / 799, 80, 200));
            const auto bandPath = dir.filePath("bands.png");
            QVERIFY(bands.save(bandPath));
            auto second = domainSong(102, QStringLiteral("第二首 Another Song"));
            second["cover_url"] = QUrl::fromLocalFile(bandPath).toString();
            service.discoverFlow()->replaceSongs({song, second});
            theme.setMotionEnabled(true);
            page->setProperty("m_activeIndex", 1);
            // Keep the old text visible during the exit transition.
            QCOMPARE(title->property("text").toString(), song["title"].toString());
            QTRY_VERIFY_WITH_TIMEOUT(backdrop->property("running").toBool(), 2000);
            QCOMPARE(backdrop->property("imageCount").toInt(), 2);
            QTRY_COMPARE_WITH_TIMEOUT(title->property("text").toString(),
                                      second["title"].toString(), 2000);
            QTRY_COMPARE_WITH_TIMEOUT(backdrop->property("imageCount").toInt(), 1, 2000);
            QCOMPARE(backdrop->property("source").toUrl(), QUrl::fromLocalFile(bandPath));
            QCOMPARE(gallery->source(), portraitUrl);
            QTRY_VERIFY_WITH_TIMEOUT(!info->property("running").toBool(), 2000);
            QVERIFY(!backdrop->property("running").toBool());
            QCOMPARE(playback.queue()->rowCount(), 0); // Presentation is not playback intent.
            if (QGuiApplication::platformName() != "offscreen") {
                const auto frame = window->grabWindow();
                const auto dpr = frame.width() / qreal(window->width());
                const qreal x = page->width() - 100, y = page->height() * .3;
                // At y=.3 the top mask is fully opaque. Undo only the known
                // bottom scrim before comparing the 35% vertical source crop.
                const auto distance = page->height() - y;
                const auto scrim = distance >= 300 ? 0. : .45 * (300 - distance) / 180;
                const auto crop = page->height() / page->width();
                const auto uv = (1 - crop) * .35 + (y / page->height()) * crop;
                const auto expected = qRound(uv * 255 * (1 - scrim) + theme.main().red() * scrim);
                const auto pixel = frame.pixelColor(qRound(x * dpr), qRound(y * dpr));
                QVERIFY2(qAbs(pixel.red() - expected) <= 3,
                         qPrintable(QString("35 percent crop actual=%1 expected=%2")
                                        .arg(pixel.red())
                                        .arg(expected)));
            }
            page->setProperty("m_activeIndex", 0);
            page->setProperty("m_activeIndex", 1);
            page->setProperty("m_activeIndex", 0);
            QVERIFY(backdrop->property("imageCount").toInt() <= 2);
            theme.setMotionEnabled(false);
            QTRY_VERIFY(!backdrop->property("running").toBool());
            QTRY_VERIFY(!info->property("running").toBool());
            QTRY_COMPARE(backdrop->property("imageCount").toInt(), 1);
            window->hide();
            QTRY_COMPARE(backdrop->property("imageCount").toInt(), 0);
            window->show();
            QTRY_COMPARE(backdrop->property("imageCount").toInt(), 1);
            QPointer<QQuickItem> retired(findVisual(page, "discoverFlowArtwork"));
            QVERIFY(retired);
            page->setProperty("m_activeIndex", 1);
            QPointer<QQuickItem> retiredPage(page);
            QVERIFY(router.navigate("recommendation-detail", {}, "3101"));
            QTRY_VERIFY(retired.isNull());
            QTRY_VERIFY(retiredPage.isNull());
            QCOMPARE(gallery->source(), portraitUrl);
            router.back();
            QTRY_VERIFY((page = findVisual(window->contentItem(), "discoverFlowPage")));
            QTRY_COMPARE(page->property("m_activeIndex").toInt(), 1);
            backdrop = findVisual(page, "discoverFlowBackdrop");
            info = findVisual(page, "discoverFlowInfo");
            QVERIFY(backdrop && info);
            QTRY_COMPARE(backdrop->property("imageCount").toInt(), 1);
            QTRY_VERIFY(findVisual(page, "discoverFlowArtwork"));
            QTRY_COMPARE(findVisual(page, "discoverFlowArtwork")->property("status").toInt(), 1);
            QTRY_VERIFY(!backdrop->property("running").toBool());
            QTRY_VERIFY(!info->property("running").toBool());
            if (QGuiApplication::platformName() != "offscreen") {
                Test::moveNativePointer(window, {5, 5});
                // Flush the frame requested by the asynchronous image upload
                // before observing an idle interval; resource construction alone
                // does not mean the returned page has been presented yet.
                QVERIFY(!window->grabWindow().isNull());
                QTest::qWait(100);
                Test::FrameSpy frames(window);
                // Native upload/material retirement can present a late frame.
                // Require two quiet intervals within a bounded drain, while a
                // persistent animation clock still fails this observation.
                int quietIntervals = 0, settlingFrames = 0;
                for (int interval = 0; interval < 8 && quietIntervals < 2; ++interval) {
                    frames.clear();
                    QTest::qWait(250);
                    settlingFrames += frames.size();
                    quietIntervals = frames.isEmpty() ? quietIntervals + 1 : 0;
                }
                qInfo() << "FLOW return settling_frames=" << settlingFrames
                        << "consecutive_idle_250ms_intervals=" << quietIntervals;
                QCOMPARE(quietIntervals, 2);
            }
        }
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void homeAgreementAndLegalParagraphAlignment()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        theme.setFloatingFrosted(false);
        ShellSettings shell(prefs);
        QVERIFY(!shell.userAgreementAccepted());
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DiscoveryService service(api, playback, account);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QSignalSpy quit(&engine, &QQmlEngine::quit);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: testWindow
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 1150; height: 800
                color: Theme.main
                Item {
                    width: parent.width / testWindow.settings.uiScale
                    height: parent.height / testWindow.settings.uiScale
                    scale: testWindow.settings.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: testWindow.router; settings: testWindow.settings }
                }
            })",
                          QUrl("qrc:/home-agreement-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        const auto nativePopups = [&] {
            QSet<QObject *> visited;
            int count = 0;
            const auto visit = [&](auto &&self, QObject *object) -> void {
                if (!object || visited.contains(object))
                    return;
                visited.insert(object);
                count += object->inherits("QQuickPopup");
                for (auto *child : object->children())
                    self(self, child);
                if (auto *item = qobject_cast<QQuickItem *>(object))
                    for (auto *child : item->childItems())
                        self(self, child);
            };
            visit(visit, root.data());
            return count;
        };
        QCOMPARE(nativePopups(), 0);
        QVERIFY(!root->findChild<QObject *>("userAgreementDialog"));
        QVERIFY(router.navigate("home"));
        QPointer<QObject> agreement;
        QTRY_VERIFY(
            (agreement = findVisualOwnerObject(window->contentItem(), "userAgreementDialog")));
        QTRY_VERIFY(agreement->property("opened").toBool());
        QCOMPARE(nativePopups(), 1);
        QVERIFY(!agreement->property("closable").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, {4, 4});
        QTest::qWait(50);
        QVERIFY(agreement && agreement->property("visible").toBool());
        auto *reject = findVisual(window->contentItem(), "userAgreementReject");
        QVERIFY(reject);
        QVERIFY(QMetaObject::invokeMethod(reject, "clicked"));
        QCOMPARE(quit.size(), 1);
        QVERIFY(!shell.userAgreementAccepted());
        QVERIFY(!prefs.value("legal/userAgreementAccepted", false).toBool());
        const auto artifacts = qEnvironmentVariable("ECHO_LEGAL_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        auto verifyParagraphs = [&](QObject *popup, const QString &name) {
            auto *content = popup->property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            QList<QQuickItem *> pending{content}, sections;
            while (!pending.isEmpty()) {
                auto *item = pending.takeLast();
                pending.append(item->childItems());
                if (item->objectName() == "legalSection")
                    sections.append(item);
            }
            QCOMPARE(sections.size(), 7);
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            int measured = 0;
            for (auto *section : sections) {
                auto *title = findVisual(section, "legalSectionTitle");
                auto *paragraph = findVisual(section, "legalSectionContent");
                QVERIFY(title && paragraph);
                const auto firstLine = QMarginsF(0, 0, 0, qMax(0., paragraph->height() - 24));
                const auto titleInk = Test::renderedInkCenter(
                    image, window, title, title->property("color").value<QColor>());
                const auto paragraphInk = Test::renderedInkCenter(
                    image, window, paragraph, paragraph->property("color").value<QColor>(),
                    firstLine);
                if (!titleInk || !paragraphInk)
                    continue; // Rows outside the clipped scrolling viewport are not painted.
                const auto error = qAbs(*titleInk - *paragraphInk);
                QVERIFY2(error <= 1.5 * shell.uiScale(),
                         qPrintable(QString("%1 / %2: first-line ink differs by %3px")
                                        .arg(name, title->property("text").toString())
                                        .arg(error)));
                ++measured;
            }
            QVERIFY(measured >= 3);
            if (!artifacts.isEmpty())
                QVERIFY(image.save(artifacts + "/" + name + ".png"));
        };
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto scale : {1., 1.25}) {
                shell.resetZoom();
                if (scale > 1)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                verifyParagraphs(agreement, QString("agreement-%1-%2").arg(int(mode)).arg(scale));
            }
        }
        window->hide();
        QTRY_VERIFY(agreement.isNull());
        QCOMPARE(nativePopups(), 0);
        QVERIFY(!shell.userAgreementAccepted());
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        QTRY_VERIFY(
            (agreement = findVisualOwnerObject(window->contentItem(), "userAgreementDialog")));
        QTRY_VERIFY(agreement->property("opened").toBool());
        auto *accept = findVisual(window->contentItem(), "userAgreementAccept");
        QVERIFY(accept);
        Test::FrameSpy acceptedFrame(window);
        window->update();
        QTRY_VERIFY(!acceptedFrame.isEmpty());
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            accept->mapToScene({accept->width() / 2, accept->height() / 2}).toPoint());
        QTRY_VERIFY(shell.userAgreementAccepted());
        QTRY_VERIFY(agreement.isNull());
        QCOMPARE(nativePopups(), 0);
        EchoMusic::SettingsStore reread(dir.filePath("prefs.ini"));
        ShellSettings restored(reread);
        QVERIFY(restored.userAgreementAccepted());
        QVERIFY(router.navigate("ranking"));
        QVERIFY(router.navigate("home"));
        QTest::qWait(100);
        QVERIFY(!findVisualOwnerObject(window->contentItem(), "userAgreementDialog"));
        QCOMPARE(nativePopups(), 0);
        QQmlComponent disclaimerComponent(
            &engine, QUrl("qrc:/qt/qml/EchoMusic/Settings/SettingsDisclaimerDialog.qml"));
        QScopedPointer<QObject> disclaimer(disclaimerComponent.createWithInitialProperties(
            {{"parent", QVariant::fromValue(window->contentItem())}}));
        QVERIFY2(disclaimer, qPrintable(disclaimerComponent.errorString()));
        QVERIFY(QMetaObject::invokeMethod(disclaimer.data(), "open"));
        QTRY_VERIFY(disclaimer->property("opened").toBool());
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto scale : {1., 1.25}) {
                shell.resetZoom();
                if (scale > 1)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                disclaimer->setProperty("uiScale", scale);
                verifyParagraphs(disclaimer.data(),
                                 QString("disclaimer-%1-%2").arg(int(mode)).arg(scale));
            }
        }
        QVERIFY(QMetaObject::invokeMethod(disclaimer.data(), "close"));
        QTRY_VERIFY(!disclaimer->property("visible").toBool());
        QCOMPARE(warnings.size(), 0);
        api.shutdown();
    }
    void songSearchClearRestoresTheActualCollection()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongCatalogModel collection;
        collection.replaceSongs(
            {domainSong(1, "Alpha"), domainSong(2, "Beta"), domainSong(3, "Delta")});
        SongCatalogActions actions(collection, playback);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import EchoMusic.Music
            Window {
                id: window
                width: 1000; height: 700; visible: true
                required property SongCatalogModel collection
                required property SongCatalogActions actions
                SongCatalogView {
                    anchors.fill: parent
                    collection: window.collection
                    actions: window.actions
                    expandedHeaderHeight: 0
                    headerComponent: Component { Item {} }
                }
            }
        )",
                          QUrl("qrc:/song-clear-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"collection", QVariant::fromValue(&collection)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        auto *input = findVisual(window->contentItem(), "discoverySongFilter");
        QVERIFY(input);
        auto *clear = findVisual(input, "clearTextAction");
        QVERIFY(clear);
        collection.toggleSelected("2");
        input->forceActiveFocus(Qt::TabFocusReason);
        for (const auto key : QByteArray("Bet"))
            QTest::keyClick(window, key);
        QTRY_COMPARE(collection.query(), QString("Bet"));
        QCOMPARE(collection.count(), 1);
        QTest::keyClick(window, Qt::Key_Backspace);
        QCOMPARE(collection.query(), QString("Be"));
        QCOMPARE(collection.count(), 1);
        for (const auto query : {QString("Be"), QString("no-matching-song")}) {
            collection.setQuery(query);
            QTRY_COMPARE(input->property("text").toString(), query);
            QTRY_VERIFY(clear->isVisible());
            const auto point =
                clear->mapToScene({clear->width() / 2, clear->height() / 2}).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QTRY_COMPARE(collection.query(), QString());
            QCOMPARE(collection.count(), 3);
            QCOMPARE(collection.selectedCount(), 1);
            QCOMPARE(collection.item(1).value("resourceId").toString(), QString("2"));
            QVERIFY(input->hasActiveFocus());
            QVERIFY(!clear->isVisible());
        }
        QCOMPARE(warnings.size(), 0);
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void catalogInsertionCallbackRetiresWithItsView()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        ThemeStore theme(prefs);
        DiscoveryService service(api, playback, account);
        service.dailySongs()->replaceSongs({domainSong(1)});
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &m : messages)
                warnings.append(m.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import EchoMusic.Controls
import EchoMusic.Music
Window {
 id:host;required property SongCatalogModel collection;required property SongCatalogActions commands;property bool loaded:false;property bool showBody:true;visible:true;width:600;height:400
 EchoPageScrollContainer {id:viewport;anchors.fill:parent;scrollView:null;pageActive:true}
 Loader {anchors.fill:parent;active:host.showBody;sourceComponent:CatalogSongList {collection:host.collection;actions:host.commands;pageContainer:viewport;loading:!host.loaded}}
})",
                          QUrl("qrc:/catalog-insertion-retirement.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"collection", QVariant::fromValue(service.dailySongs())},
             {"commands", QVariant::fromValue(service.actions(service.dailySongs()))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        for (int i = 0; i < 20; ++i) {
            root->setProperty("showBody", true);
            root->setProperty("loaded", false);
            root->setProperty("loaded", true);
            root->setProperty("showBody", false);
            QCoreApplication::processEvents();
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void recommendationItemsUseSharedColdSourceAndRetireOldReads()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        RecommendationItemsModel model;
        model.attach(&database);
        QJsonArray rows;
        for (int i = 0; i < 1000; ++i)
            rows.append(QJsonObject{
                {"title", QString::number(i)},
                {"url", "https://example.invalid/" + QString::number(i)},
                {"provider_extension", QJsonObject{{"full_fact", QString(4096, 'x')}}}});
        model.replace(rows);
        QCOMPARE(model.count(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(DiscoveryServiceTestAccess::itemPersisted(model), 15000);
        for (int i = 0; i < 1000; i += 7) {
            model.data(model.index(i), Qt::UserRole + 1);
            QTRY_COMPARE(
                model.data(model.index(i), Qt::UserRole + 1).toMap().value("title").toString(),
                QString::number(i));
        }
        const auto stats = DiscoveryServiceTestAccess::itemStatistics(model);
        QVERIFY(stats.entries <= 32);
        QVERIFY(stats.cost <= 1024 * 1024);
        bool complete = false;
        QObject consumer;
        model.requestItem(999, &consumer, [&](QJsonObject row) {
            QCOMPARE(row["provider_extension"].toObject()["full_fact"].toString().size(), 4096);
            complete = true;
        });
        QTRY_VERIFY(complete);
        bool stale = false;
        model.requestItem(500, &consumer, [&](QJsonObject) { stale = true; });
        model.replace({QJsonObject{{"title", "replacement"}}});
        QTest::qWait(50);
        QVERIFY(!stale);
        QCOMPARE(model.count(), 1);
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void recommendationMetadataCannotGrowSongRows_data()
    {
        QTest::addColumn<int>("rowWidth");
        QTest::addColumn<bool>("dark");
        QTest::newRow("wide-light") << 440 << false;
        QTest::newRow("compact-dark") << 260 << true;
    }
    void recommendationMetadataCannotGrowSongRows()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive recommendation layout regression");
        QFETCH(int, rowWidth);
        QFETCH(bool, dark);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        service.dailySongs()->replaceSongs({domainSong(1)});
        auto entry = service.dailySongs()->item(0);
        entry["title"] = QStringLiteral("歌曲标题\n第二行");
        entry["artistText"] = QStringLiteral("很长的歌手名称\n第二位歌手");
        entry["qualityLabel"] = "Hi-Res";
        entry["privilegeTags"] = QVariantList{QVariantMap{{"label", "VIP"}, {"color", "#f59e0b"}}};
        entry["recommendation"] =
            QVariantMap{{"detail", QStringLiteral("描述第一行\n第二行\r\n").repeated(100)},
                        {"curator", QVariantMap{{"name", "推荐人\n第二行"}}}};
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Discovery
import EchoMusic.Music
import EchoMusic.Theme
Window {
 id: host; visible: true; width: rowWidth; height: 220
 required property int rowWidth
 required property var entry
 required property SongCatalogActions commands
 Rectangle { anchors.fill: parent; color: Theme.main }
 Column { width: parent.width; spacing: 4
  Repeater { model: 2
   RecommendationSongRow { objectName: "boundedRecommendationSong"; width: host.width; height: 84; entry: host.entry; commands: host.commands }
  }
 }
})",
                          QUrl("qrc:/bounded-recommendation-row.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"rowWidth", rowWidth},
             {"entry", entry},
             {"commands", QVariant::fromValue(service.actions(service.dailySongs()))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = findVisual(window->contentItem(), "boundedRecommendationSong")));
        auto *reason = findVisual(row, "recommendationSongReason");
        auto *info = findVisual(row, "recommendationSongInfo");
        auto *artist = findVisual(row, "recommendationSongArtist");
        QVERIFY(reason && info && artist);
        QTRY_VERIFY(info->height() > 0);
        QVERIFY(!reason->property("text").toString().contains('\n'));
        auto *title = findVisual(row, "recommendationSongTitle");
        auto *artwork = findVisual(row, "recommendationSongArtwork");
        auto *tag = findVisual(row, "recommendationSongTag");
        QVERIFY(title && artwork && tag);
        QVERIFY(!title->property("wrapTags").toBool());
        QCOMPARE(info->height(), artwork->height());
        QVERIFY(std::abs(info->mapToItem(row, QPointF()).y() -
                         artwork->mapToItem(row, QPointF()).y()) < 1);
        QVERIFY(std::abs(tag->mapToItem(row, QPointF(0, tag->height() / 2)).y() -
                         title->mapToItem(row, QPointF(0, title->height() / 2)).y()) < 1);
        const auto box = info->mapRectToItem(row, info->boundingRect());
        QVERIFY2(box.top() >= 0 && box.bottom() <= row->height(),
                 qPrintable(QString("Song text escaped row: %1..%2 / %3")
                                .arg(box.top())
                                .arg(box.bottom())
                                .arg(row->height())));
        QVERIFY(reason->height() <= 16);
        auto *favorite = findVisual(row, "recommendationSongFavorite");
        QVERIFY(favorite);
        QCOMPARE(favorite->property("foreground").value<QColor>(), QColor("#ef4444"));
        QCOMPARE(favorite->property("text").toString(), QString("收藏"));
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::mouseMove(window, favorite->mapToScene(favorite->boundingRect().center()).toPoint());
        QTRY_VERIFY(favorite->property("hovered").toBool());
        QCOMPARE(favorite->property("visualScale").toReal(), 1.);
        QCOMPARE(favorite->size(), QSizeF(32, 32));
        QCOMPARE(favorite->property("foreground").value<QColor>(), QColor("#dc2626"));
        auto *favoriteBackground = favorite->property("background").value<QQuickItem *>();
        QVERIFY(favoriteBackground && !favoriteBackground->property("active").toBool());
        QQuickItem *favoriteImage = nullptr;
        QTRY_VERIFY((favoriteImage = findVisual(favorite, "iconImage")) &&
                    favoriteImage->property("status").toInt() == 1);
        QVERIFY(favoriteImage->property("source").toUrl().toString().contains("heart-light"));
        QTest::mouseMove(window, QPoint(1, 219));
        QTRY_VERIFY(!favorite->property("hovered").toBool());
        const auto output = qEnvironmentVariable("ECHO_RECOMMENDATION_POLISH_ARTIFACTS");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QSignalSpy frames(window, &QQuickWindow::frameSwapped);
            window->requestUpdate();
            QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(window->grabWindow().save(
                output + QString("/long-metadata-%1-%2.png").arg(rowWidth).arg(dark)));
        }
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }
    void playbackButtonsKeepAccessibilityWithoutTooltips()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive shared button regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Shell
Window {
 visible: true; width: 500; height: 120
 Row {
  EchoIconButton { objectName: "playProbe"; glyph: "play"; text: "播放"; scaleFeedback: true }
  EchoPlaybackButton { objectName: "loadingProbe"; loading: true; glyph: ""; tooltipText: "加载中" }
  EchoSoftButton { objectName: "softPlayProbe"; glyph: "play"; text: "播放"; display: AbstractButton.IconOnly }
  EchoSoftButton { objectName: "moreProbe"; text: "更多"; plain: true; hoverBackground: false }
  EchoIconButton { objectName: "favoriteProbe"; glyph: "heart"; text: "喜欢" }
  ShellActionButton {
   objectName: "playerProbe"; player: true; actions: null
   actionKey: "host/play-toggle"; actionId: "play-toggle"
   actionTitle: "播放"; actionTooltip: actionTitle; actionIcon: "play"
   actionEnabled: true; actionActive: false; actionBadge: ""
   actionBusy: false; actionHover: false; badgeTitle: ""; badgeVisible: false
  }
 }
})",
                          QUrl("qrc:/playback-tooltip-policy.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        auto *play = findVisual(window->contentItem(), "playProbe");
        auto *loading = findVisual(window->contentItem(), "loadingProbe");
        auto *soft = findVisual(window->contentItem(), "softPlayProbe");
        auto *favorite = findVisual(window->contentItem(), "favoriteProbe");
        QVERIFY(play && loading && soft && favorite);
        QVERIFY(play->property("playbackAction").toBool());
        QVERIFY(loading->property("playbackAction").toBool());
        QVERIFY(soft->property("playbackAction").toBool());
        QVERIFY(!play->findChild<QObject *>("iconButtonToolTip"));
        QVERIFY(!loading->findChild<QObject *>("iconButtonToolTip"));
        QVERIFY(!soft->findChild<QObject *>("softButtonToolTip"));
        QTRY_VERIFY(favorite->findChild<QObject *>("iconButtonToolTip"));
        auto *player = findVisual(window->contentItem(), "playerProbe");
        QVERIFY(player && player->property("playbackTooltipEnabled").toBool());
        QTRY_VERIFY(player->findChild<QObject *>("iconButtonToolTip"));
        auto *playerTip = player->findChild<QObject *>("iconButtonToolTip");
        QCOMPARE(playerTip->property("text").toString(), QString("播放"));
        player->setProperty("actionTitle", "暂停");
        player->setProperty("actionIcon", "pause");
        QCOMPARE(playerTip->property("text").toString(), QString("暂停"));
        player->setProperty("playbackLoading", true);
        QVERIFY(player->findChild<QObject *>("iconButtonToolTip"));
        QCOMPARE(play->property("text").toString(), QString("播放"));
        auto *more = findVisual(window->contentItem(), "moreProbe");
        QVERIFY(more && !more->property("hoverBackground").toBool());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *background = more->property("background").value<QQuickItem *>();
        QVERIFY(background && !background->isVisible());
        QTest::mouseMove(window, more->mapToScene(more->boundingRect().center()).toPoint());
        QTRY_VERIFY(more->property("hovered").toBool());
        QVERIFY(!background->isVisible());
        QCOMPARE(more->property("foreground").value<QColor>(),
                 theme.property("accentText").value<QColor>());
        QCOMPARE(warnings.size(), 0);
    }
    void artistRecommendationsVirtualizeAllAvatars()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive full avatar directory regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        SongCatalogModel collection;
        QJsonArray cards;
        for (int i = 1; i <= 1000; ++i)
            cards.append(QJsonObject{{"id", QString::number(i)},
                                     {"title", QString("歌手 %1").arg(i)},
                                     {"cover_url", QString("image://all-artists/%1").arg(i)}});
        collection.replaceCards(cards);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        auto *images = new ArtistImageRequests;
        engine.addImageProvider("all-artists", images);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
 id: host; visible: true; width: 900; height: 650
 required property SongCatalogModel collection
 property string openedArtist: ""
 ArtistDirectory { objectName: "allAvatars"; anchors.fill: parent; collection: host.collection; avatarsOnly: true; navigationAvailable: true; onOpenRequested: id => host.openedArtist = id }
})",
                          QUrl("qrc:/all-avatar-directory.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"collection", QVariant::fromValue(&collection)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        auto *view = findVisual(window->contentItem(), "allAvatars");
        QVERIFY(view);
        QTRY_COMPARE(view->property("count").toInt(), 1000);
        QTRY_VERIFY(images->requested().contains("1"));
        QVERIFY(!findVisual(view, "artistNameEntry"));
        QVERIFY(countVisual(view, "artistAvatarCard") <= 32);
        QVERIFY(
            QMetaObject::invokeMethod(view, "positionViewAtIndex", Q_ARG(int, 400), Q_ARG(int, 0)));
        QTRY_VERIFY(images->requested().contains("401"));
        QQuickItem *avatar = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(
                        view, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, avatar), Q_ARG(int, 400)) &&
                    avatar);
        QCOMPARE(avatar->property("resourceId").toString(), QString("401"));
        QVERIFY(QMetaObject::invokeMethod(avatar, "clicked"));
        QCOMPARE(root->property("openedArtist").toString(), QString("401"));
        QVERIFY(countVisual(view, "artistAvatarCard") <= 40);
        const auto output = qEnvironmentVariable("ECHO_RECOMMENDATION_POLISH_ARTIFACTS");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(window->grabWindow().save(output + "/all-artists-deep.png"));
        }
        view->setProperty("pageActive", false);
        for (auto *cover : view->findChildren<QObject *>("coverSource"))
            QVERIFY(!cover->property("active").toBool());
        QCOMPARE(warnings.size(), 0);
    }
    void recommendationManagerKeepsDragInItsViewport_data()
    {
        QTest::addColumn<int>("zoomSteps");
        QTest::addColumn<bool>("deep");
        QTest::newRow("top-100") << 0 << false;
        QTest::newRow("bottom-100") << 0 << true;
        QTest::newRow("top-125") << 5 << false;
        QTest::newRow("bottom-125") << 5 << true;
    }
    void recommendationManagerKeepsDragInItsViewport()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive recommendation input regression");
        QFETCH(int, zoomSteps);
        QFETCH(bool, deep);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        for (int i = 0; i < zoomSteps; ++i)
            settings.zoomIn();
        DiscoveryService service(api, playback, account);
        auto *layout = service.recommendationCards();
        for (auto *card : layout->all())
            if (!layout->contains(card->key()))
                layout->toggle(card->key());
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Shell
Window {
 id: host; visible: true; width: 1100; height: 700
 required property RouteController router
 required property ShellSettings settings
 Item {
  width: parent.width / host.settings.uiScale; height: parent.height / host.settings.uiScale
  scale: host.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
 }
})",
                          QUrl("qrc:/recommendation-manager-input.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        QVERIFY(router.navigate("home"));
        QQuickItem *pageView = nullptr;
        QTRY_VERIFY((pageView = findVisual(window->contentItem(), "recommendationCardsView")));
        pageView->setProperty("contentY", 400.);
        QMetaObject::invokeMethod(pageView, "forceLayout");
        auto *add = findVisual(window->contentItem(), "recommendationAddCard");
        QVERIFY(add && QMetaObject::invokeMethod(add, "clicked"));
        QPointer<QObject> popup;
        QTRY_VERIFY(
            (popup = findVisualOwnerObject(window->contentItem(), "recommendationConfigPopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        QVERIFY(!popup->property("modal").toBool());
        QVERIFY(!popup->property("dim").toBool());
        auto *view = findVisual(window->contentItem(), "recommendationConfigList");
        auto *reorder = findVisual(window->contentItem(), "recommendationCardReorder");
        QVERIFY(view && reorder);
        QPointer<QQuickItem> retiredView = view;
        QPointer<QQuickItem> retiredReorder = reorder;
        QVERIFY(QMetaObject::invokeMethod(view,
                                          deep ? "positionViewAtEnd" : "positionViewAtBeginning"));
        QMetaObject::invokeMethod(view, "forceLayout");
        Test::FrameSpy ready(window);
        window->requestUpdate();
        QVERIFY(ready.wait(1000));
        const auto pagePosition = pageView->property("contentY").toReal();
        QCOMPARE(reorder->mapToItem(view, QPointF()), QPointF());
        const auto backgroundWheel = [&] {
            const QPointF position(20, window->height() / 2);
            QWheelEvent wheel(position, window->mapToGlobal(position.toPoint()), {}, {0, -120},
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &wheel);
            QTest::qWait(80);
        };
        const int from = deep ? layout->count() - 1 : 0;
        const int to = deep ? from - 1 : 1;
        const auto sourceKey = layout->at(from)->key();
        QQuickItem *source = nullptr, *target = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(view, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, source),
                                              Q_ARG(int, from)) &&
                    source);
        QTRY_VERIFY(QMetaObject::invokeMethod(view, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, target), Q_ARG(int, to)) &&
                    target);
        const auto press = source->mapToScene(QPointF(70, source->height() / 2)).toPoint();
        const auto release = target->mapToScene(QPointF(70, target->height() / 2)).toPoint();
        const auto listPosition = view->property("contentY").toReal();
        QTest::mouseMove(window, press);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, press);
        const auto releaseOnFailure = qScopeGuard([window, release] {
            if (QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
                QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, release);
        });
        QTest::mouseMove(window, press + QPoint(0, deep ? -20 : 20), 30);
        QTRY_COMPARE_WITH_TIMEOUT(reorder->property("phase").toString(), QString("dragging"), 1000);
        QVERIFY(!view->property("interactive").toBool());
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, press + (release - press) * step / 6, 16);
            QCOMPARE(pageView->property("contentY").toReal(), pagePosition);
            QCOMPARE(view->property("contentY").toReal(), listPosition);
        }
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, release);
        QTRY_COMPARE(layout->at(to)->key(), sourceKey);
        QTRY_VERIFY(view->property("interactive").toBool());
        // Reordering variable-height homepage blocks can change ListView's
        // origin. Test input isolation against the settled native position.
        Test::FrameSpy committed(window);
        window->requestUpdate();
        QVERIFY(committed.wait(1000));
        const auto settledPosition = pageView->property("contentY").toReal();
        const auto inside = view->mapToScene(QPointF(view->width() - 5, view->height() / 2));
        QWheelEvent insideWheel(inside, window->mapToGlobal(inside.toPoint()), {}, {0, -120},
                                Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &insideWheel);
        QTest::qWait(80);
        QCOMPARE(pageView->property("contentY").toReal(), settledPosition);
        backgroundWheel();
        QTRY_VERIFY(pageView->property("contentY").toReal() > settledPosition);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(popup.isNull());
        QTRY_VERIFY(retiredView.isNull() && retiredReorder.isNull());
        const auto closedPosition = pageView->property("contentY").toReal();
        QWheelEvent wheel({20, 350}, window->mapToGlobal(QPoint(20, 350)), {}, {0, -120},
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QTRY_VERIFY(pageView->property("contentY").toReal() > closedPosition);
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }
    void recommendationConfigurationPersistsAndKeepsOneCard()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        service.setPreferences(&prefs);
        auto *layout = service.recommendationCards();
        QVERIFY(!layout->find("3104"));
        QVERIFY(!layout->find("3106"));
        QCOMPARE(layout->catalog().size(), 13);
        QVERIFY(!layout->find("3007"));
        QVERIFY(!layout->find("3032"));
        QAbstractItemModelTester check(layout,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        const int original = layout->count();
        QCOMPARE(original, 5);
        QCOMPARE(layout->at(0)->key(), "fm");
        QCOMPARE(layout->at(1)->key(), "daily");
        QCOMPARE(layout->at(4)->key(), "new");
        const auto fmRole = layout->roleNames().key("personalFm", -1);
        QVERIFY(fmRole >= Qt::UserRole);
        QVERIFY(layout->index(0).data(fmRole).toBool());
        QVERIFY(!layout->index(1).data(fmRole).toBool());
        const QStringList previousDefaults{"daily", "style", "3001", "3004", "3005", "3006", "3014",
                                           "3101",  "3102",  "3103", "3105", "3106", "new"};
        prefs.setValue("discovery/cards", previousDefaults);
        prefs.setValue("discovery/cardsDefaultsVersion", 0);
        layout->setPreferences(&prefs);
        QCOMPARE(layout->count(), 5);
        QCOMPARE(prefs.value("discovery/cardsDefaultsVersion").toInt(), 1);
        prefs.setValue("discovery/cards", QStringList{"daily", "style", "3001", "new"});
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        layout->setPreferences(&prefs);
        QCOMPARE(prefs.value("discovery/cards").toStringList(),
                 QStringList({"daily", "style", "3001", "new"}));
        // A later explicit full selection remains the user's choice.
        prefs.setValue("discovery/cards", previousDefaults);
        layout->setPreferences(&prefs);
        QCOMPARE(layout->count(), previousDefaults.size() - 2);
        QVERIFY(!prefs.value("discovery/cards").toStringList().contains("3106"));
        prefs.setValue("discovery/cards",
                       QStringList{"3104", "3007", "style", "3106", "3105", "3032", "new"});
        layout->setPreferences(&prefs);
        QCOMPARE(prefs.value("discovery/cards").toStringList(), QStringList({"style", "new"}));
        prefs.setValue("discovery/cards", QStringList{"3104", "3105", "3106", "3007", "3032"});
        layout->setPreferences(&prefs);
        QCOMPARE(layout->count(), 5);
        layout->toggle("3104");
        layout->toggle("3106");
        QCOMPARE(layout->count(), 5);
        layout->restoreDefaults();
        const auto second = layout->at(1)->key();
        layout->move(1, 0);
        QCOMPARE(layout->at(0)->key(), second);
        QVERIFY(!layout->index(0).data(fmRole).toBool());
        QVERIFY(layout->index(1).data(fmRole).toBool());
        QCOMPARE(prefs.value("discovery/cards").toStringList().first(), second);
        while (layout->count() > 1)
            layout->toggle(layout->at(layout->count() - 1)->key());
        layout->toggle(layout->at(0)->key());
        QCOMPARE(layout->count(), 1);
        layout->toggle("new");
        QCOMPARE(layout->count(), 2);
        layout->setPreferences(&prefs);
        QCOMPARE(layout->count(), 2);
        layout->restoreDefaults();
        QCOMPARE(layout->count(), original);
        QCOMPARE(layout->at(0)->key(), "fm");
        // A style-filter click also joins the shared card scheduler.
        DiscoveryServiceTestAccess::occupyCardRequests(service);
        service.toggleTag("tag");
        QCOMPARE(service.selectedTags(), QStringList{"tag"});
        QCOMPARE(service.state(DiscoveryService::Style), int(DiscoveryService::Idle));
        QVERIFY(!DiscoveryServiceTestAccess::hasPending(service));
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void recommendationContextStaysWithEachColdSource()
    {
        QTemporaryDir dir;
        ApiClient api(DeviceIdentity::temporary());
        SessionDatabase database(dir.filePath("recommendations"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        SongCatalogModel first, second;
        for (auto *model : {&first, &second}) {
            model->attachMetadata(&metadata);
            model->setMetadataActive(false);
            model->enableSessionStorage(database);
        }
        auto song = domainSong(1);
        auto facts = song["metadata"].toObject();
        facts["recommendation"] =
            QJsonObject{{"detail", "来源甲的推荐语"},
                        {"curator", QJsonObject{{"name", "甲"}, {"avatar_url", "image://home/1"}}}};
        song["metadata"] = facts;
        first.replaceSongs({song});
        facts["recommendation"] = QJsonObject{{"detail", "来源乙的推荐语"}};
        song["metadata"] = facts;
        second.replaceSongs({song});
        QTRY_VERIFY(first.storageReady() && second.storageReady());
        QTRY_COMPARE(first.data(first.index(0), SongCatalogModel::Recommendation)
                         .toMap()["detail"]
                         .toString(),
                     QString("来源甲的推荐语"));
        QTRY_COMPARE(second.data(second.index(0), SongCatalogModel::Recommendation)
                         .toMap()["detail"]
                         .toString(),
                     QString("来源乙的推荐语"));
        QVERIFY(!SongMetadataService::observationInput(song)["metadata"].toObject().contains(
            "recommendation"));
        QVERIFY(SongCatalogStorageTestAccess::statistics(first).entries <= 256);
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void rankingCatalogGroupsKeepServerOrderAndIntroduction_data()
    {
        QTest::addColumn<bool>("failFirst");
        QTest::addColumn<bool>("topFirst");
        QTest::addColumn<bool>("dark");
        QTest::newRow("catalog-first-light") << false << false << false;
        QTest::newRow("recommendations-first-dark") << false << true << true;
        QTest::newRow("retry-directory") << true << false << false;
    }
    void rankingCatalogGroupsKeepServerOrderAndIntroduction()
    {
        QFETCH(bool, failFirst);
        QFETCH(bool, topFirst);
        QFETCH(bool, dark);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QList<QJsonObject> requests;
        QHash<QString, QList<ApiInterceptDone>> pending;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                const auto operation = request["operation"].toString();
                if (operation == "rank_list" || operation == "rank_top" ||
                    operation == "rank_audio") {
                    requests.append(request);
                    pending[operation].append(std::move(done));
                } else
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                return std::function<void()>{};
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        AccountService account(api);
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Theme
ApplicationWindow {
 color: Theme.main
 id: host
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1100; height: 800
 RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
})",
                          QUrl("qrc:/ranking-complete-catalog.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(router.navigate("ranking"));
        QTRY_COMPARE(pending["rank_list"].size(), 1);
        QTRY_COMPARE(pending["rank_top"].size(), 1);
        QCOMPARE(requests.size(), 2);
        const auto followsBatch = [](QQuickItem *batch, QQuickItem *selector) {
            if (!batch || !selector || !batch->isVisible() || !selector->isVisible())
                return false;
            const auto bounds = selector->mapRectToItem(batch, selector->boundingRect());
            return bounds.left() >= batch->width() && bounds.left() <= batch->width() + 8 &&
                   qAbs(bounds.center().y() - batch->height() / 2) <= .5;
        };
        QQuickItem *ranking = nullptr;
        QTRY_VERIFY((ranking = findVisual(window->contentItem(), "rankingPage")));
        QTRY_VERIFY(followsBatch(findVisual(ranking, "loading-catalogBatch"),
                                 findVisual(ranking, "loading-discoveryChooseRank")));
        const auto deliver = [&](const QString &operation, const QJsonValue &data,
                                 bool failed = false) {
            auto done = pending[operation].takeFirst();
            done({failed ? 1 : 0,
                  (data.isArray() ? QJsonDocument(data.toArray()) : QJsonDocument(data.toObject()))
                      .toJson()});
        };
        if (failFirst) {
            deliver("rank_list", QJsonObject{{"message", "目录请求失败"}}, true);
            QTRY_COMPARE(service.state(DiscoveryService::RankCatalog), DiscoveryService::Error);
            QQuickItem *page = nullptr;
            QTRY_VERIFY((page = findVisual(window->contentItem(), "rankingPage")));
            QTRY_COMPARE(page->property("part").toInt(), int(DiscoveryService::RankCatalog));
            service.retry(DiscoveryService::RankCatalog);
            QTRY_COMPARE(pending["rank_list"].size(), 1);
            QCOMPARE(requests.last()["operation"].toString(), QString("rank_list"));
        }
        QJsonArray catalog;
        const QString description = "酷狗音乐人原创作品官方榜单，以推荐优秀原创作品为目的。";
        for (int i = 1; i <= 56; ++i)
            catalog.append(QJsonObject{{"id", i},
                                       {"title", QString("完整目录榜单 %1").arg(i)},
                                       {"description", description},
                                       {"category", i % 2 + 1},
                                       {"published_at", "2026-11-25 10:10:02"},
                                       {"update_frequency", "每天"}});
        const QJsonArray recommended{catalog[16], catalog[2], catalog[8]};
        deliver(topFirst ? "rank_top" : "rank_list", topFirst ? recommended : catalog);
        QTest::qWait(10);
        QVERIFY(pending["rank_audio"].isEmpty());
        // The first recommendation can be any rank. No city/name/id is pinned.
        deliver(topFirst ? "rank_list" : "rank_top", topFirst ? catalog : recommended);
        QTRY_COMPARE(service.recommendedRanks().size(), 3);
        QCOMPARE(service.recommendedRanks()[0].toMap()["id"].toInt(), 17);
        QCOMPARE(service.recommendedRanks()[1].toMap()["id"].toInt(), 3);
        QCOMPARE(service.recommendedRanks()[2].toMap()["id"].toInt(), 9);
        QTRY_COMPARE(service.ranks().size(), 56);
        QCOMPARE(service.ranks()[0].toMap()["id"].toInt(), 17);
        QCOMPARE(service.ranks()[3].toMap()["id"].toInt(), 1);
        QTRY_COMPARE(pending["rank_audio"].size(), 1);
        QCOMPARE(requests.last()["query"].toObject()["rank_id"].toInt(), 17);
        deliver("rank_audio", QJsonObject{{"songs", QJsonArray{domainSong(17)}}, {"total", 100}});
        QQuickItem *intro = nullptr, *header = nullptr;
        QTRY_VERIFY((intro = findVisual(window->contentItem(), "rankingIntroduction")));
        QTRY_VERIFY((header = findVisual(window->contentItem(), "songDetailHeader")));
        QCOMPARE(header->property("heading").toString(), QString("排行榜"));
        QCOMPARE(header->property("subtitle").toString(), QString());
        QCOMPARE(header->property("description").toString(), QString());
        QCOMPARE(intro->property("text").toString(), description);
        QCOMPARE(intro->property("font").value<QFont>().weight(), QFont::DemiBold);
        QVERIFY(!findVisual(header, "songDetailDescription")->isVisible());
        auto *metadata = findVisual(header, "songDetailSecondaryDetails");
        QVERIFY(metadata);
        QVERIFY(intro->mapToItem(header, QPointF()).y() <
                metadata->mapToItem(header, QPointF()).y());
        QCOMPARE(header->property("expandedHeight").toReal(), 176.);
        QVERIFY(QMetaObject::invokeMethod(intro, "clicked"));
        QPointer<QObject> introDialog;
        QTRY_VERIFY((introDialog = findVisualOwnerObject(window->contentItem(),
                                                         "rankingIntroductionDialog")));
        QTRY_VERIFY(introDialog->property("opened").toBool());
        QCOMPARE(introDialog->property("text").toString(), description);
        QVERIFY(QMetaObject::invokeMethod(introDialog, "close"));
        QTRY_VERIFY(introDialog.isNull());
        auto *choose = findVisual(window->contentItem(), "discoveryChooseRank");
        QVERIFY(choose);
        QTRY_VERIFY(followsBatch(findVisual(header, "catalogBatch"), choose));
        QCOMPARE(choose->property("text").toString(), QStringLiteral("完整目录榜单 17"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          choose->mapToScene(choose->boundingRect().center()).toPoint());
        QPointer<QObject> selector;
        QTRY_VERIFY(
            (selector = findVisualOwnerObject(window->contentItem(), "discoveryRankSelector")));
        QTRY_VERIFY(selector->property("opened").toBool());
        QTRY_VERIFY(choose->property("expanded").toBool());
        auto *filterIndicator = findVisual(choose, "filterIndicator");
        QVERIFY(filterIndicator);
        QTRY_COMPARE(filterIndicator->rotation(), 180.);
        auto *options = findVisual(window->contentItem(), "discoveryRankOptions");
        QVERIFY(options);
        QCOMPARE(selector->property("activeTab").toInt(), 0);
        const auto capture = [&](const QString &phase) {
            const auto output = qEnvironmentVariable("ECHO_RANK_GROUP_ARTIFACTS");
            if (output.isEmpty())
                return;
            QVERIFY(QDir().mkpath(output));
            QImage frame;
            QTRY_VERIFY(!(frame = window->grabWindow()).isNull());
            QVERIFY(frame.save(output + QString("/%1-%2-%3.png")
                                            .arg(dark ? "dark" : "light")
                                            .arg(failFirst ? "retry" : "ready")
                                            .arg(phase)));
        };
        capture("recommended");
        auto *groups = findVisual(window->contentItem(), "discoveryRankGroups");
        QVERIFY(groups);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          groups->mapToScene(groups->boundingRect().center()).toPoint());
        QTRY_VERIFY(groups->property("popupActive").toBool());
        QQuickItem *allGroup = nullptr;
        QTRY_VERIFY((allGroup = findVisual(window->contentItem(), "selectOption-1")));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          allGroup->mapToScene(allGroup->boundingRect().center()).toPoint());
        QTRY_VERIFY(!groups->property("popupActive").toBool());
        QVERIFY(selector->property("opened").toBool());
        QTRY_COMPARE(selector->property("activeTab").toInt(), 1);
        QTRY_VERIFY(options->property("count").toInt() > 1);
        capture("all");
        QVERIFY(options->inherits("QQuickListView"));
        const auto rowCount = options->property("count").toInt();
        QVERIFY(rowCount > 0 && rowCount < service.ranks().size());
        // Variable-width choices are packed into native virtual rows rather than
        // stretching every name into two fixed columns or constructing all 56.
        QVERIFY(countVisual(window->contentItem(), "discoveryRankOption") < 40);
        QVERIFY(QMetaObject::invokeMethod(options, "positionViewAtEnd"));
        QQuickItem *lastRow = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(options, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, lastRow),
                                              Q_ARG(int, rowCount - 1)) &&
                    lastRow);
        QQuickItem *last = nullptr;
        QTRY_VERIFY(([&] {
            QList<QQuickItem *> pendingItems{lastRow};
            while (!pendingItems.isEmpty()) {
                auto *item = pendingItems.takeLast();
                if (item->objectName() == "discoveryRankOption" &&
                    item->property("rankId").toInt() == 56) {
                    last = item;
                    return true;
                }
                pendingItems.append(item->childItems());
            }
            return false;
        })());
        QVERIFY(QMetaObject::invokeMethod(last, "clicked"));
        QTRY_VERIFY(selector.isNull());
        QTRY_VERIFY(!choose->property("expanded").toBool());
        QTRY_COMPARE(filterIndicator->rotation(), 0.);
        QTRY_COMPARE(pending["rank_audio"].size(), 1);
        QCOMPARE(service.selectedRank()["id"].toInt(), 56);
        QCOMPARE(requests.last()["query"].toObject()["rank_id"].toInt(), 56);
        QJsonArray rankRows;
        for (int i = 1; i <= 40; ++i)
            rankRows.append(domainSong(i));
        deliver("rank_audio", QJsonObject{{"songs", rankRows}, {"total", 100}});
        capture("selected");
        // Exercise the actual coordinator, including the collapsed toolbar flow.
        auto *catalogView = findVisual(window->contentItem(), "songCatalogView");
        QVERIFY(catalogView);
        auto *container = catalogView->property("pageContainer").value<QObject *>();
        QVERIFY(container);
        auto *scrollView = container->property("scrollView").value<QObject *>();
        QVERIFY(scrollView);
        // Source delivery precedes ListView's measured extent. Scroll only
        // after the real rows can accommodate it, as a user-visible frame does.
        QTRY_VERIFY(scrollView->property("contentHeight").toReal() >
                    scrollView->property("height").toReal() + 300.);
        QVERIFY(QMetaObject::invokeMethod(container, "scrollTo", Q_ARG(double, 200.)));
        QTRY_VERIFY(header->property("scrollTop").toReal() >= 120.);
        auto *compactFilter = findVisual(window->contentItem(), "catalogRankFilter");
        QTRY_VERIFY(compactFilter && compactFilter->isVisible());
        QCOMPARE(compactFilter, choose);
        QTRY_VERIFY(followsBatch(findVisual(header, "catalogBatchCollapsed"), compactFilter));
        QCOMPARE(compactFilter->property("text").toString(), QStringLiteral("榜单"));
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            compactFilter->mapToScene(compactFilter->boundingRect().center()).toPoint());
        QTRY_VERIFY(
            (selector = findVisualOwnerObject(window->contentItem(), "discoveryRankSelector")));
        QTRY_VERIFY(selector->property("opened").toBool());
        QTRY_VERIFY(compactFilter->property("expanded").toBool());
        QVERIFY(QMetaObject::invokeMethod(selector, "close"));
        QTRY_VERIFY(selector.isNull());
        QTRY_VERIFY(!compactFilter->property("expanded").toBool());
        QTest::mouseMove(window, {12, 12});
        auto *filterBackground = compactFilter->property("background").value<QQuickItem *>();
        QVERIFY(filterBackground);
        QTRY_VERIFY(!filterBackground->isVisible());
        capture("collapsed");
        QVERIFY(QMetaObject::invokeMethod(container, "scrollTo", Q_ARG(double, 0.)));
        QTRY_VERIFY(followsBatch(findVisual(header, "catalogBatch"), choose));
        QTRY_COMPARE(choose->property("text").toString(), QStringLiteral("完整目录榜单 56"));
        QTRY_VERIFY(filterBackground->isVisible());
        capture("expanded");

        int directories = 0, recommendations = 0;
        for (const auto &request : requests) {
            directories += request["operation"] == "rank_list";
            recommendations += request["operation"] == "rank_top";
        }
        QCOMPARE(directories, failFirst ? 2 : 1);
        QCOMPARE(recommendations, 1);
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void rankingDirectoryFallbackAndRecommendationRefreshKeepSelection()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        AccountService account(api);
        DiscoveryService service(api, playback, account);
        service.setPage("ranking", "ranking-fallback", false);
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::RankTop, 101);
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::RankCatalog, 102);
        const QJsonArray catalog{
            QJsonObject{{"id", 1}, {"title", "榜一"}}, QJsonObject{{"id", 2}, {"title", "榜二"}},
            QJsonObject{{"id", 3}, {"title", "榜三"}, {"published_at", "2026-11-25"}}};
        DiscoveryServiceTestAccess::complete(service, DiscoveryService::RankCatalog, catalog, 102);
        QVERIFY(service.ranks().isEmpty());
        DiscoveryServiceTestAccess::fail(service, DiscoveryService::RankTop, 101);
        QCOMPARE(service.ranks().size(), 3);
        QVERIFY(service.recommendedRanks().isEmpty());
        QCOMPARE(service.selectedRank()["id"].toInt(), 1);
        const QJsonObject third{{"id", 3}, {"title", "榜三"}};
        const QJsonObject second{{"id", 2}, {"title", "榜二"}};
        DiscoveryServiceTestAccess::complete(service, DiscoveryService::RankTop,
                                             QJsonArray{third, second, third}, 103);
        QCOMPARE(service.ranks().size(), 3);
        QCOMPARE(service.recommendedRanks().size(), 2);
        QCOMPARE(service.recommendedRanks()[0].toMap()["id"].toInt(), 3);
        QCOMPARE(service.recommendedRanks()[0].toMap()["published_at"].toString(),
                 QString("2026-11-25"));
        QCOMPARE(service.ranks()[2].toMap()["id"].toInt(), 1);
        QCOMPARE(service.selectedRank()["id"].toInt(), 1);
        DiscoveryServiceTestAccess::complete(service, DiscoveryService::RankTop,
                                             QJsonArray{second, third}, 104);
        QCOMPARE(service.recommendedRanks()[0].toMap()["id"].toInt(), 2);
        QCOMPARE(service.selectedRank()["id"].toInt(), 1);
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }

    void recommendationFeedsPageDeduplicateRetryAndCancel_data()
    {
        QTest::addColumn<int>("cardId");
        QTest::newRow("style") << 3103;
    }
    void recommendationFeedsPageDeduplicateRetryAndCancel()
    {
        QFETCH(int, cardId);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QList<QJsonObject> requests;
        QList<ApiInterceptDone> replies;
        auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] != "discovery_card_single") {
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                    return std::function<void()>{};
                }
                requests.append(request);
                replies.append(std::move(done));
                return std::function<void()>{};
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        AccountService account(api);
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
ApplicationWindow {
 id: feedWindow
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1200; height: 700
 RouteHost { anchors.fill: parent; router: feedWindow.router; settings: feedWindow.settings }
})",
                          QUrl("qrc:/recommendation-feed-scroll.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVariantMap query;
        if (cardId == 3103)
            query = {{"tag", "9"}, {"label", "摇滚"}, {"group", "0"}};
        QVERIFY(router.navigate("recommendation-detail", query, QString::number(cardId)));
        auto *feed = service.recommendationFeed(router.current());
        QVERIFY(feed);
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(requests.last()["query"].toObject()["card_id"].toInt(), cardId);
        auto deliver = [&](QJsonArray songs, bool failure = false) {
            auto reply = replies.takeFirst();
            reply({failure ? 1 : 0,
                   QJsonDocument(failure ? QJsonObject{{"message", "server test failure"}}
                                         : QJsonObject{{"songs", songs}})
                       .toJson()});
        };
        QJsonArray first;
        for (int i = 1; i <= 30; ++i)
            first.append(domainSong(i));
        deliver(first);
        QTRY_COMPARE(feed->collection()->totalCount(), 30);
        QTRY_VERIFY(feed->collection()->storageReady());
        feed->collection()->toggleSelected("1");
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = findVisual(window->contentItem(), "discoverySongs")));
        QCOMPARE(list->property("model").value<SongCatalogModel *>(), feed->collection());
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
        QTRY_COMPARE(replies.size(), 1); // The production near-tail hook, not a direct model call.
        feed->loadMore();                // An overlapping request is coalesced.
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtBeginning"));
        deliver({domainSong(30), domainSong(31), domainSong(31)});
        QTRY_COMPARE(feed->collection()->totalCount(), 31);
        QTRY_VERIFY(feed->collection()->storageReady());
        QCOMPARE(feed->collection()->selectedIds(), QStringList{"1"});
        feed->loadMore();
        QTRY_COMPARE(replies.size(), 1);
        deliver({}, true);
        QTRY_VERIFY(!feed->errorMessage().isEmpty());
        QCOMPARE(feed->collection()->totalCount(), 31);
        const auto before = requests.size();
        feed->loadMore();
        QTest::qWait(30);
        QCOMPARE(requests.size(), before);
        feed->retry();
        QTRY_COMPARE(replies.size(), 1);
        deliver({domainSong(32)});
        QTRY_COMPARE(feed->collection()->totalCount(), 32);
        QTRY_VERIFY(feed->collection()->storageReady());
        feed->loadMore();
        QTRY_COMPARE(replies.size(), 1);
        router.setPresentationActive(false);
        auto stale = replies.takeFirst();
        stale({0, QJsonDocument(QJsonObject{{"songs", QJsonArray{domainSong(33)}}}).toJson()});
        QTest::qWait(30);
        QCOMPARE(feed->collection()->totalCount(), 32);
        router.setPresentationActive(true);
        QCOMPARE(service.recommendationFeed(router.current()), feed);
        feed->collection()->setQuery("not in the loaded recommendation batch");
        QTRY_COMPARE(feed->collection()->count(), 0);
        const auto filteredRequests = requests.size();
        QTest::qWait(50);
        QCOMPARE(requests.size(), filteredRequests);
        feed->collection()->setQuery("");
        QTRY_COMPARE(feed->collection()->count(), 32);
        feed->loadMore();
        QTRY_COMPARE(replies.size(), 1);
        deliver({domainSong(32)});
        QTRY_VERIFY(!feed->hasMore());
        QCOMPARE(feed->collection()->totalCount(), 32);
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void recommendationHomepagePlaybackContinuesWithoutDetail_data()
    {
        QTest::addColumn<int>("cardId");
        QTest::newRow("style") << 3103;
    }
    void recommendationHomepagePlaybackContinuesWithoutDetail()
    {
        QFETCH(int, cardId);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        prefs.setValue("playback/autoNext", false);
        ApiClient api(DeviceIdentity::temporary());
        QList<ApiInterceptDone> replies;
        auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] == "discovery_card_single")
                    replies.append(std::move(done));
                else
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                return std::function<void()>{};
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback); // Domain queue transitions, no audio source.
        AccountService account(api);
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        DiscoveryService service(api, playback, account);
        service.setPage("home", "stream-play", true);
        auto *preview = service.recommendationCard(QString::number(cardId));
        QJsonArray six;
        for (int i = 1; i <= 6; ++i)
            six.append(domainSong(i));
        preview->accept({{"songs", six}});
        QTRY_VERIFY(preview->collection()->storageReady());
        const auto tag = cardId == 3103 ? QString("9") : QString();
        const auto key = service.feedQueueKey(cardId, tag);
        service.playFeed(cardId, tag, "Test recommendation", "", 0, 6, 2);
        QTRY_COMPARE(playback.sourceKey(), key);
        QTRY_COMPARE(playback.trackId(), QString("3"));
        QCOMPARE(playback.queue()->rowCount(), 6);
        auto *feed = DiscoveryServiceTestAccess::stream(service, key);
        QVERIFY(feed);
        playback.playIndex(3); // Two tracks remain: prefetch without opening a detail page.
        QTRY_COMPARE(replies.size(), 1);
        QJsonArray next;
        for (int i = 7; i <= 36; ++i)
            next.append(domainSong(i));
        replies.takeFirst()({0, QJsonDocument(QJsonObject{{"songs", next}}).toJson()});
        QTRY_COMPARE(playback.queue()->rowCount(), 36);
        QTRY_COMPARE(feed->collection()->totalCount(), 36);
        QCOMPARE(preview->collection()->totalCount(), 6);
        QTRY_VERIFY(feed->collection()->storageReady());
        playback.playIndex(33);
        QTRY_COMPARE(replies.size(), 1);
        const auto ordinary = PlaybackTrack::fromDomain(domainSong(99));
        playback.playTracks({ordinary}, 0, "Other", "queue:ordinary");
        auto stale = replies.takeFirst();
        stale({0, QJsonDocument(QJsonObject{{"songs", QJsonArray{domainSong(37)}}}).toJson()});
        QTest::qWait(30);
        QCOMPARE(playback.sourceKey(), QString("queue:ordinary"));
        QCOMPARE(playback.queue()->rowCount(), 1);
        QCOMPARE(feed->collection()->totalCount(), 36);
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void recommendationGroupRangesBorrowFullColdResources()
    {
        QTemporaryDir dir;
        ApiClient api(DeviceIdentity::temporary());
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        SongCatalogModel source, range;
        for (auto *model : {&source, &range}) {
            model->attachMetadata(&metadata);
            model->setMetadataActive(false);
            model->enableSessionStorage(database);
        }
        QJsonArray songs;
        for (int i = 1; i <= 18; ++i)
            songs.append(domainSong(i));
        source.replaceSongs(songs);
        QTRY_VERIFY(source.storageReady());
        range.replaceSourceRange(source, 6, 6);
        QObject observer;
        connect(&source, &SongCatalogModel::storageReadyChanged, &observer, [&] {
            if (source.storageReady())
                range.replaceSourceRange(source, 6, 6);
        });
        const auto accepted = readCatalogTracks(&range);
        QCOMPARE(accepted.size(), 6);
        QTRY_VERIFY(source.storageReady() && range.storageReady());
        const auto cold = readCatalogTracks(&range);
        QCOMPARE(cold.size(), 6);
        for (int i = 0; i < 6; ++i) {
            QCOMPARE(cold[i].id, QString::number(7 + i));
            QCOMPARE(cold[i].toCatalog(), accepted[i].toCatalog());
            QCOMPARE(cold[i].toCatalog()["metadata"].toObject()["resources"],
                     songs[i + 6].toObject()["metadata"].toObject()["resources"]);
        }
        range.toggleSelected("8");
        range.setQuery("Song");
        QTRY_COMPARE(range.count(), 6);
        range.replaceSourceRange(source, 6, 6);
        QCOMPARE(range.selectedIds(), QStringList{"8"});
        QCOMPARE(source.selectedCount(), 0);
        // Range entries lease the original records after the source retires.
        disconnect(&source, nullptr, &observer, nullptr);
        source.clear();
        const auto leased = readCatalogTracks(&range);
        QCOMPARE(leased.size(), 6);
        QCOMPARE(leased.first().toCatalog(), cold.first().toCatalog());
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void recommendationGroupPlayUsesOnlyItsColdRange()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        RecommendationCard card("3103", "曲风盲盒", playback);
        QJsonArray songs, groups;
        for (int i = 1; i <= 18; ++i) {
            auto song = domainSong(i);
            // Exercise queue publication without contacting a live music API.
            song["local_path"] = dir.filePath(QString("missing-%1.wav").arg(i));
            songs.append(song);
        }
        for (int i = 0; i < 3; ++i)
            groups.append(QJsonObject{{"title", "曲风 " + QString::number(i)},
                                      {"start_index", i * 6},
                                      {"song_count", 6}});
        card.accept({{"songs", songs}, {"groups", groups}});
        QTRY_VERIFY(card.collection()->storageReady());
        QTRY_VERIFY(DiscoveryServiceTestAccess::itemPersisted(*card.groups()));
        card.playGroup(1);
        QTRY_COMPARE(playback.sourceKey(), card.groupQueueKey(1));
        playback.stop();
        QCOMPARE(card.preparingGroup(), -1);
        QCOMPARE(playback.queue()->rowCount(), 6);
        for (int i = 0; i < 6; ++i)
            QCOMPARE(playback.queue()->at(i)->id, QString::number(i + 7));
        // A different style can occupy the same position after a refresh.
        auto refreshed = groups[1].toObject();
        refreshed["title"] = "新曲风";
        refreshed["start_index"] = 12;
        groups[1] = refreshed;
        card.accept({{"songs", songs}, {"groups", groups}});
        QTRY_VERIFY(card.collection()->storageReady());
        QTRY_VERIFY(DiscoveryServiceTestAccess::itemPersisted(*card.groups()));
        card.playGroup(1);
        QTRY_COMPARE(playback.queueTitle(), QString("新曲风"));
        playback.stop();
        QCOMPARE(playback.queue()->rowCount(), 6);
        QCOMPARE(playback.queue()->at(0)->id, QString("13"));
        card.playGroup(2);
        card.clear(); // Reset cancels an accepted, still-cold group metadata read.
        QCOMPARE(card.preparingGroup(), -1);
        QTest::qWait(100);
        QCOMPARE(playback.sourceKey(), card.groupQueueKey(1));
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        api.shutdown();
    }
    void recommendationContentLayoutsUseCanonicalModels_data()
    {
        QTest::addColumn<int>("viewWidth");
        QTest::newRow("wide") << 1560;
        QTest::newRow("narrow") << 960;
    }
    void recommendationContentLayoutsUseCanonicalModels()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive content layout regression");
        QFETCH(int, viewWidth);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        DiscoveryService service(api, playback, account);
        service.setPage("home", "content-layout", false);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        theme.setFloatingFrosted(false);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        EchoPageStateStore state;
        QJsonArray songs;
        for (int i = 1; i <= 30; ++i) {
            auto song = domainSong(i, i % 2 ? "Good Time" : "听见新的故事");
            song["cover_url"] = QString("image://home/%1").arg(i);
            auto facts = song["metadata"].toObject();
            facts["recommendation"] =
                QJsonObject{{"detail", i % 2 ? "音乐把今天变得不一样，分享这一刻的心动。"
                                             : "留给自己的一首歌，慢慢听。"},
                            {"curator", QJsonObject{{"name", "推荐人" + QString::number(i)},
                                                    {"avatar_url", "image://home/2"}}},
                            {"artwork_url", QString("image://home/%1").arg(i)}};
            song["metadata"] = facts;
            songs.append(song);
        }
        QJsonArray groups;
        for (const auto &name : {"摇滚", "电子", "欧美"})
            groups.append(QJsonObject{
                {"title", name},
                {"description", "只有音乐才是解药"},
                {"cover_url", "image://home/3"},
                {"color", "#478C96"},
                {"preview",
                 QJsonArray{
                     QJsonObject{{"id", "1"}, {"title", "Good Time"}, {"artist", "Owl City"}},
                     QJsonObject{{"id", "2"}, {"title", "听见新的故事"}, {"artist", "推荐歌手"}},
                     QJsonObject{{"id", "3"}, {"title", "Memories"}, {"artist", "Maroon 5"}}}}});
        for (int i = 3; i < 12; ++i) {
            auto group = groups[0].toObject();
            group["title"] = QString("主题 %1").arg(i + 1);
            groups.append(group);
        }
        for (int i = 0; i < groups.size(); ++i) {
            auto group = groups[i].toObject();
            group["id"] = i + 1;
            group["cover_url"] = QString("image://home/theme-%1").arg(i);
            group["start_index"] = (i % 5) * 6;
            group["song_count"] = 6;
            groups[i] = group;
        }
        for (const auto &key : {"3006", "3004", "3102", "3103"}) {
            auto contentSongs = songs;
            if (QString::fromLatin1(key) == "3006") {
                auto song = contentSongs[1].toObject();
                auto facts = song["metadata"].toObject();
                auto recommendation = facts["recommendation"].toObject();
                recommendation["detail"] = "《自困人海》---1\n执笔：小耀\n先导：……";
                recommendation["curator"] = QJsonObject{{"name", "推荐人\n第二行"}};
                facts["recommendation"] = recommendation;
                song["metadata"] = facts;
                contentSongs[1] = song;
            }
            service.recommendationCard(key)->accept(
                {{"songs", contentSongs},
                 {"groups", QString::fromLatin1(key) == "3102"   ? QJsonArray{groups[0]}
                            : QString::fromLatin1(key) == "3103" ? groups
                                                                 : QJsonArray{}}});
        }
        QQmlEngine engine;
        theme.attachToEngine(engine);
        auto *images = new ArtistImageRequests;
        engine.addImageProvider("home", images);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &m : messages)
                warnings.append(m.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Discovery
import EchoMusic.Shell
import EchoMusic.Theme
ApplicationWindow {
 id: host
 required property DiscoveryService service
 required property RouteController router
 required property var stateStore
 property bool showPanels: true
 visible: true; width: 1440; height: 840; color: Theme.main
 Item {
  anchors.fill: parent
  EchoPageState.scope: host.stateStore
  GridLayout {
   anchors.fill: parent; anchors.margins: 40; columns: 2; rowSpacing: 20; columnSpacing: 80
   Repeater {
    model: ["3006", "3004", "3102", "3103"]
    RecommendationPanel {
     required property string modelData
     Layout.fillWidth: true; Layout.fillHeight: true
     Layout.minimumWidth: 0; Layout.minimumHeight: 0
     card: host.service.recommendationCard(modelData)
     service: host.service; router: host.router; resourceActive: host.showPanels
    }
   }
  }
 }
})",
                          QUrl("qrc:/recommendation-content-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"service", QVariant::fromValue(&service)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"stateStore", QVariant::fromValue(&state)},
                                                   {"width", viewWidth}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        QPointer<QQuickItem> features;
        QTRY_VERIFY(
            (features = findVisual(window->contentItem(), "recommendationFeatureCarousel-3006")));
        QCOMPARE(features->property("model").value<SongCatalogModel *>(),
                 service.recommendationCard("3006")->previewCollection());
        QCOMPARE(features->x(), 0.);
        QCOMPARE(features->width(), features->parentItem()->width());
        QQuickItem *vipSleeve = nullptr, *vipCaption = nullptr, *vipArtwork = nullptr;
        QTRY_VERIFY((vipSleeve = findVisual(features, "recommendationVipSleeve")));
        QTRY_VERIFY((vipCaption = findVisual(features, "recommendationVipCaption")));
        QTRY_VERIFY((vipArtwork = findVisual(features, "recommendationVipArtwork")));
        QTRY_VERIFY(vipArtwork->height() > 120);
        QCOMPARE(vipArtwork->width(), vipArtwork->height());
        QVERIFY(vipCaption->mapToScene(QPointF()).y() >=
                vipSleeve->mapToScene(QPointF(0, vipSleeve->height())).y() + 7);
        auto *vipTitle = findVisual(features, "recommendationVipTitle");
        auto *vipArtist = findVisual(features, "recommendationVipArtist");
        QVERIFY(vipTitle && vipArtist);
        QVERIFY(vipTitle->mapToScene(QPointF()).y() < vipArtist->mapToScene(QPointF()).y());
        QVERIFY(vipArtist->mapToScene(QPointF(0, vipArtist->height())).y() <
                vipArtwork->mapToScene(QPointF()).y());
        QTRY_VERIFY(!findVisual(features, "recommendationVipReason")
                         ->property("text")
                         .toString()
                         .isEmpty());
        QQuickItem *secondVip = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(features, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, secondVip),
                                              Q_ARG(int, 1)) &&
                    secondVip);
        QQuickItem *secondSleeve = nullptr, *secondArtwork = nullptr, *secondCaption = nullptr;
        QTRY_VERIFY((secondSleeve = findVisual(secondVip, "recommendationVipSleeve")));
        QTRY_VERIFY((secondArtwork = findVisual(secondVip, "recommendationVipArtwork")));
        QTRY_VERIFY((secondCaption = findVisual(secondVip, "recommendationVipCaption")));
        // A real upstream paragraph must not steal height from its artwork.
        QTRY_COMPARE(secondSleeve->size(), vipSleeve->size());
        QTRY_COMPARE(secondArtwork->size(), vipArtwork->size());
        QCOMPARE(secondCaption->height(), vipCaption->height());
        QVERIFY(std::abs(secondArtwork->mapToItem(features, QPointF()).y() -
                         vipArtwork->mapToItem(features, QPointF()).y()) < .5);
        QVERIFY(std::abs(secondCaption->mapToItem(features, QPointF()).y() -
                         vipCaption->mapToItem(features, QPointF()).y()) < .5);
        auto *secondReason = findVisual(secondVip, "recommendationVipReason");
        QVERIFY(secondReason);
        QVERIFY(!secondReason->property("text").toString().contains('\n'));
        QVERIFY(secondReason->property("text").toString().contains("执笔"));
        auto *surface = findVisual(features, "recommendationVipSurface");
        QVERIFY(surface);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QCoreApplication::processEvents();
            const auto background = theme.main();
            const auto fill = surface->property("color").value<QColor>();
            const int difference = std::max({std::abs(fill.red() - background.red()),
                                             std::abs(fill.green() - background.green()),
                                             std::abs(fill.blue() - background.blue())});
            QVERIFY2(difference >= 12,
                     qPrintable(QString("VIP surface blends into page: %1").arg(difference)));
        }
        theme.setMode(ThemeStore::Light);
        auto *stories = findVisual(window->contentItem(), "recommendationFeatureCarousel-3004");
        auto *themes = findVisual(window->contentItem(), "recommendationGroupCarousel-3103");
        QTRY_VERIFY(stories && themes);
        auto *storyArtist = findVisual(stories, "recommendationFeatureArtist");
        auto *storyReason = findVisual(stories, "recommendationFeatureReason");
        QTRY_VERIFY(storyArtist && storyReason);
        QTRY_VERIFY(storyReason->mapToScene(QPointF()).y() >
                    storyArtist->mapToScene(QPointF(0, storyArtist->height())).y() + 12);
        for (auto *view : {stories, themes}) {
            QCOMPARE(view->property("compositionColumns").toInt(), viewWidth > 1000 ? 2 : 1);
            QQuickItem *second = nullptr;
            if (viewWidth > 1000) {
                QTRY_VERIFY(QMetaObject::invokeMethod(view, "itemAtIndex",
                                                      Q_RETURN_ARG(QQuickItem *, second),
                                                      Q_ARG(int, 1)) &&
                            second);
                QTRY_VERIFY(second->mapToItem(view, QPointF()).x() < view->width());
            }
        }
        const auto neighborIndex = themes->property("compositionColumns").toInt();
        auto *groupSource = service.recommendationCard("3103")->groups();
        QTRY_VERIFY(DiscoveryServiceTestAccess::itemCached(*groupSource, neighborIndex));
        QVERIFY(!DiscoveryServiceTestAccess::itemCached(*groupSource, 11));
        QTRY_VERIFY(images->requested().contains(QString("theme-%1").arg(neighborIndex)));
        QVERIFY(!images->requested().contains("theme-11"));
        QQuickItem *neighbor = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(themes, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, neighbor),
                                              Q_ARG(int, neighborIndex)) &&
                    neighbor);
        auto *groupArtwork = findVisual(neighbor, "recommendationGroupArtwork");
        auto *groupInformation = findVisual(neighbor, "recommendationGroupInformation");
        QVERIFY(groupArtwork && groupInformation);
        QTRY_COMPARE(groupArtwork->property("status").toInt(), 1);
        QTRY_VERIFY(std::abs(groupArtwork->height() - groupInformation->height()) < 1);
        auto *group = findVisual(neighbor, "recommendationGroupCard");
        QVERIFY(group);
        QVERIFY(!group->contains(groupArtwork->mapToItem(group, QPointF(1, 1))));
        QVERIFY(
            group->contains(groupArtwork->mapToItem(group, groupArtwork->boundingRect().center())));
        QVERIFY(group->contains(
            groupInformation->mapToItem(group, groupInformation->boundingRect().center())));
        QCOMPARE(groupArtwork->y(), groupInformation->y());
        QVERIFY(countVisual(window->contentItem(), "recommendationGroupCard") <= 8);
        auto *groupPanel = findVisual(window->contentItem(), "recommendationPanel-3103");
        QVERIFY(groupPanel);
        QVERIFY(!findVisual(groupPanel, "recommendationViewAll"));
        QVERIFY(!findVisual(groupPanel, "recommendationPlayAll"));
        auto *singlePanel = findVisual(window->contentItem(), "recommendationPanel-3102");
        QVERIFY(singlePanel);
        QQuickItem *singleMore = nullptr;
        QTRY_VERIFY((singleMore = findVisual(singlePanel, "recommendationViewAll")) &&
                    singleMore->isEnabled());
        // Probe each real recommendation shape, not only a standalone button.
        auto *themeMore = findVisual(groupPanel, "recommendationGroupMore-3103-0");
        auto *vipMore = findVisual(findVisual(window->contentItem(), "recommendationPanel-3006"),
                                   "recommendationViewAll");
        auto *storyMore = findVisual(findVisual(window->contentItem(), "recommendationPanel-3004"),
                                     "recommendationViewAll");
        QVERIFY(themeMore && vipMore && storyMore);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (auto *more : {singleMore, themeMore, vipMore, storyMore}) {
                QTest::mouseMove(window, QPoint(4, 4));
                QTRY_VERIFY(!more->property("hovered").toBool());
                auto *content = more->property("contentItem").value<QQuickItem *>();
                QVERIFY(content);
                const auto normal = content->property("color").value<QColor>();
                QTest::mouseMove(window, more->mapToScene(more->boundingRect().center()).toPoint());
                QTRY_VERIFY_WITH_TIMEOUT(more->property("hovered").toBool(), 1000);
                const auto hover = content->property("color").value<QColor>();
                QVERIFY2(hover != normal, qPrintable(more->objectName() + " " + normal.name() +
                                                     " -> " + hover.name()));
                auto *background = more->property("background").value<QQuickItem *>();
                QVERIFY(background && !background->isVisible());
                QCOMPARE(more->scale(), 1.);
            }
        }
        theme.setMode(ThemeStore::Light);
        auto *singleLocalMore = findVisual(singlePanel, "recommendationGroupMore-3102-0");
        QVERIFY(singleLocalMore && !singleLocalMore->isVisible());
        auto *singleHeading = findVisual(singlePanel, "recommendationHeading-3102");
        QVERIFY(singleHeading);
        const auto singleMoreBounds = singleMore->mapRectToScene(singleMore->boundingRect());
        const auto singleTitleBounds = singleHeading->mapRectToScene(singleHeading->boundingRect());
        QVERIFY(singleMoreBounds.top() < singleTitleBounds.bottom());
        QVERIFY(singleMoreBounds.bottom() > singleTitleBounds.top());
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            singleMore->mapToScene(QPointF(singleMore->width() / 2, singleMore->height() / 2))
                .toPoint());
        QTRY_COMPARE(router.current()->resourceId(), QString("3102"));
        QCOMPARE(router.current()->query().value("group"), QString("0"));
        auto *groupMore = findVisual(groupPanel, "recommendationGroupMore-3103-0");
        auto *groupPlay = findVisual(groupPanel, "recommendationGroupPlay-3103-0");
        QVERIFY(groupMore && groupPlay);
        QTest::mouseMove(window, QPoint(4, 4));
        QTRY_VERIFY(!groupPlay->isVisible());
        QTest::mouseMove(window, groupPlay->mapToScene(QPointF(20, 20)).toPoint());
        QTRY_VERIFY(groupPlay->isVisible());
        auto *firstGroupArtwork = findVisual(groupPanel, "recommendationGroupArtwork");
        QVERIFY(firstGroupArtwork);
        const auto playCenter = groupPlay->mapToScene(QPointF(20, 20));
        const auto coverCenter = firstGroupArtwork->mapToScene(
            QPointF(firstGroupArtwork->width() / 2, firstGroupArtwork->height() / 2));
        QVERIFY(std::hypot(playCenter.x() - coverCenter.x(), playCenter.y() - coverCenter.y()) <
                .5);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            groupMore->mapToScene(QPointF(groupMore->width() / 2, groupMore->height() / 2))
                .toPoint());
        QVERIFY(router.current());
        QCOMPARE(router.current()->resourceId(), QString("3103"));
        QCOMPARE(router.current()->query().value("group").toInt(), 0);
        theme.setMotionEnabled(true);
        auto *groupNext = findVisual(window->contentItem(), "recommendationCarouselNext-3103");
        QVERIFY(groupNext);
        // The native section hover bridges the 8px gutter without an oversized
        // hover surface overlapping this or the neighboring section's buttons.
        const auto gutter =
            themes->mapToScene(QPointF(themes->width() + 4, themes->height() / 2)).toPoint();
        QTest::mouseMove(window, themes->mapToScene(themes->boundingRect().center()).toPoint());
        QTRY_VERIFY(groupNext->isVisible());
        QTest::mouseMove(window, gutter);
        QTRY_VERIFY(groupNext->isVisible());
        QTest::mouseMove(
            window, groupNext->mapToScene(QPointF(groupNext->width() / 2, groupNext->height() / 2))
                        .toPoint());
        QTRY_VERIFY(groupNext->isVisible());
        Test::FrameSpy firstGroupFrame(window);
        QElapsedTimer firstGroupSlide;
        firstGroupSlide.start();
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            groupNext->mapToScene(QPointF(groupNext->width() / 2, groupNext->height() / 2))
                .toPoint());
        QVERIFY(firstGroupFrame.wait(1000));
        qInfo() << "first prepared group slide to observed frame us"
                << firstGroupSlide.nsecsElapsed() / 1000 << "group hot entries"
                << DiscoveryServiceTestAccess::itemStatistics(*groupSource).entries;
        QTRY_COMPARE(themes->property("currentIndex").toInt(), 1);
        auto *groupSlide =
            findVisualOwnerObject(window->contentItem(), "recommendationCarouselSlide-3103");
        QVERIFY(groupSlide);
        QTRY_VERIFY(!groupSlide->property("running").toBool());
        theme.setMotionEnabled(false);
        QVERIFY(QMetaObject::invokeMethod(themes, "step", Q_ARG(int, -1)));
        QCOMPARE(themes->property("currentIndex").toInt(), 0);
        QVERIFY(!DiscoveryServiceTestAccess::itemCached(*groupSource, 11));
        auto *favorite = findVisual(window->contentItem(), "recommendationSongFavorite");
        QVERIFY(favorite);
        QCOMPARE(favorite->size(), QSizeF(32, 32));
        QCOMPARE(favorite->property("padding").toReal(), 5.);
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationFeatureReason") &&
                    !findVisual(window->contentItem(), "recommendationFeatureReason")
                         ->property("text")
                         .toString()
                         .isEmpty());
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationGroupCarousel-3103"));
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationGroupDescription") &&
                    !findVisual(window->contentItem(), "recommendationGroupDescription")
                         ->property("text")
                         .toString()
                         .isEmpty());
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationGroupSong") &&
                    !findVisual(window->contentItem(), "recommendationGroupSong")
                         ->property("text")
                         .toString()
                         .isEmpty());
        QVERIFY(countVisual(window->contentItem(), "homeSongCard") <= 16);
        auto *next = findVisual(window->contentItem(), "recommendationCarouselNext-3006");
        QVERIFY(next);
        auto *previous = findVisual(window->contentItem(), "recommendationCarouselPrevious-3006");
        QVERIFY(previous);
        QTest::mouseMove(window, QPoint(4, 4));
        QTRY_VERIFY(!next->isVisible() && !previous->isVisible());
        auto *play = findVisual(features, "recommendationFeaturePlay");
        QVERIFY(play);
        QTRY_VERIFY(!play->isVisible());
        auto *vipItem = findVisual(features, "recommendationVipSong");
        QVERIFY(vipItem);
        QVERIFY(!vipItem->contains(vipSleeve->mapToItem(vipItem, QPointF(1, 1))));
        QVERIFY(
            vipItem->contains(vipCaption->mapToItem(vipItem, vipCaption->boundingRect().center())));
        QTest::mouseMove(window, vipSleeve->mapToScene(QPointF(1, 1)).toPoint());
        QVERIFY(!play->isVisible());
        vipItem->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(play->isVisible());
        vipItem->setFocus(false);
        features->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(!play->isVisible());
        QTest::mouseMove(
            window, play->mapToScene(QPointF(play->width() / 2, play->height() / 2)).toPoint());
        QTRY_VERIFY(play->isVisible());
        QTest::mouseMove(window, QPoint(4, 4));
        QTRY_VERIFY(!play->isVisible());
        QTest::mouseMove(
            window,
            features->mapToScene(QPointF(features->width() / 2, features->height() / 2)).toPoint());
        QTRY_VERIFY(next->isVisible());
        QVERIFY(!previous->isVisible());
        QCOMPARE(next->size(), QSizeF(40, 48));
        QCOMPARE(next->property("padding").toReal(), 6.);
        QCOMPARE(next->property("topPadding").toReal(), 10.);
        QCOMPARE(next->parentItem(), features->parentItem());
        QCOMPARE(next->mapToItem(features, QPointF()).x(), features->width() + 8);
        // Native centered anchors round an odd-height viewport to a logical
        // pixel; retain that snapping rather than shifting the product arrow.
        QVERIFY(std::abs(next->mapToItem(features, QPointF(0, next->height() / 2)).y() -
                         features->height() / 2) <= .5);
        QVERIFY(!next->property("background").value<QQuickItem *>());
        QTest::mouseMove(
            window, next->mapToScene(QPointF(next->width() / 2, next->height() / 2)).toPoint());
        QTRY_VERIFY(next->isVisible() && next->property("hovered").toBool());
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            next->mapToScene(QPointF(next->width() / 2, next->height() / 2)).toPoint());
        QTRY_COMPARE(features->property("currentIndex").toInt(), 1);
        QTRY_VERIFY(previous->isVisible());
        QCOMPARE(previous->mapToItem(features, QPointF(previous->width(), 0)).x(), -8.);
        QVERIFY(!previous->property("background").value<QQuickItem *>());
        QTest::mouseMove(window, QPoint(4, 4));
        QTRY_VERIFY(!next->isVisible() && !previous->isVisible());
        QVERIFY(countVisual(window->contentItem(), "homeSongCard") <= 16);
        QCOMPARE(state.load("recommendation-preview-3006")["index"].toInt(), 1);
        features->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_VERIFY(next->isVisible() && previous->isVisible());
        QTRY_COMPARE(features->property("currentIndex").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(features->property("currentIndex").toInt(), 1);
        QTRY_VERIFY(features->property("contentX").toReal() > 0);
        const auto previewPosition = features->property("contentX").toReal();
        root->setProperty("showPanels", false);
        QTRY_VERIFY(features.isNull());
        root->setProperty("showPanels", true);
        QTRY_VERIFY(
            (features = findVisual(window->contentItem(), "recommendationFeatureCarousel-3006")));
        QTRY_COMPARE(features->property("currentIndex").toInt(), 1);
        QTRY_COMPARE(features->property("contentX").toReal(), previewPosition);
        theme.setMotionEnabled(true);
        QPointer<QObject> slide =
            findVisualOwnerObject(window->contentItem(), "recommendationCarouselSlide-3006");
        QVERIFY(slide);
        const auto before = window->grabWindow();
        const auto start = features->property("contentX").toReal();
        Test::FrameSpy movingFrames(window);
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, 1)));
        QTRY_VERIFY(slide->property("running").toBool());
        QTRY_VERIFY(features->property("contentX").toReal() > start &&
                    features->property("contentX").toReal() < slide->property("to").toReal());
        QTRY_VERIFY(!movingFrames.isEmpty());
        const auto middle = window->grabWindow();
        QVERIFY(middle != before);
        QVERIFY(countVisual(window->contentItem(), "homeSongCard") <= 16);
        QTRY_VERIFY(!slide->property("running").toBool());
        QCOMPARE(features->property("contentX").toReal(), slide->property("to").toReal());
        Test::FrameSpy finalMotionFrame(window);
        window->update();
        QTRY_VERIFY(!finalMotionFrame.isEmpty());
        QVERIFY(middle != window->grabWindow());
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, 1)));
        QTRY_VERIFY(slide->property("running").toBool());
        theme.setMotionEnabled(false);
        QVERIFY(!slide->property("running").toBool());
        QCOMPARE(features->property("contentX").toReal(), slide->property("to").toReal());
        theme.setMotionEnabled(true);
        const auto reverseTarget = features->property("contentX").toReal();
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, 1)));
        QTRY_VERIFY(features->property("contentX").toReal() > reverseTarget);
        const auto reverseStart = features->property("contentX").toReal();
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, -1)));
        QCOMPARE(features->property("contentX").toReal(), reverseStart);
        QTRY_VERIFY(!slide->property("running").toBool());
        QCOMPARE(features->property("contentX").toReal(), reverseTarget);
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, 1)));
        QTRY_VERIFY(slide->property("running").toBool());
        window->hide();
        QVERIFY(!slide->property("running").toBool());
        QCOMPARE(features->property("contentX").toReal(), slide->property("to").toReal());
        window->show();
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(QMetaObject::invokeMethod(features, "step", Q_ARG(int, 1)));
        QTRY_VERIFY(slide->property("running").toBool());
        const auto resumeIndex = features->property("currentIndex").toInt();
        const auto resumePosition = slide->property("to").toReal();
        const auto resumeOrigin = features->property("originX").toReal();
        root->setProperty("showPanels", false);
        QTRY_VERIFY(features.isNull() && slide.isNull());
        root->setProperty("showPanels", true);
        QTRY_VERIFY(
            (features = findVisual(window->contentItem(), "recommendationFeatureCarousel-3006")));
        QTRY_COMPARE(features->property("currentIndex").toInt(), resumeIndex);
        QTRY_COMPARE(features->property("contentX").toReal(), resumePosition);
        QQuickItem *resumedItem = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(features, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, resumedItem),
                                              Q_ARG(int, resumeIndex)) &&
                    resumedItem);
        QTRY_VERIFY(qAbs(resumedItem->mapToItem(features, QPointF()).x()) < .5);
        qInfo() << "restored-carousel origin/position before" << resumeOrigin << resumePosition
                << "after" << features->property("originX").toReal()
                << features->property("contentX").toReal() << "visibleOffset"
                << resumedItem->mapToItem(features, QPointF()).x();
        const auto artifacts = qEnvironmentVariable("ECHO_CONTENT_UI_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QDir().mkpath(artifacts);
            middle.save(artifacts + "/motion-" + QTest::currentDataTag() + ".png");
            for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                Test::FrameSpy frames(window);
                theme.setMode(mode);
                window->update();
                QTRY_VERIFY(!frames.isEmpty());
                window->grabWindow().save(artifacts + "/content-" + QTest::currentDataTag() +
                                          (mode == ThemeStore::Light ? "-light.png" : "-dark.png"));
                frames.clear();
                QTest::mouseMove(
                    window,
                    features->mapToScene(QPointF(features->width() / 2, features->height() / 2))
                        .toPoint());
                window->update();
                QTRY_VERIFY(!frames.isEmpty());
                window->grabWindow().save(artifacts + "/hover-" + QTest::currentDataTag() +
                                          (mode == ThemeStore::Light ? "-light.png" : "-dark.png"));
                QTest::mouseMove(window, QPoint(4, 4));
            }
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void recommendationSourcesFollowCardSemantics()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        PlaybackServiceTestAccess::currentTrack(playback,
                                                PlaybackTrack::fromDomain(domainSong(999)));
        DiscoveryService service(api, playback, account);
        service.setPage("home", "sources", true);
        for (const auto &key : {"3014", "3001"}) {
            service.activateCard(key, true);
            const auto id = DiscoveryServiceTestAccess::cardRequest(service, key);
            QVERIFY(id);
            QCOMPARE(ApiClientTestAccess::query(api, id)["source_mixsong"].toString(), QString());
            api.cancel(id);
            service.activateCard(key, false);
            DiscoveryServiceTestAccess::completeCard(service, id, {{"songs", QJsonArray{}}});
        }
        PlaybackServiceTestAccess::currentTrack(playback, {});
        service.refreshCard("3007");
        QCOMPARE(DiscoveryServiceTestAccess::cardRequest(service, "3007"), quint64(0));
        QVERIFY(!service.recommendationCard("3007"));
        QVERIFY(!service.recommendationCard("3032"));
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void recommendationInformationUsesResponseFacts()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        auto *related = service.recommendationCard("3014");
        related->accept({{"title", "喜欢这首歌的TA也喜欢"}, {"description", "晴天 - 周杰伦"}});
        QCOMPARE(related->title(), QString("喜欢这首歌的TA也喜欢"));
        QCOMPARE(related->subtitle(), QString("晴天 - 周杰伦"));
        related->clear();
        QCOMPARE(related->title(), QString("喜欢这首歌的 TA 也喜欢"));
        auto *tagCard = service.recommendationCards()->find("3102");
        tagCard->accept({{"title", "喜欢「粤语」的TA也喜欢"}, {"description", "接口标签说明"}});
        QCOMPARE(tagCard->title(), QString("喜欢「粤语」的TA也喜欢"));
        QCOMPARE(tagCard->subtitle(), QString("接口标签说明"));
        tagCard->clear();
        QCOMPARE(tagCard->title(), QString("喜欢「…」的 TA 也喜欢"));
        auto song = domainSong(1);
        song["artists"] = QJsonArray{QJsonObject{{"name", "Alpha"}}, QJsonObject{{"name", "Alpha"}},
                                     QJsonObject{{"name", "Beta"}}};
        auto next = domainSong(2);
        next["artists"] = QJsonArray{QJsonObject{{"name", "Gamma"}}};
        for (const auto &key : {"3001", "3004", "3005", "3006", "3107"}) {
            auto *card = service.recommendationCards()->find(key);
            card->accept({{"songs", QJsonArray{song, next}}});
            QCOMPARE(card->subtitle(), QString("歌手：Alpha / Beta / Gamma"));
            card->accept({{"songs", QJsonArray{song}}, {"description", "提供方推荐说明"}});
            QCOMPARE(card->subtitle(), QString("提供方推荐说明"));
            card->clear();
            QVERIFY(card->subtitle().isEmpty());
        }
        auto metadata = next["metadata"].toObject();
        metadata["recommendation"] = QJsonObject{{"headline", "新歌推荐理由"}};
        next["metadata"] = metadata;
        auto *newSongs = service.recommendationCards()->find("new");
        newSongs->accept({{"songs", QJsonArray{next}}});
        QCOMPARE(newSongs->subtitle(), QString("新歌推荐理由"));
        QJsonArray prefix;
        for (int i = 0; i < 6; ++i)
            prefix.append(QJsonObject{});
        prefix.append(song);
        auto *privateSongs = service.recommendationCards()->find("3001");
        privateSongs->accept({{"songs", prefix}});
        QVERIFY(privateSongs->subtitle().isEmpty());
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void dailyHistorySwitchesCatalogActionsAndRejectsLateReplies()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        QList<QJsonObject> requests;
        QList<ApiInterceptDone> replies;
        ApiClient api(DeviceIdentity::temporary());
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] == "everyday_more" ||
                    request["operation"] == "everyday_history" ||
                    request["operation"] == "everyday_recommend") {
                    requests.append(request);
                    replies.append(std::move(done));
                }
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback);
        SessionDatabase cache(dir.filePath("session"));
        DiscoveryService service(api, playback, account);
        auto *history = service.dailyHistorySongs();
        history->enableSessionStorage(cache);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: host; visible: true; width: 860; height: 650
                color: Theme.main
                required property RouteController router
                required property ShellSettings settings
                Item {
                    width: parent.width / host.settings.uiScale
                    height: parent.height / host.settings.uiScale
                    scale: host.settings.uiScale
                    transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
                }
            })",
                          QUrl("qrc:/daily-history-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto item = [&](const QString &name) {
            return findVisual(window->contentItem(), name);
        };
        const auto click = [&](const QString &name) {
            QQuickItem *target = nullptr;
            QTRY_VERIFY((target = item(name)) && target->isVisible() && target->isEnabled() &&
                        target->width() > 0);
            // Switching dates recreates the extra action. Its row may still
            // have the previous zoom's geometry until the next layout pass.
            QVERIFY(Test::settleNativeItem(target));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              target->mapToScene(target->boundingRect().center()).toPoint());
        };
        const auto reply = [&](int index, const QJsonObject &payload) {
            auto done = replies.at(index);
            done({0, QJsonDocument(payload).toJson()});
        };
        const auto artifacts = qEnvironmentVariable("ECHO_DISCOVERY_ARTIFACTS");
        const auto capture = [&](const QString &name) {
            if (!artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QTest::qWait(80);
                QVERIFY(window->grabWindow().save(artifacts + "/" + name + ".png"));
            }
        };
        QVERIFY(router.navigate("recommend-songs"));
        QTRY_COMPARE(requests.size(), 1);
        QCOMPARE(requests.first()["operation"].toString(), "everyday_recommend");
        reply(0, {{"date", "20261222"},
                  {"subtitle", "今天的推荐"},
                  {"songs", QJsonArray{domainSong(1)}}});
        QTRY_VERIFY(item("dailyHistorySelect"));
        auto *select = item("dailyHistorySelect");
        QTRY_COMPARE(select->property("displayText").toString(), "历史推荐");
        QVERIFY(!select->property("popup").value<QObject *>());
        click("dailyHistorySelect");
        QTRY_COMPARE(requests.size(), 2);
        QCOMPARE(requests.last()["query"].toObject()["mode"].toString(), "list");
        replies.at(1)({5, R"({"kind":"network","message":"日期加载失败"})"});
        QTRY_COMPARE(service.state(DiscoveryService::DailyHistoryDates),
                     int(DiscoveryService::Error));
        QCOMPARE(service.dailySongs()->totalCount(), 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!select->property("popup").value<QObject *>());
        click("dailyHistorySelect");
        QTRY_COMPARE(requests.size(), 3);
        reply(2, {{"days",
                   QJsonArray{QJsonObject{{"date", "20261221"}, {"history_name", "first"}},
                              QJsonObject{{"date", "20261220"}, {"history_name", "second"}}}}});
        QTRY_COMPARE(service.dailyHistoryDates(), QStringList({"2026-12-21", "2026-12-20"}));
        QTRY_VERIFY(item("selectOption-2"));
        capture("history-options");
        click("selectOption-1");
        QTRY_COMPARE(requests.size(), 4);
        const auto first = requests.last()["query"].toObject();
        QCOMPARE(first["mode"].toString(), "song");
        QCOMPARE(first["date"].toString(), "20261221");
        QCOMPARE(first["history_name"].toString(), "first");
        QTRY_VERIFY(!select->property("popup").value<QObject *>());
        QVERIFY(!item("catalogPlayAll")->isEnabled());
        QVERIFY(!item("catalogBatch")->isEnabled());
        const auto stale =
            DiscoveryServiceTestAccess::request(service, DiscoveryService::DailyHistorySongs);
        click("dailyHistorySelect");
        QTRY_VERIFY(item("selectOption-2"));
        click("selectOption-2");
        QTRY_COMPARE(requests.size(), 5);
        QCOMPARE(requests.last()["query"].toObject()["history_name"].toString(), "second");
        DiscoveryServiceTestAccess::retired(service, stale,
                                            {{"songs", QJsonArray{domainSong(99)}}});
        QCOMPARE(history->totalCount(), 0);
        replies.at(4)({5, R"({"kind":"network","message":"歌曲加载失败"})"});
        QTRY_VERIFY(item("loadErrorRetry"));
        click("loadErrorRetry");
        QTRY_COMPARE(requests.size(), 6);
        QCOMPARE(requests.last()["query"], requests.at(4)["query"]);
        reply(5, {{"songs", QJsonArray{domainSong(2, "往期歌曲 A"), domainSong(3, "往期歌曲 B")}}});
        QTRY_COMPARE(history->totalCount(), 2);
        QTRY_COMPARE(item("songDetailHeader")->property("day").toString(), "20");
        QCOMPARE(item("discoveryDetailCount")->property("text").toString(), "2 首歌曲");
        QCOMPARE(item("discoveryDetailMetadataField")->property("text").toString(),
                 "2026-12-20 推荐");
        QCOMPARE(select->property("displayText").toString(), "2026-12-20");
        QCOMPARE(service.dailyDate(), "2026-12-22");
        QCOMPARE(service.recommendationCard("daily")->collection()->totalCount(), 1);
        QVERIFY(!item("dailyMore"));
        service.loadDailyMore();
        QCOMPARE(requests.size(), 6);
        capture("history-selected");
        theme.setMode(ThemeStore::Dark);
        for (int i = 0; i < 5; ++i)
            settings.zoomIn();
        window->resize(700, 760);
        QTRY_VERIFY(select->mapRectToScene(select->boundingRect()).right() <= window->width());
        capture("history-dark-125");
        settings.resetZoom();
        window->resize(860, 650);
        click("catalogPlayAll");
        QTRY_COMPARE(playback.sourceKey(), "queue:daily-recommend:2026-12-20");
        QCOMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(playback.queue()->at(0)->id, "2");
        click("catalogBatch");
        QTRY_VERIFY(item("batchPlay"));
        history->toggleSelected("3");
        click("batchPlay");
        QTRY_COMPARE(playback.queue()->rowCount(), 1);
        QCOMPARE(playback.queue()->at(0)->id, "3");
        QTRY_VERIFY(!item("batchPlay"));
        click("dailyHistorySelect");
        QTRY_VERIFY(item("selectOption-0"));
        QTest::keyClick(window, Qt::Key_Home);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(service.dailyHistoryDate(), QString{});
        QCOMPARE(requests.size(), 6);
        QCOMPARE(item("songDetailHeader")->property("day").toString(), "22");
        QCOMPARE(item("dailyRecommendPage")->property("collection").value<SongCatalogModel *>(),
                 service.dailySongs());
        QCOMPARE(playback.queue()->at(0)->id, "3");
        service.selectDailyDate("2026-12-21");
        QTRY_COMPARE(requests.size(), 7);
        reply(6, {{"songs", QJsonArray{}}});
        QTRY_VERIFY(item("songCatalogEmptyText") && item("songCatalogEmptyText")->isVisible());
        QCOMPARE(history->selectedCount(), 0);
        service.selectDailyDate("2026-12-20");
        QTRY_COMPARE(requests.size(), 8);
        api.advanceSession();
        QTRY_COMPARE(requests.size(), 9);
        QCOMPARE(requests.last()["operation"].toString(), "everyday_recommend");
        QVERIFY(service.dailyHistoryDate().isEmpty());
        QVERIFY(service.dailyHistoryDates().isEmpty());
        QCOMPARE(history->totalCount(), 0);
        QCOMPARE(service.dailySongs()->totalCount(), 0);
        QJsonArray rows;
        for (int id = 10; id < 30; ++id)
            rows.append(domainSong(id));
        reply(8, {{"songs", rows}, {"date", "20261222"}});
        QTRY_COMPARE(service.dailySongs()->totalCount(), 20);
        auto *songs = item("discoverySongs");
        QVERIFY(songs);
        QTRY_VERIFY(songs->property("contentHeight").toReal() > 900);
        songs->setProperty("contentY", 100.);
        QTRY_VERIFY(item("songDetailHeader")->property("progress").toReal() >= .99);
        QTRY_VERIFY(item("dailyMore") && item("dailyMore")->isVisible());
        capture("daily-more-pinned");
        click("dailyHistorySelect");
        QTRY_COMPARE(requests.size(), 10);
        reply(9, {{"days", QJsonArray{}}});
        QTRY_VERIFY(item("selectOption-1"));
        QTRY_COMPARE(item("selectOption-1")->property("text").toString(), "暂无历史推荐");
        QVERIFY(!item("selectOption-1")->isEnabled());
        capture("history-empty-dates");
        QCOMPARE(service.dailySongs()->totalCount(), 20);
        QTest::keyClick(window, Qt::Key_Escape);
        api.advanceSession();
        QTRY_COMPARE(requests.size(), 11);
        service.loadDailyHistory();
        QTRY_COMPARE(requests.size(), 12);
        reply(11,
              {{"days", QJsonArray{QJsonObject{{"date", "20261223"}, {"history_name", "same"}},
                                   QJsonObject{{"date", "20261222"}, {"history_name", "prior"}}}}});
        QTRY_COMPARE(service.dailyHistoryDates().size(), 2);
        service.selectDailyDate("2026-12-23");
        QTRY_COMPARE(requests.size(), 13);
        reply(12, {{"songs", QJsonArray{domainSong(42)}}});
        QTRY_COMPARE(history->totalCount(), 1);
        QTRY_VERIFY(item("catalogBatch") && item("catalogBatch")->isEnabled());
        click("catalogBatch");
        QTRY_VERIFY(item("batchPlay"));
        history->toggleSelected("42");
        reply(10, {{"date", "20261223"}, {"songs", QJsonArray{domainSong(43)}}});
        QTRY_VERIFY(service.dailyHistoryDate().isEmpty());
        QCOMPARE(service.dailyHistoryDates(), QStringList({"2026-12-22"}));
        QTRY_VERIFY(!item("batchPlay"));
        QCOMPARE(history->selectedCount(), 0);
        QCOMPARE(history->totalCount(), 0);
        QCOMPARE(service.dailySongs()->totalCount(), 1);
        QCOMPARE(requests.size(), 13);
        auto *today = service.dailySongs();
        QTRY_VERIFY(item("dailyMore") && item("dailyMore")->isEnabled());
        for (int i = 0; i < 5; ++i)
            settings.zoomIn();
        window->resize(700, 760);
        QTRY_VERIFY(item("dailyMore")->mapRectToScene(item("dailyMore")->boundingRect()).right() <=
                    window->width());
        capture("daily-more-dark-125");
        click("dailyMore");
        QTRY_COMPARE(requests.size(), 14);
        QCOMPARE(requests.last()["operation"].toString(), "everyday_more");
        service.loadDailyMore();
        QCOMPARE(requests.size(), 14);
        QTRY_VERIFY(!item("dailyMore")->isEnabled());
        QSignalSpy notices(&service, &DiscoveryService::notice);
        replies.at(13)({5, R"({"kind":"network","message":"额外歌曲加载失败"})"});
        QTRY_COMPARE(service.state(DiscoveryService::DailyMore), int(DiscoveryService::Error));
        QCOMPARE(service.state(DiscoveryService::Daily), int(DiscoveryService::Ready));
        QCOMPARE(today->totalCount(), 1);
        QCOMPARE(notices.size(), 1);
        QVERIFY(notices.first().first().toString().contains("额外歌曲加载失败"));
        QTRY_VERIFY(item("dailyMore") && item("dailyMore")->isEnabled());
        QCOMPARE(item("dailyMore")->property("text").toString(), "VIP +30");
        click("dailyMore");
        QTRY_COMPARE(requests.size(), 15);
        service.selectDailyDate("2026-12-22");
        QTRY_COMPARE(requests.size(), 16);
        reply(14, {{"songs", QJsonArray{domainSong(44)}}});
        reply(15, {{"songs", QJsonArray{domainSong(45)}}});
        QTRY_COMPARE(history->totalCount(), 1);
        QCOMPARE(today->totalCount(), 1);
        service.selectDailyDate({});
        settings.resetZoom();
        window->resize(860, 650);
        QTRY_COMPARE(service.state(DiscoveryService::DailyMore), int(DiscoveryService::Idle));
        QPointer<QQuickItem> more = item("dailyMore");
        QVERIFY(more);
        click("dailyMore");
        QTRY_COMPARE(requests.size(), 17);
        reply(16, {{"songs",
                    QJsonArray{domainSong(43), domainSong(46), domainSong(46), domainSong(47)}}});
        QTRY_COMPARE(today->totalCount(), 3);
        QCOMPARE(service.dailyDate(), "2026-12-23");
        QTRY_VERIFY(more && more->isVisible() && !more->isEnabled());
        QCOMPARE(more->property("text").toString(), "已追加");
        QCOMPARE(notices.last().first().toString(), "已追加 2 首 VIP 推荐");
        QVERIFY(!more->property("loading").toBool());
        capture("daily-more-disabled");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          more->mapToScene(more->boundingRect().center()).toPoint());
        service.loadDailyMore();
        QCOMPARE(requests.size(), 17);
        QCOMPARE(item("discoveryDetailCount")->property("text").toString(), "3 首歌曲");
        click("catalogPlayAll");
        QTRY_COMPARE(playback.sourceKey(), "queue:daily-recommend");
        QTRY_COMPARE(playback.queue()->rowCount(), 3);
        QCOMPARE(playback.queue()->at(0)->id, "43");
        QCOMPARE(playback.queue()->at(2)->id, "47");
        click("catalogBatch");
        QTRY_VERIFY(item("batchPlay"));
        today->toggleSelected("46");
        click("batchPlay");
        QTRY_COMPARE(playback.queue()->rowCount(), 1);
        QCOMPARE(playback.queue()->at(0)->id, "46");
        api.advanceSession();
        QTRY_COMPARE(requests.size(), 18);
        reply(17, {{"songs", rows}, {"date", "20261223"}});
        QTRY_COMPARE(today->totalCount(), 20);
        click("dailyMore");
        QTRY_COMPARE(requests.size(), 19);
        api.advanceSession();
        QTRY_COMPARE(requests.size(), 20);
        reply(18, {{"songs", QJsonArray{domainSong(48)}}});
        reply(19, {{"songs", QJsonArray{domainSong(49)}}, {"date", "20261223"}});
        QTRY_COMPARE(today->totalCount(), 1);
        click("dailyMore");
        QTRY_COMPARE(requests.size(), 21);
        reply(20, {{"songs", QJsonArray{}}});
        QTRY_COMPARE(service.state(DiscoveryService::DailyMore), int(DiscoveryService::Ready));
        QCOMPARE(today->totalCount(), 1);
        QTRY_VERIFY(item("dailyMore") && item("dailyMore")->isVisible() &&
                    !item("dailyMore")->isEnabled());
        root.reset();
        QCoreApplication::processEvents();
        QCOMPARE(warnings.size(), 0);
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }

    void dailyMoreBelongsToOneDailySnapshot()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QStringList operations;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                const auto op = request["operation"].toString();
                operations.append(op);
                QJsonArray rows;
                const int first = op == "everyday_more" ? 31 : 1;
                if (first == 31) {
                    rows.append(domainSong(7));
                    rows.append(domainSong(31));
                }
                for (int i = first; i < first + 30; ++i)
                    rows.append(domainSong(i));
                const auto payload = QJsonDocument(QJsonObject{{"songs", rows}}).toJson();
                QTimer::singleShot(0, &api,
                                   [done = std::move(done), payload] { done({0, payload}); });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase cache(dir.filePath("session"));
        DiscoveryService service(api, playback, account);
        auto *today = service.dailySongs();
        today->enableSessionStorage(cache);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        QVERIFY(router.navigate("recommend-songs"));
        QTRY_COMPARE(today->totalCount(), 30);
        today->toggleSelected("7");
        service.loadDailyMore();
        QTRY_COMPARE(today->totalCount(), 60);
        QCOMPARE(today->sourceIndexOf("31"), 30);
        QCOMPARE(today->sourceIndexOf("60"), 59);
        QCOMPARE(today->selectedCount(), 1);
        QVERIFY(router.navigate("recommend-songs"));
        service.loadDailyMore();
        QCOMPARE(operations, QStringList({"everyday_recommend", "everyday_more"}));
        router.refresh();
        QTRY_COMPARE(today->totalCount(), 30);
        QCOMPARE(service.state(DiscoveryService::DailyMore), int(DiscoveryService::Idle));
        QCOMPARE(operations.size(), 3);
        QCOMPARE(operations.last(), "everyday_recommend");
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void titlebarRefreshReloadsRecommendationSources_data()
    {
        QTest::addColumn<QString>("route");
        QTest::addColumn<QString>("resource");
        QTest::addColumn<bool>("stream");
        for (const auto &key :
             {"daily", "style", "new", "3001", "3014", "3005", "3004", "3006", "3101", "3102"})
            QTest::newRow(key) << QString("recommendation-detail") << QString(key) << false;
        QTest::newRow("style-stream")
            << QString("recommendation-detail") << QString("3103") << true;
        QTest::newRow("new-song") << QString("new-song") << QString("new") << false;
        for (const auto &name : {"recommend-songs", "discover-flow"})
            QTest::newRow(name) << QString(name) << QString{} << false;
    }
    void titlebarRefreshReloadsRecommendationSources()
    {
        QFETCH(QString, route);
        QFETCH(QString, resource);
        QFETCH(bool, stream);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QList<QJsonObject> requests;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] == "ai_free_scene") {
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({0, "[]"}); });
                    return std::function<void()>{};
                }
                requests.append(request);
                const auto song = domainSong(requests.size(), "fresh recommendation");
                const QJsonObject payload{
                    {"songs", QJsonArray{song}},
                    {"items", QJsonArray{QJsonObject{{"item_id", song["id"]}, {"song", song}}}}};
                QTimer::singleShot(0, &api, [done = std::move(done), payload] {
                    done({0, QJsonDocument(payload).toJson()});
                });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        QVariantMap query;
        if (resource == "3103")
            query = {{"tag", "9"}, {"label", "摇滚"}, {"group", "0"}};
        else if (resource == "3102")
            query = {{"group", "0"}};
        QVERIFY(router.navigate(route, query, resource));
        auto *feed = stream ? service.recommendationFeed(router.current()) : nullptr;
        auto *card = service.recommendationCard(resource);
        auto *collection = feed                         ? feed->collection()
                           : card                       ? card->collection()
                           : route == "recommend-songs" ? service.dailySongs()
                                                        : service.discoverFlow();
        QTRY_COMPARE(collection->totalCount(), 1);
        QCOMPARE(requests.size(), 1);
        collection->setQuery("__no_match__");
        QTRY_COMPARE(collection->count(), 0);
        QVERIFY(router.navigate(route, query, resource));
        QTest::qWait(20);
        QCOMPARE(requests.size(), 1); // Cached activation does not refetch.
        const auto firstInstance = router.current()->instanceId();
        router.refresh();
        QVERIFY(firstInstance != router.current()->instanceId());
        QTRY_COMPARE(requests.size(), 2);
        QTRY_COMPARE(collection->count(), 1);
        QCOMPARE(collection->query(), QString{});
        QTRY_COMPARE(
            collection->data(collection->index(0), SongCatalogModel::ResourceId).toString(),
            QString("2"));
        if (feed) {
            QCOMPARE(service.recommendationFeed(router.current()), feed);
            QCOMPARE(requests.last()["query"].toObject()["page"].toInt(), 1);
            QCOMPARE(requests.last()["query"].toObject()["tagid"],
                     requests.first()["query"].toObject()["tagid"]);
        }
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }

    void recommendationDetailsFollowEachMoreButton()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive offscreen route regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        RouteController router;
        DiscoveryService service(api, playback, account);
        const QStringList keys{"daily", "style", "3001", "new", "3014",
                               "3005",  "3004",  "3006", "3101"};
        prefs.setValue("discovery/cards", keys);
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        service.setPreferences(&prefs);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
ApplicationWindow { id:host; required property RouteController router; required property ShellSettings settings; visible:true; width:1400; height:800
 RouteHost { anchors.fill:parent; router:host.router; settings:host.settings }
})",
                          QUrl("qrc:/recommendation-detail-identity.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(router.navigate("home"));
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::Daily,
            QJsonObject{{"songs", QJsonArray{domainSong(1, "daily song")}}});
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::Style,
            QJsonObject{{"songs", QJsonArray{domainSong(2, "style song")}}});
        for (const auto &key : keys)
            if (key != "daily" && key != "style")
                service.recommendationCard(key)->accept(
                    {{"songs", QJsonArray{domainSong(3, key + " song")}}});
        QSet<QString> identities;
        for (const auto &key : keys) {
            QQuickItem *cards = nullptr;
            QTRY_VERIFY((cards = findVisual(window->contentItem(), "recommendationCardsView")));
            int cardIndex = -1;
            for (int i = 0; i < service.recommendationCards()->count(); ++i)
                if (service.recommendationCards()->at(i)->key() == key)
                    cardIndex = i;
            QVERIFY(cardIndex >= 0);
            // Home sections are virtualized; bring each real module into the
            // viewport before querying and clicking its More action.
            QVERIFY(QMetaObject::invokeMethod(cards, "forceLayout"));
            QVERIFY(QMetaObject::invokeMethod(cards, "positionViewAtIndex", Q_ARG(int, cardIndex),
                                              Q_ARG(int, 1)));
            QQuickItem *panel = nullptr;
            QTRY_VERIFY((panel = findVisual(window->contentItem(), "recommendationPanel-" + key)));
            auto *more = findVisual(panel, "recommendationViewAll");
            QVERIFY(more);
            QTest::mouseClick(
                window, Qt::LeftButton, Qt::NoModifier,
                more->mapToScene(QPointF(more->width() / 2, more->height() / 2)).toPoint());
            if (key == "daily")
                QTRY_COMPARE(router.current()->name(), QString("recommend-songs"));
            else if (key == "new")
                QTRY_COMPARE(router.current()->name(), QString("new-song"));
            else
                QTRY_COMPARE(router.current()->resourceId(), key);
            identities.insert(router.current()->key());
            QQuickItem *detail = nullptr;
            const auto detailName = key == "daily" ? "dailyRecommendPage" : "freeListenPage";
            QTRY_VERIFY((detail = findVisual(window->contentItem(), detailName)));
            auto *expected = service.recommendationCards()->find(key);
            QCOMPARE(service.actions(expected->collection()), expected->actions());
            if (key == "daily")
                QTRY_VERIFY(findVisual(detail, "dailyHistorySelect"));
            else
                QTRY_COMPARE(detail->property("card").value<RecommendationCard *>(), expected);
            QCOMPARE(detail->property("collection").value<SongCatalogModel *>(),
                     expected->collection());
            QTRY_COMPARE(expected->collection()
                             ->data(expected->collection()->index(0), SongCatalogModel::Title)
                             .toString(),
                         key + " song");
            QVERIFY(!findVisual(detail, "freeListenRefresh"));
            // Returning must render actual rows even after the detail withdrew
            // its presentation window. Query state stays with the cached detail.
            for (bool filtered : {false, true}) {
                if (filtered) {
                    expected->collection()->setQuery("__no_match__");
                    QTRY_COMPARE(expected->collection()->count(), 0);
                }
                router.back();
                QTRY_VERIFY(findVisual(window->contentItem(), "homePage"));
                QQuickItem *returned = nullptr;
                QTRY_VERIFY(
                    (returned = findVisual(window->contentItem(), "recommendationPanel-" + key)));
                QQuickItem *preview = nullptr;
                QTRY_VERIFY((preview = findVisual(returned, "homeSongCard")) &&
                            preview->isVisible() &&
                            preview->property("presentationReady").toBool());
                QTRY_COMPARE(preview->property("title").toString(), key + " song");
                QCOMPARE(expected->previewCollection()->count(), 1);
                QCOMPARE(expected->previewCollection()->query(), QString{});
                if (filtered) {
                    bool completed = false;
                    const auto songId = preview->property("resourceId").toString();
                    QObject commandOwner;
                    expected->previewCollection()->requestTrack(
                        songId, &commandOwner,
                        [&](PlaybackTrack track) { completed = track.id == songId; });
                    expected->setPreviewActive(false);
                    QTRY_VERIFY(completed); // Hiding cannot cancel an accepted song action.
                    expected->setPreviewActive(true);
                }
                const auto artifacts = qEnvironmentVariable("ECHO_RECOMMENDATION_RETURN_ARTIFACTS");
                if (!artifacts.isEmpty()) {
                    QVERIFY(QDir().mkpath(artifacts));
                    QVERIFY(window->grabWindow().save(artifacts + "/return-" + key +
                                                      (filtered ? "-filtered.png" : ".png")));
                }
                if (!filtered) {
                    router.forward();
                    QTRY_VERIFY(findVisual(window->contentItem(), detailName));
                }
            }
        }
        QCOMPARE(identities.size(), keys.size());
        // Retire its earlier payload to exercise a cold detail request.
        service.recommendationCard("3004")->clear();
        QVERIFY(router.navigate("recommendation-detail", {}, "3004"));
        service.setPage("recommendation-detail", router.current()->instanceId(), true);
        auto *cold = service.recommendationCards()->find("3004");
        QCOMPARE(cold->status(), int(DiscoveryService::Loading));
        const auto request = DiscoveryServiceTestAccess::cardRequest(service, "3004");
        QVERIFY(request);
        api.cancel(request);
        DiscoveryServiceTestAccess::completeCard(
            service, request, {{"songs", QJsonArray{domainSong(5, "fresh card result")}}});
        QQuickItem *detail = nullptr;
        QTRY_VERIFY((detail = findVisual(window->contentItem(), "freeListenPage")));
        QTRY_COMPARE(detail->property("card").value<RecommendationCard *>(), cold);
        QCOMPARE(cold->status(), int(DiscoveryService::Ready));
        QTRY_COMPARE(cold->collection()
                         ->data(cold->collection()->index(0), SongCatalogModel::Title)
                         .toString(),
                     "fresh card result");
        // A cold group route waits for its canonical parent, never showing the
        // unrelated free-listening source while its group metadata arrives.
        QVERIFY(router.navigate("recommendation-detail", {{"group", QString("0")}}, "3103"));
        QTRY_VERIFY((detail = findVisual(window->contentItem(), "freeListenPage")));
        QPointer<RecommendationCard> firstGroup;
        QTRY_VERIFY((firstGroup = detail->property("card").value<RecommendationCard *>()));
        QVERIFY(firstGroup != service.recommendationCard("3103"));
        QJsonArray groupSongs, groupRows;
        for (int i = 0; i < 18; ++i)
            groupSongs.append(domainSong(i + 100, "group song " + QString::number(i)));
        for (int i = 0; i < 3; ++i)
            groupRows.append(QJsonObject{{"title", "曲风 " + QString::number(i)},
                                         {"description", "分组介绍"},
                                         {"start_index", i * 6},
                                         {"song_count", 6}});
        service.recommendationCard("3103")->accept({{"songs", groupSongs}, {"groups", groupRows}});
        QSet<QString> groupRoutes;
        for (int i = 0; i < 3; ++i) {
            QVERIFY(
                router.navigate("recommendation-detail", {{"group", QString::number(i)}}, "3103"));
            groupRoutes.insert(router.current()->key());
            QTRY_VERIFY((detail = findVisual(window->contentItem(), "freeListenPage")));
            RecommendationCard *scoped = nullptr;
            QTRY_VERIFY((scoped = detail->property("card").value<RecommendationCard *>()));
            QTRY_COMPARE(scoped->status(), int(DiscoveryService::Ready));
            QCOMPARE(scoped->title(), "曲风 " + QString::number(i));
            const auto tracks = readCatalogTracks(scoped->collection());
            QCOMPARE(tracks.size(), 6);
            QCOMPARE(tracks.first().id, QString::number(100 + i * 6));
            QCOMPARE(tracks.last().id, QString::number(105 + i * 6));
            if (!i)
                QCOMPARE(scoped, firstGroup.data());
            QVERIFY(SongCatalogStorageTestAccess::metadataActive(*scoped->collection()));
            router.setPresentationActive(false);
            QVERIFY(!SongCatalogStorageTestAccess::metadataActive(*scoped->collection()));
            router.setPresentationActive(true);
            QVERIFY(SongCatalogStorageTestAccess::metadataActive(*scoped->collection()));
        }
        QCOMPARE(groupRoutes.size(), 3);
        QVERIFY(router.navigate("recommendation-detail", {{"group", QString("99")}}, "3103"));
        QTRY_VERIFY((detail = findVisual(window->contentItem(), "freeListenPage")));
        QTRY_COMPARE(detail->property("catalogStatus").toInt(), int(DiscoveryService::Error));
        QCOMPARE(detail->property("collection").value<SongCatalogModel *>()->totalCount(), 0);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }

    // The outer page is a natural-height virtual ListView, whose extent for
    // unmeasured delegates is estimated. A loading section must already reserve
    // the extent its response will occupy, otherwise cards below shift the
    // whole page and leave blank space when a fast scroll reaches the bottom.
    void recommendationSectionsReserveLoadedExtentWhileLoading_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<int>("viewWidth");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        for (const auto &key : {"daily", "style", "3001", "3004", "3005", "3006", "3014", "3101",
                                "3102", "3103", "new", "3107"})
            QTest::newRow(key) << QString(key) << 1200 << false << 1.;
        for (const auto &key : {"3001", "3004", "3006", "3102"})
            for (const bool dark : {false, true})
                for (const double scale : {1., 1.25})
                    if (dark || scale > 1.)
                        QTest::newRow(qPrintable(QString("%1-%2-%3").arg(key).arg(dark).arg(scale)))
                            << QString(key) << 760 << dark << scale;
    }
    void recommendationSectionsReserveLoadedExtentWhileLoading()
    {
        QFETCH(QString, key);
        QFETCH(int, viewWidth);
        QFETCH(bool, dark);
        QFETCH(double, scale);
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive offscreen route regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase cache(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(cache);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        theme.setFloatingFrosted(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        RouteController router;
        DiscoveryService service(api, playback, account);
        prefs.setValue("discovery/cards", QStringList{key});
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        service.setPreferences(&prefs);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: host
                required property RouteController router
                required property ShellSettings settings
                property real uiScale: 1
                visible: true; width: 1200; height: 900; color: Theme.main
                Item {
                    width: host.width / host.uiScale; height: host.height / host.uiScale
                    scale: host.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
                }
            })",
                          QUrl("qrc:/recommendation-loading-extent.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)},
                                                   {"width", viewWidth},
                                                   {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QQmlIncubationController construction;
        engine.setIncubationController(&construction);
        QVERIFY(router.navigate("home"));
        QVERIFY(!router.current()->loadingComponent().isEmpty());
        QPointer<QQuickItem> routeSkeleton;
        QTRY_VERIFY((routeSkeleton = findVisual(window->contentItem(), "routeLoadingSurface")));
        QQuickItem *panel = nullptr;
        QTRY_VERIFY(([&] {
            construction.incubateFor(5);
            panel = findVisual(window->contentItem(), "recommendationPanel-" + key);
            return panel && construction.incubatingObjectCount() == 0;
        })());
        engine.setIncubationController(window->incubationController());
        QTRY_VERIFY(routeSkeleton.isNull());
        QVERIFY(Test::settleNativeItem(panel));
        auto *card = service.recommendationCards()->find(key);
        QVERIFY(card);
        QVERIFY(card->status() != int(DiscoveryService::Ready));
        auto *surface = findVisual(panel, "recommendationSectionSurface");
        QVERIFY(surface);
        QCOMPARE(surface->width(), panel->width());
        QCOMPARE(surface->height(), panel->height());
        if (key != "3102" && key != "3103") {
            auto *more = findVisual(panel, "recommendationViewAll");
            auto *play = findVisual(panel, "recommendationPlayAll");
            auto *heading = findVisual(panel, "recommendationHeading-" + key);
            QVERIFY(more && play && heading);
            QVERIFY(more->property("plain").toBool());
            QCOMPARE(more->property("text").toString(), QString("更多"));
            QCOMPARE(more->property("glyph").toString(), QString("chevron-right"));
            QVERIFY(more->property("glyphAfterText").toBool());
            QQuickItem *moreGlyph = nullptr, *moreLabel = nullptr;
            QTRY_VERIFY((moreGlyph = findVisual(more, "buttonGlyph")) &&
                        (moreLabel = findVisual(more, "buttonLabel")));
            QVERIFY(moreGlyph->mapRectToScene(moreGlyph->boundingRect()).left() >=
                    moreLabel->mapRectToScene(moreLabel->boundingRect()).right());
            QCOMPARE(play->width(), play->height());
            const auto playRect = play->mapRectToScene(play->boundingRect());
            const auto headingRect = heading->mapRectToScene(heading->boundingRect());
            const auto moreRect = more->mapRectToScene(more->boundingRect());
            QVERIFY(playRect.left() >= headingRect.left());
            QVERIFY(playRect.right() <= headingRect.right() + 1);
            QVERIFY(playRect.right() < moreRect.left());
            QVERIFY(qAbs(more->mapToItem(panel, QPointF(more->width(), 0)).x() -
                         (panel->width() - 16)) < 1);
        }
        QVERIFY(Test::settleNativeItem(panel));
        QPointer<QQuickItem> skeleton;
        QTRY_VERIFY((skeleton = findVisual(panel, "recommendationSkeleton")));
        QVERIFY(skeleton->width() > 0 && skeleton->height() > 0);
        if (skeleton->property("presentationMode").toInt() == 0) {
            auto *title = findVisual(skeleton, "recommendationSkeletonTitle");
            QVERIFY(title);
            QTRY_VERIFY(title->width() > 20 && title->height() > 0);
        }
        const auto captures = qEnvironmentVariable("ECHO_RECOMMENDATION_SKELETON_OUTPUT");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            QVERIFY(window->grabWindow().save(captures + "/" + QTest::currentDataTag() + ".png"));
        }
        const auto loadingHeight = panel->height();
        QVERIFY(loadingHeight >= 252);
        QJsonArray songs;
        for (int i = 1; i <= 6; ++i)
            songs.append(domainSong(i));
        card->accept({{"songs", songs}});
        QTRY_COMPARE(card->status(), int(DiscoveryService::Ready));
        QTRY_VERIFY(skeleton.isNull());
        QTRY_VERIFY(!findVisual(panel, "recommendationSkeleton"));
        QTRY_COMPARE(panel->height(), loadingHeight);
        card->setState(DiscoveryService::Loading);
        QVERIFY(!findVisual(panel, "recommendationSkeleton"));
        QTRY_COMPARE(panel->height(), loadingHeight);
        card->setState(DiscoveryService::Error, "refresh failed");
        QTRY_COMPARE(panel->height(), loadingHeight);
        // A theme group is real content even when its song source is empty.
        if (key == "3102" || key == "3103") {
            card->accept({{"groups",
                           QJsonArray{QJsonObject{{"title", "主题"}, {"preview", QJsonArray{}}}}}});
            QTRY_COMPARE(panel->height(), loadingHeight);
        }

        card->accept({{"songs", QJsonArray{domainSong(1)}}});
        QTest::qWait(20);
        const auto retainedHeight = panel->height();
        if (key != "3004" && key != "3006" && key != "3102" && key != "3103")
            QVERIFY(retainedHeight <
                    loadingHeight); // A ready one-song section remains naturally short.
        card->setState(DiscoveryService::Loading);
        QTRY_COMPARE(panel->height(), retainedHeight);
        card->setState(DiscoveryService::Error, "refresh failed");
        QTRY_COMPARE(panel->height(), retainedHeight);
        card->accept({});
        if (key == "3107")
            QTRY_COMPARE(panel->property("bodyHeight").toReal(), 96.);
        else
            QTRY_VERIFY(panel->height() < loadingHeight);
        card->setState(DiscoveryService::Loading);
        QTRY_COMPARE(panel->height(), loadingHeight);
        QTRY_VERIFY(findVisual(panel, "recommendationSkeleton"));
        if (key == "daily" || key == "style" || key == "3014") {
            auto *heading = findVisual(panel, "recommendationHeading-" + key);
            auto *detail = findVisual(panel, key == "style" ? QString("styleRecommendationFilters")
                                                            : "recommendationInformation-" + key);
            QVERIFY(heading && detail);
            QVERIFY(panel->property("inlineInformation").toBool());
            QVERIFY(detail->mapToScene(QPointF()).x() >=
                    heading->mapToScene(QPointF(heading->width(), 0)).x());
            window->resize(240, 900);
            QTRY_VERIFY(!panel->property("inlineInformation").toBool());
            QTRY_VERIFY(
                (detail = findVisual(panel, key == "style" ? QString("styleRecommendationFilters")
                                                           : "recommendationInformation-" + key)));
            QTRY_VERIFY(detail->mapToScene(QPointF()).y() >=
                        heading->mapToScene(QPointF(0, heading->height())).y());
            QVERIFY(detail->mapToItem(panel, QPointF(detail->width(), 0)).x() <=
                    panel->width() + 1);
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        engine.setIncubationController(nullptr);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }

    void homeFastBottomKeepsViewportCovered_data()
    {
        QTest::addColumn<int>("testWidth");
        QTest::addColumn<bool>("featureFirst");
        QTest::newRow("desktop-mixed") << 1200 << false;
        QTest::newRow("narrow-mixed") << 380 << false;
        QTest::newRow("desktop-feature-first") << 1200 << true;
        QTest::newRow("narrow-feature-first") << 380 << true;
    }
    void homeFastBottomKeepsViewportCovered()
    {
        QFETCH(int, testWidth);
        QFETCH(bool, featureFirst);
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive offscreen route regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase cache(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(cache);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        theme.setFloatingFrosted(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        RouteController router;
        DiscoveryService service(api, playback, account);
        QStringList keys{"daily", "fm",   "style", "3001", "3004", "3005", "3006",
                         "3014",  "3101", "3102",  "3103", "new",  "3107"};
        if (featureFirst) {
            keys.move(keys.indexOf("3006"), 0);
            keys.move(keys.indexOf("3103"), 1);
        }
        prefs.setValue("discovery/cards", keys);
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        service.setPreferences(&prefs);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            ApplicationWindow {
                id: host
                required property RouteController router
                required property ShellSettings settings
                required property int testWidth
                visible: true; width: testWidth; height: 900
                RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
            })",
                          QUrl("qrc:/recommendation-loading-extent.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)},
                                                   {"testWidth", testWidth}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(router.navigate("home"));
        QQuickItem *view = nullptr;
        QTRY_VERIFY((view = findVisual(window->contentItem(), "recommendationCardsView")));
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationPanel-daily"));
        QJsonArray songs;
        for (int i = 1; i <= 6; ++i)
            songs.append(domainSong(i));

        service.recommendationCards()->find("daily")->accept({{"songs", songs}});
        service.recommendationCards()->find("style")->accept({{"songs", songs}});
        QTest::qWait(50);
        const auto response = [&](const QString &key) {
            QJsonObject result{{"songs", songs}};
            if (key == "3102" || key == "3103") {
                QJsonArray preview;
                for (int i = 0; i < 3; ++i)
                    preview.append(QJsonObject{
                        {"id", QString::number(i + 1)}, {"title", "主题歌曲"}, {"artist", "歌手"}});
                QJsonObject group{{"title", "主题"},
                                  {"description", "按真实呈现结构测试多种推荐内容"},
                                  {"preview", preview},
                                  {"start_index", 0},
                                  {"song_count", 3}};
                result["groups"] = QJsonArray{group, group};
            }
            return result;
        };
        const auto number = [&](const char *name) { return view->property(name).toReal(); };
        const auto visibleBottom = [&] {
            qreal bottom = number("contentY");
            auto *content = view->property("contentItem").value<QQuickItem *>();
            for (auto *slot : content->childItems()) {
                if (slot->property("card").isValid() &&
                    slot->y() < number("contentY") + view->height())
                    bottom = std::max(bottom, slot->y() + slot->height());
            }
            return bottom;
        };
        const auto bottom =
            number("originY") + number("contentHeight") - view->height() + number("bottomMargin");
        view->setProperty("contentY", bottom);
        QMetaObject::invokeMethod(view, "forceLayout");
        auto *lastPanel = findVisual(window->contentItem(), "recommendationPanel-3107");
        QVERIFY(lastPanel);
        // Establish the first rendered bottom frame, after native bounds fixup;
        // coordinates before that first paint are not a stationary viewport.
        Test::FrameSpy bottomFrame(window);
        window->update();
        QVERIFY(bottomFrame.wait(1000));
        // originY is an estimate when preceding variable-height delegates are
        // absent. Follow a real visible section in viewport coordinates instead.
        const auto anchorY = [&] { return lastPanel->mapToItem(view, QPointF()).y(); };
        qreal maximumBlank = 0, maximumShift = 0;
        qreal previousY = anchorY();
        for (int frame = 0; frame < 40; ++frame) {
            if (frame >= 4 && frame < 4 + keys.size())
                service.recommendationCards()
                    ->find(keys[frame - 4])
                    ->accept(response(keys[frame - 4]));
            window->update();
            QTest::qWait(16);
            const qreal y = number("contentY");
            const qreal blank = y + view->height() - visibleBottom();
            maximumBlank = std::max(maximumBlank, blank);
            maximumShift = std::max(maximumShift, qAbs(anchorY() - previousY));
            previousY = anchorY();
        }
        qInfo() << "home-fast-bottom maxBlank/maxShift" << maximumBlank << maximumShift;
        QVERIFY2(maximumBlank <= 25,
                 "Fast bottom scroll left an uncovered viewport beyond its 24px margin");
        QVERIFY2(maximumShift <= 1,
                 "Loaded sections moved the stationary viewport after a fast bottom scroll");
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drained.size(), 1);
        api.shutdown();
    }

    void homeScrollGeometryRemainsStable_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<int>("zoomSteps");
        QTest::addColumn<int>("windowWidth");
        QTest::newRow("light-100") << false << 0 << 1150;
        QTest::newRow("dark-100") << true << 0 << 1150;
        QTest::newRow("light-125") << false << 5 << 1150;
        QTest::newRow("dark-125") << true << 5 << 1150;
        QTest::newRow("narrow-light-100") << false << 0 << 780;
        QTest::newRow("narrow-dark-125") << true << 5 << 780;
        QTest::newRow("wide-light-100") << false << 0 << 1400;
    }

    void unchangedMetadataReadNotifiesColdPresentationDemand()
    {
        QTemporaryDir dir;
        SessionDatabase cache(dir.filePath("session"));
        SongCatalogModel model;
        model.enableSessionStorage(cache);
        model.replaceSongs({domainSong(1)});
        QTRY_VERIFY(model.storageReady());
        QCOMPARE(SongCatalogStorageTestAccess::statistics(model).entries, 0);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        SongCatalogStorageTestAccess::raceUnchangedMetadataWithViewRead(model);
        QTRY_VERIFY(model.data(model.index(0), SongCatalogModel::PresentationReady).toBool());
        QVERIFY(!changed.isEmpty());
        QSignalSpy drained(&cache, &SessionDatabase::closed);
        cache.shutdown();
        QTRY_COMPARE(drained.size(), 1);
    }

    void homeScrollGeometryRemainsStable()
    {
        QFETCH(bool, dark);
        QFETCH(int, zoomSteps);
        QFETCH(int, windowWidth);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase cache(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(cache);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        theme.setFloatingFrosted(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        for (int i = 0; i < zoomSteps; ++i)
            settings.zoomIn();
        RouteController router;
        DiscoveryService service(api, playback, account);
        const QStringList stressCards{"daily", "style", "3001", "3004", "3005", "3006",
                                      "3014",  "3101",  "3102", "3103", "new"};
        prefs.setValue("discovery/cards", stressCards);
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        service.setPreferences(&prefs);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        engine.addImageProvider("home", new ArtistImageRequests);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &m : messages)
                warnings.append(m.toString());
        });
        Test::DelegateInstances songInstances(
            [](const QString &name) { return name == "homeSongCard"; });
        Test::DelegateInstances panelInstances(
            [](const QString &name) { return name.startsWith("recommendationPanel-"); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: host
                required property RouteController router
                required property ShellSettings settings
                required property int testWidth
                visible: true; width: testWidth; height: 800; color: Theme.main
                Item { width: parent.width / host.settings.uiScale; height: parent.height / host.settings.uiScale; scale: host.settings.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
                }
            })",
                          QUrl("qrc:/recommendation-ui-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)},
                                                   {"testWidth", windowWidth}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        songInstances.watch(window->contentItem());
        panelInstances.watch(window->contentItem());
        // The last section is many viewports away. Count even short-lived
        // delegates that disappear before the first layout settles.
        Test::DelegateInstances farSections(
            [](const QString &name) { return name == "recommendationPanel-new"; });
        farSections.watch(window->contentItem());
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(router.navigate("home"));
        QJsonArray songs;
        QJsonArray compositionSongs;
        const auto compositionSource = qEnvironmentVariable("ECHO_HOME_COMPOSITION_SOURCE");
        if (!compositionSource.isEmpty()) {
            QFile fixture(compositionSource);
            QVERIFY(fixture.open(QIODevice::ReadOnly));
            compositionSongs =
                QJsonDocument::fromJson(fixture.readAll()).object()["songs"].toArray();
            QVERIFY(compositionSongs.size() >= 6);
        }
        for (int i = 1; i <= 1000; ++i) {
            auto song = domainSong(i, "这是一首用于核对歌名空间的中文长歌名");
            if (i <= std::min(6, int(compositionSongs.size())))
                song = compositionSongs[i - 1].toObject();
            else
                song["cover_url"] = QString("image://home/%1").arg(i);
            songs.append(song);
        }
        DiscoveryServiceTestAccess::complete(service, DiscoveryService::Daily,
                                             QJsonObject{{"songs", songs}, {"date", "20261124"}});
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::Style,
            QJsonObject{
                {"songs", songs},
                {"groups",
                 QJsonArray{QJsonObject{
                     {"name", "风格"},
                     {"child", QJsonArray{QJsonObject{{"id", "test-pop"}, {"name", "流行"}},
                                          QJsonObject{{"id", "test-rock"}, {"name", "摇滚"}}}}}}}});
        auto *card = service.recommendationCards()->find("3001");
        card->accept({{"songs", songs}});
        if (!compositionSource.isEmpty())
            service.recommendationCards()->find("new")->accept({{"songs", songs}});
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationCardsView"));
        QPointer<QQuickItem> view = findVisual(window->contentItem(), "recommendationCardsView");
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationPreview"));
        auto *dailyInformation =
            findVisual(window->contentItem(), "recommendationInformation-daily");
        QVERIFY(dailyInformation);
        QTRY_COMPARE(dailyInformation->property("text").toString(), QString("11月24日"));
        QCOMPARE(farSections.created(), 0);
        // A narrow single-column preview can fill the initial viewport. Reveal
        // the next heading before checking its controls, retaining the first row.
        auto *firstSection = findVisual(window->contentItem(), "recommendationPanel-daily");
        QVERIFY(firstSection);
        const auto firstBottom =
            firstSection->mapToItem(view, QPointF(0, firstSection->height())).y();
        if (firstBottom + 128 > view->height()) {
            view->setProperty("contentY", view->property("contentY").toReal() + firstBottom + 128 -
                                              view->height());
            QMetaObject::invokeMethod(view, "forceLayout");
        }
        QQuickItem *stylePreview = nullptr, *styleFilters = nullptr;
        QTRY_VERIFY(
            (stylePreview = findVisual(window->contentItem(), "styleRecommendationPreview")) &&
            (styleFilters = findVisual(window->contentItem(), "styleRecommendationFilters")));
        QTRY_VERIFY(stylePreview->height() >= 186);
        QVERIFY(stylePreview->mapToScene(QPointF(0, 0)).y() >=
                styleFilters->mapToScene(QPointF(0, styleFilters->height())).y());
        for (const auto &key : {QString("daily"), QString("style")}) {
            auto *section = findVisual(window->contentItem(), "recommendationPanel-" + key);
            auto *heading = findVisual(section, "recommendationHeading-" + key);
            auto *detail = key == "daily" ? dailyInformation : styleFilters;
            QVERIFY(section && heading && detail);
            if (section->property("inlineInformation").toBool()) {
                const auto titleBounds = heading->mapRectToScene(heading->boundingRect());
                const auto detailBounds = detail->mapRectToScene(detail->boundingRect());
                QTRY_VERIFY(detail->mapRectToScene(detail->boundingRect()).left() >=
                            heading->mapRectToScene(heading->boundingRect()).right());
                QVERIFY(detailBounds.top() < titleBounds.bottom() &&
                        detailBounds.bottom() > titleBounds.top());
            }
            if (section->width() > 600)
                QVERIFY(section->property("inlineInformation").toBool());
        }

        const auto countVisual = [&](const QString &name) {
            int count = 0;
            QList<QQuickItem *> pending{window->contentItem()};
            while (!pending.isEmpty()) {
                auto *item = pending.takeLast();
                pending.append(item->childItems());
                if (item->objectName() == name)
                    ++count;
            }
            return count;
        };
        QCOMPARE(view->property("spacing").toReal(), 32.);
        auto *dailyPanel = findVisual(window->contentItem(), "recommendationPanel-daily");
        auto *stylePanel = findVisual(window->contentItem(), "recommendationPanel-style");
        QVERIFY(dailyPanel && stylePanel);
        QVERIFY(!findVisual(dailyPanel, "filterLabel"));
        QVERIFY(!findVisual(stylePanel, "recommendationInformation-style"));
        QCOMPARE(dailyPanel->mapToItem(view, QPointF()).x(), 24.);
        QCOMPARE(dailyPanel->width(), view->width() - 48);
        QCOMPARE(stylePanel->mapToItem(view, QPointF()).y() -
                     dailyPanel->mapToItem(view, QPointF()).y() - dailyPanel->height(),
                 32.);
        QVERIFY(countVisual("homeSongCard") <= 40);
        QTRY_VERIFY(countVisual("homeSongCard") > 0);
        const auto initialSongInstances = songInstances.created();
        const auto initialPanelInstances = panelInstances.created();
        QVERIFY(initialSongInstances > 0 && initialSongInstances < 70);
        QTRY_COMPARE(previewPresentationError(window->contentItem()), QString());
        auto *songRow = findVisual(window->contentItem(), "homeSongCard");
        auto *songTitle = findVisual(songRow, "recommendationSongTitle");
        auto *songTags = findVisual(songRow, "recommendationSongTag");
        auto *songArtist = findVisual(songRow, "recommendationSongArtist");
        auto *artwork = findVisual(songRow, "recommendationSongArtwork");
        auto *info = findVisual(songRow, "recommendationSongInfo");
        auto *favorite = findVisual(songRow, "recommendationSongFavorite");
        QVERIFY(songTitle && songTags && songArtist);
        QVERIFY(artwork && info);
        QVERIFY(favorite);
        QCOMPARE(favorite->size(), QSizeF(32, 32));
        QCOMPARE(favorite->property("padding").toReal(), 5.);
        QCOMPARE(artwork->height(), 54.);
        QVERIFY(std::abs(artwork->mapToScene(QPointF(0, artwork->height() / 2)).y() -
                         info->mapToScene(QPointF(0, info->height() / 2)).y()) < 1);
        auto *nameBox = songTitle->property("textBox").value<QQuickItem *>();
        // Short titles retain their natural width; long titles must still have
        // enough room beside the inline badges.
        QVERIFY(nameBox && (nameBox->width() >= 90 || !songTitle->property("truncated").toBool()));
        QVERIFY(
            songTags->mapToScene(QPointF(0, 0)).x() >=
            songTitle->property("textBox").value<QQuickItem *>()->mapToScene(QPointF(0, 0)).x());
        QTRY_VERIFY(std::abs(songTags->mapToScene(QPointF(0, songTags->height() / 2)).y() -
                             songTitle->mapToScene(QPointF(0, songTitle->height() / 2)).y()) < 1);
        // The style picker is created only when requested and supports multiple
        // selections without recreating the popup after each choice.
        QVERIFY(!findVisualOwnerObject(window->contentItem(), "styleRecommendationPicker"));
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            styleFilters->mapToScene(QPointF(styleFilters->width() / 2, styleFilters->height() / 2))
                .toPoint());
        QPointer<QObject> picker;
        QTRY_VERIFY(
            (picker = findVisualOwnerObject(window->contentItem(), "styleRecommendationPicker")));
        QTRY_VERIFY(picker->property("opened").toBool());
        for (const auto &id : {"test-pop", "test-rock"}) {
            auto *option = findVisual(window->contentItem(), "option-" + QString::fromLatin1(id));
            QVERIFY(option);
            QTest::mouseClick(
                window, Qt::LeftButton, Qt::NoModifier,
                option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
            QTRY_VERIFY(service.selectedTags().contains(QString::fromLatin1(id)));
            QVERIFY(picker && picker->property("opened").toBool());
        }
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(picker.isNull());
        QVERIFY(Test::prepareNativeInput(window));
        QList<qint64> presentLatencies;
        for (int step = 1; step <= 20; ++step) {
            Test::FrameSpy frame(window);
            QElapsedTimer elapsed;
            elapsed.start();
            view->setProperty("contentY", -108. + step * 48);
            window->update();
            QVERIFY(frame.wait(1000));
            presentLatencies.append(elapsed.nsecsElapsed() / 1000);
            QVERIFY(countVisual("homeSongCard") <= 40);
        }
        std::sort(presentLatencies.begin(), presentLatencies.end());
        qInfo() << "home scroll to presented frame us p50/p95/max" << presentLatencies[10]
                << presentLatencies[18] << presentLatencies.last();
        view->setProperty("contentY", -108.);
        const auto artifacts = qEnvironmentVariable("ECHO_HOME_SCROLL_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QDir().mkpath(artifacts);
            window->grabWindow().save(artifacts + "/" +
                                      QString::fromLatin1(QTest::currentDataTag()) + ".png");
        }
        // Config creates only on demand and destroys the complete Popup at close.
        service.recommendationCards()->restoreDefaults();
        if (!artifacts.isEmpty()) {
            QTRY_COMPARE(view->property("count").toInt(), 5);
            QTRY_COMPARE(previewPresentationError(window->contentItem()), QString());
            window->grabWindow().save(artifacts + "/home-defaults-" +
                                      QString::fromLatin1(QTest::currentDataTag()) + ".png");
        }
        QVERIFY(!findVisualOwnerObject(window->contentItem(), "recommendationConfigPopup"));
        auto *add = findVisual(window->contentItem(), "recommendationAddCard");
        QVERIFY(add);
        QCOMPARE(add->property("text").toString(), QStringLiteral("管理推荐"));
        QVERIFY(std::abs(add->mapToScene(QPointF(add->width(), 0)).x() -
                         view->mapToScene(QPointF(view->width() - 24, 0)).x()) < 1);
        Test::FrameSpy popupFrame(window);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          add->mapToScene(QPointF(add->width() / 2, add->height() / 2)).toPoint());
        QPointer<QObject> popup;
        QTRY_VERIFY(
            (popup = findVisualOwnerObject(window->contentItem(), "recommendationConfigPopup")));
        QTRY_VERIFY(popup->property("opened").toBool());
        QCOMPARE(popup->property("heading").toString(), QStringLiteral("管理推荐"));
        QTRY_VERIFY(!findVisual(window->contentItem(), "recommendationPageScrollBar")->isVisible());
        auto *configList = findVisual(window->contentItem(), "recommendationConfigList");
        QVERIFY(configList);
        QCOMPARE(countVisual("popupScrollBar"), 1);
        auto *configIcon = findVisual(window->contentItem(), "recommendationConfigIcon-daily");
        QVERIFY(configIcon);
        QTRY_COMPARE(configIcon->property("status").toInt(), 1);
        auto *remove = findVisual(window->contentItem(), "recommendationRemove-daily");
        QVERIFY(remove);
        auto *rowBody = remove->parentItem()->parentItem();
        QCOMPARE(rowBody->height(), 42.);
        QCOMPARE(configIcon->width(), 18.);
        QCOMPARE(remove->width(), 28.);
        const auto rowCenter = rowBody->mapToScene(QPointF(0, rowBody->height() / 2)).y();
        QVERIFY(std::abs(configIcon->mapToScene(QPointF(0, configIcon->height() / 2)).y() -
                         rowCenter) < 0.6 * settings.uiScale());
        QVERIFY(std::abs(remove->mapToScene(QPointF(0, remove->height() / 2)).y() - rowCenter) <
                0.6 * settings.uiScale());
        QVERIFY(rowBody->mapToScene(QPointF(rowBody->width(), 0)).x() -
                    remove->mapToScene(QPointF(remove->width(), 0)).x() >=
                9 * settings.uiScale());
        auto *reorder = findVisual(window->contentItem(), "recommendationCardReorder");
        QVERIFY(reorder);
        QTRY_VERIFY(reorder->property("usable").toBool());
        QTRY_VERIFY(!popupFrame.isEmpty());
        if (!artifacts.isEmpty())
            window->grabWindow().save(artifacts + "/config-top-" +
                                      QString::fromLatin1(QTest::currentDataTag()) + ".png");
        const auto startY = configList->property("contentY").toReal();
        configList->setProperty("contentY", configList->property("originY").toReal() +
                                                configList->property("contentHeight").toReal() -
                                                configList->height());
        auto *candidate = findVisual(window->contentItem(), "recommendationAdd-3107");
        QVERIFY(candidate);
        const auto beforeAdd = service.recommendationCards()->count();
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            candidate->mapToScene(QPointF(candidate->width() / 2, candidate->height() / 2))
                .toPoint());
        QTRY_COMPARE(service.recommendationCards()->count(), beforeAdd + 1);
        service.recommendationCards()->toggle("3107");
        QCOMPARE(service.recommendationCards()->count(), beforeAdd);
        if (!artifacts.isEmpty())
            window->grabWindow().save(artifacts + "/config-" +
                                      QString::fromLatin1(QTest::currentDataTag()) + ".png");
        configList->setProperty("contentY", startY);
        QMetaObject::invokeMethod(configList, "forceLayout");
        Test::FrameSpy restoredConfigFrame(window);
        window->requestUpdate();
        QVERIFY(restoredConfigFrame.wait(1000));
        const auto firstKey = service.recommendationCards()->at(0)->key();
        const auto secondKey = service.recommendationCards()->at(1)->key();
        QQuickItem *firstRow = nullptr;
        // Find index zero rather than assuming a viewport without a header.
        QTRY_VERIFY(QMetaObject::invokeMethod(configList, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, firstRow),
                                              Q_ARG(int, 0)) &&
                    firstRow);
        // At a short scaled viewport the inline header can push row two beyond
        // the scroll surface. Scroll the actual rows into view before dragging.
        configList->setProperty("contentY", firstRow->y());
        QMetaObject::invokeMethod(configList, "forceLayout");
        QQuickItem *secondRow = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(configList, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, secondRow),
                                              Q_ARG(int, 1)) &&
                    secondRow);
        QVERIFY(secondRow->mapToItem(configList, QPointF(0, secondRow->height())).y() <=
                configList->height());
        const auto press = firstRow->mapToScene(QPointF(16, firstRow->height() / 2)).toPoint();
        const auto release = secondRow->mapToScene(QPointF(16, secondRow->height() / 2)).toPoint();
        QTest::mouseMove(window, press);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, press);
        QTest::mouseMove(window, press + QPoint(0, 16), 30);
        QTRY_COMPARE(reorder->property("phase").toString(), "dragging");
        QTest::mouseMove(window, release, 50);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, release);
        QTRY_COMPARE(service.recommendationCards()->at(0)->key(), secondKey);
        QCOMPARE(service.recommendationCards()->at(1)->key(), firstKey);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(popup.isNull());
        QTRY_VERIFY(findVisual(window->contentItem(), "recommendationPageScrollBar")->isVisible());
        // This stress case restores its explicit catalog after testing reset.
        for (auto *candidateCard : service.recommendationCards()->all())
            if (!stressCards.contains(candidateCard->key()) &&
                service.recommendationCards()->contains(candidateCard->key()))
                service.recommendationCards()->toggle(candidateCard->key());
        for (const auto &key : stressCards)
            if (!service.recommendationCards()->contains(key))
                service.recommendationCards()->toggle(key);
        QTRY_COMPARE(view->property("count").toInt(), stressCards.size());
        QTRY_VERIFY(view->property("contentHeight").toReal() > view->height());
        const qreal target = 700;
        auto *pageViewport = findVisual(window->contentItem(), "recommendationViewport");
        QVERIFY(pageViewport);
        QVERIFY(QMetaObject::invokeMethod(pageViewport, "scrollTo", Q_ARG(double, target + 108)));
        QTest::qWait(30);
        QVERIFY(view->property("contentY").toReal() - view->property("originY").toReal() > 0);
        auto *savedPanel = findVisual(window->contentItem(), "recommendationPanel-3001");
        QVERIFY(savedPanel);
        const auto savedPanelY = savedPanel->mapToScene(QPointF()).y();
        auto *source = card->collection();
        QVERIFY(SongCatalogStorageTestAccess::hasStore(*source));
        const auto hot = SongCatalogStorageTestAccess::statistics(*source);
        QVERIFY(hot.entries <= 256);
        QVERIFY(hot.cost <= 4 * 1024 * 1024);
        QVERIFY(router.navigate("recommendation-detail", {}, "3001"));
        QTRY_VERIFY(view.isNull());
        QCOMPARE(service.detailCard()->collection(), source);
        QCOMPARE(source->totalCount(), 1000);
        router.back();
        QTRY_VERIFY((view = findVisual(window->contentItem(), "recommendationCardsView")));
        QQuickItem *restoredPanel = nullptr;
        QTRY_VERIFY(
            (restoredPanel = findVisual(window->contentItem(), "recommendationPanel-3001")));
        QTRY_VERIFY(std::abs(restoredPanel->mapToScene(QPointF()).y() - savedPanelY) < 1);
        QCOMPARE(card->collection(), source);
        QCOMPARE(source->totalCount(), 1000);
        QVERIFY(countVisual("homeSongCard") <= 40);
        for (int round = 0; round < 3; ++round) {
            QPointer<QQuickItem> old = view;
            QVERIFY(router.navigate("recommendation-detail", {}, "3001"));
            QTRY_VERIFY(old.isNull());
            router.back();
            QTRY_VERIFY((view = findVisual(window->contentItem(), "recommendationCardsView")));
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        qInfo() << "Recommendation virtualization: songs-per-source=" << songs.size()
                << "initial-song-instances=" << initialSongInstances
                << "peak-song-instances-including-pool=" << songInstances.peakLive()
                << "total-song-instances-created=" << songInstances.created()
                << "initial-panel-instances=" << initialPanelInstances
                << "peak-panel-instances=" << panelInstances.peakLive();
        QVERIFY(songInstances.created() > 0 && songInstances.peakLive() < 70);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        QSignalSpy metadataDrained(&metadata, &SongMetadataService::closed);
        metadata.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(metadataDrained.size(), 1, 15000);
        QSignalSpy cacheDrained(&cache, &SessionDatabase::closed);
        cache.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(cacheDrained.size(), 1, 15000);
        api.shutdown();
    }

    void artistDirectorySlicesRetainIdentityWithoutDuplicatingTheCatalog()
    {
        auto source = std::make_unique<SongCatalogModel>();
        ArtistDirectorySliceModel featured, names;
        names.setFeatured(false);
        featured.setSourceModel(source.get());
        names.setSourceModel(source.get());
        QAbstractItemModelTester firstCheck(&featured,
                                            QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester tailCheck(&names,
                                           QAbstractItemModelTester::FailureReportingMode::QtTest);
        QJsonArray cards;
        for (int i = 1; i <= 21; ++i)
            cards.append(
                QJsonObject{{"id", QString::number(i)}, {"title", "歌手 " + QString::number(i)}});
        source->replaceCards(cards);
        QCOMPARE(featured.count(), 20);
        QCOMPARE(names.count(), 1);
        QCOMPARE(featured.index(19, 0).data(SongCatalogModel::ResourceId).toString(), "20");
        QCOMPARE(names.index(0, 0).data(SongCatalogModel::ResourceId).toString(), "21");
        featured.setAvatarLimit(3);
        names.setAvatarLimit(3);
        QCOMPARE(featured.count(), 3);
        QCOMPARE(names.count(), 18);
        QCOMPARE(names.index(0, 0).data(SongCatalogModel::ResourceId).toString(), "4");
        source->toggleSort(2);
        QCOMPARE(featured.index(0, 0).data(SongCatalogModel::ResourceId),
                 source->index(0, 0).data(SongCatalogModel::ResourceId));
        QCOMPARE(names.index(0, 0).data(SongCatalogModel::ResourceId),
                 source->index(3, 0).data(SongCatalogModel::ResourceId));
        source->replaceCards({QJsonObject{{"id", "replacement"}, {"title", "新歌手"}}});
        QCOMPARE(featured.count(), 1);
        QCOMPARE(names.count(), 0);
        featured.setAvatarLimit(-1);
        names.setAvatarLimit(-1);
        QCOMPARE(featured.count(), 0);
        QCOMPARE(names.count(), 1);
        QCOMPARE(names.index(0, 0).data(SongCatalogModel::ResourceId).toString(), "replacement");
        source.reset();
        QCOMPARE(featured.count(), 0);
        QCOMPARE(names.count(), 0);
        QStandardItemModel incremental;
        featured.setAvatarLimit(20);
        names.setAvatarLimit(20);
        featured.setSourceModel(&incremental);
        names.setSourceModel(&incremental);
        for (int i = 1; i <= 21; ++i)
            incremental.appendRow(new QStandardItem(QString::number(i)));
        QCOMPARE(featured.count(), 20);
        QCOMPARE(names.count(), 1);
        incremental.insertRow(0, new QStandardItem("front"));
        QCOMPARE(featured.count(), 20);
        QCOMPARE(names.count(), 2);
        QCOMPARE(names.index(0, 0).data().toString(), "20");
        incremental.removeRow(0);
        QCOMPARE(featured.count(), 20);
        QCOMPARE(names.index(0, 0).data().toString(), "21");
    }
    void artistDirectoryLoadsOnlyTheFeaturedAvatars_data()
    {
        QTest::addColumn<bool>("stored");
        QTest::newRow("memory") << false;
        QTest::newRow("session-sqlite") << true;
    }
    void artistDirectoryLoadsOnlyTheFeaturedAvatars()
    {
        QFETCH(bool, stored);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        SongCatalogModel collection;
        ArtistDirectoryModel storedCollection;
        storedCollection.attach(&database);
        const auto replace = [&](QJsonArray values) {
            if (stored)
                storedCollection.replace({QJsonObject{{"label", "热门"}, {"artists", values}}});
            else
                collection.replaceCards(values);
        };
        QQmlEngine engine;
        theme.attachToEngine(engine);
        auto *images = new ArtistImageRequests;
        engine.addImageProvider("artist-limit", images);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QJsonArray cards;
        for (int i = 1; i <= 1000; ++i)
            cards.append(QJsonObject{
                {"id", QString::number(i)},
                {"title", i == 21 ? QStringLiteral("第21位长名称歌手 Artist ").repeated(8)
                                  : "歌手 Artist " + QString::number(i)},
                {"cover_url", "image://artist-limit/" + QString::number(i)}});
        replace(cards);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import EchoMusic.Music
            import EchoMusic.Controls
            import EchoMusic.Theme
            import EchoMusic.Shell
            Window {
                id: window
                required property var collection
                required property ShellSettings settings
                property real uiScale: settings.uiScale
                property string openedArtist: ""
                function scrollDirectory(offset: real): void { viewport.scrollTo(offset); }
                function showNames(): void {
                    viewport.scrollTo(artists.headerItem.height);
                    artists.currentIndex = 0;
                }
                visible: true; width: 1000; height: 700
                Rectangle { anchors.fill: parent; color: Theme.main }
                Item {
                    width: parent.width / window.uiScale; height: parent.height / window.uiScale
                    scale: window.uiScale; transformOrigin: Item.TopLeft
                    EchoPageScrollContainer {
                        id: viewport
                        anchors.fill: parent; scrollView: artists
                        ArtistDirectory {
                            id: artists
                            objectName: "artistsUnderTest"
                            x: 40; width: parent.width - 60; height: parent.height
                            collection: window.collection
                            navigationAvailable: true
                            pageContainer: viewport
                            onOpenRequested: id => window.openedArtist = id
                        }
                    }
                }
            })",
                          QUrl("qrc:/artist-limit-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"collection", QVariant::fromValue(stored ? static_cast<QObject *>(&storedCollection)
                                                       : static_cast<QObject *>(&collection))},
             {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        auto *view = findVisual(window->contentItem(), "artistsUnderTest");
        QVERIFY(view);
        QVERIFY(Test::prepareNativeInput(window));
        QTRY_COMPARE(view->property("featuredCount").toInt(), 20);
        QTRY_COMPARE(view->property("count").toInt(), 980);
        QTRY_VERIFY(!images->requested().isEmpty());
        QCOMPARE(countVisual(view, "artistAvatarCard"), 20);
        const auto artifacts = qEnvironmentVariable("ECHO_ARTIST_DIRECTORY_ARTIFACTS");
        int peakNames = 0;
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                settings.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        settings.zoomIn();
                for (int width : {1000, 650}) {
                    window->resize(width, 700);
                    QTest::qWait(40);
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "scrollDirectory",
                                                      Q_ARG(double, 0.)));
                    QTest::qWait(50);
                    auto *avatar = findVisual(view, "artistAvatarCard");
                    QVERIFY(avatar);
                    QVERIFY(!avatar->property("background").value<QQuickItem *>());
                    auto *portrait = findVisual(avatar, "artistDirectoryAvatar");
                    auto *caption = findVisual(avatar, "artistDirectoryCaption");
                    QVERIFY(portrait && caption);
                    QVERIFY(qAbs(portrait->width() - avatar->width()) < 0.5);
                    QVERIFY(qAbs(portrait->height() - portrait->width()) < 0.5);
                    QCOMPARE(caption->property("horizontalAlignment").toInt(),
                             int(Qt::AlignHCenter));
                    const auto avatarColumnCenter =
                        avatar->mapToItem(view, QPointF(avatar->width() / 2, 0)).x();
                    if (!artifacts.isEmpty())
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/avatars-%1-%2-w%3.png")
                                                                      .arg(dark ? "dark" : "light")
                                                                      .arg(scale)
                                                                      .arg(width)));
                    // Visit all featured rows, then the first and final names.
                    const auto *header = view->property("headerItem").value<QQuickItem *>();
                    QVERIFY(header);
                    for (qreal offset = 0; offset < header->height(); offset += 250) {
                        QVERIFY(QMetaObject::invokeMethod(root.data(), "scrollDirectory",
                                                          Q_ARG(double, offset)));
                        QTest::qWait(12);
                    }
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "showNames"));
                    QTRY_VERIFY(view->property("currentItem").value<QQuickItem *>());
                    QTest::qWait(40);
                    auto *firstName = view->property("currentItem").value<QQuickItem *>();
                    QVERIFY(firstName);
                    QCOMPARE(firstName->property("resourceId").toString(), "21");
                    QCOMPARE(countVisual(firstName, "coverImage"), 0);
                    QVERIFY(
                        qAbs(firstName->mapToItem(view, QPointF(firstName->width() / 2, 0)).x() -
                             avatarColumnCenter) < 0.5);
                    auto *nameContent = firstName->property("contentItem").value<QQuickItem *>();
                    QVERIFY(nameContent);
                    QCOMPARE(nameContent->property("horizontalAlignment").toInt(),
                             int(Qt::AlignHCenter));
                    QTRY_VERIFY(firstName->property("presentationReady").toBool());
                    QSignalSpy opened(view, SIGNAL(openRequested(QString)));
                    firstName->forceActiveFocus(Qt::TabFocusReason);
                    QTest::keyClick(window, Qt::Key_Space);
                    QCOMPARE(opened.size(), 1);
                    QCOMPARE(opened.first().first().toString(),
                             firstName->property("resourceId").toString());
                    QVERIFY(firstName->property("resourceId").toString().toInt() >= 21);
                    peakNames = qMax(peakNames, countVisual(view, "artistNameEntry"));
                    QVERIFY2(peakNames > 0 && peakNames < 150,
                             qPrintable(QString("names=%1 width=%2 scale=%3 dark=%4")
                                            .arg(peakNames)
                                            .arg(width)
                                            .arg(scale)
                                            .arg(dark)));
                    if (!artifacts.isEmpty())
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/names-%1-%2-w%3.png")
                                                                      .arg(dark ? "dark" : "light")
                                                                      .arg(scale)
                                                                      .arg(width)));
                    view->setProperty("currentIndex", 979);
                    QVERIFY(QMetaObject::invokeMethod(view, "positionViewAtEnd"));
                    QTest::qWait(40);
                    QTRY_VERIFY(view->property("currentItem").value<QQuickItem *>());
                    auto *lastName = view->property("currentItem").value<QQuickItem *>();
                    QCOMPARE(lastName->property("resourceId").toString(), "1000");
                    QVERIFY(lastName->mapRectToItem(view, lastName->boundingRect())
                                .intersects(view->boundingRect()));
                    peakNames = qMax(peakNames, countVisual(view, "artistNameEntry"));
                    QVERIFY(peakNames > 0 && peakNames < 150);
                    for (const auto &id : images->requested())
                        QVERIFY2(id.toInt() >= 1 && id.toInt() <= 20, qPrintable(id));
                }
            }
        // An incomplete avatar row stays separate; text starts at the first column
        // of the following row instead of filling empty avatar slots.
        settings.resetZoom();
        window->resize(1000, 700);
        view->setProperty("avatarLimit", 6);
        QTRY_COMPARE(view->property("featuredCount").toInt(), 6);
        QTRY_COMPARE(view->property("count").toInt(), 994);
        QVERIFY(QMetaObject::invokeMethod(root.data(), "scrollDirectory", Q_ARG(double, 0.)));
        QTest::qWait(60);
        QCOMPARE(view->property("columns").toInt(), 4);
        QCOMPARE(countVisual(view, "artistAvatarCard"), 6);
        const auto *partialHeader = view->property("headerItem").value<QQuickItem *>();
        QVERIFY(partialHeader);
        QVERIFY(qAbs(partialHeader->height() - (2 * view->property("cardHeight").toReal() + 40)) <
                0.5);
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/partial-avatar-row.png"));
        QVERIFY(QMetaObject::invokeMethod(root.data(), "showNames"));
        QTRY_VERIFY(view->property("currentItem").value<QQuickItem *>());
        QCOMPARE(
            view->property("currentItem").value<QQuickItem *>()->property("resourceId").toString(),
            "7");
        view->setProperty("pageActive", false);
        qInfo("Artist1000: %d distinct avatar URLs requested; 20 bounded cards; peak %d "
              "materialized names",
              int(images->requested().size()), peakNames);
        QTest::qWait(30);
        const auto verifyReleased = [&](auto &&self, QQuickItem *item) -> void {
            if (item->objectName() == "coverImage")
                QVERIFY(item->property("source").toUrl().isEmpty());
            for (auto *child : item->childItems())
                self(self, child);
        };
        verifyReleased(verifyReleased, view);
        QCOMPARE(stored ? storedCollection.count() : collection.count(), 1000);
        replace({QJsonObject{{"id", "new"}, {"title", "筛选后的歌手"}}});
        QTRY_COMPARE(view->property("featuredCount").toInt(), 1);
        QTRY_COMPARE(view->property("count").toInt(), 0);
        if (stored)
            storedCollection.clear();
        else
            collection.clear();
        QTRY_COMPARE(view->property("featuredCount").toInt(), 0);
        QCOMPARE(warnings.size(), 0);
    }
    void catalogFilterSortSelectionAndMetadata()
    {
        SongCatalogModel model;
        QAbstractItemModelTester check(&model,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.replaceSongs(
            {domainSong(1, "乙 Beta"), domainSong(2, "甲 Alpha"), domainSong(3, "丙 Gamma")});
        QCOMPARE(model.count(), 3);
        model.toggleSelected("1");
        model.setQuery("Alpha");
        QCOMPARE(model.count(), 1);
        model.selectAll(true);
        QCOMPARE(model.selectedCount(), 3);
        QCOMPARE(readCatalogTracks(&model, true).size(), 3);
        model.toggleSelected("1");
        QCOMPARE(model.selectedCount(), 2);
        QCOMPARE(readCatalogTracks(&model, true).first().id, QString("2"));
        model.setQuery({});
        model.toggleSort(2);
        const auto ascending = model.item(0).value("resourceId");
        model.toggleSort(2);
        QVERIFY(model.item(0).value("resourceId") != ascending);
        model.toggleSort(2);
        QCOMPARE(model.item(0).value("resourceId").toString(), QString("1"));
        QCOMPARE(model.item(0).value("qualityLabel").toString(), QString("SQ"));
        QVERIFY(model.item(0).value("original").toBool());
        QCOMPARE(
            model.item(0).value("privilegeTags").toList().first().toMap().value("label").toString(),
            QString("VIP"));
        const auto track = readCatalogTracks(&model).first();
        QCOMPARE(track.catalogMetadata.value("audio_id").toInt(), 120);
        QVERIFY(!track.catalogMetadata.value("resources").toArray().isEmpty());
        auto mapOnlyHigh = domainSong(9);
        auto metadata = mapOnlyHigh["metadata"].toObject();
        metadata["rights"] = QJsonObject{{"quality_map", QJsonObject{{"attr0", 64}}}};
        // Cloud entries may include only base/ogg resource hashes. The explicit
        // encoded availability still says Hi-Res; do not discard that fact.
        mapOnlyHigh["metadata"] = metadata;
        SongCatalogModel high;
        high.replaceSongs({mapOnlyHigh});
        QCOMPARE(high.item(0)["qualityLabel"].toString(), QString("Hi-Res"));
        QCOMPARE(track.toDomain().value("metadata").toObject(), track.catalogMetadata);
    }
    void borrowedCommandsSurviveQmlGarbageCollection()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        QPointer<SongCatalogActions> commands = service.actions(service.dailySongs());
        {
            QQmlEngine engine;
            engine.globalObject().setProperty("service", engine.newQObject(&service));
            {
                const auto value = engine.evaluate("service.actions(service.dailySongs)");
                QVERIFY(!value.isError());
            }
            for (int i = 0; i < 3; ++i)
                engine.collectGarbage();
            QVERIFY(commands);
            QVERIFY(!commands->isFavorite("unknown"));
        }
        QVERIFY(commands);
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void filteringAndSortUseSourceFieldsAndTieBreaks()
    {
        SongCatalogModel model;
        auto a = domainSong(1, "同名 Song "), b = domainSong(2, "同名 Song");
        a["artists"] = QJsonArray{QJsonObject{{"id", 1}, {"name", "Beta"}}};
        b["artists"] = QJsonArray{QJsonObject{{"id", 2}, {"name", "Alpha"}}};
        model.replaceSongs({a, b});
        model.setQuery("Song  Beta");
        QCOMPARE(model.count(), 0); // Do not match across unrelated columns.
        model.setQuery({});
        model.toggleSort(2);
        QCOMPARE(model.item(0)["resourceId"].toString(), QString("2"));
        model.toggleSort(2);
        QCOMPARE(model.item(0)["resourceId"].toString(), QString("1"));
        model.toggleSort(2);
        QCOMPARE(model.item(0)["resourceId"].toString(), QString("1"));
        a["title"] = "éclair";
        b["title"] = "eclair";
        a["artists"] = QJsonArray{QJsonObject{{"id", 1}, {"name", "Alpha"}}};
        b["artists"] = QJsonArray{QJsonObject{{"id", 2}, {"name", "Beta"}}};
        model.replaceSongs({a, b});
        model.toggleSort(2);
        QCOMPARE(model.item(0)["resourceId"].toString(), QString("1"));
    }
    void backgroundReadRetainsAcceptedSongsAndFailure()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        using A = DiscoveryServiceTestAccess;
        for (const auto &name : {"recommend-songs", "discover-flow"}) {
            const bool daily = QString(name) == "recommend-songs";
            const auto part = daily ? DiscoveryService::Daily : DiscoveryService::DiscoverFlow;
            auto *songs = daily ? service.dailySongs() : service.discoverFlow();
            QVERIFY(router.navigate(name));
            auto request = A::request(service, part);
            QVERIFY(request);
            A::complete(service, part,
                        QJsonObject{{"songs", QJsonArray{domainSong(1), domainSong(2)}},
                                    {"date", "20261202"}},
                        request);
            api.cancel(request);
            auto *route = router.current();
            songs->toggleSelected("2");
            const QPersistentModelIndex retained(songs->index(1));
            QSignalSpy resets(songs, &QAbstractItemModel::modelReset);
            service.retry(part);
            QCOMPARE(router.current(), route);
            QCOMPARE(songs->totalCount(), 2);
            request = A::request(service, part);
            QVERIFY(request);
            A::complete(service, part,
                        QJsonObject{{"songs", QJsonArray{domainSong(2), domainSong(3)}},
                                    {"date", "20261202"}},
                        request);
            api.cancel(request);
            QVERIFY(retained.isValid());
            QCOMPARE(retained.row(), 0);
            QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
            QCOMPARE(resets.count(), 0);
            service.retry(part);
            request = A::request(service, part);
            QVERIFY(request);
            A::fail(service, part, request);
            api.cancel(request);
            QCOMPARE(songs->totalCount(), 2);
        }
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void independentRequestsAndSessionIsolation()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        QVERIFY(router.navigate("home"));
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::Style, 71);
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::Playlists, 72);
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::Playlists,
            QJsonArray{QJsonObject{{"id", "collection_1"}, {"title", "歌单"}}}, 72);
        QCOMPARE(service.playlists()->count(), 1);
        QVERIFY(DiscoveryServiceTestAccess::hasPending(service));
        QVERIFY(router.navigate("recommend-songs"));
        QVERIFY(!DiscoveryServiceTestAccess::hasPending(service));
        DiscoveryServiceTestAccess::retired(
            service, 71, {{"songs", QJsonArray{domainSong(10)}}, {"groups", QJsonArray{}}});
        QCOMPARE(service.styleSongs()->count(), 0);
        DiscoveryServiceTestAccess::complete(service, DiscoveryService::Daily,
                                             QJsonObject{{"songs", QJsonArray{domainSong(1)}},
                                                         {"date", "20261016"},
                                                         {"subtitle", "真实领域说明"}});
        QCOMPARE(service.dailySongs()->count(), 1);
        api.advanceSession();
        QCOMPARE(service.dailySongs()->count(), 0);
        QCOMPARE(service.playlists()->count(), 0);
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    // Keep the original six-song card density while its commands and unified
    // detail page retain the complete SQL-backed thirty-song source.
    void conceptCardKeepsSixSongLayoutAndThirtySongSource_data()
    {
        QTest::addColumn<int>("windowWidth");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("zoom");
        QTest::newRow("wide-light-100") << 1100 << false << 1.;
        QTest::newRow("wide-dark-125") << 1100 << true << 1.25;
        QTest::newRow("narrow-light-125") << 600 << false << 1.25;
        QTest::newRow("narrow-dark-100") << 600 << true << 1.;
    }
    void conceptCardKeepsSixSongLayoutAndThirtySongSource()
    {
        QFETCH(int, windowWidth);
        QFETCH(bool, dark);
        QFETCH(double, zoom);
        QTemporaryDir directory;
        SettingsStore prefs(directory.filePath("prefs.ini"));
        prefs.setValue("discovery/cards", QStringList{"3107"});
        prefs.setValue("discovery/cardsDefaultsVersion", 1);
        ApiClient api(DeviceIdentity::temporary());
        const auto interceptor = api.addInterceptor(
            1, [&api](const QJsonObject &, ApiInterceptNext, ApiInterceptDone done) {
                QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, directory.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback);
        SessionDatabase database(directory.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        while (settings.uiScale() + .001 < zoom)
            settings.zoomIn();
        DiscoveryService service(api, playback, account);
        service.setPreferences(&prefs);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        QJsonArray songs;
        for (int i = 1; i <= 30; ++i)
            songs.append(domainSong(i, QString("概念歌曲 %1 / Song %1").arg(i)));
        auto *card = service.recommendationCard("3107");
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: host; visible: true; width: 1100; height: 900
                background: Rectangle { color: Theme.main }
                required property RouteController router
                required property ShellSettings settings
                Item {
                    width: parent.width / host.settings.uiScale
                    height: parent.height / host.settings.uiScale
                    scale: host.settings.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
                }
            })",
                          QUrl("qrc:/concept-thirty-songs.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)},
                                                   {"width", windowWidth}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(router.navigate("home"));
        card->accept({{"songs", songs}, {"title", "AI免费听"}});
        QCOMPARE(card->title(), QString("概念免费听"));
        QQuickItem *panel = nullptr, *view = nullptr;
        QTRY_VERIFY((panel = findVisual(window->contentItem(), "recommendationPanel-3107")));
        QTRY_VERIFY((view = findVisual(panel, "recommendationPreview")));
        QTRY_COMPARE(view->property("count").toInt(), 30);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(Test::settleNativeItem(panel));
        QTRY_COMPARE(previewPresentationError(view), QString());
        const int columns = panel->property("contentWidth").toReal() >= 652 ? 2 : 1;
        QCOMPARE(panel->property("bodyHeight").toReal(), 6. / columns * 84);
        const auto rowAt = [&](int index) {
            QQuickItem *row = nullptr;
            QMetaObject::invokeMethod(view, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row),
                                      Q_ARG(int, index));
            return row;
        };
        for (int index = 0; index < 6; ++index) {
            QQuickItem *row = nullptr;
            QTRY_VERIFY((row = rowAt(index)) && row->isVisible() &&
                        row->property("presentationReady").toBool());
            QCOMPARE(row->property("resourceId").toString(), QString::number(index + 1));
            QCOMPARE(row->property("title").toString(),
                     QString("概念歌曲 %1 / Song %1").arg(index + 1));
            const auto mapped = row->mapRectToItem(view, row->boundingRect());
            if (!view->boundingRect().contains(mapped))
                qInfo() << "scaled mapping" << index << mapped << "native slot" << row->position()
                        << row->size() << "viewport" << view->boundingRect();
            // GridView slots share content coordinates. Avoid an unnecessary
            // scene transform round trip when testing an edge at exactly zero.
            QVERIFY(view->boundingRect().contains(QRectF(row->position(), row->size())));
            QCOMPARE(qRound(row->x()), qRound(index % columns * view->width() / columns));
            QCOMPARE(qRound(row->y()), index / columns * 84);
        }
        QVERIFY(!rowAt(6) || !rowAt(6)->isVisible());
        QVERIFY(countVisual(view, "homeSongCard") <= 8);
        QVERIFY(!findVisual(panel, "recommendationConceptCarousel"));
        const auto artifacts = qEnvironmentVariable("ECHO_CONCEPT_CARD_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(window->grabWindow().save(artifacts + "/" + QTest::currentDataTag() + ".png"));
        }
        // A visible preview row still adopts all thirty songs, at that row.
        auto *play = findVisual(rowAt(5), "recommendationSongPlay");
        QVERIFY(play);
        const auto point = play->mapToScene(play->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, point);
        QTRY_VERIFY(play->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(playback.trackId(), QString("6"));
        QCOMPARE(playback.sourceKey(), DiscoverQueueController::queueKey());
        QCOMPARE(playback.queue()->rowCount(), 30);
        QCOMPARE(playback.queue()->at(29)->id, QString("30"));
        // The title's play action starts the same complete source from its head.
        auto *playAll = findVisual(panel, "recommendationPlayAll");
        QVERIFY(playAll);
        const auto allPoint = playAll->mapToScene(playAll->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, allPoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, allPoint);
        QTRY_COMPARE(playback.trackId(), QString("1"));
        QCOMPARE(playback.queue()->rowCount(), 30);
        auto *more = findVisual(panel, "recommendationViewAll");
        QVERIFY(more);
        const auto morePoint = more->mapToScene(more->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, morePoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, morePoint);
        QTRY_COMPARE(router.current()->name(), QString("discover-flow"));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = findVisual(window->contentItem(), "discoverFlowPage")));
        QTRY_COMPARE(service.discoverFlow()->totalCount(), 30);
        QTRY_COMPARE(page->property("currentId").toString(), QString("1"));
        auto *next = findVisual(page, "discoverFlowNext");
        QVERIFY(next);
        QVERIFY(Test::settleNativeItem(next));
        const auto nextPoint = next->mapToScene(next->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, nextPoint);
        for (int index = 1; index < 30; ++index) {
            QVERIFY(next->isEnabled());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, nextPoint);
            QTRY_COMPARE(playback.trackId(), QString::number(index + 1));
            QTRY_COMPARE(page->property("currentId").toString(), QString::number(index + 1));
        }
        QCOMPARE(playback.queue()->rowCount(), 30);
        router.back();
        QTRY_VERIFY((view = findVisual(window->contentItem(), "recommendationPreview")));
        QTRY_VERIFY(rowAt(5) && rowAt(5)->property("presentationReady").toBool());
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.removeInterceptor(interceptor);
        api.shutdown();
    }
    void conceptPreviewSeparatesNavigationDoubleClickAndButtons()
    {
        QTemporaryDir directory;
        SettingsStore prefs(directory.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, directory.filePath("playback.sqlite"));
        DiscoveryService service(api, playback, account);
        service.dailySongs()->replaceSongs({domainSong(1)});
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Discovery
            import EchoMusic.Music
            Window {
                id: host; visible: true; width: 600; height: 120
                required property var entry
                required property SongCatalogActions commands
                RecommendationSongRow {
                    objectName: "conceptPreviewRow"; anchors.centerIn: parent
                    width: 580; height: 84
                    entry: host.entry; commands: host.commands
                    openOnClick: true; customPlayback: true
                }
            })",
                          QUrl("qrc:/concept-preview-interaction.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"entry", service.dailySongs()->item(0)},
             {"commands", QVariant::fromValue(service.actions(service.dailySongs()))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = findVisual(window->contentItem(), "conceptPreviewRow")));
        QSignalSpy opened(row, SIGNAL(openRequested())), played(row, SIGNAL(playRequested()));
        // The centred delegate moves when the window receives its first size.
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(Test::prepareNativeInput(window));
        const auto corner = row->mapToScene({1, 1}).toPoint();
        Test::moveNativePointer(window, corner);
        QVERIFY(!row->property("hovered").toBool());
        QVERIFY(!row->contains(QPointF(1, 1)));
        const auto point = row->mapToScene({260, 42}).toPoint();
        Test::moveNativePointer(window, point);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(opened.size(), 1);
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(played.size(), 1);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
        QCOMPARE(opened.size(), 1);
        auto *button = findVisual(row, "recommendationSongPlay");
        QVERIFY(button);
        const auto playPoint = button->mapToScene(button->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, playPoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, playPoint);
        QTRY_COMPARE(played.size(), 2);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
        QCOMPARE(opened.size(), 1);
        auto *favorite = findVisual(row, "recommendationSongFavorite");
        QVERIFY(favorite);
        const auto favoritePoint =
            favorite->mapToScene(favorite->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, favoritePoint);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, favoritePoint);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
        QCOMPARE(opened.size(), 1);
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void conceptQueueContinuesOffPageAndSceneSwitchKeepsCurrentTrack()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/autoNext", false);
        ApiClient api(DeviceIdentity::temporary());
        QList<QPair<QJsonObject, ApiInterceptDone>> replies;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] == "ai_recommend_song" ||
                    request["operation"] == "ai_free_scene_recommend")
                    replies.append({request, std::move(done)});
                else
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback);
        DiscoveryService service(api, playback, account);
        service.setPage("home", "concept-preview", true);
        QJsonArray preview;
        for (int i = 1; i <= 30; ++i)
            preview.append(domainSong(i));
        service.recommendationCard("3107")->accept({{"songs", preview}});
        service.playConceptPreview(0);
        QTRY_COMPARE(playback.trackId(), QString("1"));
        QCOMPARE(playback.queue()->rowCount(), 30);
        QCOMPARE(playback.sourceKey(), QString("queue:home-discover"));
        QCOMPARE(playback.queueTitle(), QString("概念免费听"));
        service.setPage("ranking", "away",
                        false); // Off-page service still borrows the live source.
        service.setPage("ranking", "away", true);
        playback.playIndex(28);
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(replies.first().first["query"].toObject()["page"].toInt(), 2);
        replies.takeFirst().second(
            {0, QJsonDocument(QJsonObject{{"songs", QJsonArray{domainSong(31), domainSong(32),
                                                               domainSong(33)}}})
                    .toJson()});
        QTRY_COMPARE(playback.queue()->rowCount(), 33);
        DiscoveryServiceTestAccess::scenes(
            service, QJsonArray{QJsonObject{{"id", "focus"}, {"name", "专注"}, {"tagid", 112807}}});
        service.setPage("discover-flow", "concept-page", true);
        const auto current = playback.trackId();
        const auto position = playback.positionMs();
        service.selectScene("focus");
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(replies.first().first["operation"].toString(), QString("ai_free_scene_recommend"));
        QCOMPARE(playback.trackId(), current);
        QJsonArray scene;
        for (int i = 1001; i <= 1030; ++i)
            scene.append(domainSong(i));
        replies.takeFirst().second({0, QJsonDocument(QJsonObject{{"songs", scene}}).toJson()});
        QTRY_COMPARE(playback.queue()->rowCount(), 31);
        QCOMPARE(playback.trackId(), current);
        QCOMPARE(playback.positionMs(), position);
        QCOMPARE(playback.queue()->at(0)->id, current);
        QCOMPARE(playback.queue()->at(1)->id, QString("1001"));
        playback.next();
        QTRY_COMPARE(playback.trackId(), QString("1001"));
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void conceptModesRestoreClassicAndKeepQueueAndScene()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("discovery/freeListenMode", "classic");
        prefs.setValue("discovery/freeListenScene", "focus");
        ApiClient api(DeviceIdentity::temporary());
        QList<QPair<QJsonObject, ApiInterceptDone>> replies;
        QStringList operations;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                const auto operation = request["operation"].toString();
                operations.append(operation);
                if (operation == "home_discover" || operation == "ai_recommend_song" ||
                    operation == "ai_free_scene_recommend")
                    replies.append({request, std::move(done)});
                else if (operation == "ai_free_scene") {
                    const auto data =
                        QJsonDocument(QJsonArray{QJsonObject{
                                          {"id", "focus"}, {"name", "专注"}, {"tagid", 112807}}})
                            .toJson();
                    QTimer::singleShot(0, &api,
                                       [done = std::move(done), data] { done({0, data}); });
                } else
                    QTimer::singleShot(0, &api, [done = std::move(done)] { done({1, "{}"}); });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        PlaybackServiceTestAccess::hold(playback);
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        playback.attachMetadata(metadata);
        DiscoveryService service(api, playback, account);
        service.setPreferences(&prefs);
        service.setPage("discover-flow", "classic", true);
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(service.listenMode(), QString("classic"));
        QVERIFY(!operations.contains("ai_free_scene"));
        QCOMPARE(replies.first().first["operation"].toString(), QString("home_discover"));
        QCOMPARE(replies.first().first["query"].toObject()["page_size"].toInt(), 4);
        const auto classic = [](int first) {
            QJsonArray items;
            for (int i = first; i < first + 4; ++i)
                items.append(QJsonObject{{"item_id", QString::number(i)},
                                         {"alg_path", "classic"},
                                         {"song", domainSong(i)}});
            return QJsonDocument(QJsonObject{{"items", items}}).toJson();
        };
        const auto standard = [](int first) {
            QJsonArray songs;
            for (int i = first; i < first + 4; ++i)
                songs.append(domainSong(i));
            return QJsonDocument(QJsonObject{{"songs", songs}, {"is_end", 1}}).toJson();
        };
        replies.takeFirst().second({0, classic(101)});
        QTRY_COMPARE(service.discoverFlow()->totalCount(), 4);
        QTRY_VERIFY(service.discoverFlow()->storageReady());
        service.playDiscover("101");
        QTRY_COMPARE(playback.trackId(), QString("101"));
        const auto position = playback.positionMs();
        service.selectListenMode("standard");
        QTRY_COMPARE(replies.size(), 1);
        QVERIFY(operations.contains("ai_free_scene"));
        QCOMPARE(service.sceneId(), QString("focus"));
        QCOMPARE(replies.first().first["operation"].toString(), QString("ai_free_scene_recommend"));
        QCOMPARE(playback.trackId(), QString("101"));
        replies.takeFirst().second({0, standard(201)});
        QTRY_COMPARE(playback.queue()->rowCount(), 5);
        QCOMPARE(playback.queue()->at(1)->id, QString("201"));
        QCOMPARE(playback.positionMs(), position);
        service.selectListenMode("classic");
        QTRY_COMPARE(replies.size(), 1);
        auto retired = replies.takeFirst();
        service.selectListenMode("standard");
        QTRY_COMPARE(replies.size(), 1);
        retired.second({0, classic(301)});
        QTest::qWait(20);
        QCOMPARE(service.discoverFlow()->totalCount(), 0);
        QCOMPARE(playback.queue()->at(1)->id, QString("201"));
        replies.takeFirst().second({0, standard(401)});
        QTRY_COMPARE(playback.queue()->at(1)->id, QString("401"));
        service.selectListenMode("classic");
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(replies.first().first["operation"].toString(), QString("home_discover"));
        replies.takeFirst().second({0, classic(501)});
        QTRY_COMPARE(playback.queue()->at(1)->id, QString("501"));
        QCOMPARE(playback.trackId(), QString("101"));
        QCOMPARE(playback.positionMs(), position);
        service.setPage("ranking", "off-page", true);
        playback.next();
        QTRY_COMPARE(playback.trackId(), QString("501"));
        playback.next();
        QTRY_COMPARE(playback.trackId(), QString("502"));
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(replies.first().first["operation"].toString(), QString("home_discover"));
        replies.takeFirst().second({0, classic(601)});
        QTRY_COMPARE(playback.queue()->rowCount(), 9);
        QCOMPARE(prefs.value("discovery/freeListenMode").toString(), QString("classic"));
        QCOMPARE(prefs.value("discovery/freeListenScene").toString(), QString("focus"));
        service.shutdown();
        DiscoveryService restored(api, playback, account);
        restored.setPreferences(&prefs);
        QCOMPARE(restored.listenMode(), QString("classic"));
        QCOMPARE(restored.sceneId(), QString("focus"));
        restored.setPage("home", "card", false);
        QJsonArray songs;
        for (int i = 1; i <= 30; ++i)
            songs.append(domainSong(i));
        restored.recommendationCard("3107")->accept({{"songs", songs}});
        QTRY_VERIFY(restored.recommendationCard("3107")->collection()->storageReady());
        restored.playConceptPreview();
        QTRY_COMPARE(playback.trackId(), QString("1"));
        QCOMPARE(restored.listenMode(), QString("standard"));
        QCOMPARE(prefs.value("discovery/freeListenMode").toString(), QString("standard"));
        QCOMPARE(playback.queue()->rowCount(), 30);
        restored.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void conceptScenePopupAndNewSongTabRendering()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        DiscoveryService service(api, playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        DiscoveryServiceTestAccess::scenes(
            service, QJsonArray{QJsonObject{{"id", "focus"}, {"name", "专注"}, {"tagid", 112807}},
                                QJsonObject{{"id", "sport"}, {"name", "运动"}, {"tagid", 112815}}});
        QVERIFY(router.navigate("discover-flow"));
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::DiscoverFlow,
            QJsonObject{{"songs", QJsonArray{domainSong(1), domainSong(2)}}});
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const auto &messages) {
            for (const auto &message : messages)
                warnings.append(message.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import EchoMusic.Shell
            import EchoMusic.Theme
            ApplicationWindow {
                id: root
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 1150; height: 800
                Rectangle { anchors.fill: parent; color: Theme.main }
                Item {
                    width: parent.width / root.settings.uiScale
                    height: parent.height / root.settings.uiScale
                    scale: root.settings.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: root.router; settings: root.settings }
                }
            })",
                          QUrl("qrc:/concept-upgrade-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto click = [&](QQuickItem *item) {
            const auto point = item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        };
        const auto artifacts = qEnvironmentVariable("ECHO_CONCEPT_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto zoom : {1., 1.25}) {
                settings.resetZoom();
                while (settings.uiScale() + .001 < zoom)
                    settings.zoomIn();
                QQuickItem *button = nullptr;
                QTRY_VERIFY(
                    (button = findVisual(window->contentItem(), "freeListenScenePickerButton")));
                auto *modeSelect = findVisual(window->contentItem(), "freeListenModeSelect");
                QVERIFY(modeSelect);
                QVERIFY(Test::prepareNativeInput(window));
                QVERIFY(Test::settleNativeItem(modeSelect));
                click(modeSelect);
                QQuickItem *classic = nullptr;
                QTRY_VERIFY((classic = findVisual(window->contentItem(), "selectOption-1")));
                QVERIFY(Test::settleNativeItem(classic));
                click(classic);
                QTRY_COMPARE(service.listenMode(), QString("classic"));
                QTRY_VERIFY(!button->isVisible());
                QTRY_VERIFY(!modeSelect->property("popup").value<QObject *>());
                DiscoveryServiceTestAccess::complete(
                    service, DiscoveryService::DiscoverFlow,
                    QJsonObject{{"songs", QJsonArray{domainSong(301), domainSong(302),
                                                     domainSong(303), domainSong(304)}}});
                QTRY_COMPARE(service.discoverFlow()
                                 ->data(service.discoverFlow()->index(0), SongCatalogModel::Title)
                                 .toString(),
                             QString("中文 Song"));
                QVERIFY(Test::settleNativeItem(modeSelect));
                const auto modeArtifacts = qEnvironmentVariable("ECHO_CONCEPT_MODES_ARTIFACTS");
                if (!modeArtifacts.isEmpty()) {
                    QVERIFY(QDir().mkpath(modeArtifacts));
                    QVERIFY(window->grabWindow().save(
                        modeArtifacts + QString("/classic-%1-%2.png").arg(int(mode)).arg(zoom)));
                }
                QVERIFY(Test::settleNativeItem(modeSelect));
                click(modeSelect);
                QQuickItem *standard = nullptr;
                QTRY_VERIFY((standard = findVisual(window->contentItem(), "selectOption-0")));
                QVERIFY(Test::settleNativeItem(standard));
                click(standard);
                QTRY_COMPARE(service.listenMode(), QString("standard"));
                QTRY_VERIFY(button->isVisible());
                QTRY_VERIFY(!modeSelect->property("popup").value<QObject *>());
                QJsonArray standardSongs;
                for (int i = 1; i <= 30; ++i)
                    standardSongs.append(domainSong(i));
                DiscoveryServiceTestAccess::complete(service, DiscoveryService::DiscoverFlow,
                                                     QJsonObject{{"songs", standardSongs}});
                QTRY_COMPARE(service.discoverFlow()
                                 ->data(service.discoverFlow()->index(0), SongCatalogModel::Title)
                                 .toString(),
                             QString("中文 Song"));
                QVERIFY(Test::settleNativeItem(modeSelect));
                if (!modeArtifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        modeArtifacts + QString("/standard-%1-%2.png").arg(int(mode)).arg(zoom)));
                QVERIFY(!findVisualOwnerObject(window->contentItem(), "freeListenScenePicker"));
                QVERIFY(Test::prepareNativeInput(window));
                click(button);
                QPointer<QObject> popup;
                QTRY_VERIFY((
                    popup = findVisualOwnerObject(window->contentItem(), "freeListenScenePicker")));
                QTRY_VERIFY(popup->property("opened").toBool());
                if (QGuiApplication::platformName() != "offscreen") {
                    Test::FrameSpy frame(window);
                    window->requestUpdate();
                    QTRY_VERIFY(!frame.isEmpty());
                }
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/scene-%1-%2.png").arg(int(mode)).arg(zoom)));
                QQuickItem *option = nullptr;
                QTRY_VERIFY((option = findVisual(window->contentItem(), "option-focus")));
                QVERIFY(Test::settleNativeItem(option));
                click(option);
                QTRY_COMPARE(service.sceneId(), QString("focus"));
                QTRY_VERIFY(popup.isNull());
                click(button);
                QTRY_VERIFY((
                    popup = findVisualOwnerObject(window->contentItem(), "freeListenScenePicker")));
                QTRY_VERIFY(popup->property("opened").toBool());
                if (QGuiApplication::platformName() != "offscreen") {
                    Test::FrameSpy frame(window);
                    window->requestUpdate();
                    QTRY_VERIFY(!frame.isEmpty());
                }
                QTest::keyClick(window, Qt::Key_Escape);
                QTRY_VERIFY(popup.isNull());
                QVERIFY(router.navigate("new-song"));
                QJsonArray songs;
                for (int i = 1; i <= 30; ++i)
                    songs.append(domainSong(i));
                auto *card = service.newSongsCard();
                card->tabCard()->acceptPage({{"songs", songs}, {"total", 30}},
                                            api.sessionRevision());
                QQuickItem *tabs = nullptr;
                QTRY_VERIFY((tabs = findVisual(window->contentItem(), "newSongTabs")));
                QTRY_VERIFY(findVisual(window->contentItem(), "newSongTabJapanese"));
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/new-%1-%2.png").arg(int(mode)).arg(zoom)));
                if (QGuiApplication::platformName() != "offscreen") {
                    Test::FrameSpy frame(window);
                    window->requestUpdate();
                    QTRY_VERIFY(!frame.isEmpty());
                }
                auto *japanese = findVisual(window->contentItem(), "newSongTabJapanese");
                click(japanese);
                QTRY_COMPARE(card->tab(), 4);
                card->tabCard()->acceptPage({{"songs", songs}, {"total", 30}},
                                            api.sessionRevision());
                auto *all = findVisual(window->contentItem(), "newSongTabAll");
                click(all);
                QTRY_COMPARE(card->tab(), 0);
                QCOMPARE(card->collection()->totalCount(), 30);
                QVERIFY(router.navigate("discover-flow"));
            }
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void conceptScenesPersistAndNewSongTabsKeepIndependentPages()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("discovery/freeListenScene", "focus");
        ApiClient api(DeviceIdentity::temporary());
        QList<QJsonObject> requests;
        const auto interceptor = api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                requests.append(request);
                const auto operation = request["operation"].toString();
                const auto query = request["query"].toObject();
                QJsonValue value;
                if (operation == "ai_free_scene") {
                    value = QJsonArray{
                        QJsonObject{{"id", "focus"}, {"name", "专注"}, {"tagid", 112807}},
                        QJsonObject{{"id", "niche_radio"}, {"name", "小众Radio"}, {"tagid", -2}}};
                } else {
                    const int rank = query["rank_id"].toInt();
                    const int page = query["page"].toInt(1);
                    QJsonArray songs;
                    if (operation == "top_song") {
                        if (page == 1)
                            songs = {domainSong(rank + 1), domainSong(rank + 2)};
                        if (page == 2)
                            songs = {domainSong(rank + 2), domainSong(rank + 3)};
                    } else
                        songs = {domainSong(operation == "ai_free_scene_recommend" ? 501 : 601)};
                    value = QJsonObject{{"songs", songs}, {"total", 100}, {"is_end", 1}};
                }
                const auto payload = value.isArray() ? QJsonDocument(value.toArray()).toJson()
                                                     : QJsonDocument(value.toObject()).toJson();
                QTimer::singleShot(0, &api,
                                   [done = std::move(done), payload] { done({0, payload}); });
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        PlaybackServiceTestAccess::hold(playback);
        DiscoveryService service(api, playback, account);
        service.setPreferences(&prefs);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, true);
        QVERIFY(!router.available("free-listen"));
        QVERIFY(router.navigate("discover-flow"));
        QTRY_COMPARE(service.sceneLabel(), QString("专注"));
        QTRY_COMPARE(service.discoverFlow()->totalCount(), 1);
        QCOMPARE(service.scenes().size(), 3);
        QCOMPARE(service.scenes().first().toMap()["name"].toString(), QString("默认"));
        QCOMPARE(requests.last()["operation"].toString(), QString("ai_free_scene_recommend"));
        QCOMPARE(requests.last()["query"].toObject()["tagid"].toInt(), 112807);
        service.selectScene("niche_radio");
        QTRY_COMPARE(requests.last()["operation"].toString(), QString("personal_fm"));
        QCOMPARE(requests.last()["query"].toObject()["mode"].toString(), QString("small"));
        QCOMPARE(prefs.value("discovery/freeListenScene").toString(), QString("niche_radio"));
        service.selectScene("");
        QTRY_COMPARE(requests.last()["operation"].toString(), QString("ai_recommend_song"));
        QTRY_COMPARE(service.state(DiscoveryService::DiscoverFlow), int(DiscoveryService::Ready));
        const auto before = requests.size();
        service.selectScene("missing-scene");
        QCOMPARE(requests.size(), before);
        QCOMPARE(service.sceneId(), QString{});
        QVERIFY(router.navigate("new-song"));
        auto *card = service.newSongsCard();
        QTRY_COMPARE(card->collection()->totalCount(), 2);
        QCOMPARE(card->tab(), 0);
        QCOMPARE(requests.last()["query"].toObject()["rank_id"].toInt(), 0);
        card->collection()->setQuery("1");
        card->collection()->toggleSelected("1");
        card->selectTab(1);
        card->selectTab(2); // Late completion of 华语 cannot replace 欧美.
        QTRY_COMPARE(card->status(), int(DiscoveryService::Ready));
        QCOMPARE(card->collection()->item(0)["resourceId"].toString(), QString("29"));
        const auto loadedRequests = requests.size();
        card->selectTab(1);
        QTRY_COMPARE(card->collection()->totalCount(), 2);
        QCOMPARE(card->collection()->item(0)["resourceId"].toString(), QString("21609"));
        QCOMPARE(requests.size(), loadedRequests);
        card->selectTab(0);
        QCOMPARE(card->collection()->query(), QString("1"));
        QCOMPARE(card->collection()->selectedIds(), QStringList{"1"});
        card->collection()->setQuery("no visible match");
        card->loadMore();
        QTRY_COMPARE(card->collection()->totalCount(), 3);
        QCOMPARE(requests.last()["query"].toObject()["page"].toInt(), 2);
        card->loadMore();
        QTRY_VERIFY(!card->hasMore());
        QCOMPARE(requests.last()["query"].toObject()["page"].toInt(), 3);
        const auto exhausted = requests.size();
        card->loadMore();
        QCOMPARE(requests.size(), exhausted);
        for (int tab = 3; tab < 5; ++tab) {
            card->selectTab(tab);
            QTRY_COMPARE(card->status(), int(DiscoveryService::Ready));
            QCOMPARE(card->collection()->totalCount(), 2);
        }
        auto *freeCard = service.recommendationCard("3107");
        freeCard->accept({{"title", "免费听"}, {"songs", QJsonArray{domainSong(1)}}});
        QCOMPARE(freeCard->title(), QString("概念免费听"));
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void freeListenAndDiscoverFlowPages()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        playback.attachLibrary(library, mutations);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        shell.acceptUserAgreement(); // These scenarios start after first-run consent.
        RouteController router;
        DiscoveryService service(api, playback, account);
        DiscoveryRouteCoordinator routes(service, router, false);
        // The two pages exist now, so both routes stop being unavailable.
        QVERIFY(!router.available("free-listen"));
        QVERIFY(router.available("new-song"));
        QVERIFY(router.available("discover-flow"));

        // FreeListen: one replace, and every distinct quality label is exposed.
        QVERIFY(router.navigate("recommendation-detail", {}, "3101"));
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::FreeListen, 201, true);
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::FreeListen,
            QJsonObject{{"songs", QJsonArray{domainSong(1), domainSong(2)}},
                        {"card_info", QJsonObject{{"card_title", "免费听"}}}},
            201);
        QCOMPARE(service.state(DiscoveryService::FreeListen), int(DiscoveryService::Ready));
        QCOMPARE(service.freeListen()->count(), 2);
        QVERIFY(service.freeListen()->item(0).contains("qualityTags"));
        QVERIFY(service.freeListen()->item(0).value("qualityTags").toList().contains("SQ"));
        // Size alone does not identify a playable quality resource or yield a label.
        const QJsonObject hashless{
            {"id", "9009"},
            {"hash", QString(32, '9')},
            {"title", "空 hash"},
            {"duration_ms", 1000},
            {"artists", QJsonArray{}},
            {"metadata", QJsonObject{{"resources", QJsonArray{QJsonObject{{"quality", "high"},
                                                                          {"hash", ""}}}}}}};
        service.freeListen()->replaceSongs({hashless});
        QVERIFY(!service.freeListen()->item(0).value("qualityTags").toList().contains("Hi-Res"));
        service.freeListen()->replaceSongs({domainSong(1), domainSong(2)});
        // DiscoverFlow follows the shared discovery source, never its own queue.
        QVERIFY(!service.discoverFlowActive());

        // DiscoverFlow: itemized replace, then two appends.
        QVERIFY(router.navigate("discover-flow"));
        DiscoveryServiceTestAccess::pending(service, DiscoveryService::DiscoverFlow, 301, true);
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::DiscoverFlow,
            QJsonObject{
                {"items",
                 QJsonArray{
                     QJsonObject{{"item_id", "a"}, {"alg_path", "alg-a"}, {"song", domainSong(10)}},
                     QJsonObject{
                         {"item_id", "b"}, {"alg_path", "alg-b"}, {"song", domainSong(11)}}}},
                {"unmapped_items", QJsonArray{}}},
            301);
        QCOMPARE(service.state(DiscoveryService::DiscoverFlow), int(DiscoveryService::Ready));
        QCOMPARE(service.discoverFlow()->count(), 2);
        DiscoveryServiceTestAccess::completeAppend(
            service, DiscoveryService::DiscoverFlow,
            QJsonObject{
                {"items", QJsonArray{QJsonObject{
                              {"item_id", "c"}, {"alg_path", "alg-c"}, {"song", domainSong(12)}}}},
                {"unmapped_items", QJsonArray{}}},
            302);
        QCOMPARE(service.discoverFlow()->count(), 3);
        // A batch of already-served rows adds nothing and raises the info notice.
        QSignalSpy notices(&service, &DiscoveryService::notice);
        DiscoveryServiceTestAccess::completeAppend(
            service, DiscoveryService::DiscoverFlow,
            QJsonObject{
                {"items", QJsonArray{QJsonObject{
                              {"item_id", "a"}, {"alg_path", "alg-a"}, {"song", domainSong(10)}}}},
                {"unmapped_items", QJsonArray{}}},
            303);
        QCOMPARE(service.discoverFlow()->count(), 3);
        QCOMPARE(notices.size(), 1);
        // A failed bottom preload keeps the served rows and stays usable.
        DiscoveryServiceTestAccess::failAppend(service, DiscoveryService::DiscoverFlow, 304);
        QCOMPARE(service.state(DiscoveryService::DiscoverFlow), int(DiscoveryService::Ready));
        QCOMPARE(service.discoverFlow()->count(), 3);
        // A successful replacement without items shows the no-recommendations error card.
        DiscoveryServiceTestAccess::complete(
            service, DiscoveryService::DiscoverFlow,
            QJsonObject{{"items", QJsonArray{}}, {"unmapped_items", QJsonArray{}}}, 305);
        QCOMPARE(service.state(DiscoveryService::DiscoverFlow), int(DiscoveryService::Error));
        QCOMPARE(service.error(DiscoveryService::DiscoverFlow), QStringLiteral("暂时没有推荐歌曲"));
        QCOMPARE(service.discoverFlow()->count(), 0);

        service.recommendationCard("3101")->accept(
            {{"songs", QJsonArray{domainSong(1), domainSong(2)}}});
        // Both pages load through the real RouteHost without QML warnings.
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
            import QtQuick.Window
            import EchoMusic.Shell
            import EchoMusic.Theme
            Window {
                id: testWindow
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 1150; height: 800
                Rectangle { anchors.fill: parent; color: Theme.main }
                Item {
                    width: parent.width / testWindow.settings.uiScale
                    height: parent.height / testWindow.settings.uiScale
                    scale: testWindow.settings.uiScale; transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: testWindow.router; settings: testWindow.settings }
                }
            })",
                          QUrl("qrc:/free-listen-flow-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(router.navigate("recommendation-detail", {}, "3101"));
        QTRY_VERIFY(findVisual(window->contentItem(), "freeListenPage"));
        auto *freePage = findVisual(window->contentItem(), "freeListenPage");
        auto *countRow = findVisual(freePage, "songCatalogCountRow");
        auto *countBadge = findVisual(freePage, "songCatalogCountBadge");
        auto *underline = findVisual(freePage, "songCatalogTabUnderline");
        QVERIFY(countRow && countBadge);
        QVERIFY(underline && underline->isVisible());
        QCOMPARE(underline->height(), 3.);
        QCOMPARE(underline->width(), 16.);
        QCOMPARE(countRow->property("text").toString(), QString("歌曲"));
        QVERIFY(countBadge->isVisible());
        QCOMPARE(countBadge->property("count").toInt(),
                 service.recommendationCard("3101")->collection()->totalCount());
        const auto tabArtifacts = qEnvironmentVariable("ECHO_FREE_LISTEN_TAB_ARTIFACTS");
        if (const auto width = qEnvironmentVariableIntValue("ECHO_FREE_LISTEN_TAB_WIDTH");
            width > 0)
            window->setWidth(width);
        if (!tabArtifacts.isEmpty())
            QVERIFY(QDir().mkpath(tabArtifacts));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const auto zoom : {1., 1.25}) {
                theme.setMode(mode);
                shell.resetZoom();
                if (zoom > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                QTest::qWait(80);
                // Leaving now destroys the view; each reopen owns new widgets.
                freePage = findVisual(window->contentItem(), "freeListenPage");
                QVERIFY(freePage);
                countRow = findVisual(freePage, "songCatalogCountRow");
                countBadge = findVisual(freePage, "songCatalogCountBadge");
                underline = findVisual(freePage, "songCatalogTabUnderline");
                QVERIFY(countRow && countBadge && underline);
                auto *textBox = countRow->property("textBox").value<QQuickItem *>();
                QVERIFY(textBox);
                QTRY_VERIFY(
                    qFuzzyCompare(underline->mapToItem(textBox, {underline->width() / 2, 0}).x(),
                                  textBox->width() / 2));
                QTRY_VERIFY(qAbs(textBox->mapToScene({0, textBox->height() / 2 - 1}).y() -
                                 countBadge->mapToScene({0, countBadge->height() / 2}).y()) < .001);
                const auto image = window->grabWindow();
                QVERIFY(!image.isNull());
                if (QGuiApplication::platformName() != "offscreen") {
                    const auto center = underline->mapToScene({underline->width() / 2, 1});
                    const auto ratio = qreal(image.width()) / window->width();
                    const auto pixel =
                        image.pixelColor(qRound(center.x() * ratio), qRound(center.y() * ratio));
                    QCOMPARE(pixel, theme.accent());
                    const auto titleInk =
                        Test::renderedInkCenter(image, window, textBox, theme.text());
                    const auto badgeInk =
                        Test::renderedInkCenter(image, window, countBadge,
                                                countBadge->property("foreground").value<QColor>());
                    QVERIFY(titleInk && badgeInk);
                    QVERIFY(qAbs(*titleInk - *badgeInk - zoom) <= zoom);
                }
                if (!tabArtifacts.isEmpty())
                    QVERIFY(image.save(tabArtifacts +
                                       QString("/free-listen-%1-%2.png").arg(int(mode)).arg(zoom)));
                // Use the production header button, then real checkbox/footer
                // input. Both first open and reopen must own a fresh Popup.
                QVERIFY(Test::prepareNativeInput(window));
                const auto popupCount = [&] {
                    QSet<QObject *> visited;
                    int count = 0;
                    const auto visit = [&](auto &&self, QObject *object) -> void {
                        if (!object || visited.contains(object))
                            return;
                        visited.insert(object);
                        count += object->inherits("QQuickPopup");
                        for (auto *child : object->children())
                            self(self, child);
                        if (auto *item = qobject_cast<QQuickItem *>(object))
                            for (auto *child : item->childItems())
                                self(self, child);
                    };
                    visit(visit, root.data());
                    return count;
                };
                QTRY_COMPARE(popupCount(), 0);
                for (int cycle = 0; cycle < 2; ++cycle) {
                    auto *entry = findVisual(freePage, "catalogBatch");
                    QVERIFY(entry && entry->isVisible() && entry->isEnabled());
                    QVERIFY(Test::prepareNativeInput(window));
                    const auto click = [&](QQuickItem *item) {
                        const auto point =
                            item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
                        Test::moveNativePointer(window, point);
                        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
                    };
                    click(entry);
                    QPointer<QObject> drawer;
                    QTRY_VERIFY((drawer = findVisualOwnerObject(window->contentItem(),
                                                                "discoveryBatchDrawer")));
                    QTRY_VERIFY(drawer->property("opened").toBool());
                    // Native Popup.opened precedes the nested footer Flow's
                    // layout polish after a scale change. Let rendered input
                    // geometry settle before mapping its button coordinates.
                    QTest::qWait(80);
                    QCOMPARE(popupCount(), 1);
                    QCOMPARE(service.recommendationCard("3101")->collection()->selectedCount(), 0);
                    auto *select = findVisual(window->contentItem(), "batchSelectAll");
                    QVERIFY(select);
                    click(select);
                    QTRY_COMPARE(service.recommendationCard("3101")->collection()->selectedCount(),
                                 2);
                    auto *footer = findVisual(window->contentItem(), "batchActions");
                    QVERIFY(footer);
                    QStringList labels;
                    for (auto *item : footer->childItems())
                        if (item->isVisible() && item->property("text").isValid())
                            labels.append(item->property("text").toString());
                    QCOMPARE(labels,
                             (QStringList{QStringLiteral("播放"), QStringLiteral("添加到")}));
                    QSignalSpy addRequested(playback.libraryActions(),
                                            &PlaybackLibraryActions::dialogRequested);
                    auto *add = findVisual(window->contentItem(), "batchAddTo");
                    QVERIFY(add && add->isEnabled());
                    QSignalSpy addClicked(add, SIGNAL(clicked()));
                    click(add);
                    QTRY_COMPARE(addClicked.size(), 1);
                    QTRY_COMPARE(addRequested.size(), 1);
                    if (!tabArtifacts.isEmpty() && cycle == 0)
                        QVERIFY(window->grabWindow().save(
                            tabArtifacts +
                            QString("/free-listen-batch-%1-%2.png").arg(int(mode)).arg(zoom)));
                    if (cycle == 0)
                        QTest::keyClick(window, Qt::Key_Escape);
                    else
                        QVERIFY(router.navigate("discover-flow"));
                    QTRY_VERIFY(drawer.isNull());
                    QTRY_COMPARE(popupCount(), 0);
                }
                QVERIFY(router.navigate("recommendation-detail", {}, "3101"));
                QTRY_VERIFY(findVisual(window->contentItem(), "freeListenPage"));
            }
        QVERIFY(router.navigate("discover-flow"));
        QTRY_VERIFY(findVisual(window->contentItem(), "discoverFlowPage"));
        QTRY_VERIFY(findVisual(window->contentItem(), "discoverFlowStage") ||
                    findVisual(window->contentItem(), "discoverFlowError"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void queuePersistsCatalogMetadata()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        PlaybackStorageWorker worker;
        QSignalSpy failures(&worker, &PlaybackStorageWorker::failed),
            loaded(&worker, &PlaybackStorageWorker::loaded);
        worker.initialize(path);
        const auto track = PlaybackTrack::fromDomain(domainSong(1));
        PlaybackQueueState state{"queue:test", "Catalog", {track}, 0, {}};
        worker.save(42, {state}, state.key);
        worker.record(42, track, 1500);
        worker.load(42, 7);
        QCOMPARE(failures.size(), 0);
        QCOMPARE(loaded.size(), 1);
        const auto states = loaded.first()[2].value<PlaybackQueueStates>();
        QCOMPARE(states.size(), 1);
        QCOMPARE(states[0].tracks.first().catalogMetadata, track.catalogMetadata);
        QCOMPARE(states[0].tracks.first().catalogPrivilege, 10u);
        worker.close();
        PlaybackStorageWorker reopened;
        QSignalSpy restored(&reopened, &PlaybackStorageWorker::loaded);
        reopened.initialize(path);
        reopened.load(42, 8);
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first()[2].value<PlaybackQueueStates>()[0].tracks.first().toDomain(),
                 track.toDomain());
        QCOMPARE(restored.first()[2]
                     .value<PlaybackQueueStates>()[0]
                     .tracks.first()
                     .catalogMetadata["source_file_name"]
                     .toString(),
                 QString("Artist 歌手 - 中文 Song (Live).mp3"));
        reopened.close();
        const auto name = QStringLiteral("discovery-history-check");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT p.snapshot FROM playback_history h JOIN "
                               "playback_history_payloads p ON p.payload_key=h.payload_key"));
            QVERIFY(query.next());
            QCOMPARE(QJsonDocument::fromJson(query.value(0).toByteArray()).object(),
                     track.toDomain());
            QVERIFY(query.exec("UPDATE playback_tracks SET catalog_metadata='[1]'"));
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        PlaybackStorageWorker damaged;
        QSignalSpy rejected(&damaged, &PlaybackStorageWorker::failed),
            invalidLoad(&damaged, &PlaybackStorageWorker::loaded);
        damaged.initialize(path);
        damaged.load(42, 9);
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(invalidLoad.size(), 0);
        damaged.close();
    }
    void partialCatalogFactsAndUnknownPrivilegesSurviveQueueAndHistory()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("partial.sqlite");
        auto song = domainSong(1);
        song["privilege"] = QJsonValue::Null;
        song["album_title"] = QJsonValue::Null;
        song["original_code"] = 3;
        song["duration_ms"] = QJsonValue::Null;
        auto artists = song["artists"].toArray();
        auto artist = artists.first().toObject();
        artist["id"] = QJsonValue::Null;
        artists[0] = artist;
        song["artists"] = artists;
        auto metadata = song["metadata"].toObject();
        metadata["resources"] = QJsonArray{
            QJsonObject{{"quality", "high"}, {"hash", QJsonValue::Null}, {"size_bytes", 12345}}};
        metadata["rights"] = QJsonObject{
            {"preview", QJsonObject{{"start_ms", 81000}, {"end_ms", QJsonValue::Null}}}};
        song["metadata"] = metadata;
        const auto track = PlaybackTrack::fromDomain(song);
        QVERIFY(track.toDomain()["privilege"].isNull());
        QVERIFY(track.toDomain()["duration_ms"].isNull());
        QCOMPARE(track.catalogMetadata["artist_refs"], song["artists"]);
        QVERIFY(track.catalogMetadata["album_title"].isNull());
        SongCatalogModel model;
        model.replaceSongs(QJsonArray{song});
        QCOMPARE(model.data(model.index(0), SongCatalogModel::QualityLabel).toString(), QString());
        PlaybackStorageWorker worker;
        QSignalSpy errors(&worker, &PlaybackStorageWorker::failed);
        worker.initialize(path);
        PlaybackQueueState state{"queue:partial", "Partial", {track}, 0, {}};
        worker.save(42, {state}, state.key);
        worker.record(42, track, 1000);
        worker.close();
        QCOMPARE(errors.size(), 0);
        PlaybackStorageWorker reopened;
        QSignalSpy loaded(&reopened, &PlaybackStorageWorker::loaded);
        reopened.initialize(path);
        reopened.load(42, 9);
        QCOMPARE(loaded.size(), 1);
        const auto restored = loaded.first()[2].value<PlaybackQueueStates>()[0].tracks[0];
        QCOMPARE(restored.toDomain(), track.toDomain());
        QVERIFY(restored.toDomain()["privilege"].isNull());
        QVERIFY(restored.toDomain()["duration_ms"].isNull());
        QVERIFY(restored.catalogMetadata["artist_refs"].toArray()[0].toObject()["id"].isNull());
        QCOMPARE(restored.catalogMetadata["resources"], metadata["resources"]);
        reopened.close();
        const auto connection = QStringLiteral("partial-facts-history-check");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT p.snapshot FROM playback_history h JOIN "
                               "playback_history_payloads p ON p.payload_key=h.payload_key"));
            QVERIFY(query.next());
            QCOMPARE(QJsonDocument::fromJson(query.value(0).toByteArray()).object(),
                     track.toDomain());
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);
    }
    void catalogExportsFullMetadataOnlyAtActionBoundary()
    {
        auto song = domainSong(901, "状态保留 Metadata");
        song["duration_ms"] = QJsonValue::Null;
        song["artists"] = QJsonArray{QJsonObject{{"id", "42"}, {"name", "歌手 Artist"}}};
        song["metadata"] = QJsonObject{
            {"resources", QJsonArray{QJsonObject{{"quality", "hi_res"}, {"hash", "lossless"}}}},
            {"cloud_source", QJsonObject{{"song_id", 12345}, {"opaque", "preserve"}}},
            {"originality_code", 1},
            {"unknown", QJsonValue::Null}};
        const auto expected = PlaybackTrack::fromDomain(song);
        SongCatalogModel catalog;
        catalog.replaceSongs({song});
        catalog.toggleSelected(expected.id);
        catalog.setQuery("Metadata");
        catalog.toggleSort(2);
        const auto links = catalog.data(catalog.index(0), SongCatalogModel::ArtistLinks).toList();
        QCOMPARE(links, expected.artistLinks());
        QVERIFY(catalog.data(catalog.index(0), SongCatalogModel::Original).toBool());
        QVERIFY(
            catalog.data(catalog.index(0), SongCatalogModel::DurationText).toString().isEmpty());
        const auto exported = catalog.trackProjection(expected.id);
        QVERIFY(exported);
        QCOMPARE(exported->toDomain(), expected.toDomain());
        QCOMPARE(readCatalogTracks(&catalog).first().toDomain(), expected.toDomain());
        QCOMPARE(readCatalogTracks(&catalog, true).first().toDomain(), expected.toDomain());
        // Exporting does not replace the cached page's sorting/filter/selection.
        QCOMPARE(catalog.query(), QString("Metadata"));
        QCOMPARE(catalog.sortField(), 2);
        QCOMPARE(catalog.selectedCount(), 1);
        catalog.replaceCards(
            {QJsonObject{{"id", 1}, {"creator", "Creator"}, {"duration_ms", 1200}}});
        QVERIFY(catalog.data(catalog.index(0), SongCatalogModel::ArtistLinks).toList().isEmpty());
        QVERIFY(readCatalogTracks(&catalog).isEmpty());
    }
    void incompleteAndRepeatedCatalogIdsKeepEveryRow()
    {
        auto song = domainSong(1);
        auto partial = song;
        partial["id"] = "";
        partial["title"] = "缺失标识，保留标题";
        partial["duration_ms"] = QJsonValue::Null;
        SongCatalogModel model;
        model.replaceSongs(QJsonArray{song, song, partial, partial});
        QCOMPARE(model.count(), 4);
        QSet<QString> keys;
        for (int row = 0; row < model.count(); ++row) {
            const auto key = model.data(model.index(row), SongCatalogModel::ResourceId).toString();
            QVERIFY(!keys.contains(key));
            keys.insert(key);
            const auto track = model.trackProjection(key);
            QVERIFY(track.has_value());
            QCOMPARE(track->id, row < 2 ? song["id"].toString() : QString());
            if (row >= 2) {
                QVERIFY(!track->playable());
                QVERIFY(model.data(model.index(row), SongCatalogModel::DurationText)
                            .toString()
                            .isEmpty());
            }
        }
        model.appendSongs(QJsonArray{song, partial});
        QCOMPARE(model.count(), 6);
    }
    void upgradesOwnVersionOneSchema()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        // Reconstruct this application's real v1 schema by removing every
        // later additive column, preserving its original queue/history rows.
        PlaybackStorageWorker seed;
        seed.initialize(path);
        const auto track = PlaybackTrack::fromDomain(domainSong(1));
        PlaybackQueueState state{"queue:test", "Catalog", {track}, 0, {}};
        seed.save(42, {state}, state.key);
        seed.record(42, track, 1500);
        seed.close();
        const auto name = QStringLiteral("discovery-v1-check");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            for (const auto *sql :
                 {"DROP INDEX playback_queue_payload_ref",
                  "DROP INDEX playback_history_payload_ref",
                  "ALTER TABLE playback_tracks DROP COLUMN payload_key",
                  "ALTER TABLE playback_history DROP COLUMN payload_key",
                  "DROP TABLE playback_song_payloads", "DROP TABLE playback_history_payloads",
                  "ALTER TABLE playback_tracks DROP COLUMN catalog_metadata",
                  "ALTER TABLE playback_tracks DROP COLUMN catalog_privilege",
                  "ALTER TABLE playback_history DROP COLUMN track_snapshot",
                  "ALTER TABLE playback_accounts DROP COLUMN last_local_queue",
                  "ALTER TABLE playback_queues DROP COLUMN last_used",
                  "ALTER TABLE playback_accounts DROP COLUMN position_ms",
                  "ALTER TABLE playback_history DROP COLUMN source",
                  "DROP TABLE playback_queue_usage", "DROP TABLE playback_fm_profile",
                  "DROP TABLE playback_fm_garbage", "PRAGMA user_version=1"})
                QVERIFY2(query.exec(sql), sql);
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        PlaybackStorageWorker upgraded;
        QSignalSpy failures(&upgraded, &PlaybackStorageWorker::failed),
            loaded(&upgraded, &PlaybackStorageWorker::loaded);
        upgraded.initialize(path);
        upgraded.load(42, 10);
        QCOMPARE(failures.size(), 0);
        QCOMPARE(loaded.size(), 1);
        const auto oldTrack = loaded.first()[2].value<PlaybackQueueStates>()[0].tracks.first();
        QCOMPARE(oldTrack.title, track.title);
        QVERIFY(oldTrack.catalogMetadata.isEmpty());
        QCOMPARE(oldTrack.catalogPrivilege, 0u);
        upgraded.save(42, {state}, state.key);
        loaded.clear();
        upgraded.load(42, 11);
        QCOMPARE(loaded.first()[2].value<PlaybackQueueStates>()[0].tracks.first().catalogMetadata,
                 track.catalogMetadata);
        upgraded.close();
    }
    void liveDiscoveryPlaybackThroughQtService()
    {
        if (qEnvironmentVariable("ECHO_LIVE_DISCOVERY_PLAYBACK") != "1")
            QSKIP("Opt-in current-account discovery/playback; credentials only in memory");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        ApiClient api(DeviceIdentity{identity["mid"].toString(), identity["dfid"].toString(),
                                     identity["guid"].toString(), identity["mac"].toString(),
                                     identity["device_name"].toString(), "-", "-"});
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        NetworkPreferences network(prefs, api);
        QVERIFY(network.transportAvailable());
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                               identity["token"].toString(), identity["t1"].toString()));
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        DiscoveryService service(api, playback, account);
        service.setPage("home", "live-home", true);
        QTRY_VERIFY_WITH_TIMEOUT(
            service.state(DiscoveryService::Style) != DiscoveryService::Loading, 45000);
        QVERIFY2(service.state(DiscoveryService::Style) == DiscoveryService::Ready,
                 qPrintable(service.error(DiscoveryService::Style)));
        const auto tracks = readCatalogTracks(service.styleSongs());
        QVERIFY(!tracks.isEmpty());
        QVERIFY(tracks.first().playable());
        service.play(service.styleSongs(), tracks.first().id, false);
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(), "Actual discovery source/decoder failed");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 200, 15000);
        QCOMPARE(playback.currentTrack().id, tracks.first().id);
        QCOMPARE(playback.currentTrack().catalogMetadata, tracks.first().catalogMetadata);
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        service.setPage("recommend-songs", "live-daily", true);
        QTRY_COMPARE_WITH_TIMEOUT(service.state(DiscoveryService::Daily),
                                  int(DiscoveryService::Ready), 45000);
        QVERIFY(service.dailySongs()->count() > 0);
        service.setPage("ranking", "live-rank", true);
        QTRY_COMPARE_WITH_TIMEOUT(service.state(DiscoveryService::RankSongs),
                                  int(DiscoveryService::Ready), 45000);
        const auto ranks = readCatalogTracks(service.rankingSongs());
        QVERIFY(!ranks.isEmpty());
        service.play(service.rankingSongs(), ranks.first().id, false);
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(), "Actual rank source/decoder failed");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 200, 15000);
        QCOMPARE(playback.currentTrack().catalogMetadata, ranks.first().catalogMetadata);
        QVERIFY(playback.currentTrack().catalogMetadata["ranking"].isObject());
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }

    void recommendedAndCategoryRoutesLoadOnlyTheirCatalogs()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QStringList operations;
        const auto interceptor = api.addInterceptor(1, [&](const QJsonObject &request,
                                                           ApiInterceptNext,
                                                           ApiInterceptDone done) {
            const auto operation = request["operation"].toString();
            operations.append(operation);
            QByteArray payload = "[]";
            if (operation == "top_album")
                payload =
                    R"({"regions":{"chn":[{"id":"A","title":"Album"}],"eur":[{"id":"B","title":"Other"}]}})";
            else if (operation == "playlist_tags")
                payload = R"([{"name":"分类","children":[{"id":"sample","name":"分类一"}]}])";
            else if (operation == "top_playlist" || operation == "top_ip")
                payload = R"([{"id":"P","title":"Playlist"}])";
            QTimer::singleShot(0, &api, [done = std::move(done), payload] { done({0, payload}); });
            return std::function<void()>{};
        });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DiscoveryService discovery(api, playback, account);
        DiscoveryRouteCoordinator routes(discovery, router, true);
        ExploreService service(api, playback, router, true);
        service.setDiscovery(&discovery);
        service.registerRoutes(router);
        QVERIFY(router.navigate("explore"));
        QTRY_COMPARE(service.albums()->count(), 2);
        QTRY_COMPARE(discovery.playlists()->count(), 1);
        QTRY_COMPARE(discovery.editors()->count(), 1);
        QCOMPARE(operations.count("playlist_tags"), 0);
        QCOMPARE(operations.count("top_playlist"), 1);
        QCOMPARE(operations.count("top_album"), 1);
        service.selectRegion("chn");
        QCOMPARE(service.albums()->count(), 1);
        QTest::qWait(20);
        QCOMPARE(operations.count("top_album"), 1);
        QVERIFY(router.navigate("playlist-categories"));
        QTRY_COMPARE(service.category(), QString("sample"));
        QTRY_COMPARE(service.cards()->count(), 1);
        QCOMPARE(operations.count("playlist_tags"), 1);
        QCOMPARE(operations.count("top_playlist"), 2);
        QCOMPARE(operations.count("top_album"), 1);
        router.back();
        QTest::qWait(30);
        QCOMPARE(service.region(), QString("chn"));
        QCOMPARE(operations.count("playlist_tags"), 1);
        QCOMPARE(operations.count("top_playlist"), 2);
        QCOMPARE(operations.count("top_album"), 1);
        discovery.shutdown();
        service.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE(drain.size(), 1);
        api.shutdown();
    }

    void artistDirectoryUsesSharedLoadingCards_data()
    {
        QTest::addColumn<bool>("compact");
        QTest::newRow("light-wide") << false;
        QTest::newRow("dark-125-narrow") << true;
    }
    void artistDirectoryUsesSharedLoadingCards()
    {
        QFETCH(bool, compact);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("ui/motionEnabled", false);
        ApiClient api(DeviceIdentity::temporary());
        int reads = 0;
        const auto interceptor =
            api.addInterceptor(1, [&](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
                ++reads;
                return std::function<void()>{};
            });
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DiscoveryService discovery(api, playback, account);
        DiscoveryRouteCoordinator routes(discovery, router, true);
        ExploreService service(api, playback, router, true);
        service.setDiscovery(&discovery);
        service.registerRoutes(router);
        ThemeStore theme(prefs);
        theme.setMode(compact ? ThemeStore::Dark : ThemeStore::Light);
        ShellSettings shell(prefs);
        if (compact)
            for (int step = 0; step < 5; ++step)
                shell.zoomIn();
        QQmlEngine engine;
        QQmlIncubationController incubation;
        engine.setIncubationController(&incubation);
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1150; height: 800
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width/window.settings.uiScale; height: parent.height/window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/artist-loading-cards.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        if (compact)
            window->setWidth(850);
        QVERIFY(router.navigate("artist-recommendations"));
        QQuickItem *loading = nullptr;
        QQuickItem *construction = nullptr;
        QTRY_VERIFY((construction = findVisual(window->contentItem(), "routeLoadingSurface")));
        QVERIFY(construction->isVisible());
        QVERIFY(!findVisual(window->contentItem(), "artistRecommendationsPage"));
        QVERIFY(construction->property("cards").toBool());
        QVERIFY(construction->property("artistCards").toBool());
        QPointer<QQuickItem> retiredConstruction = construction;
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return (loading = findVisual(window->contentItem(), "exploreArtistLoading"));
        })());
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return !retiredConstruction;
        })());
        QTRY_VERIFY(reads > 0 && service.loading());
        QVERIFY(loading->isVisible());
        QCOMPARE(loading->property("count").toInt(), loading->property("columns").toInt() * 2);
        QVERIFY(loading->property("artist").toBool());
        const auto presented = [loading] {
            qreal opacity = 1.;
            for (auto *item = loading; item; item = item->parentItem())
                opacity *= item->isVisible() ? item->opacity() : 0.;
            return opacity > .99;
        };
        QTRY_VERIFY(presented());
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        const auto artifacts = qEnvironmentVariable("ECHO_DISCOVERY_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(frame.save(artifacts + "/artist-loading-" + QTest::currentDataTag() + ".png"));
        }
        ExploreServiceTestAccess::complete(
            service, ExploreService::Artists,
            QJsonObject{
                {"groups",
                 QJsonArray{QJsonObject{
                     {"label", "热门"},
                     {"artists", QJsonArray{QJsonObject{{"id", "20"}, {"title", "Artist"}}}}}}}});
        QTRY_VERIFY(!loading->isVisible());
        QTRY_COMPARE(loading->property("count").toInt(), 0);
        QCOMPARE(service.artists()->count(), 1);
        service.retry();
        QVERIFY(service.loading());
        QVERIFY(!loading->isVisible()); // Existing cards survive a warm read.
        QCOMPARE(warnings.count(), 0);
        root.reset();
        service.shutdown();
        discovery.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void exploreProjectionsTabIdentityAndRetiredRequests()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ExploreService service(api, playback, router, false);
        DiscoveryService discovery(api, playback, account);
        service.setDiscovery(&discovery);
        service.registerRoutes(router);
        QVERIFY(router.navigate("explore"));
        QCOMPARE(service.tab(), 0);
        QVERIFY(router.navigate("playlist-categories"));
        QCOMPARE(service.tab(), 1);
        ExploreServiceTestAccess::complete(
            service, ExploreService::Playlists,
            QJsonArray{QJsonObject{{"id", "P"}, {"title", "Playlist"}}});
        ExploreServiceTestAccess::complete(
            service, ExploreService::Albums,
            QJsonObject{
                {"regions",
                 QJsonObject{{"chn", QJsonArray{QJsonObject{{"id", "A"}, {"title", "Album"}}}}}}});
        QCOMPARE(service.cards()->count(), 1);
        QCOMPARE(service.cards()->item(0)["resourceId"].toString(), "P");
        QCOMPARE(service.albums()->count(), 1);
        ExploreServiceTestAccess::pending(service, ExploreService::Playlists, 711);
        QVERIFY(router.navigate("artist-recommendations"));
        QCOMPARE(service.tab(), 4);
        ExploreServiceTestAccess::retired(service, 711, {{"id", "stale"}});
        ExploreServiceTestAccess::complete(
            service, ExploreService::Artists,
            QJsonObject{
                {"groups",
                 QJsonArray{QJsonObject{
                     {"label", "热门"},
                     {"artists", QJsonArray{QJsonObject{{"id", "20"}, {"title", "Artist"}}}}}}}});
        QCOMPARE(service.artists()->count(), 1);
        QCOMPARE(service.artists()->index(0).data(SongCatalogModel::ResourceId).toString(), "20");
        router.back();
        QCOMPARE(service.tab(), 1);
        QCOMPARE(service.cards()->item(0)["resourceId"].toString(), "P");
        api.advanceSession();
        QCOMPARE(service.cards()->count(), 0);
        QCOMPARE(service.albums()->count(), 0);
        service.shutdown();
        discovery.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }

    void playlistCarouselRestoresAndStaysSingleRow()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive carousel regression");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        SongCatalogModel cards;
        QJsonArray entries;
        for (int i = 0; i < 1000; ++i)
            entries.append(QJsonObject{{"id", QString::number(i + 1)},
                                       {"title", QString("Playlist %1").arg(i)},
                                       {"cover_url", QString("image://home/item-%1").arg(i)}});
        cards.replaceCards(entries);
        RouteController router;
        EchoPageStateStore state;
        state.save("playlist-carousel-test", {{"index", 600}});
        QQmlEngine engine;
        theme.attachToEngine(engine);
        auto *images = new ArtistImageRequests;
        engine.addImageProvider("home", images);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Discovery
import EchoMusic.Shell
import EchoMusic.Music
Window {
 id: host; visible: true; width: 1100; height: 500
 required property SongCatalogModel cards
 required property RouteController router
 required property var stateStore
 Item {
  anchors.fill: parent; EchoPageState.scope: host.stateStore
  Flickable {
   id: scroll; anchors.fill: parent; contentHeight: 1000
   PlaylistCollectionSection {
    objectName: "strip"; x:40; width:1000; height:implicitHeight
    stateKey:"test"; heading:"推荐歌单"; collection:host.cards
    router:host.router; scrollView:scroll; contentTop:0
   }
  }
 }
})",
                          QUrl("qrc:/playlist-carousel-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"cards", QVariant::fromValue(&cards)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"stateStore", QVariant::fromValue(&state)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QQuickItem *view = nullptr;
        QTRY_VERIFY((view = findVisual(window->contentItem(), "playlistCarousel-test")));
        QTRY_COMPARE(view->property("currentIndex").toInt(), 600);
        QTRY_VERIFY(!images->requested().isEmpty());
        for (const auto &id : images->requested())
            QVERIFY2(id.mid(QString("item-").size()).toInt() >= 598, qPrintable(id));
        auto *strip = findVisual(window->contentItem(), "strip");
        QVERIFY(strip);
        QVERIFY(strip->height() < 400);
        auto *card = findVisual(view, "contentDelegate");
        QVERIFY(card);
        QCOMPARE(card->height(), strip->property("cardWidth").toReal() + 70);
        QVERIFY(QMetaObject::invokeMethod(view, "step", Q_ARG(int, 1)));
        QTRY_COMPARE(state.load("playlist-carousel-test")["index"].toInt(), 601);
        strip->setProperty("loading", true);
        QTest::qWait(20);
        QCOMPARE(view->property("currentIndex").toInt(), 601);
        strip->setProperty("resourceActive", false);
        QTRY_VERIFY(!findVisual(window->contentItem(), "playlistCarousel-test"));
        strip->setProperty("resourceActive", true);
        QTRY_VERIFY((view = findVisual(window->contentItem(), "playlistCarousel-test")));
        QTRY_COMPARE(view->property("currentIndex").toInt(), 601);
        QCOMPARE(warnings.size(), 0);
    }

    void playlistGridStartsAtRestoredViewport()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive restored grid regression");
        QTemporaryDir dir;
        SettingsStore preferences(dir.filePath("prefs.ini"));
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        SongCatalogModel cards;
        QJsonArray entries;
        for (int i = 0; i < 1000; ++i)
            entries.append(QJsonObject{{"id", QString::number(i + 1)},
                                       {"title", QString("Playlist %1").arg(i)},
                                       {"cover_url", QString("image://home/item-%1").arg(i)}});
        cards.replaceCards(entries);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        auto *images = new ArtistImageRequests;
        engine.addImageProvider("home", images);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Music
Window {
 id: host; visible: true; width: 1200; height: 700
 required property SongCatalogModel source
 property int creations: 0
 property bool resources: true
 property alias regionView: region.view
 Flickable {
  id: outer; objectName: "restoredGridScroll"; anchors.fill: parent; contentWidth: width; contentHeight: region.height
  contentY: 12000
  EchoVirtualGridSection {
   id: region; anchors.left: parent.left; anchors.right: parent.right
   model: host.source; itemCount: host.source.count; columns: 6; cellHeight: 240
   scrollView: outer; contentTop: 0; resourceActive: host.resources
   delegate: ContentCard {
    width: region.cellWidth - 20; height: 220; durationText: ""
    Component.onCompleted: host.creations++
   }
  }
 }
})",
                          QUrl("qrc:/restored-playlist-grid.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"source", QVariant::fromValue(&cards)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        QTRY_VERIFY(images->requested().contains("item-300"));
        int minimum = 1000;
        for (const auto &name : images->requested())
            minimum = std::min(minimum, name.mid(5).toInt());
        qInfo() << "restored playlist grid first requested row" << minimum << "creations"
                << root->property("creations").toInt() << "requested images"
                << images->requested().size();
        QVERIFY2(minimum >= 280, "Restored viewport must not decode the catalog beginning");
        QVERIFY(root->property("creations").toInt() <= 90);
        QPointer<QObject> previous = root->property("regionView").value<QObject *>();
        QVERIFY(previous);
        root->setProperty("resources", false);
        QTRY_VERIFY(previous.isNull());
        root->setProperty("resources", true);
        QTRY_VERIFY(root->property("regionView").value<QObject *>());
        auto *scroll = findVisual(qobject_cast<QQuickWindow *>(root.data())->contentItem(),
                                  "restoredGridScroll");
        QVERIFY(scroll);
        scroll->setProperty("contentY", 0);
        QTRY_VERIFY(images->requested().contains("item-0"));
        scroll->setProperty("contentY", 24000);
        QTRY_VERIFY(images->requested().contains("item-600"));
        qInfo() << "playlist grid restore/top/deep creations"
                << root->property("creations").toInt();
        QVERIFY(root->property("creations").toInt() < 220);
    }

    void exploreSpacingAndScrollingHeadersStayBelowPinnedContent_data()
    {
        QTest::addColumn<int>("routeWidth");
        QTest::addColumn<double>("zoom");
        for (int width : {870, 1150})
            for (double scale : {1., 1.25})
                QTest::newRow(qPrintable(QString("w%1-zoom%2").arg(width).arg(scale)))
                    << width << scale;
    }

    void exploreSpacingAndScrollingHeadersStayBelowPinnedContent()
    {
        QFETCH(int, routeWidth);
        QFETCH(double, zoom);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        RouteController router;
        DiscoveryService discovery(api, playback, account);
        DiscoveryRouteCoordinator routes(discovery, router, false);
        ExploreService service(api, playback, router, false);
        service.setDiscovery(&discovery);
        service.registerRoutes(router);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import EchoMusic.Shell
import EchoMusic.Theme
Window {id:host;required property RouteController router;required property ShellSettings settings;visible:true;width:1150;height:800;Rectangle{anchors.fill:parent;color:Theme.main}Item{width:parent.width/host.settings.uiScale;height:parent.height/host.settings.uiScale;scale:host.settings.uiScale;transformOrigin:Item.TopLeft;RouteHost{anchors.fill:parent;router:host.router;settings:host.settings}}})",
                          QUrl("qrc:/playlist-square-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->resize(routeWidth, 800);
        if (zoom > 1.)
            for (int step = 0; step < 5; ++step)
                settings.zoomIn();
        auto checkEdges = [](QQuickItem *item, QQuickItem *page, qreal trailingGap = 0.) {
            QVERIFY(item && page);
            QTRY_COMPARE(item->mapToItem(page, QPointF()).x(), 24.);
            QTRY_VERIFY(qAbs(page->width() -
                             item->mapToItem(page, QPointF(item->width() - trailingGap, 0)).x() -
                             24.) < .01);
        };
        QVERIFY(router.navigate("explore"));
        QJsonArray cards;
        for (int i = 0; i < 60; ++i)
            cards.append(QJsonObject{{"id", QString::number(i + 1)}, {"title", "Playlist"}});
        DiscoveryServiceTestAccess::complete(discovery, DiscoveryService::Playlists, cards);
        DiscoveryServiceTestAccess::complete(discovery, DiscoveryService::Editors, cards);
        ExploreServiceTestAccess::complete(service, ExploreService::Albums,
                                           QJsonObject{{"regions", QJsonObject{{"chn", cards}}}});
        QTRY_VERIFY(findVisual(window->contentItem(), "playlistSquareView"));
        auto *filter = findVisual(window->contentItem(), "playlistRecommendationFilter");
        auto *recommended = findVisual(window->contentItem(), "playlistSection-recommended-0");
        QVERIFY(filter && recommended);
        auto *heading = findVisual(window->contentItem(), "playlistRecommendationHeading");
        auto *title = findVisual(window->contentItem(), "playlistRecommendationTitle");
        auto *description = findVisual(window->contentItem(), "playlistRecommendationDescription");
        QVERIFY(heading && title && description);
        auto *explorePage = findVisual(window->contentItem(), "playlistSquareView");
        checkEdges(heading, explorePage);
        for (const auto &section : {"recommended-0", "editors", "albums-chn"}) {
            auto *item = findVisual(explorePage, QString("playlistSection-") + section);
            if (item)
                checkEdges(item, explorePage);
        }
        QCOMPARE(description->mapToItem(heading, QPointF()).y() -
                     title->mapToItem(heading, QPointF(0, title->height())).y(),
                 5.);
        QTRY_COMPARE(recommended->mapToItem(explorePage, QPointF()).y() -
                         heading->mapToItem(explorePage, QPointF(0, heading->height())).y(),
                     32.);
        const auto capture = qEnvironmentVariable("ECHO_RECOMMENDATION_POLISH_ARTIFACTS");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            Test::FrameSpy frame(window);
            window->requestUpdate();
            QVERIFY(frame.wait(1000));
            QVERIFY(window->grabWindow().save(
                capture + QString("/playlist-heading-w%1-zoom%2.png").arg(routeWidth).arg(zoom)));
        }
        const auto filterBounds = filter->mapRectToItem(recommended, filter->boundingRect());
        QVERIFY(filterBounds.top() >= 16 - .01 && filterBounds.bottom() <= 52 + .01);
        QVERIFY(filterBounds.right() >= recommended->width() - 17);
        QVERIFY(Test::prepareNativeInput(window));
        for (int index : {1, 0}) {
            QVERIFY(QMetaObject::invokeMethod(filter, "openPopup"));
            QTRY_VERIFY(filter->property("popupActive").toBool());
            QQuickItem *choice = nullptr;
            QTRY_VERIFY((
                choice = findVisual(window->contentItem(), QString("selectOption-%1").arg(index))));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              choice->mapToScene(choice->boundingRect().center()).toPoint());
            QTRY_VERIFY(!filter->property("popupActive").toBool());
            QCOMPARE(discovery.category(), index ? QString("11292") : QString("0"));
        }
        QVERIFY(!findVisual(window->contentItem(), "playlistCategoryPickerButton"));
        auto *entry = findVisual(window->contentItem(), "playlistCategoriesEntry");
        QVERIFY(entry);
        QVERIFY(Test::prepareNativeInput(window));
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint());
        QTRY_COMPARE(router.current()->name(), QString("playlist-categories"));
        QTRY_VERIFY(findVisual(window->contentItem(), "playlistCategoriesPage"));
        QVERIFY(!findVisual(window->contentItem(), "playlistSquareView"));
        checkEdges(findVisual(window->contentItem(), "playlistCategoriesGrid"),
                   findVisual(window->contentItem(), "playlistCategoriesPage"), 20.);
        ExploreServiceTestAccess::complete(service, ExploreService::Playlists, cards);
        ExploreServiceTestAccess::complete(
            service, ExploreService::Categories,
            QJsonArray{QJsonObject{
                {"name", "分类"},
                {"children", QJsonArray{QJsonObject{{"id", "sample-a"}, {"name", "分类一"}},
                                        QJsonObject{{"id", "sample-b"}, {"name", "分类二"}}}}}});
        auto *categoryButton = findVisual(window->contentItem(), "playlistCategoryPickerButton");
        QVERIFY(categoryButton);
        QVERIFY(Test::prepareNativeInput(window));
        Test::FrameSpy pickerFrame(window);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            categoryButton
                ->mapToScene(QPointF(categoryButton->width() / 2, categoryButton->height() / 2))
                .toPoint());
        QPointer<QObject> picker;
        QTRY_VERIFY(
            (picker = findVisualOwnerObject(window->contentItem(), "playlistCategoryPicker")));
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_VERIFY(!pickerFrame.isEmpty());
        QVERIFY(!picker->property("multiple").toBool());
        auto *choice = findVisual(window->contentItem(), "option-sample-b");
        QVERIFY(choice);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            choice->mapToScene(QPointF(choice->width() / 2, choice->height() / 2)).toPoint());
        QTRY_COMPARE(service.category(), QString("sample-b"));
        QTRY_VERIFY(picker.isNull());
        QVERIFY(router.navigate("artist-recommendations"));
        QTRY_VERIFY(findVisual(window->contentItem(), "artistRecommendationsPage"));
        QVERIFY(!findVisual(window->contentItem(), "playlistSquareView"));
        checkEdges(findVisual(window->contentItem(), "exploreArtistDirectory"),
                   findVisual(window->contentItem(), "artistRecommendationsPage"), 20.);
        QVERIFY2(warnings.isEmpty(),
                 qPrintable(warnings.isEmpty() ? QString{}
                                               : warnings.first().toList().first().toString()));
        root.reset();
        discovery.shutdown();
        service.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }

    void nativeRecommendationPages()
    {
        if (!qEnvironmentVariableIsSet("ECHO_RECOMMENDATION_LIVE_INPUT"))
            QSKIP("Opt-in current account read-only recommendation/UI capture");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        ApiClient api(DeviceIdentity{identity["mid"].toString(), identity["dfid"].toString(),
                                     identity["guid"].toString(), identity["mac"].toString(),
                                     identity["device_name"].toString(), "-", "-"});
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        NetworkPreferences network(prefs, api);
        QVERIFY(network.transportAvailable());
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                               identity["token"].toString(), identity["t1"].toString()));
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        SessionDatabase cache(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(cache);
        playback.attachMetadata(metadata);
        ThemeStore theme(prefs);
        ShellSettings settings(prefs);
        settings.acceptUserAgreement();
        RouteController router;
        DiscoveryService discovery(api, playback, account);
        discovery.setPreferences(&prefs);
        DiscoveryRouteCoordinator routes(discovery, router, true);
        ExploreService explore(api, playback, router, true);
        explore.setDiscovery(&discovery);
        explore.registerRoutes(router);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        QObject observer;
        connect(&engine, &QQmlEngine::warnings, &observer, [&](const auto &messages) {
            for (const auto &m : messages)
                warnings.append(m.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Shell
import EchoMusic.Theme
ApplicationWindow { id:host;required property RouteController router;required property ShellSettings settings;visible:true;width:1150;height:800;color:Theme.main
 Item {width:parent.width/host.settings.uiScale;height:parent.height/host.settings.uiScale;scale:host.settings.uiScale;transformOrigin:Item.TopLeft;RouteHost{anchors.fill:parent;router:host.router;settings:host.settings}}
})",
                          QUrl("qrc:/live-recommendation-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        const auto artifacts = qEnvironmentVariable("ECHO_RECOMMENDATION_ARTIFACTS");
        if (!artifacts.isEmpty())
            QDir().mkpath(artifacts);
        const auto capture = [&](const QString &file, const QString &pageName) {
            QVERIFY(Test::prepareNativeInput(window));
            QQuickItem *visiblePage = nullptr;
            QTRY_VERIFY((visiblePage = findVisual(window->contentItem(), pageName)));
            const auto presented = [&] {
                for (auto *item = visiblePage; item; item = item->parentItem())
                    if (!item->isVisible() || item->opacity() < .999)
                        return false;
                return true;
            };
            QTRY_VERIFY(presented());
            Test::FrameSpy frames(window);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            QSet<QRgb> colors;
            for (int y = 0; y < image.height(); y += 16)
                for (int x = 0; x < image.width(); x += 16)
                    colors.insert(image.pixel(x, y));
            QVERIFY(colors.size() > 8);
            if (!artifacts.isEmpty())
                image.save(artifacts + "/" + file);
        };
        for (bool dark : {false, true})
            for (int zoom : {100, 125}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                settings.resetZoom();
                if (zoom == 125)
                    for (int i = 0; i < 5; ++i)
                        settings.zoomIn();
                QVERIFY(router.navigate("home"));
                QTRY_VERIFY(findVisual(window->contentItem(), "recommendationCardsView"));
                auto *view = findVisual(window->contentItem(), "recommendationCardsView");
                view->setProperty("contentY", -108.);
                QTRY_COMPARE_WITH_TIMEOUT(discovery.recommendationCards()->find("daily")->status(),
                                          int(DiscoveryService::Ready), 45000);
                QTRY_COMPARE_WITH_TIMEOUT(discovery.recommendationCards()->find("style")->status(),
                                          int(DiscoveryService::Ready), 45000);
                for (int i = 0; i < 2; ++i) {
                    auto *card = discovery.recommendationCards()->at(i);
                    QTRY_COMPARE_WITH_TIMEOUT(card->status(), int(DiscoveryService::Ready), 45000);
                    for (int row = 0; row < std::min(6, card->collection()->count()); ++row)
                        QTRY_VERIFY(
                            !card->collection()
                                 ->data(card->collection()->index(row), SongCatalogModel::Title)
                                 .toString()
                                 .isEmpty());
                }
                QTRY_COMPARE(previewPresentationError(window->contentItem()), QString());
                capture(QString("/songs-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom).mid(1),
                        "homePage");
                for (int row = 2; row < discovery.recommendationCards()->count(); ++row) {
                    QVERIFY(QMetaObject::invokeMethod(view, "positionViewAtIndex", Q_ARG(int, row),
                                                      Q_ARG(int, 0)));
                    {
                        auto *card = discovery.recommendationCards()->at(row);
                        QTRY_VERIFY_WITH_TIMEOUT(card->status() >= 2, 45000);
                        QVERIFY2(card->status() == 2,
                                 qPrintable(card->title() + ": " + card->errorMessage()));
                    }
                }
                capture(
                    QString("/songs-tail-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom).mid(1),
                    "homePage");
                QVERIFY(router.navigate("recommendation-detail", {}, "3001"));
                QTRY_VERIFY(findVisual(window->contentItem(), "freeListenPage"));
                QVERIFY(discovery.detailCard()->collection()->count() > 0);
                capture(QString("/detail-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom).mid(1),
                        "freeListenPage");
                QVERIFY(router.navigate("explore"));
                QTRY_COMPARE_WITH_TIMEOUT(discovery.state(DiscoveryService::Playlists),
                                          int(DiscoveryService::Ready), 45000);
                QTRY_COMPARE_WITH_TIMEOUT(discovery.state(DiscoveryService::Editors),
                                          int(DiscoveryService::Ready), 45000);
                QTRY_VERIFY_WITH_TIMEOUT(!explore.loading(), 45000);
                QTRY_VERIFY(findVisual(window->contentItem(), "playlistSquareView"));
                capture(
                    QString("/playlists-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom).mid(1),
                    "explorePage");
                QVERIFY(router.navigate("ranking"));
                QTRY_COMPARE_WITH_TIMEOUT(discovery.state(DiscoveryService::RankSongs),
                                          int(DiscoveryService::Ready), 45000);
                QVERIFY(router.navigate("artist-recommendations"));
                QTRY_VERIFY_WITH_TIMEOUT(!explore.loading(), 45000);
                QVERIFY(explore.cards()->count() > 0);
                capture(QString("/artists-%1-%2.png").arg(dark ? "dark" : "light").arg(zoom).mid(1),
                        "artistRecommendationsPage");
            }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        discovery.shutdown();
        explore.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        QSignalSpy metadataDrained(&metadata, &SongMetadataService::closed);
        metadata.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(metadataDrained.size(), 1, 15000);
        QSignalSpy cacheDrained(&cache, &SessionDatabase::closed);
        cache.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(cacheDrained.size(), 1, 15000);
        api.shutdown();
    }
    void themedDateInkCentersInNativePixels()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setAccent(QColor("#c95532"));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Theme
import EchoMusic.Discovery
Window {
 id: window
 visible: true; width: 440; height: 300
 property real zoom: 1
 property real coverScale: 1
 property string day: "19"
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  x: 20; y: 20; scale: window.zoom; transformOrigin: Item.TopLeft
  DiscoveryThemedCover {
   objectName: "dateCover"; width: 150; height: 150; day: window.day
   scale: window.coverScale; transformOrigin: Item.TopLeft
  }
 }
})",
                          QUrl("qrc:/date-cover-native.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *cover = findVisual(window->contentItem(), "dateCover");
        QVERIFY(cover);
        const auto artifacts = qEnvironmentVariable("ECHO_DISCOVERY_ARTIFACTS");
        if (!artifacts.isEmpty())
            QDir().mkpath(artifacts);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const double zoom : {1., 1.25})
                for (const double size : {150., 32.})
                    for (const auto *day : {"1", "19", "31"}) {
                        root->setProperty("zoom", zoom);
                        root->setProperty("coverScale", size / 150.);
                        root->setProperty("day", day);
                        QTRY_COMPARE(cover->property("status").toInt(), 1);
                        QTest::qWait(50);
                        const auto image = window->grabWindow();
                        QVERIFY(!image.isNull());
                        const double ratio = double(image.width()) / window->width();
                        const auto scene = cover->mapRectToScene(cover->boundingRect());
                        const QRectF pixels(scene.topLeft() * ratio, scene.size() * ratio);
                        const auto ink = Test::renderedInkBounds(
                            image,
                            pixels
                                .adjusted(pixels.width() * .2, pixels.height() * .2,
                                          -pixels.width() * .2, -pixels.height() * .2)
                                .toAlignedRect(),
                            Qt::white);
                        QVERIFY(ink);
                        const QPointF center(ink->x() + ink->width() / 2.,
                                             ink->y() + ink->height() / 2.);
                        QVERIFY2(
                            qAbs(center.x() - pixels.center().x()) <= 1. &&
                                qAbs(center.y() - pixels.center().y()) <= 1.,
                            qPrintable(QString("day %1 size %2 zoom %3 ink %4,%5 expected %6,%7")
                                           .arg(day)
                                           .arg(size)
                                           .arg(zoom)
                                           .arg(center.x())
                                           .arg(center.y())
                                           .arg(pixels.center().x())
                                           .arg(pixels.center().y())));
                        if (!artifacts.isEmpty() && QString(day) == "19")
                            QVERIFY(image.save(
                                artifacts + QString("/date-%1-%2-%3.png")
                                                .arg(mode == ThemeStore::Light ? "light" : "dark")
                                                .arg(zoom)
                                                .arg(size)));
                    }
        }
    }
    void detailHeadersDistributeEveryMetadataRow()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        ThemeStore theme(prefs);
        ShellSettings shell(prefs);
        shell.acceptUserAgreement(); // These scenarios start after first-run consent.
        RouteController router;
        DiscoveryService service(api, playback, account);
        DiscoveryRouteCoordinator routes(service, router, false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList errors;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &warnings) {
            for (const auto &warning : warnings)
                errors.append(warning.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import EchoMusic.Shell
            import EchoMusic.Theme
            Window {
                id: testWindow
                required property RouteController router
                required property ShellSettings settings
                visible: true; width: 1150; height: 800
                Rectangle { anchors.fill: parent; color: Theme.main }
                Item {
                    width: parent.width / testWindow.settings.uiScale
                    height: parent.height / testWindow.settings.uiScale
                    scale: testWindow.settings.uiScale
                    transformOrigin: Item.TopLeft
                    RouteHost { anchors.fill: parent; router: testWindow.router; settings: testWindow.settings }
                }
            })",
                          QUrl("qrc:/discovery-detail-spacing-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto artifacts = qEnvironmentVariable("ECHO_DISCOVERY_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25})
                // Production minimum window 1100 minus the expanded 230px
                // sidebar leaves 870px for this routed page.
                for (int width : {1150, 870})
                    for (const QString &route :
                         {QStringLiteral("ranking"), QStringLiteral("recommend-songs")}) {
                        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                        shell.resetZoom();
                        if (scale > 1.)
                            for (int i = 0; i < 5; ++i)
                                shell.zoomIn();
                        window->resize(width, 800);
                        QVERIFY(router.navigate(route));
                        const auto pageName =
                            route == "ranking" ? "rankingPage" : "dailyRecommendPage";
                        QTRY_VERIFY(findVisual(window->contentItem(), pageName));
                        auto *page = findVisual(window->contentItem(), pageName);
                        for (bool optional : {true, false}) {
                            const bool intro = route == "ranking" && optional;
                            DiscoveryServiceTestAccess::seedDetailPresentation(service, intro,
                                                                               optional);
                            QTRY_VERIFY(findVisual(page, "songDetailHeader"));
                            auto *list = findVisual(page, "discoverySongs");
                            QVERIFY(list);
                            list->setProperty("contentY", -list->property("topMargin").toReal());
                            QTest::qWait(60);
                            auto *header = findVisual(page, "songDetailHeader");
                            QTRY_COMPARE(header->property("progress").toReal(), 0.);
                            auto *coverSlot = findVisual(header, "songDetailCoverSlot");
                            QVERIFY(coverSlot);
                            QCOMPARE(coverSlot->mapToItem(page, QPointF()).x(), 24.);
                            QCOMPARE(list->mapToItem(page, QPointF()).x(), 24.);
                            QVERIFY(qAbs(page->width() -
                                         list->mapToItem(page, QPointF(list->width(), 0)).x() -
                                         24.) < .01);
                            QList<QQuickItem *> rows;
                            for (const auto *name :
                                 {"songDetailTitleRow", "songDetailPrimaryDetails",
                                  "songDetailSecondaryDetails", "songDetailDescription",
                                  "songDetailActions"}) {
                                auto *item = findVisual(header, name);
                                QVERIFY(item);
                                if (item->isVisible())
                                    rows.append(item);
                            }
                            QCOMPARE(rows.size(), route == "ranking" && !intro ? 3 : 4);
                            for (auto *row : rows) {
                                const auto rect = row->mapRectToItem(header, row->boundingRect());
                                QVERIFY2(rect.right() <= header->width() - 23,
                                         qPrintable(QString("%1 %2 right %3 header %4")
                                                        .arg(route, row->objectName())
                                                        .arg(rect.right())
                                                        .arg(header->width())));
                            }
                            QList<qreal> gaps;
                            for (int i = 1; i < rows.size(); ++i) {
                                const auto before =
                                    rows[i - 1]->mapRectToItem(header, rows[i - 1]->boundingRect());
                                const auto after =
                                    rows[i]->mapRectToItem(header, rows[i]->boundingRect());
                                gaps.append(after.top() - before.bottom());
                            }
                            for (auto gap : gaps)
                                QVERIFY2(gap >= -1 && qAbs(gap - gaps.first()) <= 1.01,
                                         qPrintable(QString("%1 width%2 scale%3 gaps %4 / %5")
                                                        .arg(route)
                                                        .arg(width)
                                                        .arg(scale)
                                                        .arg(gaps.first())
                                                        .arg(gap)));
                            auto *cover = findVisual(header, "songDetailCoverSlot");
                            QVERIFY(cover);
                            const auto bottom = [](QQuickItem *item, QQuickItem *target) {
                                return item->mapRectToItem(target, item->boundingRect()).bottom();
                            };
                            QVERIFY(qAbs(bottom(rows.last(), header) - bottom(cover, header)) <= 1);
                            QCOMPARE(countVisual(header, "discoveryDetailMetadataField"),
                                     optional ? (intro ? 3 : 1) : 0);
                            const auto image = window->grabWindow();
                            QVERIFY(!image.isNull());
                            if (!artifacts.isEmpty())
                                QVERIFY(image.save(artifacts +
                                                   QString("/%1-%2-%3-w%4-%5.png")
                                                       .arg(route)
                                                       .arg(dark ? "dark" : "light")
                                                       .arg(scale)
                                                       .arg(width)
                                                       .arg(optional ? "full" : "minimal")));
                            // The same rows collapse without leaving metadata
                            // interactive or displacing the 32px title/cover.
                            list->setProperty("contentY", 500);
                            QTRY_VERIFY(!rows[1]->isVisible());
                            auto *title = rows.first();
                            QTRY_VERIFY2(
                                qAbs(title->height() - 32) < .01,
                                qPrintable(QString("route=%1 width=%2 zoom=%3 title=%4 progress=%5")
                                               .arg(route)
                                               .arg(width)
                                               .arg(scale)
                                               .arg(title->height())
                                               .arg(header->property("progress").toReal())));
                            QVERIFY(qAbs(title->mapToItem(header, QPointF{}).y() -
                                         cover->mapToItem(header, QPointF{}).y()) < .01);
                            list->setProperty("contentY", -list->property("topMargin").toReal());
                            QTRY_COMPARE(header->property("progress").toReal(), 0.);
                        }
                    }
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        service.shutdown();
        root.reset();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN_WRAPPER(DiscoveryTest, QTEST_MAIN_SETUP())
#include "DiscoveryTest.moc"
