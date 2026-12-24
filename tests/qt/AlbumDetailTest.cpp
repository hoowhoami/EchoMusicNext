#include "AlbumDetailService.h"
#include "NativeWindow.h"
#include "CatalogRead.h"
#include "SongMetadataService.h"
#include "NetworkPreferences.h"
#include "PlaybackService.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include <QAbstractItemModelTester>
#include <algorithm>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QImage>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include "SettingsStore.h"
#include <QTemporaryDir>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class AlbumDetailContextTestAccess
{
public:
    static void unionPending(AlbumDetailContext &c, quint64 id)
    {
        c.m_union = true;
        pending(c, id, 1);
        c.m_requests[id].aggregate = true;
    }
    static void pending(AlbumDetailContext &c, quint64 id, quint32 page)
    {
        c.m_requests.insert(id, {page, c.m_api.sessionRevision(), c.m_generation});
    }
    static void pendingAvatar(AlbumDetailContext &c, quint64 id)
    {
        c.m_avatarRequest = id;
        c.m_avatarArtistId = 3520;
        c.m_avatarPending = {0, c.m_api.sessionRevision(), c.m_generation};
    }
    static void finishPending(AlbumDetailContext &c, quint64 id)
    {
        c.m_requests.remove(id);
        emit c.changed();
    }
    static void accept(AlbumDetailContext &c, quint64 id, const QJsonObject &value)
    {
        c.accept(id, QJsonDocument(value).toJson());
    }
    static void seed(AlbumDetailContext &c, const QString &title,
                     const QString &description = QStringLiteral("专辑介绍 Description"))
    {
        c.m_detail = {{"id", 960399},
                      {"title", title},
                      {"artists", QJsonArray{QJsonObject{{"id", 3520}, {"name", "周杰伦"}},
                                             QJsonObject{{"id", 3521}, {"name", "方文山"}}}},
                      {"cover_url", "https://example.test/album.jpg"},
                      {"published_at", "2008-10-15"},
                      {"description", description},
                      {"language", "国语"},
                      {"category", "录音室专辑"}};
        c.m_actions.setQueueContext(title, "queue:album:" + c.m_route.resourceId());
        emit c.changed();
    }
    static void setDescription(AlbumDetailContext &c, const QString &description)
    {
        c.m_detail["description"] = description;
        emit c.changed();
    }
    static void setPublisher(AlbumDetailContext &c, const QString &publisher)
    {
        c.m_detail["publisher"] = publisher;
        emit c.changed();
    }
    static void setSize(AlbumDetailContext &c, quint32 size)
    {
        c.m_pageSize = size;
    }
    static void setCover(AlbumDetailContext &c, const QString &url)
    {
        c.m_detail["cover_url"] = url;
        emit c.changed();
    }
    static void fail(AlbumDetailContext &c, quint64 id)
    {
        c.fail(id, QByteArrayLiteral("{\"message\":\"sample album failure\"}"));
    }
    static int refreshPayloads(const AlbumDetailContext &c)
    {
        return c.m_refreshSongs.size();
    }
    static int stagedRows(const AlbumDetailContext &c)
    {
        return c.m_refreshRows.size();
    }
    static void markComplete(AlbumDetailContext &c)
    {
        c.m_complete = true;
        emit c.changed();
    }
};
} // namespace EchoMusic
namespace
{
QJsonObject albumSong(int id)
{
    return {{"id", QString::number(id)},
            {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
            {"title", "中文 Song " + QString::number(id)},
            {"artists", QJsonArray{QJsonObject{{"id", 1}, {"name", "歌手 Artist"}}}},
            {"album_id", "960399"},
            {"album_title", "专辑 Album"},
            {"duration_ms", 180000},
            {"cover_url", "https://example.test/cover.jpg"},
            {"privilege", 10},
            {"metadata",
             QJsonObject{{"disc", 1},
                         {"position", id},
                         {"has_accompaniment", 0},
                         {"accompaniment_code", 0},
                         {"payment_type", 3},
                         {"resources", QJsonArray{QJsonObject{
                                           {"quality", "flac"},
                                           {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
                                           {"size_bytes", 2048}}}}}}};
}
QJsonObject domainPage(int number, std::initializer_list<int> ids)
{
    QJsonArray items;
    for (int id : ids)
        items.append(QJsonObject{{"song", albumSong(id)},
                                 {"metadata", QJsonObject{}},
                                 {"disc", 1},
                                 {"position", id},
                                 {"has_accompaniment", 0},
                                 {"accompaniment_code", 0}});
    return {
        {"page", QJsonObject{{"page", number}, {"page_size", 2}, {"total", 7}, {"items", items}}},
        {"disc_count", 2}};
}
QQuickItem *albumVisual(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *found = albumVisual(child, name))
            return found;
    return nullptr;
}
QObject *albumObject(QObject *object, const QString &name)
{
    if (object->objectName() == name)
        return object;
    for (auto *child : object->children())
        if (auto *found = albumObject(child, name))
            return found;
    return nullptr;
}
int albumVisualCount(QQuickItem *item, const QString &name)
{
    int count = item->objectName() == name;
    for (auto *child : item->childItems())
        count += albumVisualCount(child, name);
    return count;
}
} // namespace
class AlbumDetailTest : public QObject
{
    Q_OBJECT
private slots:
    void unionPublishesAlbumAndTracksTogether()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        AlbumDetailContextTestAccess::unionPending(*context, 8501);
        QVERIFY(context->detailLoading() && context->songsLoading());
        auto value = domainPage(1, {1, 2});
        value["detail"] = QJsonObject{
            {"id", 960399},
            {"title", "专辑"},
            {"video_urls",
             QJsonArray{"https://example.test/first.mp4", "https://example.test/second.mp4"}},
            {"duration_ms", 360000},
            {"artists", QJsonArray{QJsonObject{
                            {"id", 1}, {"avatar_url", "https://example.test/artist.jpg"}}}}};
        AlbumDetailContextTestAccess::accept(*context, 8501, value);
        QVERIFY(context->complete());
        QCOMPARE(context->songs()->count(), 2);
        QCOMPARE(context->detail()["duration_ms"].toLongLong(), 360000);
        QCOMPARE(context->detail()["duration_text"].toString(), QString("6 分钟"));
        QVERIFY(!context->detail().contains("video_urls"));
        QObject surface;
        auto *video = context->artwork();
        video->setSurfaceActive(&surface, true);
        QCOMPARE(video->source(), QUrl("https://example.test/first.mp4"));
        video->nextSource(video->source());
        QCOMPARE(video->source(), QUrl("https://example.test/second.mp4"));
        video->setSurfaceActive(&surface, false);
        QVERIFY(playback.dynamicCover()->source().isEmpty());
        QCOMPARE(context->detail()["artists"].toList().first().toMap()["avatar_url"].toString(),
                 QString("https://example.test/artist.jpg"));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void refreshStagesSqlRecordsAndAtomicallyReplacesTheOldWindow()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        {
            SettingsStore prefs(dir.filePath("prefs.ini"));
            ApiClient api(DeviceIdentity::temporary());
            SongMetadataService metadata(api);
            metadata.enableSqlIndex(database);
            PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
            playback.attachMetadata(metadata);
            RouteController router;
            AlbumDetailService service(api, playback, router, false);
            service.registerRoutes(router);
            QVERIFY(router.navigate("album-detail", {}, "960399"));
            auto *context = service.contextFor(router.current());
            AlbumDetailContextTestAccess::seed(*context, "Album");
            AlbumDetailContextTestAccess::setSize(*context, 2);
            const auto respond = [&](quint64 request, int number, std::initializer_list<int> ids) {
                auto root = domainPage(number, ids);
                auto page = root.value("page").toObject();
                auto rows = page.value("items").toArray();
                for (int i = 0; i < rows.size(); ++i) {
                    auto row = rows[i].toObject();
                    row.insert("disc", QJsonValue::Null);
                    row.insert("metadata",
                               QJsonObject{{"opaque", QJsonValue::Null},
                                           {"resources", QJsonArray{QString(10000, 'r')}}});
                    rows[i] = row;
                }
                page.insert("items", rows);
                root.insert("page", page);
                AlbumDetailContextTestAccess::pending(*context, request, number);
                AlbumDetailContextTestAccess::accept(*context, request, root);
            };
            respond(11001, 1, {1, 2});
            respond(11002, 2, {3});
            QTRY_VERIFY(context->complete());
            QTRY_VERIFY(context->songs()->storageReady());
            QCOMPARE(context->songs()->totalCount(), 3);
            context->reload();
            respond(12001, 1, {7, 8});
            QTRY_COMPARE(AlbumDetailContextTestAccess::stagedRows(*context), 2);
            QCOMPARE(AlbumDetailContextTestAccess::refreshPayloads(*context), 0);
            QCOMPARE(readCatalogTracks(context->songs()).first().id, QString("1"));
            respond(12002, 2, {9});
            QTRY_VERIFY(context->complete());
            const auto refreshed = readCatalogTracks(context->songs());
            QCOMPARE(refreshed.size(), 3);
            QCOMPARE(refreshed.first().id, QString("7"));
            QVERIFY(refreshed.first().catalogMetadata.value("opaque").isNull());
            QVERIFY(refreshed.first().catalogMetadata.value("disc").isNull());
            QCOMPARE(refreshed.first()
                         .catalogMetadata.value("resources")
                         .toArray()
                         .first()
                         .toString()
                         .size(),
                     10000);
            context->reload();
            respond(13001, 1, {11, 12});
            QTRY_COMPARE(AlbumDetailContextTestAccess::stagedRows(*context), 2);
            AlbumDetailContextTestAccess::pending(*context, 13002, 2);
            AlbumDetailContextTestAccess::fail(*context, 13002);
            QTRY_VERIFY(context->complete());
            QCOMPARE(readCatalogTracks(context->songs()).first().id, QString("7"));
            QCOMPARE(AlbumDetailContextTestAccess::stagedRows(*context), 0);
            service.shutdown();
            router.shutdown();
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
            api.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void pagedCatalogArrivesInSourceOrder()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        QVERIFY(!router.available("album-detail"));
        service.registerRoutes(router);
        QVERIFY(router.available("album-detail"));
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        QVERIFY(context);
        QAbstractItemModelTester check(context->songs(),
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        AlbumDetailContextTestAccess::seed(*context, "魔杰座");
        AlbumDetailContextTestAccess::setSize(*context, 2);
        AlbumDetailContextTestAccess::pending(*context, 1001, 1);
        AlbumDetailContextTestAccess::pending(*context, 1002, 2);
        AlbumDetailContextTestAccess::pending(*context, 1003, 3);
        AlbumDetailContextTestAccess::accept(*context, 1002, domainPage(2, {3, 4}));
        QCOMPARE(context->songs()->count(), 0);
        AlbumDetailContextTestAccess::accept(*context, 1003, domainPage(3, {5}));
        QCOMPARE(context->songs()->count(), 0);
        AlbumDetailContextTestAccess::accept(*context, 1001, domainPage(1, {1, 2}));
        QCOMPARE(context->songs()->count(), 5);
        QVERIFY(context->complete());
        QVERIFY(!context->songsLoading());
        QCOMPARE(context->errorMessage(), QString());
        QCOMPARE(context->songs()->item(0)["resourceId"].toString(), QString("1"));
        QCOMPARE(context->songs()->item(4)["resourceId"].toString(), QString("5"));
        // Disc/position/accompaniment facts stay in the queue/history snapshot.
        const auto track = context->songs()->trackProjection("3");
        QVERIFY(track);
        QCOMPARE(track->catalogMetadata.value("disc").toInt(), 1);
        QCOMPARE(track->catalogMetadata.value("position").toInt(), 3);
        QVERIFY(track->catalogMetadata.contains("accompaniment_code"));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void shortPageDiscardsInFlightSiblings()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        AlbumDetailContextTestAccess::seed(*context, "魔杰座");
        AlbumDetailContextTestAccess::setSize(*context, 2);
        AlbumDetailContextTestAccess::pending(*context, 2201, 1);
        AlbumDetailContextTestAccess::pending(*context, 2202, 2);
        AlbumDetailContextTestAccess::pending(*context, 2203, 3);
        AlbumDetailContextTestAccess::accept(*context, 2201, domainPage(1, {1, 2}));
        AlbumDetailContextTestAccess::accept(*context, 2203, domainPage(3, {4, 5}));
        AlbumDetailContextTestAccess::accept(*context, 2202, domainPage(2, {3}));
        QCOMPARE(context->songs()->count(), 3);
        QVERIFY(context->complete());
        // A page completing after EOF must not extend the album.
        AlbumDetailContextTestAccess::pending(*context, 2204, 4);
        AlbumDetailContextTestAccess::accept(*context, 2204, domainPage(4, {9}));
        QCOMPARE(context->songs()->count(), 3);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void nullDetailKeepsItsMissingResourceMeaning()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        playback.preferences()->setRememberProgress(true);
        PlaybackTrack episode;
        episode.id = "123";
        episode.albumId = 999999999;
        episode.title = "第一集";
        const QString key = "queue:audiobook:999999999";
        auto *resume = playback.resume();
        resume->checkpoint(key, "有声作品", episode, 98000, 1200000);
        const auto cards = resume->cards(key, {});
        QCOMPARE(cards.size(), 1);
        QVERIFY(router.navigate("album-detail", {{"category", "2"}}, "999999999"));
        resume->locate(key);
        QCOMPARE(resume->targetTrack(), episode.id);
        auto *context = service.contextFor(router.current());
        AlbumDetailContextTestAccess::pending(*context, 8101, 0);
        AlbumDetailContextTestAccess::pending(*context, 8102, 1);
        emit api.succeeded(8101, "null");
        QCOMPARE(context->errorMessage(), QString("该专辑已下架或暂不可用"));
        QVERIFY(!context->detailLoading() && !context->songsLoading());
        AlbumDetailContextTestAccess::accept(*context, 8102, domainPage(1, {1}));
        QCOMPARE(context->songs()->count(), 0);
        QCOMPARE(resume->cards(key, {}), cards);
        context->reload();
        QVERIFY(context->errorMessage().isEmpty());
        AlbumDetailContextTestAccess::pending(*context, 8103, 0);
        AlbumDetailContextTestAccess::accept(*context, 8103, {});
        QCOMPARE(context->errorMessage(), QString("该专辑已下架或暂不可用"));
        context->reload();
        AlbumDetailContextTestAccess::pending(*context, 8104, 0);
        AlbumDetailContextTestAccess::fail(*context, 8104);
        QCOMPARE(context->errorMessage(), QString("sample album failure"));
        QCOMPARE(resume->cards(key, {}), cards);
        service.shutdown();
        router.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    void refreshFailurePreservesCachedCatalog()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        AlbumDetailContextTestAccess::seed(*context, "魔杰座");
        AlbumDetailContextTestAccess::setSize(*context, 2);
        AlbumDetailContextTestAccess::pending(*context, 2001, 1);
        AlbumDetailContextTestAccess::accept(*context, 2001, domainPage(1, {1, 2}));
        AlbumDetailContextTestAccess::pending(*context, 2101, 2);
        AlbumDetailContextTestAccess::accept(*context, 2101, domainPage(2, {3}));
        QCOMPARE(context->songs()->count(), 3);
        QVERIFY(context->complete());
        // A refresh keeps the playable catalog until every page succeeds.
        context->reload();
        QCOMPARE(context->songs()->count(), 3);
        AlbumDetailContextTestAccess::pending(*context, 2002, 1);
        AlbumDetailContextTestAccess::fail(*context, 2002);
        QCOMPARE(context->songs()->count(), 3);
        QCOMPARE(context->errorMessage(), QString("sample album failure"));
        QVERIFY(context->complete());
        // A successful retry replaces the catalog.
        context->reload();
        AlbumDetailContextTestAccess::pending(*context, 2003, 1);
        AlbumDetailContextTestAccess::accept(*context, 2003, domainPage(1, {7}));
        QCOMPARE(context->songs()->count(), 1);
        QCOMPARE(context->songs()->item(0)["resourceId"].toString(), QString("7"));
        QVERIFY(context->errorMessage().isEmpty());
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void sessionChangeClearsAndRejectsLatePages()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        AlbumDetailContextTestAccess::seed(*context, "魔杰座");
        AlbumDetailContextTestAccess::setSize(*context, 2);
        AlbumDetailContextTestAccess::pending(*context, 3001, 1);
        AlbumDetailContextTestAccess::pending(*context, 3002, 2);
        AlbumDetailContextTestAccess::pendingAvatar(*context, 3003);
        QVERIFY(!context->detailLoading());
        api.advanceSession();
        QCOMPARE(context->songs()->count(), 0);
        QVERIFY(context->detail().isEmpty());
        AlbumDetailContextTestAccess::accept(*context, 3001, domainPage(1, {1, 2}));
        AlbumDetailContextTestAccess::accept(*context, 3002, domainPage(2, {3, 4}));
        QCOMPARE(context->songs()->count(), 0);
        AlbumDetailContextTestAccess::seed(*context, "新会话专辑");
        AlbumDetailContextTestAccess::accept(*context, 3003, {{"avatar_url", "file:///late.png"}});
        QVERIFY(!context->detail()["artists"].toList().first().toMap().contains("avatar_url"));
        AlbumDetailContextTestAccess::pendingAvatar(*context, 3004);
        AlbumDetailContextTestAccess::accept(*context, 3004,
                                             {{"avatar_url", "file:///current.png"}});
        QCOMPARE(context->detail()["artists"].toList().first().toMap()["avatar_url"].toString(),
                 QString("file:///current.png"));
        AlbumDetailContextTestAccess::pendingAvatar(*context, 3005);
        service.shutdown();
        AlbumDetailContextTestAccess::accept(*context, 3005,
                                             {{"avatar_url", "file:///closed.png"}});
        QCOMPARE(context->detail()["artists"].toList().first().toMap()["avatar_url"].toString(),
                 QString("file:///current.png"));
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void sharedMetadataPreservesAuthorActions()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
import EchoMusic.Theme
Window {
 visible: true; width: 900; height: 120; color: Theme.main
 DetailMetadataRow {
  objectName: "sharedMetadata"; width: parent.width - 48; x: 24; y: 24
  authors: [{id: "3520", name: "MAKE_LOVE"}, {id: "3521", name: "Mingginyu"}]
  authorLinks: true; authorObjectName: "sharedAuthor"
  secondaryText: "2021-10-03 发布"; labels: ["兴奋", "车载", "游戏"]
 }
})",
                          QUrl("qrc:/shared-metadata-actions.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->requestActivate();
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowActive(window));
        auto *metadata = albumVisual(window->contentItem(), "sharedMetadata");
        QVERIFY(metadata);
        QSignalSpy activated(metadata, SIGNAL(authorActivated(QString)));
        QVERIFY(activated.isValid());
        const auto click = [&] {
            auto *author = albumVisual(metadata, "sharedAuthor");
            const auto center = author->mapToScene(author->boundingRect().center()).toPoint();
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center);
        };
        QTest::qWait(100);
        click();
        QTRY_COMPARE(activated.size(), 1);
        QCOMPARE(activated.first().first().toString(), QString("3520"));
        metadata->setProperty("authorLinks", false);
        QTest::qWait(100);
        click();
        QTest::qWait(30);
        QCOMPARE(activated.size(), 1);
    }
    void nativeAlbumPage()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        AlbumDetailService service(api, playback, router, false);
        service.registerRoutes(router);
        ThemeStore theme(prefs);
        ShellSettings shell(prefs);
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
import EchoMusic.Albums
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1150; height: 800
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width / window.settings.uiScale
  height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale
  transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/album-detail-runtime.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->requestActivate();
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(router.navigate("album-detail", {}, "960399"));
        auto *context = service.contextFor(router.current());
        QVERIFY(context);
        QTRY_VERIFY(albumVisual(window->contentItem(), "albumDetailPage"));
        auto *pageItem = albumVisual(window->contentItem(), "albumDetailPage");
        // The route creates no popup before a user action.
        QTRY_VERIFY(albumObject(pageItem, "albumIntroDialogOwner"));
        auto *introOwner = albumObject(pageItem, "albumIntroDialogOwner");
        QVERIFY(!introOwner->property("item").value<QObject *>());
        // Publishing a detail request shows the album skeleton, then the real
        // header/songs after the typed response arrives.
        AlbumDetailContextTestAccess::pending(*context, 4001, 0);
        emit context->changed();
        QTRY_VERIFY(albumVisual(window->contentItem(), "songDetailSkeleton"));
        AlbumDetailContextTestAccess::finishPending(*context, 4001);
        QTRY_VERIFY(!albumVisual(window->contentItem(), "songDetailSkeleton"));
        AlbumDetailContextTestAccess::seed(
            *context, "中文与 Latin 专辑长名称",
            QStringLiteral("中文与 Latin 的完整专辑简介，用于检查截断和查看详情入口。 ")
                .repeated(80));
        // A local file keeps the visual verification deterministic and avoids a
        // background HTTP request during the offscreen page test.
        QImage cover(400, 400, QImage::Format_RGB32);
        cover.fill(QColor("#4b5c6b"));
        const auto artworkFile = qEnvironmentVariable("ECHO_ALBUM_COVER_FILE");
        if (!artworkFile.isEmpty()) {
            QVERIFY(cover.load(artworkFile));
        }
        QVERIFY(cover.save(dir.filePath("album-cover.png")));
        const auto coverUrl = QUrl::fromLocalFile(dir.filePath("album-cover.png")).toString();
        AlbumDetailContextTestAccess::setCover(*context, coverUrl);
        AlbumDetailContextTestAccess::pendingAvatar(*context, 4002);
        AlbumDetailContextTestAccess::accept(*context, 4002, {{"avatar_url", coverUrl}});
        QTRY_VERIFY(albumVisual(pageItem, "albumDetailCover"));
        auto *albumCover = albumVisual(pageItem, "albumDetailCover");
        QTRY_COMPARE(albumCover->property("source").toUrl(), QUrl(coverUrl));
        QTRY_COMPARE(albumCover->property("status").toInt(), 1);
        QCOMPARE(albumCover->width(), albumCover->height());
        QJsonArray songs;
        for (int i = 1; i <= 200; ++i) {
            auto song = albumSong(i);
            song["cover_url"] = coverUrl;
            songs.append(song);
        }
        context->songs()->appendSongs(songs);
        AlbumDetailContextTestAccess::markComplete(*context);
        QTRY_VERIFY(albumVisual(window->contentItem(), "albumDetailPage"));
        QTRY_VERIFY(albumVisual(window->contentItem(), "songDelegate"));
        auto *header = albumVisual(window->contentItem(), "songDetailHeader");
        QVERIFY(header);
        auto *title = albumVisual(header, "songDetailTitleRow");
        auto *publish = albumVisual(header, "albumPublishLine");
        auto *category = albumVisual(header, "albumCategoryLine");
        auto *artist = albumVisual(header, "albumArtistLink");
        auto *typeTag = albumVisual(header, "songDetailTypeTag");
        QVERIFY(title && publish && category && artist && typeTag);
        QCOMPARE(typeTag->property("text").toString(), QString("ALBUM"));
        QCOMPARE(publish->property("text").toString(), QString("2008-10-15 发行"));
        QVERIFY(!albumVisual(header, "songDetailSecondaryDetails")->property("active").toBool());
        AlbumDetailContextTestAccess::setPublisher(*context, "杰威尔音乐有限公司");
        QTest::qWait(50);
        QCOMPARE(publish->property("text").toString(), QString("2008-10-15 发行"));
        auto *count = albumVisual(header, "albumSongCount");
        auto *avatar = albumVisual(header, "albumArtistAvatar");
        auto *languageTag = albumVisual(category, "albumLanguage");
        auto *preview = albumVisual(header, "songDetailDescriptionPreview");
        QVERIFY(count && avatar && languageTag && preview);
        QVERIFY(!albumVisual(category, "albumCategoryTag"));
        QCOMPARE(preview->property("font").value<QFont>().pixelSize(),
                 count->property("font").value<QFont>().pixelSize());
        QCOMPARE(count->property("text").toString(), QString("200 首歌曲"));
        QCOMPARE(languageTag->property("text").toString(), QString("国语"));
        QCOMPARE(avatar->property("source").toUrl(), QUrl(coverUrl));
        QTRY_COMPARE(avatar->property("status").toInt(), 1);
        QCOMPARE(avatar->size(), QSizeF(20, 20));
        QVERIFY(avatar->property("circular").toBool());
        QVERIFY(publish->mapToItem(header, QPointF()).x() >
                artist->mapToItem(header, QPointF()).x());
        QVERIFY(category->mapToItem(header, QPointF()).x() >
                publish->mapToItem(header, QPointF()).x());
        QVERIFY(preview->mapToItem(header, QPointF()).x() >
                count->mapToItem(header, QPointF()).x());
        QCOMPARE(count->mapToItem(header, QPointF()).x(),
                 albumVisual(header, "albumArtistRow")->mapToItem(header, QPointF()).x());
        QCOMPARE(albumVisualCount(header, "albumArtistLink"), 2);
        // Header collapse follows the shared sliver rules.
        auto *list = albumVisual(window->contentItem(), "discoverySongs");
        QVERIFY(list);
        QTRY_COMPARE_WITH_TIMEOUT(header->property("progress").toReal(), 0., 3000);
        list->setProperty("contentY", 500);
        QTRY_COMPARE(header->property("progress").toReal(), 1.);
        list->setProperty("contentY", -list->property("topMargin").toReal());
        QTRY_COMPARE(header->property("progress").toReal(), 0.);
        // Search and sort are owned by the shared catalog model.
        context->songs()->setQuery("Song 20");
        QTRY_VERIFY(context->songs()->count() > 0 && context->songs()->count() < 200);
        context->songs()->setQuery(QString());
        QCOMPARE(context->songs()->count(), 200);
        // Intro dialog is created on the user action and released after close.
        const auto artifacts = qEnvironmentVariable("ECHO_ALBUM_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        auto *introAction = albumVisual(header, "songDetailDescriptionAction");
        QVERIFY(introAction && introAction->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          introAction->mapToScene(introAction->boundingRect().center()).toPoint());
        QTRY_VERIFY(introOwner->property("item").value<QObject *>());
        auto *dialog = introOwner->property("item").value<QObject *>();
        QCOMPARE(dialog->property("heading").toString(), QString("专辑介绍"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *introScroll = albumVisual(window->contentItem(), "textDialogScroll");
        QVERIFY(introScroll);
        QVERIFY(introScroll->property("contentHeight").toReal() > introScroll->height());
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/intro-top.png"));
        QCOMPARE(dialog->property("text").toString(),
                 context->detail().value("description").toString());
        introScroll->forceActiveFocus();
        const auto wheelAt =
            introScroll->mapToScene({introScroll->width() / 2, introScroll->height() / 2});
        QWheelEvent wheel(wheelAt, window->mapToGlobal(wheelAt), {}, {0, -120}, Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QTRY_VERIFY(introScroll->property("contentY").toReal() > 0);
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(introScroll->property("contentY").toReal() > 0);
        QCOMPARE(introScroll->property("contentY").toReal(),
                 introScroll->property("contentHeight").toReal() - introScroll->height());
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/intro-end.png"));
        QVERIFY(introOwner->metaObject()->invokeMethod(introOwner, "close"));
        QTRY_VERIFY(!introOwner->property("item").value<QObject *>());
        // Render the real header at both themes, zooms and window widths.
        for (bool dark : {false, true})
            for (double scale : {1., 1.25})
                for (int width : {1150, 650}) {
                    window->resize(width, 800);
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QTest::qWait(200);
                    const auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    if (!artifacts.isEmpty())
                        QVERIFY(frame.save(artifacts + QString("/album-%1-%2-w%3.png")
                                                           .arg(dark ? "dark" : "light")
                                                           .arg(scale)
                                                           .arg(width)));
                    QVERIFY(publish->isVisible());
                    QVERIFY(!albumVisual(header, "songDetailSecondaryDetails")
                                 ->property("active")
                                 .toBool());
                    auto *publicationText = publish->property("textItem").value<QObject *>();
                    QVERIFY(publicationText);
                    QCOMPARE(publicationText->property("text").toString(),
                             QString("2008-10-15 发行"));
                    const auto ratio = qreal(frame.width()) / window->width();
                    const auto rowCenter =
                        avatar->mapRectToScene(avatar->boundingRect()).center().y();
                    QList<qreal> authorBaselines;
                    const auto verifyInk = [&](auto &&self, QQuickItem *item, bool textRow,
                                               bool authorRow) -> bool {
                        authorRow = authorRow || item->objectName() == "albumArtistLink";
                        textRow = textRow || item->objectName() == "albumArtistLink" ||
                                  item->objectName() == "albumPublishLine" ||
                                  item->objectName() == "albumLanguage" ||
                                  item->objectName().startsWith("albumTag-");
                        if (textRow && item->isVisible() &&
                            item->property("textFormat").isValid() &&
                            item->property("lineHeight").isValid()) {
                            if (authorRow)
                                authorBaselines.append(
                                    item->mapToItem(header, {0, item->baselineOffset()}).y());
                            const auto shown = item->property("text").toString();
                            if (std::none_of(shown.cbegin(), shown.cend(),
                                             [](QChar c) { return c.isLetterOrNumber(); }))
                                return true; // An elided name keeps its baseline; dots are below
                                             // its letter body.
                            const auto bounds = item->mapRectToScene(
                                QRectF(0, -2, item->width(), item->height() + 4));
                            const auto region =
                                QRectF(bounds.topLeft() * ratio, bounds.size() * ratio)
                                    .toAlignedRect()
                                    .intersected(frame.rect());
                            const auto ink = item->property("color").value<QColor>();
                            int top = frame.height(), bottom = -1;
                            for (int y = region.top(); y <= region.bottom(); ++y)
                                for (int x = region.left(); x <= region.right(); ++x) {
                                    const auto color = frame.pixelColor(x, y);
                                    if (qAbs(color.red() - ink.red()) +
                                            qAbs(color.green() - ink.green()) +
                                            qAbs(color.blue() - ink.blue()) <
                                        50) {
                                        top = qMin(top, y);
                                        bottom = qMax(bottom, y);
                                    }
                                }
                            const auto center = (top + bottom + 1) / (2 * ratio);
                            if (bottom < top || qAbs(center - rowCenter) > 1. / ratio) {
                                qWarning()
                                    << "Album identity ink/avatar center" << item->property("text")
                                    << center << rowCenter << scale << width;
                                return false;
                            }
                        }
                        for (auto *child : item->childItems())
                            if (!self(self, child, textRow, authorRow))
                                return false;
                        return true;
                    };
                    QVERIFY(
                        verifyInk(verifyInk, albumVisual(header, "albumArtistRow"), false, false));
                    QVERIFY(!authorBaselines.isEmpty());
                    for (auto baseline : authorBaselines)
                        QVERIFY(qAbs(baseline - authorBaselines.first()) < .01);
                    QVERIFY(category->mapToItem(header, QPointF(category->width(), 0)).x() <=
                            header->width() - 24);
                }
        auto *coverSlot = albumVisual(header, "songDetailCoverSlot");
        auto *titleRow = albumVisual(header, "songDetailTitleRow");
        auto *metadataRow = albumVisual(header, "albumArtistRow");
        auto *introRow = albumVisual(header, "songDetailDescription");
        const auto coverSize = coverSlot->size();
        const auto titlePosition = titleRow->mapToItem(header, QPointF());
        const auto metadataPosition = metadataRow->mapToItem(header, QPointF());
        const auto introPosition = introRow->mapToItem(header, QPointF());
        AlbumDetailContextTestAccess::setDescription(*context, "");
        QTest::qWait(100);
        QCOMPARE(header->property("coverSize").toReal(), 150.);
        QCOMPARE(header->property("expandedHeight").toReal(), 176.);
        QCOMPARE(coverSlot->size(), coverSize);
        QCOMPARE(titleRow->mapToItem(header, QPointF()), titlePosition);
        QCOMPARE(metadataRow->mapToItem(header, QPointF()), metadataPosition);
        QCOMPARE(introRow->mapToItem(header, QPointF()), introPosition);
        QTRY_VERIFY(count->isVisible());
        QCOMPARE(preview->property("text").toString(), QString());
        // Structured metadata remains accessible even without an introduction.
        QTRY_VERIFY(introAction->isVisible());
        QVERIFY(!introOwner->property("item").value<QObject *>());
        // A union result keeps release date, language and tags on the artist row,
        // keeps song count beside the introduction, and omits tags when no intro exists.
        window->resize(1150, 800);
        shell.resetZoom();
        QTest::qWait(100);
        AlbumDetailContextTestAccess::pending(*context, 9881, 0);
        auto rich = QJsonObject::fromVariantMap(context->detail());
        rich["published_at"] = "2020-10-16 00:00:00";
        rich["tags"] = QJsonArray{"年度热播", "蝰蛇超清"};
        rich["tag_type"] = 3;
        rich["duration_ms"] = 3720000;
        rich["style"] = "2020发行 · 流行 · 国语";
        rich["summary"] = "";
        rich["description"] = "";
        rich["rating"] = 9;
        rich["rating_count"] = 42;
        AlbumDetailContextTestAccess::accept(*context, 9881, rich);
        QTRY_COMPARE(header->property("expandedHeight").toReal(), 176.);
        QVERIFY(!albumVisual(header, "songDetailSecondaryDetails")->property("active").toBool());
        QVERIFY(!albumVisual(header, "songDetailTertiaryDetails")->property("active").toBool());
        QTRY_COMPARE(publish->property("text").toString(), QString("2020-10-16 发行"));
        QTRY_VERIFY(albumVisual(category, "albumLanguage") && albumVisual(category, "albumTag-0") &&
                    albumVisual(category, "albumTag-1"));
        auto *richLanguage = albumVisual(category, "albumLanguage");
        auto *firstTag = albumVisual(category, "albumTag-0");
        auto *nextTag = albumVisual(category, "albumTag-1");
        QCOMPARE(richLanguage->property("text").toString(), QString("国语"));
        QCOMPARE(firstTag->property("text").toString(), QString("年度热播"));
        QCOMPARE(nextTag->property("text").toString(), QString("蝰蛇超清"));
        QVERIFY(Test::settleNativeItem(firstTag));
        QVERIFY(richLanguage->mapToItem(header, QPointF()).x() >
                publish->mapToItem(header, QPointF()).x());
        QVERIFY(firstTag->mapToItem(header, QPointF()).x() >
                richLanguage->mapToItem(header, QPointF()).x());
        QVERIFY(nextTag->mapToItem(header, QPointF()).x() >
                firstTag->mapToItem(header, QPointF()).x());
        QVERIFY(qAbs(firstTag->mapToItem(header, QPointF(0, firstTag->height() / 2)).y() -
                     publish->mapToItem(header, QPointF(0, publish->height() / 2)).y()) <= 1);
        QCOMPARE(count->property("text").toString(), QString("200 首歌曲"));
        QVERIFY(count->isVisible());
        QCOMPARE(preview->property("text").toString(), QString());
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/album-rich-no-intro.png"));
        const auto box = [header](QQuickItem *item) {
            return item->mapRectToItem(header, item->boundingRect());
        };
        auto *actionsRow = albumVisual(header, "songDetailActions");
        QVERIFY(actionsRow);
        const QList<qreal> gaps{box(metadataRow).top() - box(titleRow).bottom(),
                                box(introRow).top() - box(metadataRow).bottom(),
                                box(actionsRow).top() - box(introRow).bottom()};
        for (auto gap : gaps) {
            QVERIFY(qAbs(gap - gaps.first()) <= 1.01);
            QVERIFY(gap <= 16.01);
        }
        AlbumDetailContextTestAccess::pending(*context, 9882, 0);
        rich["summary"] = "简短介绍";
        rich["description"] = " 简短介绍 ";
        AlbumDetailContextTestAccess::accept(*context, 9882, rich);
        QTRY_COMPARE(preview->property("text").toString(), QString("简短介绍"));
        QVERIFY(preview->mapToItem(header, QPointF()).x() >
                count->mapToItem(header, QPointF()).x());
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/album-rich-with-intro.png"));
        QVERIFY(QMetaObject::invokeMethod(introAction, "click"));
        QTRY_VERIFY(introOwner->property("opened").toBool());
        const auto *richIntro = introOwner->property("item").value<QObject *>();
        QVERIFY(richIntro);
        QCOMPARE(richIntro->property("rating").toString(), QString("9.0 分（42 人评分）"));
        QVERIFY(richIntro->property("text").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(introOwner, "close"));
        QTRY_VERIFY(!introOwner->property("item").value<QObject *>());
        router.replaceQuery({{"category", "2"}});
        QTRY_VERIFY(header->property("audiobook").toBool());
        QTRY_COMPARE(typeTag->property("text").toString(), QString("AUDIOBOOK"));
        rich["category"] = "广播剧";
        rich["publisher"] = "声音出版社";
        AlbumDetailContextTestAccess::pending(*context, 9883, 0);
        AlbumDetailContextTestAccess::accept(*context, 9883, rich);
        QTRY_COMPARE(publish->property("text").toString(), QString("2020-10-16 · 声音出版社"));
        auto *audiobookCategory = albumVisual(category, "albumCategoryTag");
        auto *audiobookLanguage = albumVisual(category, "albumLanguage");
        QVERIFY(audiobookCategory && audiobookLanguage);
        QCOMPARE(audiobookCategory->property("text").toString(), QString("广播剧"));
        QCOMPARE(audiobookLanguage->property("text").toString(), QString("国语"));
        QCOMPARE(count->property("text").toString(), QString("200 集"));
        QVERIFY(!albumVisual(category, "albumTag-0"));
        for (int width : {1150, 650}) {
            window->resize(width, 800);
            QVERIFY(Test::settleNativeItem(publish));
            QVERIFY(publish->isVisible());
            QCOMPARE(header->property("expandedHeight").toReal(), 176.);
            if (!artifacts.isEmpty())
                QVERIFY(window->grabWindow().save(artifacts +
                                                  QString("/audiobook-w%1.png").arg(width)));
        }
        AlbumDetailContextTestAccess::setPublisher(*context, "  ");
        QTRY_COMPARE(publish->property("text").toString(), QString("2020-10-16"));
        router.replaceQuery({});
        QTRY_VERIFY(!header->property("audiobook").toBool());
        QTRY_COMPARE(publish->property("text").toString(), QString("2020-10-16 发行"));
        QTRY_VERIFY(albumVisual(category, "albumTag-0"));
        QVERIFY(!albumVisual(category, "albumCategoryTag"));
        window->resize(1150, 800);
        shell.resetZoom();
        auto boundary = rich;
        boundary["language"] = "  国语  ";
        boundary["tags"] = QJsonArray{" 年度热播 ",  "国语",     "年度热播",  "",        " \t ",
                                      "constructor", "toString", "__proto__", "蝰蛇超清"};
        boundary["summary"] = " \t\r\n ";
        boundary["description"] = "  完整介绍 \n ";
        AlbumDetailContextTestAccess::pending(*context, 9884, 0);
        AlbumDetailContextTestAccess::accept(*context, 9884, boundary);
        QTRY_COMPARE(preview->property("text").toString(), QString("完整介绍"));
        auto *boundaryLanguage = albumVisual(category, "albumLanguage");
        QVERIFY(boundaryLanguage);
        QCOMPARE(boundaryLanguage->property("text").toString(), QString("国语"));
        QCOMPARE(albumVisualCount(category, "albumLanguage"), 1);
        const QStringList boundaryTags{"年度热播", "constructor", "toString", "__proto__",
                                       "蝰蛇超清"};
        for (int i = 0; i < boundaryTags.size(); ++i) {
            auto *tag = albumVisual(category, "albumTag-" + QString::number(i));
            QVERIFY(tag);
            QCOMPARE(tag->property("text").toString(), boundaryTags[i]);
        }
        QVERIFY(!albumVisual(category, "albumTag-5"));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25})
                for (int width : {1150, 650}) {
                    window->resize(width, 800);
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QVERIFY(Test::settleNativeItem(count));
                    QVERIFY(publish->isVisible() && count->isVisible());
                    QCOMPARE(count->property("text").toString(), QString("200 首歌曲"));
                    QCOMPARE(preview->property("text").toString(), QString("完整介绍"));
                    QCOMPARE(header->property("expandedHeight").toReal(), 176.);
                    QVERIFY(!albumVisual(header, "songDetailSecondaryDetails")
                                 ->property("active")
                                 .toBool());
                    for (int i = 0; i < boundaryTags.size(); ++i) {
                        auto *tag = albumVisual(category, "albumTag-" + QString::number(i));
                        QVERIFY(tag);
                        if (tag->isVisible())
                            QVERIFY(tag->mapRectToItem(header, tag->boundingRect()).right() <=
                                    header->width() - 24);
                    }
                    if (!artifacts.isEmpty())
                        QVERIFY(window->grabWindow().save(
                            artifacts + QString("/metadata-boundary-%1-%2-w%3.png")
                                            .arg(dark ? "dark" : "light")
                                            .arg(scale)
                                            .arg(width)));
                }
        boundary.remove("language");
        boundary["tags"] = QJsonArray{" 年度热播 ", "年度热播", "蝰蛇超清", "  "};
        boundary["summary"] = " 简短介绍 ";
        boundary["description"] = " \t\n ";
        AlbumDetailContextTestAccess::pending(*context, 9885, 0);
        AlbumDetailContextTestAccess::accept(*context, 9885, boundary);
        QTRY_COMPARE(preview->property("text").toString(), QString("简短介绍"));
        QTRY_VERIFY(!albumVisual(category, "albumLanguage"));
        auto *firstBoundaryTag = albumVisual(category, "albumTag-0");
        auto *secondBoundaryTag = albumVisual(category, "albumTag-1");
        QVERIFY(firstBoundaryTag && secondBoundaryTag);
        QCOMPARE(firstBoundaryTag->property("text").toString(), QString("年度热播"));
        QCOMPARE(secondBoundaryTag->property("text").toString(), QString("蝰蛇超清"));
        QVERIFY(!albumVisual(category, "albumTag-2"));
        boundary.remove("tags");
        boundary["summary"] = " \t\r\n ";
        AlbumDetailContextTestAccess::pending(*context, 9886, 0);
        AlbumDetailContextTestAccess::accept(*context, 9886, boundary);
        QTRY_COMPARE(preview->property("text").toString(), QString());
        QTRY_VERIFY(!category->isVisible());
        QVERIFY(count->isVisible());
        boundary["language"] = "英语";
        boundary["tags"] = QJsonValue::Null;
        boundary["summary"] = QJsonValue::Null;
        boundary["description"] = QJsonValue::Null;
        AlbumDetailContextTestAccess::pending(*context, 9887, 0);
        AlbumDetailContextTestAccess::accept(*context, 9887, boundary);
        QTRY_VERIFY(albumVisual(category, "albumLanguage"));
        QCOMPARE(albumVisual(category, "albumLanguage")->property("text").toString(),
                 QString("英语"));
        QVERIFY(!albumVisual(category, "albumTag-0"));
        QCOMPARE(preview->property("text").toString(), QString());
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN_WRAPPER(AlbumDetailTest, QTEST_MAIN_SETUP())
#include "AlbumDetailTest.moc"
