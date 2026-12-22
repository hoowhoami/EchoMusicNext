#include "CatalogRead.h"
#include "PlaylistDetailService.h"
#include "FavoriteSongIndex.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include "NativeWindow.h"
#include "NetworkPreferences.h"
#include "PlaybackLibraryActions.h"
#include "SidebarPlaylistModel.h"
#include "AccountService.h"
#include "SharingCommands.h"
#include <iostream>
#include <memory>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickWindow>
#include "SettingsStore.h"
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QTemporaryDir>
#include <QtTest>
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#endif
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    // Canonical current-song presentation without audio/network authorization.
    static void present(PlaybackService &playback, const PlaybackTrack &track)
    {
        playback.m_track = track;
        emit playback.changed();
    }
};
class UserPlaylistModelTestAccess
{
public:
    static void defaultKind(UserPlaylistModel &model, quint32 kind)
    {
        model.m_rows[0].defaultKind = kind;
        emit model.changed();
    }
    static void setKind(UserPlaylistModel &model, const QString &kind)
    {
        auto &row = model.m_rows[0];
        row.kind = kind;
        row.globalId = kind == "owned" ? "cover-playlist" : "local-collection";
        row.creatorGlobalId = "cover-playlist";
        emit model.changed();
    }
    static void accept(UserPlaylistModel &model, ApiClient &api, const QJsonObject &payload)
    {
        model.m_request = 123;
        model.m_sessionRevision = api.sessionRevision();
        model.succeed(123, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    }
    static void changeOwner(UserPlaylistModel &model, quint64 creator, int source,
                            quint64 listId = 7)
    {
        model.m_rows[0].creatorId = creator;
        model.m_rows[0].sourceCode = source;
        model.m_rows[0].cloudId = {listId};
        emit model.changed();
    }
    static void seed(UserPlaylistModel &model, ApiClient &api, bool custom = false)
    {
        model.beginResetModel();
        model.m_rows.clear();
        UserPlaylistModel::Row row;
        row.cloudId = {7};
        row.globalId = "cover-playlist";
        row.title = "Cover playlist";
        row.cover = custom ? "https://example.com/manual.jpg" : "https://example.com/server.jpg";
        row.sourceCode = 1;
        row.revision = 9;
        row.songCount = 3;
        row.creatorId = api.currentAccountUserId();
        row.customCover = custom;
        model.m_rows.append(row);
        model.m_sessionRevision = api.sessionRevision();
        model.m_coverAccount = api.currentAccountUserId();
        model.endResetModel();
    }
};
class SongMetadataServiceTestAccess
{
public:
    static void flight(SongMetadataService &service, quint64 id, const QStringList &ids)
    {
        service.m_flights.insert(id, ids);
    }
    static void accept(SongMetadataService &service, quint64 id, const QJsonArray &values)
    {
        service.accept(id, QJsonDocument(values).toJson());
    }
};
class CloudAudioIndexTestAccess
{
public:
    static void page(CloudAudioIndex &source, const QJsonObject &root)
    {
        source.acceptCachedPage(root);
    }
};
class PlaylistDetailContextTestAccess
{
public:
    static bool hasRichMirror(const PlaylistDetailContext &c)
    {
        for (const auto &row : c.m_cloudEntries)
            if (row.value("song").toObject().contains("title") ||
                !row.value("metadata").toObject().isEmpty())
                return true;
        return false;
    }
    static int hints(const PlaylistDetailContext &c)
    {
        return c.m_hintAttempted.size();
    }
    static bool storing(const PlaylistDetailContext &c)
    {
        return c.m_storingPage;
    }
    static bool enriching(const PlaylistDetailContext &c)
    {
        return c.m_enriching;
    }
    static void finishPlayback(PlaylistDetailContext &c, const QJsonArray &songs)
    {
        c.cancel();
        c.m_publishToken =
            c.m_publication.begin(c.m_api.sessionRevision(), c.m_resourceId, false).token;
        c.m_network = false;
        c.m_songs.setMetadataActive(false);
        c.m_detail = {{"global_id", c.m_resourceId}, {"title", "Inline playlist"}};
        c.m_actions.setQueueContext("Inline playlist", "queue:playlist:" + c.m_resourceId);
        c.m_songs.replaceSongs(songs);
        c.m_complete = true;
        c.m_total = songs.size();
        emit c.changed();
    }
    static void preparePages(PlaylistDetailContext &c, bool owned)
    {
        c.cancel();
        c.m_publishToken =
            c.m_publication.begin(c.m_api.sessionRevision(), c.m_resourceId, false).token;
        c.m_network = false;
        c.m_songs.setMetadataActive(false);
        c.m_detail = {{"global_id", c.m_resourceId}, {"title", "Inline playlist"}};
        c.m_actions.setQueueContext("Inline playlist", "queue:playlist:" + c.m_resourceId);
        if (owned)
            cloud(c);
    }
    static void allowNetwork(PlaylistDetailContext &c)
    {
        c.m_network = true;
    }
    static void pending(PlaylistDetailContext &c, quint64 id, quint32 page)
    {
        c.m_requests.insert(id, {page, c.m_api.sessionRevision(), c.m_generation});
    }
    static void finishPending(PlaylistDetailContext &c, quint64 id)
    {
        c.m_requests.remove(id);
        emit c.changed();
    }
    static void accept(PlaylistDetailContext &c, quint64 id, const QJsonValue &value)
    {
        c.accept(
            id, (value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject()))
                    .toJson());
    }
    static void seed(PlaylistDetailContext &c, const QString &title,
                     const QString &description = QStringLiteral("歌单介绍 Description"))
    {
        c.m_detail = {{"global_id", c.m_resourceId},
                      {"title", title},
                      {"creator_id", 100},
                      {"creator_name", "Donyean 中文"},
                      {"published_at", "2021-04-05"},
                      {"description", description},
                      {"tags", "韩语,R&B,安静"}};
        c.m_actions.setQueueContext(title, "queue:playlist:" + c.m_resourceId);
        emit c.changed();
    }
    static void headerFields(PlaylistDetailContext &c, const QString &description,
                             const QString &tags, quint64 filtered)
    {
        c.m_detail["description"] = description;
        c.m_detail["tags"] = tags;
        c.m_filteredInvalidCount = filtered;
        emit c.changed();
    }
    static void publisher(PlaylistDetailContext &c, const QString &name, const QString &date)
    {
        c.m_detail["creator_name"] = name;
        c.m_detail["published_at"] = date;
        emit c.changed();
    }
    static void setSize(PlaylistDetailContext &c, quint32 size)
    {
        c.m_pageSize = size;
    }
    static void fail(PlaylistDetailContext &c, quint64 id)
    {
        c.fail(id, QByteArrayLiteral("{\"message\":\"sample page failure\"}"));
    }
    static void markClosed(PlaylistDetailContext &c)
    {
        c.m_complete = true;
        c.m_total = c.songs()->totalCount();
        emit c.changed();
    }
    static void cloud(PlaylistDetailContext &c)
    {
        c.m_cloud = ApiClient::CloudPlaylistId{7};
        c.m_snapshotCloudId = 7;
        c.m_pageSize = 2;
    }
    static void resumeCachedPresentation(PlaylistDetailContext &c, const QJsonArray &values)
    {
        // Hide uses cancel(); cached public facts can arrive from another
        // consumer while this route is dormant. Resume without fetching tracks.
        c.cancel();
        SongMetadataServiceTestAccess::flight(c.m_metadata, 999003,
                                              c.m_songs.incompletePresentationIds());
        SongMetadataServiceTestAccess::accept(c.m_metadata, 999003, values);
        c.m_network = true;
        c.activate();
        c.m_network = false;
    }
    static bool completing(const PlaylistDetailContext &c)
    {
        return !c.m_metadataRequests.isEmpty();
    }
};
class PlaylistDetailServiceTestAccess
{
public:
    static PlaylistDetailContext *pending(PlaylistDetailService &service)
    {
        return service.m_pendingPlayback;
    }
};
class ApiClientTestAccess
{
public:
    static QJsonObject requestForOperation(const ApiClient &api, const QString &operation)
    {
        for (const auto &pending : api.m_pending)
            if (pending.request.value("operation").toString() == operation)
                return pending.request;
        return {};
    }
};
} // namespace EchoMusic
QJsonObject playlistSong(int id)
{
    return {{"song",
             QJsonObject{{"id", QString::number(id)},
                         {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
                         {"title", "中文 Song " + QString::number(id)},
                         {"artists", QJsonArray{QJsonObject{{"id", 1}, {"name", "歌手 Artist"}}}},
                         {"album_id", "960399"},
                         {"album_title", "专辑 Album"},
                         {"duration_ms", 180000},
                         {"privilege", 10}}},
            {"metadata",
             QJsonObject{{"payment_type", 3},
                         {"old_copyright_code", 0},
                         {"resources", QJsonArray{QJsonObject{
                                           {"quality", "flac"},
                                           {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
                                           {"size_bytes", 2048}}}}}}};
}
QJsonObject domainPage(int number, std::initializer_list<int> ids)
{
    QJsonArray items;
    for (int id : ids)
        items.append(playlistSong(id));
    return {{"page", number}, {"page_size", 2}, {"total", 7}, {"items", items}};
}
QQuickItem *playlistVisual(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *found = playlistVisual(child, name))
            return found;
    return nullptr;
}
QQuickItem *renderedText(QQuickItem *item)
{
    if (item->property("textFormat").isValid() && item->property("lineHeight").isValid() &&
        item->property("font").canConvert<QFont>() && item->property("text").isValid())
        return item;
    for (auto *child : item->childItems())
        if (auto *found = renderedText(child))
            return found;
    return nullptr;
}
qreal renderedInkCenter(const QImage &image, QQuickWindow *window, QQuickItem *label,
                        const QColor &inkColor = {}, qreal inkWidth = -1)
{
    if (!label)
        return -1;
    const qreal ratio = image.width() / qreal(window->width());
    const auto bounds = label->mapRectToScene(
        QRectF(0, -2, inkWidth >= 0 ? inkWidth : label->width(), label->height() + 4));
    const auto region = QRectF(bounds.topLeft() * ratio, bounds.size() * ratio)
                            .toAlignedRect()
                            .intersected(image.rect());
    const auto foreground =
        inkColor.isValid() ? inkColor : label->property("color").value<QColor>();
    int top = image.height(), bottom = -1;
    for (int y = region.top(); y <= region.bottom(); ++y)
        for (int x = region.left(); x <= region.right(); ++x) {
            const auto c = image.pixelColor(x, y);
            const int distance = qAbs(c.red() - foreground.red()) +
                                 qAbs(c.green() - foreground.green()) +
                                 qAbs(c.blue() - foreground.blue());
            if (distance < 50) {
                top = qMin(top, y);
                bottom = qMax(bottom, y);
            }
        }
    return bottom >= top ? (top + bottom + 1) / (2 * ratio) : -1;
}
qreal renderedIconInkCenter(const QImage &image, QQuickWindow *window, QQuickItem *button)
{
    const qreal ratio = image.width() / qreal(window->width());
    const auto scene = button->mapRectToScene(button->boundingRect());
    const auto region = QRectF(scene.topLeft() * ratio, scene.size() * ratio)
                            .toAlignedRect()
                            .intersected(image.rect());
    if (region.isEmpty())
        return -1;
    // Padding isolates the glyph from adjacent text. The button has no hover
    // plate; sample its actual surface rather than assuming a white theme.
    const auto background = image.pixelColor(region.topLeft());
    const auto foreground = button->property("foreground").value<QColor>();
    const qreal direction[] = {qreal(foreground.red() - background.red()),
                               qreal(foreground.green() - background.green()),
                               qreal(foreground.blue() - background.blue())};
    const qreal contrast =
        direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2];
    if (contrast <= 0)
        return -1;
    int top = image.height(), bottom = -1;
    for (int y = region.top(); y <= region.bottom(); ++y)
        for (int x = region.left(); x <= region.right(); ++x) {
            const auto pixel = image.pixelColor(x, y);
            const qreal coverage = ((pixel.red() - background.red()) * direction[0] +
                                    (pixel.green() - background.green()) * direction[1] +
                                    (pixel.blue() - background.blue()) * direction[2]) /
                                   contrast;
            // Fractionally scaled SVG strokes may have no opaque edge pixels.
            // Measure the half-coverage silhouette, not a near-pure-color subset
            // whose missing antialiased edges can bias the apparent center.
            if (coverage >= .5) {
                top = qMin(top, y);
                bottom = qMax(bottom, y);
            }
        }
    return bottom >= top ? (top + bottom + 1) / (2 * ratio) : -1;
}
qreal renderedNameBodyCenter(const QImage &frame, QQuickWindow *window, QQuickItem *item)
{
    auto *label = renderedText(item);
    if (!label)
        return -1;
    const auto name = label->property("text").toString();
    const auto font = label->property("font").value<QFont>();
    // A capital at the beginning isolates the letter body from later
    // underscores/descenders. CJK names retain their complete glyph check.
    const auto width = !name.isEmpty() && name.front().isUpper()
                           ? QFontMetricsF(font).horizontalAdvance(name.left(1))
                           : label->width();
    return renderedInkCenter(frame, window, label, {}, width);
}
int playlistVisualCount(QQuickItem *item, const QString &name)
{
    int count = item->objectName() == name;
    for (auto *child : item->childItems())
        count += playlistVisualCount(child, name);
    return count;
}
class PageReadyTiming final : public QObject
{
    Q_OBJECT
public:
    QElapsedTimer clock;
    QList<qint64> samples;
    bool armed = false;
    void start()
    {
        clock.start();
        armed = true;
    }
public slots:
    void presented(const QString &)
    {
        if (armed) {
            samples.append(clock.elapsed());
            armed = false;
        }
    }
};
class PlaylistDetailTest : public QObject
{
    Q_OBJECT
private slots:
    void storedCloudPlaylistUsesBoundedHintReadsBeyondTheHotCache()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        {
            SettingsStore prefs(dir.filePath("prefs.ini"));
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setNetworkTransport(1));
            QVERIFY(api.setAccount(100, "offline-domain-fixture"));
            SongMetadataService metadata(api);
            metadata.enableSqlIndex(database);
            PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
            playback.attachMetadata(metadata);
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api);
            PlaylistMutationService mutations(api);
            RouteController router;
            router.registerPage({"playlist-detail", "/playlist/:id", QUrl("qrc:/unused.qml")});
            QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
            PlaylistDetailContext context(api, playback, library, mutations, metadata,
                                          *router.current(), false);
            PlaylistDetailContextTestAccess::seed(context, "Stored playlist");
            PlaylistDetailContextTestAccess::cloud(context);
            QJsonArray hints, entries;
            for (int i = 1; i <= 130; ++i) {
                auto entry = playlistSong(i);
                entry.insert("file_id", 1000 + i);
                entry.insert("sort_index", 131 - i);
                auto meta = entry.value("metadata").toObject();
                meta.insert("opaque", QJsonValue::Null);
                entry.insert("metadata", meta);
                entries.append(entry);
                auto song = entry.value("song").toObject();
                song.insert("cover_url", QString("https://example.com/%1.jpg").arg(i));
                hints.append(QJsonObject{{"song", song},
                                         {"metadata", QJsonObject{}},
                                         {"file_id", 2000 + i},
                                         {"audio_id", 3000 + i},
                                         {"source_file_name", "Original.flac"}});
            }
            PlaylistDetailContextTestAccess::pending(context, 14001, 1);
            PlaylistDetailContextTestAccess::accept(
                context, 14001,
                QJsonObject{
                    {"cloud_list_id", 7},
                    {"revision", 9},
                    {"page", QJsonObject{{"items", entries}, {"total", 130}, {"page", 1}}}});
            QTRY_VERIFY(context.complete());
            CloudAudioIndexTestAccess::page(
                *playback.cloudSources(),
                {{"page", QJsonObject{{"items", hints}, {"total", 130}}}});
            QTRY_VERIFY(playback.cloudSources()->complete());

            QTRY_COMPARE(PlaylistDetailContextTestAccess::hints(context), 130);
            QTRY_VERIFY(!PlaylistDetailContextTestAccess::enriching(context));
            QTRY_VERIFY(context.songs()->presentationsReady());
            QCOMPARE(context.songs()->totalCount(), 130);
            QVERIFY(!PlaylistDetailContextTestAccess::hasRichMirror(context));
            const auto tracks = readCatalogTracks(context.songs());
            QCOMPARE(tracks.size(), 130);
            QCOMPARE(tracks.first().id, QString("130"));
            QCOMPARE(tracks.first().cover, QString("https://example.com/130.jpg"));
            QVERIFY(tracks.first().catalogMetadata.value("opaque").isNull());
            QCOMPARE(tracks.first().catalogMetadata.value("resources"),
                     playlistSong(130).value("metadata").toObject().value("resources"));
            QTRY_COMPARE(library.coverFor("cover-playlist", {}),
                         QString("https://example.com/130.jpg"));
            QTest::qWait(80);
            QCOMPARE(PlaylistDetailContextTestAccess::hints(context), 130);
            context.shutdown();
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
            api.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void hashlessPlaylistRowsDoNotStopPaginationOrEnterPlayback_data()
    {
        QTest::addColumn<bool>("cloud");
        QTest::newRow("public-detail") << false;
        QTest::newRow("cloud-detail") << true;
    }
    void hashlessPlaylistRowsDoNotStopPaginationOrEnterPlayback()
    {
        QFETCH(bool, cloud);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        SongMetadataService metadata(api);
        RouteController router;
        router.registerPage({"playlist-detail", "/playlist/:id", QUrl("qrc:/unused.qml")});
        QVERIFY(router.navigate("playlist-detail", {}, "filter-playlist"));
        auto context = std::make_unique<PlaylistDetailContext>(api, playback, library, mutations,
                                                               metadata, *router.current(), false);
        PlaylistDetailContextTestAccess::seed(*context, "Filtered playlist");
        if (cloud)
            PlaylistDetailContextTestAccess::cloud(*context);
        const auto acceptPage = [&](int number, int total, const QJsonArray &items) {
            const QJsonObject page{
                {"page", number}, {"page_size", 2}, {"total", total}, {"items", items}};
            PlaylistDetailContextTestAccess::pending(*context, 99000 + number, number);
            PlaylistDetailContextTestAccess::accept(
                *context, 99000 + number,
                cloud ? (number == 2 ? QJsonObject{{"page", page}}
                                     : QJsonObject{{"revision", 9}, {"page", page}})
                      : page);
        };
        auto hashless = playlistSong(90);
        auto hashlessSong = hashless["song"].toObject();
        hashlessSong["hash"] = " \t ";
        hashless["song"] = hashlessSong;
        // An entirely filtered page is still a received page, including a
        // named row without an audio hash. It must not end the playlist load.
        acceptPage(1, 6, {QJsonObject{{"song", QJsonObject{}}}, hashless});
        QCOMPARE(context->songs()->totalCount(), 0);
        QCOMPARE(context->total(), quint64(6));
        QVERIFY(!context->complete());
        QCOMPARE(context->filteredInvalidCount(), quint64(2));
        // Missing presentation alone is not a reason to discard a resource.
        const auto sparseSong =
            QJsonObject{{"id", "1"}, {"hash", playlistSong(1)["song"].toObject()["hash"]}};
        acceptPage(2, 6, {QJsonObject{{"song", sparseSong}}, playlistSong(2)});
        QCOMPARE(context->songs()->totalCount(), 2);
        QVERIFY(!context->complete());
        QCOMPARE(context->filteredInvalidCount(), quint64(2));
        acceptPage(3, 6, {hashless, playlistSong(3)});
        QVERIFY(context->complete());
        QCOMPARE(context->songs()->totalCount(), 3);
        QCOMPARE(context->total(), quint64(6));
        QCOMPARE(context->filteredInvalidCount(), quint64(3));
        const auto tracks = readCatalogTracks(context->songs());
        QCOMPARE(tracks[0].id, QString("1"));
        QCOMPARE(tracks[1].id, QString("2"));
        QCOMPARE(tracks[2].id, QString("3"));
        context->actions()->play();
        QCOMPARE(playback.queue()->rowCount(), 3);
        for (const auto &track : playback.queue()->tracks())
            QVERIFY(!track.hash.trimmed().isEmpty());
        // An entirely invalid playlist completes with an empty catalog too.
        context->reload();
        QCOMPARE(context->filteredInvalidCount(), quint64(0));
        if (cloud)
            PlaylistDetailContextTestAccess::cloud(*context);
        acceptPage(1, 2, {hashless, QJsonObject{{"song", QJsonObject{}}}});
        QVERIFY(context->complete());
        QCOMPARE(context->songs()->totalCount(), 0);
        QCOMPARE(context->total(), quint64(2));
        QCOMPARE(context->filteredInvalidCount(), quint64(2));
        context.reset();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void filteredCountHeaderHintUpdatesAndClearsOnRefresh()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        SongMetadataService metadata(api);
        RouteController router;
        router.registerPage({"playlist-detail", "/playlist/:id", QUrl("qrc:/unused.qml")});
        QVERIFY(router.navigate("playlist-detail", {}, "filter-playlist"));
        PlaylistDetailContext context(api, playback, library, mutations, metadata,
                                      *router.current(), false);
        PlaylistDetailContextTestAccess::seed(context, "歌单过滤提示");
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Playlists
Window {
    id: filterWindow
    required property PlaylistDetailContext detail
    property real uiScale: 1
    visible: true
    width: 1000
    height: 320
    color: Theme.main
    Item {
        width: filterWindow.width / filterWindow.uiScale
        height: filterWindow.height / filterWindow.uiScale
        scale: filterWindow.uiScale
        transformOrigin: Item.TopLeft
        PlaylistDetailHeader {
            anchors.left: parent.left
            anchors.right: parent.right
            detailContext: filterWindow.detail
        }
    }
})",
                          QUrl("qrc:/playlist-filter-header.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"detail", QVariant::fromValue(&context)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        QTRY_VERIFY(playlistVisual(window->contentItem(), "playlistFilterInfo"));
        auto *info = playlistVisual(window->contentItem(), "playlistFilterInfo");
        QVERIFY(!info->isVisible());
        auto page = domainPage(1, {1});
        page["items"] = QJsonArray{playlistSong(1), QJsonObject{{"song", QJsonObject{}}}};
        page["total"] = 2;
        PlaylistDetailContextTestAccess::pending(context, 99101, 1);
        PlaylistDetailContextTestAccess::accept(context, 99101, page);
        QTRY_VERIFY(info->isVisible());
        QCOMPARE(info->property("text").toString(), QString("查看无效歌曲过滤说明"));
        QCOMPARE(info->property("tooltipText").toString(),
                 QString("当前列表已过滤 1 首无效歌曲\n通常是因为歌曲信息缺失无法参与播放"));
        const auto artifacts = qEnvironmentVariable("ECHO_PLAYLIST_FILTER_CAPTURES");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25})
                for (int width : {1000, 650}) {
                    Test::moveNativePointer(window, QPoint(1, 1));
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    root->setProperty("uiScale", scale);
                    window->resize(width, 320);
                    QTest::qWait(60);
                    auto *count = playlistVisual(window->contentItem(), "playlistSongCount");
                    QVERIFY(count);
                    const auto countBounds = count->mapRectToScene(count->boundingRect());
                    const auto infoBounds = info->mapRectToScene(info->boundingRect());
                    QVERIFY(infoBounds.left() >= countBounds.right());
                    QVERIFY(qAbs(infoBounds.left() - countBounds.right() - 4 * scale) < .01);
                    QCOMPARE(info->width(), qreal(18));
                    QCOMPARE(info->height(), qreal(18));
                    QVERIFY(!info->property("hoverBackground").toBool());
                    const auto alignmentFrame = window->grabWindow();
                    QVERIFY(!alignmentFrame.isNull());
                    const auto ratio = qreal(alignmentFrame.width()) / window->width();
                    const auto textCenter =
                        renderedInkCenter(alignmentFrame, window, renderedText(count));
                    const auto iconCenter = renderedIconInkCenter(alignmentFrame, window, info);
                    QVERIFY2(textCenter > 0 && iconCenter > 0 &&
                                 qAbs(textCenter - iconCenter) <= 1. / ratio,
                             qPrintable(QString("Filter icon/text ink: %1 / %2 at %3")
                                            .arg(iconCenter)
                                            .arg(textCenter)
                                            .arg(scale)));
                    QVERIFY(window->contentItem()->boundingRect().contains(infoBounds));
                    Test::moveNativePointer(window, infoBounds.center().toPoint());
                    QTRY_VERIFY(info->property("hovered").toBool());
                    QTRY_VERIFY(info->findChild<QObject *>("iconButtonToolTip"));
                    auto *tip = info->findChild<QObject *>("iconButtonToolTip");
                    QTRY_VERIFY(tip->property("visible").toBool());
                    const auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    if (!artifacts.isEmpty())
                        QVERIFY(frame.save(artifacts + QString("/filter-%1-%2-%3.png")
                                                           .arg(dark ? "dark" : "light")
                                                           .arg(scale)
                                                           .arg(width)));
                }
        context.reload();
        QCOMPARE(context.filteredInvalidCount(), quint64(0));
        QTRY_VERIFY(!info->isVisible());
        // A clean readback must also clear the previous filtered count.
        PlaylistDetailContextTestAccess::cloud(context);
        PlaylistDetailContextTestAccess::pending(context, 99102, 1);
        PlaylistDetailContextTestAccess::accept(context, 99102,
                                                QJsonObject{{"revision", 9}, {"page", page}});
        QCOMPARE(context.filteredInvalidCount(), quint64(1));
        mutations.trackPageReconciled(
            QJsonObject{
                {"user_id", 0},
                {"cloud_list_id", 7},
                {"revision", 10},
                {"page", QJsonObject{{"items", QJsonArray{playlistSong(2)}}, {"total", 1}}}},
            api.sessionRevision());
        QCOMPARE(context.filteredInvalidCount(), quint64(0));
        root.reset();
        context.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void sidebarStoredPlaybackReadsAllPagesBeforeRetiringTheContext_data()
    {
        QTest::addColumn<bool>("cloud");
        QTest::addColumn<bool>("shuffle");
        QTest::newRow("owned-cloud") << true << false;
        QTest::newRow("collected-public") << false << false;
        QTest::newRow("owned-shuffle") << true << true;
        QTest::newRow("collected-shuffle") << false << true;
    }
    void sidebarStoredPlaybackReadsAllPagesBeforeRetiringTheContext()
    {
        QFETCH(bool, cloud);
        QFETCH(bool, shuffle);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        {
            SettingsStore prefs(dir.filePath("prefs.ini"));
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setAccount(100, "inline-play-domain-fixture"));
            PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
            playback.setPlayMode(shuffle ? PlaybackService::Shuffle : PlaybackService::ListLoop);
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api);
            UserPlaylistModelTestAccess::setKind(library, cloud ? "owned" : "collected");
            PlaylistMutationService mutations(api);
            LibraryController controller(api, library, mutations);
            SongMetadataService metadata(api);
            metadata.enableSqlIndex(database);
            RouteController router;
            router.registerPage({"home", "/home", QUrl("qrc:/unused-home.qml")});
            QVERIFY(router.navigate("home"));
            PlaylistDetailService service(api, playback, library, mutations, *controller.order(),
                                          metadata, router, true);
            service.attachLibraryController(controller);
            QSignalSpy notices(&service, &PlaylistDetailService::notice);
            const auto route = router.current();
            const auto mounted = router.mountedCount();
            QVERIFY(controller.playPlaylist(7));
            QPointer<PlaylistDetailContext> context =
                PlaylistDetailServiceTestAccess::pending(service);
            QVERIFY(context);
            PlaylistDetailContextTestAccess::preparePages(*context, cloud);
            for (int page = 1; page <= 2; ++page) {
                QJsonArray entries;
                for (int i = (page - 1) * 140 + 1; i <= page * 140; ++i) {
                    auto entry = playlistSong(i);
                    entry.insert("sort_index", i);
                    entries.append(entry);
                }
                const QJsonObject value{{"items", entries}, {"total", 280}, {"page", page}};
                PlaylistDetailContextTestAccess::pending(*context, 98000 + page, page);
                PlaylistDetailContextTestAccess::accept(
                    *context, 98000 + page,
                    cloud ? QJsonObject{{"revision", 9}, {"page", value}} : value);
                if (page == 1) {
                    // The offline seam has no transport to start page two.
                    // Keep its pending request just as real pagination does.
                    PlaylistDetailContextTestAccess::pending(*context, 98002, 2);
                    QTRY_COMPARE(context->songs()->totalCount(), 140);
                    QCOMPARE(playback.queue()->rowCount(), 0);
                    QCOMPARE(controller.pendingPlayListId(), quint64(7));
                }
            }
            QTRY_COMPARE(playback.queue()->rowCount(), 280);
            QCOMPARE(playback.sourceKey(), "queue:playlist:cover-playlist");
            QCOMPARE(controller.pendingPlayListId(), quint64(0));
            QCOMPARE(router.current(), route);
            QCOMPARE(router.mountedCount(), mounted);
            QVERIFY(!PlaylistDetailServiceTestAccess::pending(service));
            QTRY_VERIFY(!context);
            QCOMPARE(notices.size(), 0);
            PlaybackTracks tracks;
            QString readError;
            bool read = false;
            QObject reader;
            playback.queue()->requestTracks(&reader, [&](auto values, auto error) {
                tracks = std::move(values);
                readError = std::move(error);
                read = true;
            });
            QTRY_VERIFY(read);
            QVERIFY2(readError.isEmpty(), qPrintable(readError));
            QCOMPARE(tracks.first().id, QString("1"));
            QCOMPARE(tracks.last().id, QString("280"));
            if (!shuffle)
                QCOMPARE(playback.trackId(), QString("1"));
            QCOMPARE(tracks.last().catalogMetadata.value("resources"),
                     playlistSong(280).value("metadata").toObject().value("resources"));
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
    void sidebarPlaybackCancelsWhileReadingStoredSongs_data()
    {
        QTest::addColumn<QString>("cancel");
        for (const auto &action :
             {"replacement", "other-track", "account", "shutdown", "failure", "cache-recovery"})
            QTest::newRow(action) << QString(action);
    }
    void sidebarPlaybackCancelsWhileReadingStoredSongs()
    {
        QFETCH(QString, cancel);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        {
            SettingsStore prefs(dir.filePath("prefs.ini"));
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setAccount(100, "inline-play-domain-fixture"));
            PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api);
            UserPlaylistModelTestAccess::setKind(library, "owned");
            PlaylistMutationService mutations(api);
            LibraryController controller(api, library, mutations);
            SongMetadataService metadata(api);
            metadata.enableSqlIndex(database);
            RouteController router;
            PlaylistDetailService service(api, playback, library, mutations, *controller.order(),
                                          metadata, router, true);
            service.attachLibraryController(controller);
            QVERIFY(controller.playPlaylist(7));
            QPointer<PlaylistDetailContext> context =
                PlaylistDetailServiceTestAccess::pending(service);
            const QJsonArray songs{playlistSong(1)["song"], playlistSong(2)["song"]};
            PlaylistDetailContextTestAccess::finishPlayback(*context, songs);
            QCOMPARE(controller.pendingPlayListId(), quint64(7));
            QCOMPARE(PlaylistDetailServiceTestAccess::pending(service), context.data());
            QCOMPARE(playback.queue()->rowCount(), 0);
            if (cancel == "cache-recovery") {
                PlaylistDetailContextTestAccess::allowNetwork(*context);
                QSignalSpy invalidated(&database, &SessionDatabase::invalidated);
                QVERIFY(database.submit(
                    this,
                    [](QSqlDatabase &db, const QString &) {
                        const auto path = db.databaseName();
                        db.close();
                        return QFile::remove(path);
                    },
                    [](bool) {}));
                // The next read observes a closed, missing source, retiring
                // admitted old work just as a wholly lost disposable cache does.
                QVERIFY(database.submit(
                    this, [](QSqlDatabase &, const QString &) { return true; }, [](bool) {}));
                QTRY_COMPARE(invalidated.size(), 1);
                QCOMPARE(PlaylistDetailServiceTestAccess::pending(service), context.data());
                QVERIFY(context->loading());
                QCOMPARE(controller.pendingPlayListId(), quint64(7));
                PlaylistDetailContextTestAccess::preparePages(*context, false);
                PlaylistDetailContextTestAccess::pending(*context, 99010, 1);
                PlaylistDetailContextTestAccess::accept(
                    *context, 99010,
                    QJsonObject{{"items", QJsonArray{playlistSong(3)}}, {"total", 1}});
            } else if (cancel == "replacement") {
                QVERIFY(controller.playPlaylist(7));
                auto *replacement = PlaylistDetailServiceTestAccess::pending(service);
                QVERIFY(replacement && replacement != context);
                // Retired children cannot clear a newer intent before deleteLater.
                emit context->songs()->readFailed("retired read");
                QCOMPARE(PlaylistDetailServiceTestAccess::pending(service), replacement);
                PlaylistDetailContextTestAccess::finishPlayback(*replacement,
                                                                {playlistSong(3)["song"]});
            } else if (cancel == "other-track") {
                playback.playTracks({PlaybackTrack::fromDomain(playlistSong(4)["song"].toObject())},
                                    0, "Other queue", "queue:test-other");
            } else if (cancel == "account") {
                QVERIFY(api.setAccount(101, "another-domain-fixture"));
            } else if (cancel == "shutdown") {
                service.shutdown();
            } else
                emit context->songs()->readFailed("cache read failure");
            QTRY_VERIFY(!context);
            QTRY_VERIFY(!PlaylistDetailServiceTestAccess::pending(service));
            QTRY_COMPARE(database.pendingJobs(), 0);
            QCOMPARE(controller.pendingPlayListId(), quint64(0));
            if (cancel == "replacement" || cancel == "cache-recovery")
                QCOMPARE(playback.trackId(), QString("3"));
            else if (cancel == "other-track")
                QCOMPARE(playback.trackId(), QString("4"));
            else
                QCOMPARE(playback.queue()->rowCount(), 0);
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
    void sidebarPlaybackLoadsWithoutMountingAPageAndCancelsOldIntents_data()
    {
        QTest::addColumn<bool>("stored");
        QTest::newRow("memory") << false;
        QTest::newRow("session-sqlite") << true;
    }
    void sidebarPlaybackLoadsWithoutMountingAPageAndCancelsOldIntents()
    {
        QFETCH(bool, stored);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "inline-play-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        UserPlaylistModelTestAccess::setKind(library, "owned");
        PlaylistMutationService mutations(api);
        LibraryController controller(api, library, mutations);
        SongMetadataService metadata(api);
        if (stored)
            metadata.enableSqlIndex(database);
        RouteController router;
        router.registerPage({"home", "/home", QUrl("qrc:/unused-home.qml")});
        QVERIFY(router.navigate("home"));
        PlaylistDetailService service(api, playback, library, mutations, *controller.order(),
                                      metadata, router, true);
        service.attachLibraryController(controller);
        const auto route = router.current();
        const auto mounted = router.mountedCount();
        QVERIFY(controller.playPlaylist(7));
        QPointer<PlaylistDetailContext> first = PlaylistDetailServiceTestAccess::pending(service);
        QVERIFY(first);
        QVERIFY(first->loading());
        QVERIFY(!first->comments());
        QVERIFY(controller.playPlaylist(7));
        auto *second = PlaylistDetailServiceTestAccess::pending(service);
        QVERIFY(second && second != first);
        QCOMPARE(controller.pendingPlayListId(), quint64(7));
        const QJsonArray songs{playlistSong(1)["song"], playlistSong(2)["song"]};
        // A stale completion from the canceled intent cannot start playback.
        PlaylistDetailContextTestAccess::finishPlayback(*first, songs);
        QCOMPARE(playback.queue()->rowCount(), 0);
        PlaylistDetailContextTestAccess::finishPlayback(*second, songs);
        QTRY_COMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(playback.sourceKey(), "queue:playlist:cover-playlist");
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        QCOMPARE(router.current(), route);
        QCOMPARE(router.mountedCount(), mounted);
        QVERIFY(!PlaylistDetailServiceTestAccess::pending(service));
        QVERIFY(controller.playPlaylist(7));
        QVERIFY(PlaylistDetailServiceTestAccess::pending(service));
        const auto tracks = playback.queue()->tracks();
        playback.playTracks(tracks, 1, "Another queue", "queue:test-other");
        QVERIFY(!PlaylistDetailServiceTestAccess::pending(service));
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        // Empty/failed loads leave the current queue intact and release busy.
        QSignalSpy notices(&service, &PlaylistDetailService::notice);
        QVERIFY(controller.playPlaylist(7));
        auto *empty = PlaylistDetailServiceTestAccess::pending(service);
        QVERIFY(empty);
        PlaylistDetailContextTestAccess::finishPlayback(*empty, {});
        QCOMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        QCOMPARE(notices.size(), 1);
        QVERIFY(controller.playPlaylist(7));
        auto *failed = PlaylistDetailServiceTestAccess::pending(service);
        QVERIFY(failed);
        PlaylistDetailContextTestAccess::pending(*failed, 99011, 0);
        PlaylistDetailContextTestAccess::fail(*failed, 99011);
        QCOMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        QCOMPARE(notices.size(), 2);
        QVERIFY(controller.playPlaylist(7));
        QVERIFY(PlaylistDetailServiceTestAccess::pending(service));
        QVERIFY(QMetaObject::invokeMethod(&api, "sessionChanged", Q_ARG(quint64, 1000)));
        QVERIFY(!PlaylistDetailServiceTestAccess::pending(service));
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        QCOMPARE(playback.queue()->rowCount(), 2);
        // A ready current page is reused without creating a second reader.
        UserPlaylistModelTestAccess::seed(library, api);
        UserPlaylistModelTestAccess::setKind(library, "owned");
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *ready = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::finishPlayback(*ready, songs);
        const auto detailRoute = router.current();
        QVERIFY(controller.playPlaylist(7));
        QVERIFY(!PlaylistDetailServiceTestAccess::pending(service));
        QCOMPARE(controller.pendingPlayListId(), quint64(0));
        QCOMPARE(router.current(), detailRoute);
        QTRY_COMPARE(playback.sourceKey(), "queue:playlist:cover-playlist");
        QCOMPARE(playback.queue()->rowCount(), 2);
        // Successful deletion leaves only the matching detail. No write is sent.
        emit controller.removed("another-playlist");
        QCOMPARE(router.current(), detailRoute);
        emit controller.removed("cover-playlist");
        QCOMPARE(router.current(), route);
        service.shutdown();
        router.shutdown();
    }
    void replayAfterRemovalUsesEditedPlaylist()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        playback.attachMetadata(metadata);
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        UserPlaylistModelTestAccess::setKind(library, "owned");
        PlaylistMutationService mutations(api);
        LibraryController controller(api, library, mutations);
        RouteController router;
        router.registerPage({"home", "/home", QUrl("qrc:/unused-home.qml")});
        PlaylistDetailService service(api, playback, library, mutations, *controller.order(),
                                      metadata, router, true);
        service.registerRoutes(router);
        service.attachLibraryController(controller);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        QPointer<PlaylistDetailContext> detail = service.contextFor(router.current());
        using A = PlaylistDetailContextTestAccess;
        A::preparePages(*detail, true);
        QJsonArray entries;
        for (int id : {1, 2, 3}) {
            auto row = playlistSong(id);
            row["file_id"] = id * 111;
            row["sort_index"] = id;
            entries.append(row);
        }
        const QJsonObject snapshot{{"cloud_list_id", 7},
                                   {"revision", 10},
                                   {"page", QJsonObject{{"items", entries}, {"total", 3}}}};
        const auto queued = [&] {
            QStringList ids;
            for (const auto &track : playback.queue()->tracks())
                ids.append(track.id);
            return ids;
        };
        A::pending(*detail, 19101, 1);
        A::accept(*detail, 19101, snapshot);
        QTRY_VERIFY(detail->complete());
        detail->actions()->play();
        const QStringList original{"1", "2", "3"}, edited{"1", "3"};
        QTRY_COMPARE(queued(), original);
        mutations.trackFilesRemoved(7, {222}, api.sessionRevision());
        mutations.tracksReconciled(7, 10, 2, api.sessionRevision());
        QCOMPARE(detail->songs()->totalCount(), 2);
        QCOMPARE(queued(), original);
        detail->actions()->play();
        QTRY_COMPARE(queued(), edited);
        // A readback at the acknowledged version may still list the removed file.
        mutations.trackPageReconciled(snapshot, api.sessionRevision());
        QTRY_VERIFY(detail->complete());
        QCOMPARE(detail->songs()->totalCount(), 2);
        QCOMPARE(queued(), edited);

        // Off-page replay loads a fresh source without mounting the detail page.
        QVERIFY(router.navigate("home"));
        QVERIFY(detail);
        const auto replay = [&](quint64 request, const QJsonObject &page) {
            const auto sequence = playback.clock().value("trackSeq");
            QVERIFY(controller.playPlaylist(7));
            auto *pending = PlaylistDetailServiceTestAccess::pending(service);
            QVERIFY(pending);
            A::preparePages(*pending, true);
            A::pending(*pending, request, 1);
            A::accept(*pending, request, page);
            QTRY_COMPARE(controller.pendingPlayListId(), quint64(0));
            QVERIFY(playback.clock().value("trackSeq") != sequence);
            QCOMPARE(playback.sourceKey(), "queue:playlist:cover-playlist");
        };
        replay(19102, snapshot);
        QCOMPARE(queued(), edited);
        auto newer = snapshot;
        newer["revision"] = 11;
        replay(19103, newer);
        QCOMPARE(queued(), original);
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void acknowledgedRemovalSurvivesRefreshFailureAndLatePages()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        playback.attachMetadata(metadata);
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        RouteController router;
        router.registerPage({"playlist-detail", "/playlist/:id", QUrl("qrc:/unused.qml")});
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        PlaylistDetailContext context(api, playback, library, mutations, metadata,
                                      *router.current(), false);
        PlaylistDetailContextTestAccess::preparePages(context, true);
        const auto entry = [](int id) {
            auto value = playlistSong(id);
            value["file_id"] = id * 111;
            value["sort_index"] = id;
            return value;
        };
        const auto snapshot = [](int revision, int total, QJsonArray items) {
            return QJsonObject{{"cloud_list_id", 7},
                               {"revision", revision},
                               {"page", QJsonObject{{"items", items}, {"total", total}}}};
        };
        PlaylistDetailContextTestAccess::pending(context, 19001, 1);
        PlaylistDetailContextTestAccess::accept(context, 19001,
                                                snapshot(10, 2, {entry(1), entry(2)}));
        QTRY_VERIFY(context.complete());
        QTRY_COMPARE(context.songs()->count(), 2);
        context.songs()->toggleSelected("2");
        const QPersistentModelIndex retained(context.songs()->index(1));
        QSignalSpy resets(context.songs(), &QAbstractItemModel::modelReset);
        const auto title = context.detail()["title"];
        context.reload();
        QCOMPARE(context.songs()->totalCount(), 2);
        QCOMPARE(context.detail()["title"], title);
        PlaylistDetailContextTestAccess::pending(context, 19002, 1);
        auto pendingMembership = entry(1);
        pendingMembership["file_id"] = 999;
        PlaylistDetailContextTestAccess::accept(context, 19002,
                                                snapshot(11, 4, {pendingMembership, entry(3)}));
        QTRY_VERIFY(!PlaylistDetailContextTestAccess::storing(context));
        QCOMPARE(context.songs()->totalCount(), 2);
        PlaylistDetailContextTestAccess::pending(context, 19003, 2);
        // The staged new file belongs to the same audio as an accepted old
        // file. Removing it must not remove the accepted membership.
        mutations.trackFilesRemoved(7, {999}, api.sessionRevision());
        QCOMPARE(context.songs()->totalCount(), 2);
        mutations.trackFilesRemoved(7, {111}, api.sessionRevision());
        mutations.tracksReconciled(7, 12, 1, api.sessionRevision());
        QTRY_COMPARE(context.songs()->totalCount(), 1);
        QVERIFY(retained.isValid());
        QCOMPARE(retained.row(), 0);
        QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
        const auto remaining = readCatalogTracks(context.songs());
        QCOMPARE(remaining.size(), 1);
        QCOMPARE(remaining.first().id, QString("2"));
        QCOMPARE(remaining.first().catalogMetadata.value("resources"),
                 playlistSong(2).value("metadata").toObject().value("resources"));
        PlaylistDetailContextTestAccess::accept(context, 19003, snapshot(11, 2, {entry(1)}));
        QCOMPARE(context.songs()->totalCount(), 1);
        PlaylistDetailContextTestAccess::pending(context, 19004, 1);
        PlaylistDetailContextTestAccess::fail(context, 19004);
        QCOMPARE(context.songs()->totalCount(), 1);
        mutations.trackPageReconciled(snapshot(12, 2, {entry(1), entry(2)}), api.sessionRevision());
        QTRY_VERIFY(context.complete());
        QTRY_COMPARE(context.songs()->totalCount(), 1);
        QVERIFY(retained.isValid());
        QVERIFY(resets.isEmpty());
        mutations.trackPageReconciled(snapshot(12, 2, {entry(1), entry(2)}), api.sessionRevision());
        QTRY_VERIFY(context.complete());
        QCOMPARE(context.songs()->totalCount(), 1);
        // A new membership for the same audio is not the removed file.
        auto added = entry(1);
        added["file_id"] = 999;
        mutations.trackPageReconciled(snapshot(13, 2, {added, entry(2)}), api.sessionRevision());
        QTRY_VERIFY(context.complete());
        QTRY_COMPARE(context.songs()->totalCount(), 2);
        QVERIFY(api.setAccount(200, "other-token"));
        QCOMPARE(context.songs()->totalCount(), 0);
        context.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void explicitRefreshReplacesContextWithoutRevivingRemovedFiles()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        SongMetadataService metadata(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        PlaylistDetailService service(api, playback, library, mutations, order, metadata, router,
                                      false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        QPointer<PlaylistDetailContext> original = service.contextFor(router.current());
        using A = PlaylistDetailContextTestAccess;
        A::preparePages(*original, true);
        const auto entry = [](int id) {
            auto row = playlistSong(id);
            row["file_id"] = id * 111;
            return row;
        };
        const QJsonObject snapshot{
            {"cloud_list_id", 7},
            {"revision", 12},
            {"page", QJsonObject{{"items", QJsonArray{entry(1), entry(2)}}, {"total", 2}}}};
        A::pending(*original, 19201, 1);
        A::accept(*original, 19201, snapshot);
        QCOMPARE(original->songs()->totalCount(), 2);
        mutations.trackFilesRemoved(7, {111}, api.sessionRevision());
        mutations.tracksReconciled(7, 12, 1, api.sessionRevision());
        QCOMPARE(original->songs()->totalCount(), 1);
        const auto instance = router.current()->instanceId();
        router.refresh();
        QVERIFY(router.current()->instanceId() != instance);
        auto *replacement = service.contextFor(router.current());
        QVERIFY(replacement != original);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!original);
        A::preparePages(*replacement, true);
        A::pending(*replacement, 19202, 1);
        A::accept(*replacement, 19202, snapshot);
        QCOMPARE(replacement->songs()->totalCount(), 1);
        QCOMPARE(replacement->songs()->item(0)["resourceId"].toString(), QString("2"));
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void confirmedTrackPagesKeepUnchangedRowsAndDetails()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, metadata, router,
                                      false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "Retained title");
        PlaylistDetailContextTestAccess::cloud(*context);
        const auto snapshot = [](int list, int revision, const QJsonArray &items) {
            return QJsonObject{{"user_id", 100},
                               {"cloud_list_id", list},
                               {"revision", revision},
                               {"page", QJsonObject{{"items", items}, {"total", items.size()}}}};
        };
        mutations.trackPageReconciled(snapshot(7, 10, {playlistSong(1), playlistSong(2)}),
                                      api.sessionRevision());
        QCOMPARE(context->songs()->totalCount(), 2);
        context->songs()->toggleSelected("2");
        const QPersistentModelIndex retained(context->songs()->index(1));
        QSignalSpy resets(context->songs(), &QAbstractItemModel::modelReset);
        const auto route = router.current();
        context->reload();
        QCOMPARE(router.current(), route);
        QCOMPARE(service.contextFor(route), context);
        QCOMPARE(context->songs()->totalCount(), 2);
        QVERIFY(retained.isValid());
        mutations.libraryInvalidated();
        mutations.trackPageReconciled(snapshot(8, 11, {}), api.sessionRevision());
        QCoreApplication::processEvents();
        QCOMPARE(context->songs()->totalCount(), 2);
        mutations.trackPageReconciled(
            snapshot(7, 11, {playlistSong(1), playlistSong(2), playlistSong(3)}),
            api.sessionRevision());
        QCOMPARE(context->songs()->totalCount(), 3);
        QVERIFY(retained.isValid());
        QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
        mutations.trackPageReconciled(snapshot(7, 12, {playlistSong(2), playlistSong(3)}),
                                      api.sessionRevision());
        QCOMPARE(retained.row(), 0);
        QVERIFY(retained.isValid());
        QCOMPARE(context->detail()["title"].toString(), QString("Cover playlist"));
        QVERIFY(resets.isEmpty());
        QVERIFY(context->complete());
        QVERIFY(!context->loading());
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void libraryResponseVariationsDoNotRejectThePage()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "test-token"));
        UserPlaylistModel library(api);
        QAbstractItemModelTester tester(&library,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QJsonObject row{{"cloud_list_id", 7},
                              {"global_id", "collection-7"},
                              {"title", "Known fields"},
                              {"kind", "owned"},
                              {"editable", true},
                              {"song_count", 3},
                              {"revision", 1}};
        auto other = row;
        other["cloud_list_id"] = 8;
        other["global_id"] = "collection-8";
        other["title"] = "Second row";
        other["kind"] = "unknown";
        // Count/page echoes and extensions must not become a second schema gate.
        const QJsonObject payload{{"user_id", 100},
                                  {"total_revision", 4},
                                  {"page", QJsonObject{{"total", 1},
                                                       {"page", 42},
                                                       {"page_size", 999},
                                                       {"items", QJsonArray{row, row, other}}}}};
        UserPlaylistModelTestAccess::accept(library, api, payload);
        QCOMPARE(library.state(), UserPlaylistModel::State::Ready);
        // Repeated identifiers are separate provider rows. The model assigns
        // stable view identities instead of dropping or merging catalog facts.
        QCOMPARE(library.rowCount(), 3);
        QCOMPARE(library.index(0).data(UserPlaylistModel::TitleRole).toString(), "Known fields");
        QCOMPARE(library.index(1).data(UserPlaylistModel::CloudListIdRole).toULongLong(), 7);
        QCOMPARE(library.index(2).data(UserPlaylistModel::CloudListIdRole).toULongLong(), 8);
        QCOMPARE(library.index(2).data(UserPlaylistModel::KindRole).toString(), "unknown");
        QVERIFY(!library.cloudIdAt(2));
        QVERIFY(library.errorMessage().isEmpty());
        api.shutdown();
    }

    void filenameArtistPresentationAcquiresIdentityWithoutChangingSource()
    {
        const QJsonObject rawArtists{{"id", 0}, {"name", ""}};
        QJsonObject song{{"id", "64323384"},
                         {"title", "我的楼兰"},
                         {"hash", "18EFAFDA366BDA9CEDEEC7F520227AB9"},
                         {"artists", QJsonArray{QJsonObject{{"name", "云朵"}}}},
                         {"album_id", "2603117"},
                         {"album_title", "倔强"},
                         {"cover_url", "https://example.test/cover.jpg"},
                         {"metadata", QJsonObject{{"source_file_name", "云朵 - 我的楼兰.mp3"},
                                                  {"filename_artist_name", "云朵"},
                                                  {"artists", QJsonArray{rawArtists}}}}};
        QVERIFY(SongMetadataService::needsCompletion(song));
        SongCatalogModel model;
        model.appendSongs({song});
        auto before = model.trackProjection("64323384").value();
        QCOMPARE(before.title, QString("我的楼兰"));
        QCOMPARE(before.artist, QString("云朵"));
        QCOMPARE(before.artistLinks()[0].toMap()["id"].toString(), QString());
        model.toggleSelected("64323384");
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        const QJsonObject presentation{
            {"id", "64323384"},
            {"title", "我的楼兰"},
            {"artists", QJsonArray{QJsonObject{{"id", 6743}, {"name", "云朵"}}}}};
        model.applyPresentations({presentation});
        const auto after = model.trackProjection("64323384").value();
        QCOMPARE(after.artistLinks()[0].toMap()["id"].toString(), QString("6743"));
        QCOMPARE(after.title, QString("我的楼兰"));
        QCOMPARE(after.catalogMetadata["artists"].toArray(), QJsonArray{rawArtists});
        QCOMPARE(after.hash, before.hash);
        QCOMPARE(after.catalogMetadata["source_file_name"],
                 before.catalogMetadata["source_file_name"]);
        QCOMPARE(resets.size(), 0);
        QCOMPARE(model.selectedCount(), 1);
        song["artists"] = QJsonArray{rawArtists};
        auto meta = song["metadata"].toObject();
        meta.remove("filename_artist_name");
        song["metadata"] = meta;
        QVERIFY(SongMetadataService::needsCompletion(song));
        QCOMPARE(SongMetadataService::completeSong(song, presentation)["artists"],
                 presentation["artists"]);
    }
    void metadataConsumersShareFactsAndCancelIndependently()
    {
        ApiClient api(DeviceIdentity::temporary());
        SongMetadataService metadata(api);
        QSignalSpy ready(&metadata, &SongMetadataService::completed);
        SongMetadataServiceTestAccess::flight(metadata, 999001, {"1"});
        const auto first = metadata.request({"1"});
        const auto canceled = metadata.request({"1"});
        metadata.cancel(canceled);
        SongMetadataServiceTestAccess::accept(metadata, 999001,
                                              {QJsonObject{{"id", "1"}, {"title", "Canonical"}}});
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.first()[0].toULongLong(), first);
        const auto cached = metadata.request({"1"});
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(ready.last()[0].toULongLong(), cached);
        QCOMPARE(ready.last()[1].toJsonArray().size(), 1);
        SongMetadataServiceTestAccess::flight(metadata, 999002, {"2"});
        metadata.request({"2"});
        SongMetadataServiceTestAccess::accept(metadata, 999002, {});
        QTRY_COMPARE(ready.size(), 3);
        metadata.request({"2"});
        QTRY_COMPARE(ready.size(), 4);
        QVERIFY(ready.last()[1].toJsonArray().isEmpty());
        metadata.shutdown();
        api.shutdown();
    }
    void completionPreservesOriginalTitleAndSynchronizesSortedCover()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "test-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        SidebarPlaylistModel sidebar(library);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "Cover playlist");
        PlaylistDetailContextTestAccess::cloud(*context);
        auto entry = [](int id, int sort, const QString &cover) {
            auto v = playlistSong(id);
            auto s = v["song"].toObject();
            s["cover_url"] = cover;
            s["artists"] = QJsonArray{};
            s["album_id"] = "0";
            s["album_title"] = "";
            v["song"] = s;
            v["sort_index"] = sort;
            auto meta = v["metadata"].toObject();
            meta["source_file_name"] = "原歌手 - Original (Live).mp3";
            v["metadata"] = meta;
            return v;
        };
        const auto reply = [](int page, const QJsonArray &items) {
            return QJsonObject{
                {"user_id", 100},
                {"cloud_list_id", 7},
                {"revision", 9},
                {"page",
                 QJsonObject{{"page", page}, {"page_size", 2}, {"total", 3}, {"items", items}}}};
        };
        PlaylistDetailContextTestAccess::pending(*context, 90001, 1);
        PlaylistDetailContextTestAccess::accept(
            *context, 90001,
            reply(1, {entry(2, 20, "https://example.com/second.jpg"), entry(1, 10, "")}));
        QCOMPARE(library.index(0).data(UserPlaylistModel::CoverUrlRole).toString(),
                 QString("https://example.com/server.jpg"));
        PlaylistDetailContextTestAccess::pending(*context, 90002, 2);
        PlaylistDetailContextTestAccess::accept(
            *context, 90002, reply(2, {entry(3, 30, "https://example.com/third.jpg")}));
        QVERIFY(context->complete());
        QCOMPARE(context->detail()["cover_url"].toString(),
                 QString("https://example.com/second.jpg"));
        QCOMPARE(sidebar.index(0, 0).data(UserPlaylistModel::CoverUrlRole).toString(),
                 context->detail()["cover_url"].toString());
        const auto before = context->songs()->trackProjection("1").value();
        context->songs()->toggleSelected("1");
        QSignalSpy resets(context->songs(), &QAbstractItemModel::modelReset);
        PlaylistDetailContextTestAccess::resumeCachedPresentation(
            *context,
            {QJsonObject{{"id", "1"},
                         {"title", "Original (Live)"},
                         {"album_id", "123"},
                         {"album_title", "Album"},
                         {"artists", QJsonArray{QJsonObject{{"id", 8}, {"name", "Artist"}}}},
                         {"cover_url", "https://example.com/first.jpg"}}});
        QTRY_COMPARE(context->songs()->trackProjection("1")->title, QString("Original (Live)"));
        QCOMPARE(resets.size(), 0);
        QCOMPARE(context->songs()->selectedCount(), 1);
        const auto after = context->songs()->trackProjection("1").value();
        QCOMPARE(after.hash, before.hash);
        QCOMPARE(after.catalogPrivilege, before.catalogPrivilege);
        QCOMPARE(after.catalogMetadata["resources"], before.catalogMetadata["resources"]);
        QCOMPARE(after.catalogMetadata["source_file_name"],
                 before.catalogMetadata["source_file_name"]);
        QCOMPARE(after.title, QString("Original (Live)"));
        QCOMPARE(context->detail()["cover_url"].toString(),
                 QString("https://example.com/first.jpg"));
        QCOMPARE(sidebar.index(0, 0).data(UserPlaylistModel::CoverUrlRole).toString(),
                 context->detail()["cover_url"].toString());
        UserPlaylistModelTestAccess::seed(library, api, true);
        library.publishAutoCover({7}, 99, "https://example.com/auto.jpg", api.sessionRevision());
        QCOMPARE(context->detail()["cover_url"].toString(),
                 QString("https://example.com/manual.jpg"));
        const auto session = api.sessionRevision();
        QVERIFY(api.setAccount(200, "other-token"));
        UserPlaylistModelTestAccess::seed(library, api);
        library.publishAutoCover({7}, 100, "https://example.com/stale.jpg", session);
        QCOMPARE(library.index(0).data(UserPlaylistModel::CoverUrlRole).toString(),
                 QString("https://example.com/server.jpg"));
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void refreshWhileDelegatesAreAliveKeepsTheBackingModel()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongCatalogModel songs;
        SongCatalogActions actions(songs, playback);
        ThemeStore theme(prefs);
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
import EchoMusic.Music
import EchoMusic.Theme
Window {
 id: window
 required property SongCatalogModel songs
 required property SongCatalogActions actions
 property bool busy: true
 property string errorText: ""
 color: Theme.main
 visible: true; width: 1000; height: 700
 SongCatalogView {
  anchors.fill: parent
  collection: window.songs; actions: window.actions; loading: window.busy
  resourceActive: true
  errorMessage: window.errorText
  headerComponent: Component { SongDetailHeader { heading: "Refresh lifecycle" } }
 }
})",
                          QUrl("qrc:/song-refresh-lifecycle.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"songs", QVariant::fromValue(&songs)}, {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto drainIncubation = [&] {
            if (auto *controller = engine.incubationController())
                controller->incubateFor(20);
            QCoreApplication::processEvents();
        };
        QJsonArray page;
        for (int i = 1; i <= 100; ++i) {
            const auto value = playlistSong(i);
            auto song = value["song"].toObject();
            song["metadata"] = value["metadata"];
            page.append(song);
        }
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *catalog = playlistVisual(window->contentItem(), "songCatalogView");
        QVERIFY(catalog);
        QTRY_COMPARE(catalog->property("scrollTop").toReal(), 0.);
        QJsonArray initialPage;
        for (int i = 30; i < page.size(); ++i)
            initialPage.append(page[i]);
        songs.appendSongs(initialPage);
        window->setProperty("busy", false);
        QTRY_VERIFY(playlistVisual(window->contentItem(), "songDelegate"));
        drainIncubation();
        QTest::qWait(350);
        QCOMPARE(catalog->property("scrollTop").toReal(), 0.);
        // A later globally sorted page can insert songs before the first
        // accepted page. The expanded header remains part of logical top.
        songs.replaceSongs(page, true);
        QTest::qWait(350);
        QCOMPARE(catalog->property("scrollTop").toReal(), 0.);
        auto *list = playlistVisual(window->contentItem(), "discoverySongs");
        QVERIFY(list);
        QSignalSpy modelChanges(list, SIGNAL(modelChanged()));
        QPointer<QQuickItem> retainedRow = playlistVisual(window->contentItem(), "songDelegate");
        QVERIFY(retainedRow);
        const auto retainedId = retainedRow->property("resourceId").toString();
        const auto retainedY = retainedRow->mapToScene({0, 0}).y();
        songs.toggleSelected(retainedId);
        auto extended = page;
        auto extra = playlistSong(101)["song"].toObject();
        extra["metadata"] = playlistSong(101)["metadata"];
        extended.append(extra);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            songs.replaceSongs(extended, true);
            drainIncubation();
            QVERIFY(retainedRow);
            QCOMPARE(retainedRow->property("resourceId").toString(), retainedId);
            QTRY_VERIFY(qAbs(retainedRow->mapToScene({0, 0}).y() - retainedY) < .1);
            QCOMPARE(songs.selectedCount(), 1);
            songs.replaceSongs(page, true);
            drainIncubation();
            QVERIFY(retainedRow);
            QTRY_VERIFY(qAbs(retainedRow->mapToScene({0, 0}).y() - retainedY) < .1);
            const auto captures = qEnvironmentVariable("ECHO_COLLECTION_INCREMENTAL_CAPTURES");
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                QTest::qWait(40);
                QVERIFY(window->grabWindow().save(captures + (mode == ThemeStore::Light
                                                                  ? "/retained-light.png"
                                                                  : "/retained-dark.png")));
            }
        }
        window->setProperty("busy", true);
        drainIncubation();
        QVERIFY(retainedRow);
        QVERIFY(retainedRow->isVisible());
        // CatalogSongList keeps cold placeholders in pooled delegates.
        // A refresh must never replace a visible, populated row with one.
        const auto visibleSkeleton = [](auto &&visit, QQuickItem *item) -> bool {
            if (!item->isVisible())
                return false;
            if (item->objectName() == "songSkeletonRow")
                return true;
            for (auto *child : item->childItems())
                if (visit(visit, child))
                    return true;
            return false;
        };
        QVERIFY(!visibleSkeleton(visibleSkeleton, window->contentItem()));
        QCOMPARE(songs.selectedCount(), 1);
        QCOMPARE(modelChanges.count(), 0);
        window->setProperty("busy", false);
        for (int i = 0; i < 40; ++i) {
            // Reproduce the success -> playlist reload -> empty -> loading
            // sequence with live required-role delegates, without online writes.
            songs.clear();
            window->setProperty("busy", true);
            drainIncubation();
            QTRY_VERIFY(playlistVisual(window->contentItem(), "songSkeletonRow"));
            auto *loading = playlistVisual(window->contentItem(), "catalogLoadingSongs");
            QVERIFY(loading);
            QTest::qWait(20);
            const auto loadingImage = window->grabWindow();
            const auto artifacts = qEnvironmentVariable("ECHO_SKELETON_OVERLAP_ARTIFACTS");
            if (i == 0 && !artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QVERIFY(loadingImage.save(artifacts + "/catalog-loading.png"));
            }
            auto *content = loading->property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            QList<QRectF> rows;
            for (auto *child : content->childItems())
                if (child->objectName() == "songSkeletonRow" && child->isVisible())
                    rows.append(child->mapRectToScene(child->boundingRect()));
            QVERIFY(rows.size() > 1);
            std::sort(rows.begin(), rows.end(),
                      [](const auto &a, const auto &b) { return a.top() < b.top(); });
            for (int r = 0; r < rows.size(); ++r) {
                QVERIFY2(qAbs(rows[r].height() - 60) < .5,
                         qPrintable(QString("Loading row height=%1").arg(rows[r].height())));
                if (r)
                    QVERIFY2(rows[r].top() >= rows[r - 1].bottom() - .5,
                             "Song skeleton delegates overlap while the catalog reloads");
            }
            theme.setMode(i % 2 == 0 ? ThemeStore::Dark : ThemeStore::Light);
            if (i % 5 == 0) {
                window->hide();
                drainIncubation();
                window->show();
            }
            // Allow an actual frame before retiring loading materials, rather
            // than only testing synchronous QML creation/destruction.
            QTest::qWait(20);
            if (i % 2 == 0) {
                window->setProperty("errorText", QStringLiteral("加载失败，请重试"));
                window->setProperty("busy", false); // Cancel/failed reload.
                drainIncubation();
            }
            songs.appendSongs(page);
            window->setProperty("errorText", QString());
            window->setProperty("busy", false);
            drainIncubation();
            QTRY_VERIFY(playlistVisual(window->contentItem(), "songDelegate"));
        }
        // Loading presentation must not replace a live role model with an
        // integer model. Stable ownership keeps delegate contexts valid.
        QCOMPARE(modelChanges.size(), 0);
        QCOMPARE(songs.count(), 100);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void appendPreservesSelectionAndAvoidsResets()
    {
        SongCatalogModel model;
        QAbstractItemModelTester check(&model,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto song = [](int id) {
            auto v = playlistSong(id);
            auto s = v["song"].toObject();
            s["metadata"] = v["metadata"];
            return s;
        };
        model.appendSongs({song(1), song(2)});
        model.toggleSelected("1");
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        model.appendSongs({song(2), song(3)});
        QCOMPARE(resets.size(), 0);
        // Duplicate domain ids stay as separate rows with distinct view keys.
        QCOMPARE(model.count(), 4);
        QCOMPARE(model.selectedCount(), 1);
        QVERIFY(model.item(1)["resourceId"].toString() != model.item(2)["resourceId"].toString());
        QCOMPARE(model.trackProjection("3")->catalogMetadata["payment_type"].toInt(), 3);
        model.setQuery("3");
        model.appendSongs({song(4)});
        QCOMPARE(model.count(), 1);
        QCOMPARE(model.selectedCount(), 1);
        model.setQuery({});
        model.replaceSongs({song(2), song(1), song(3), song(4)}, true);
        QCOMPARE(model.item(0)["resourceId"].toString(), QString("2"));
        QCOMPARE(model.selectedCount(), 1);
    }
    void orderedBatchLateDeliveryAndRouteEviction()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "public-one"));
        auto *route = router.current();
        auto *context = service.contextFor(route);
        QAbstractItemModelTester check(context->songs(),
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        PlaylistDetailContextTestAccess::seed(*context, "第一个歌单");
        PlaylistDetailContextTestAccess::setSize(*context, 2);
        PlaylistDetailContextTestAccess::pending(*context, 1001, 1);
        PlaylistDetailContextTestAccess::accept(*context, 1001, domainPage(1, {1, 2}));
        QCOMPARE(context->songs()->count(), 2);
        // The disabled transport makes followup requests fail. Reset only the
        // presentation error; these are canonical-domain lifecycle inputs.
        context->reload();
        PlaylistDetailContextTestAccess::seed(*context, "第一个歌单");
        PlaylistDetailContextTestAccess::setSize(*context, 2);
        PlaylistDetailContextTestAccess::pending(*context, 2001, 1);
        PlaylistDetailContextTestAccess::pending(*context, 2002, 2);
        PlaylistDetailContextTestAccess::pending(*context, 2003, 3);
        PlaylistDetailContextTestAccess::pending(*context, 2004, 4);
        PlaylistDetailContextTestAccess::accept(*context, 2003, domainPage(3, {5}));
        QCOMPARE(context->songs()->count(), 2);
        PlaylistDetailContextTestAccess::accept(*context, 2002, domainPage(2, {2, 4}));
        QCOMPARE(context->songs()->count(), 2);
        PlaylistDetailContextTestAccess::accept(*context, 2001, domainPage(1, {1, 2}));
        // Short nonempty pages do not establish EOF while total says more.
        PlaylistDetailContextTestAccess::accept(*context, 2004, domainPage(4, {}));
        QCOMPARE(context->songs()->count(), 5);
        QVERIFY(context->complete());
        // The repeated album audio id keeps both provider rows and the second
        // occurrence receives its own view key.
        QVERIFY(context->songs()->item(1)["resourceId"].toString() !=
                context->songs()->item(2)["resourceId"].toString());
        QCOMPARE(context->songs()->item(3)["resourceId"].toString(), QString("4"));
        QCOMPARE(context->songs()->item(4)["resourceId"].toString(), QString("5"));
        PlaylistDetailContextTestAccess::pending(*context, 3001, 4);
        QVERIFY(router.navigate("playlist-detail", {}, "public-two"));
        PlaylistDetailContextTestAccess::accept(*context, 3001, domainPage(4, {7}));
        QCOMPARE(context->songs()->count(), 5);
        auto *second = service.contextFor(router.current());
        QVERIFY(second != context);
        QCOMPARE(second->songs()->count(), 0);
        QPointer<PlaylistDetailContext> old = context;
        router.setCachePolicy(false, 1);
        QTRY_VERIFY(old.isNull());
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void emptyPageDiscardsInFlightSiblings()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "eof-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "EOF");
        PlaylistDetailContextTestAccess::setSize(*context, 2);
        PlaylistDetailContextTestAccess::pending(*context, 9101, 1);
        PlaylistDetailContextTestAccess::pending(*context, 9102, 2);
        PlaylistDetailContextTestAccess::pending(*context, 9103, 3);
        PlaylistDetailContextTestAccess::accept(*context, 9101, domainPage(1, {1, 2}));
        PlaylistDetailContextTestAccess::accept(*context, 9103, domainPage(3, {5, 6}));
        PlaylistDetailContextTestAccess::accept(*context, 9102, domainPage(2, {}));
        QCOMPARE(context->songs()->count(), 2);
        QVERIFY(context->complete());
        // Late pages after EOF cannot extend the settled catalog.
        PlaylistDetailContextTestAccess::pending(*context, 9104, 4);
        PlaylistDetailContextTestAccess::accept(*context, 9104, domainPage(4, {9, 10}));
        QCOMPARE(context->songs()->count(), 2);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void partialFailureAndAccountGeneration()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "partial-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "Partial");
        PlaylistDetailContextTestAccess::setSize(*context, 2);
        PlaylistDetailContextTestAccess::pending(*context, 7001, 1);
        PlaylistDetailContextTestAccess::accept(*context, 7001, domainPage(1, {1, 2}));
        PlaylistDetailContextTestAccess::pending(*context, 7002, 2);
        PlaylistDetailContextTestAccess::pending(*context, 7003, 3);
        PlaylistDetailContextTestAccess::pending(*context, 7004, 4);
        PlaylistDetailContextTestAccess::fail(*context, 7003);
        QVERIFY(context->loading());
        QVERIFY(context->errorMessage().isEmpty());
        PlaylistDetailContextTestAccess::accept(*context, 7004, domainPage(4, {9}));
        PlaylistDetailContextTestAccess::accept(*context, 7002, domainPage(2, {3, 4}));
        QCOMPARE(context->songs()->count(), 4);
        QVERIFY(!context->complete());
        QVERIFY(!context->loading());
        QCOMPARE(context->errorMessage(), QString("sample page failure"));
        PlaylistDetailContextTestAccess::pending(*context, 8001, 4);
        api.advanceSession();
        QCOMPARE(context->songs()->count(), 0);
        QVERIFY(context->detail().isEmpty());
        PlaylistDetailContextTestAccess::accept(*context, 8001, domainPage(4, {9}));
        QCOMPARE(context->songs()->count(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void liveOwnPlaylistPlayback()
    {
        if (!qEnvironmentVariableIsSet("ECHO_PLAYLIST_ACCOUNT_INPUT"))
            QSKIP("Opt-in current account, memory-only credentials and isolated playback state");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity{identity["mid"].toString(), identity["dfid"].toString(),
                                     identity["guid"].toString(), identity["mac"].toString(),
                                     identity["device_name"].toString(), "-", "-"});
        NetworkPreferences network(prefs, api);
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                               identity["token"].toString(), identity["t1"].toString()));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, true);
        service.registerRoutes(router);
        library.fetchMore({});
        QTRY_VERIFY_WITH_TIMEOUT(library.state() != UserPlaylistModel::State::Loading, 45000);
        QCOMPARE(library.state(), UserPlaylistModel::State::Ready);
        int row = -1;
        for (int i = 0; i < library.rowCount(); ++i)
            if (library.cloudIdAt(i) &&
                library.index(i).data(UserPlaylistModel::SongCountRole).toULongLong() > 0) {
                row = i;
                break;
            }
        QVERIFY(row >= 0);
        const auto global = library.index(row).data(UserPlaylistModel::GlobalIdRole).toString();
        QVERIFY(router.navigate("playlist-detail", {}, global));
        auto *context = service.contextFor(router.current());
        QTRY_VERIFY_WITH_TIMEOUT(!context->loading(), 45000);
        QVERIFY2(context->errorMessage().isEmpty(),
                 "Current-account playlist detail or cloud tracks failed");
        QVERIFY(context->complete());
        QVERIFY(context->owned());
        QTRY_VERIFY_WITH_TIMEOUT(!library.favoriteSongs()->loading(), 45000);
        QVERIFY2(library.favoriteSongs()->errorMessage().isEmpty(),
                 qPrintable(library.favoriteSongs()->errorMessage()));
        QVERIFY(context->songs()->count() > 0);
        const auto tracks = readCatalogTracks(context->songs());
        QVERIFY(!tracks.isEmpty());
        QVERIFY(tracks.first().catalogMetadata["rights"].isObject());
        QVERIFY(!tracks.first().catalogMetadata["artists"].toArray().isEmpty());
        context->actions()->play(tracks.first().id, false);
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(),
                 "Actual private-playlist source/decoder failed");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 200, 15000);
        QCOMPARE(playback.currentTrack().catalogMetadata, tracks.first().catalogMetadata);
        playback.pause();
        QVERIFY(api.setAccount(0, {}));
        QCOMPARE(context->songs()->count(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void shortPlaylistKeepsExpandedHeader_data()
    {
        QTest::addColumn<int>("count");
        QTest::addColumn<int>("height");
        for (int count : {0, 1, 3, 6, 10})
            for (int height : {500, 650, 800})
                QTest::newRow(qPrintable(QString("%1-%2").arg(count).arg(height)))
                    << count << height;
        QTest::newRow("77-800") << 77 << 800;
    }
    void shortPlaylistKeepsExpandedHeader()
    {
        QFETCH(int, count);
        QFETCH(int, height);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        PlaylistDetailService service(api, playback, library, mutations, order, metadata, router,
                                      false);
        service.registerRoutes(router);
        ShellSettings shell(prefs);
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Playlists
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1000; height: 800
 color: Theme.main
 Item {
  width: parent.width/window.settings.uiScale; height: parent.height/window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/short-playlist.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->resize(1000, height);
        QVERIFY(router.navigate("playlist-detail", {}, "short-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::pending(*context, 910001, 0);
        emit context->changed();
        QTRY_VERIFY(playlistVisual(window->contentItem(), "songDetailSkeleton"));
        auto *skeletonCover =
            playlistVisual(window->contentItem(), "songDetailInitialCoverSkeleton");
        QVERIFY(skeletonCover);
        QTRY_COMPARE(skeletonCover->size(), QSizeF(150, 150));
        QPointer<QQuickItem> retiredSkeleton =
            playlistVisual(window->contentItem(), "songDetailSkeleton");
        QHash<QString, QList<QRectF>> loadingHeaderGeometry;
        QHash<QString, qreal> loadingFirstRow;
        if ((count == 3 || count == 77) && height == 800) {
            auto *loadingPage = playlistVisual(window->contentItem(), "songDetailSkeleton");
            const QStringList names{"songDetailCoverSlot", "songDetailTitleRow",
                                    "songDetailPrimaryDetails", "songDetailDescription",
                                    "songDetailActions"};
            const auto capture = qEnvironmentVariable("ECHO_DETAIL_GEOMETRY_ARTIFACTS");
            if (!capture.isEmpty())
                QVERIFY(QDir().mkpath(capture));
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMotionEnabled(false);
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    auto *loadingHeader = playlistVisual(loadingPage, "loading-songDetailHeader");
                    QVERIFY(loadingHeader);
                    QTRY_COMPARE(loadingHeader->height(), 176.);
                    const auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    QList<QRectF> geometry;
                    for (const auto &name : names) {
                        auto *item = playlistVisual(loadingHeader, "loading-" + name);
                        QVERIFY2(item, qPrintable(name));
                        geometry.append(item->mapRectToItem(loadingHeader, item->boundingRect()));
                    }
                    const auto key = QString("%1-%2").arg(dark).arg(scale);
                    loadingHeaderGeometry.insert(key, geometry);
                    auto *row = playlistVisual(loadingPage, "songSkeletonRow");
                    QVERIFY(row);
                    loadingFirstRow.insert(key, row->mapToItem(loadingPage, QPointF()).y());
                    if (!capture.isEmpty())
                        QVERIFY(frame.save(capture + "/loading-" + key + ".png"));
                }
            shell.resetZoom();
        }
        PlaylistDetailContextTestAccess::seed(*context, "Short playlist");
        QTest::qWait(100);
        QJsonArray songs;
        for (int i = 1; i <= count; ++i)
            songs.append(playlistSong(i)["song"].toObject());
        context->songs()->appendSongs(songs);
        PlaylistDetailContextTestAccess::finishPending(*context, 910001);
        PlaylistDetailContextTestAccess::markClosed(*context);
        QTRY_VERIFY(playlistVisual(window->contentItem(), "songCatalogView"));
        QTRY_VERIFY(retiredSkeleton.isNull());
        auto *view = playlistVisual(window->contentItem(), "songCatalogView");
        auto *list = playlistVisual(view, "discoverySongs");
        auto *header = playlistVisual(view, "songDetailHeader");
        QVERIFY(list && header);
        QTest::qWait(100);
        QTRY_COMPARE_WITH_TIMEOUT(view->property("scrollTop").toReal(), 0., 1000);
        QCOMPARE(header->property("progress").toReal(), 0.);
        if ((count == 3 || count == 77) && height == 800) {
            if (count == 77)
                PlaylistDetailContextTestAccess::publisher(*context, "MAKE_LOVE", "2021-10-03");
            const auto capture = qEnvironmentVariable("ECHO_DETAIL_GEOMETRY_ARTIFACTS");
            if (!capture.isEmpty())
                QVERIFY(QDir().mkpath(capture));
            const QStringList names{"songDetailCoverSlot", "songDetailTitleRow",
                                    "songDetailPrimaryDetails", "songDetailDescription",
                                    "songDetailActions"};
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QList<QRectF> baseline;
                    for (int variant = 0; variant < 5; ++variant) {
                        // Present/absent/whitespace intro and absent tags/filter
                        // all retain the same two metadata slots in the real page.
                        PlaylistDetailContextTestAccess::headerFields(
                            *context,
                            (variant == 0 || variant == 4)
                                ? "GTA5无止境流行音乐 Non-Stop-Pop FM 已按电台顺序排列"
                            : variant == 3 ? "   "
                                           : "",
                            variant == 0 ? "兴奋,车载,游戏" : "",
                            (variant == 2 || variant == 4) ? 1 : 0);
                        QTest::qWait(100);
                        QCOMPARE(header->property("coverSize").toReal(), 150.);
                        QCOMPARE(header->property("expandedHeight").toReal(), 176.);
                        QCOMPARE(view->property("expandedHeaderHeight").toReal(), 176.);
                        auto *preview = playlistVisual(header, "songDetailDescriptionPreview");
                        auto *songCount = playlistVisual(header, "playlistSongCount");
                        QVERIFY(preview && songCount);
                        QCOMPARE(preview->property("font").value<QFont>().pixelSize(),
                                 songCount->property("font").value<QFont>().pixelSize());
                        QList<QRectF> actual;
                        for (const auto &name : names) {
                            auto *item = playlistVisual(header, name);
                            QVERIFY2(item, qPrintable(name));
                            actual.append(item->mapRectToItem(header, item->boundingRect()));
                        }
                        if (variant == 0) {
                            baseline = actual;
                            const auto key = QString("%1-%2").arg(dark).arg(scale);
                            QCOMPARE(actual, loadingHeaderGeometry.value(key));
                            auto *row = playlistVisual(view, "songDelegate");
                            QTRY_VERIFY((row = playlistVisual(view, "songDelegate")));
                            QCOMPARE(row->mapToItem(view, QPointF()).y(),
                                     loadingFirstRow.value(key));
                        } else {
                            QCOMPARE(actual, baseline);
                        }
                        auto *creator = playlistVisual(header, "playlistCreatorRow");
                        auto *intro = playlistVisual(header, "songDetailDescription");
                        auto *title = playlistVisual(header, "songDetailTitleRow");
                        QCOMPARE(creator->mapToItem(header, QPointF()).x(),
                                 title->mapToItem(header, QPointF()).x());
                        QCOMPARE(intro->mapToItem(header, QPointF()).x(),
                                 title->mapToItem(header, QPointF()).x());
                        const auto frame = window->grabWindow();
                        const auto ratio = qreal(frame.width()) / window->width();
                        auto *avatar = playlistVisual(header, "playlistCreatorAvatar");
                        QVERIFY(avatar);
                        const auto identityCenter =
                            avatar->mapRectToScene(avatar->boundingRect()).center().y();
                        const auto verifyIdentity = [&](auto &&self, QQuickItem *item) -> bool {
                            if ((item->objectName() == "playlistCreatorName" ||
                                 item->objectName() == "playlistPublishedDate" ||
                                 item->objectName() == "playlistMetadataTag") &&
                                item->isVisible()) {
                                const auto center =
                                    item->objectName() == "playlistCreatorName"
                                        ? renderedNameBodyCenter(frame, window, item)
                                        : renderedInkCenter(frame, window, renderedText(item));
                                if (center <= 0 || qAbs(center - identityCenter) > 1. / ratio) {
                                    qWarning() << "Identity ink/avatar center" << item->objectName()
                                               << center << identityCenter << scale;
                                    return false;
                                }
                            }
                            for (auto *child : item->childItems())
                                if (!self(self, child))
                                    return false;
                            return true;
                        };
                        if (!capture.isEmpty())
                            QVERIFY(frame.save(capture + QString("/identity-%1-%2-variant%3.png")
                                                             .arg(dark ? "dark" : "light")
                                                             .arg(scale)
                                                             .arg(variant)));
                        QVERIFY(verifyIdentity(verifyIdentity, creator));
                        auto *date = playlistVisual(header, "playlistPublishedDate");
                        QVERIFY(!date->property("truncated").toBool());
                        if (!capture.isEmpty() && count == 77) {
                            const auto saveRow = [&](QQuickItem *row, const QString &name) {
                                const auto scene =
                                    row->mapRectToScene(row->boundingRect()).adjusted(0, -6, 0, 6);
                                const auto pixels =
                                    QRectF(scene.topLeft() * ratio, scene.size() * ratio)
                                        .toAlignedRect();
                                return frame.copy(pixels).save(
                                    capture + QString("/%1-%2-%3-variant%4.png")
                                                  .arg(name, dark ? "dark" : "light")
                                                  .arg(scale)
                                                  .arg(variant));
                            };
                            QVERIFY(saveRow(creator, "publisher-row"));
                            QVERIFY(saveRow(intro, "count-row"));
                        }
                        if (variant == 2 || variant == 4) {
                            auto *hint = playlistVisual(header, "playlistFilterInfo");
                            QVERIFY(hint && hint->isVisible());
                            QVERIFY(!hint->property("hoverBackground").toBool());
                            QCOMPARE(hint->property("text").toString(),
                                     QString("查看无效歌曲过滤说明"));
                            QCOMPARE(hint->property("tooltipText").toString(),
                                     QString("当前列表已过滤 1 "
                                             "首无效歌曲\n通常是因为歌曲信息缺失无法参与播放"));
                            const auto textCenter =
                                renderedInkCenter(frame, window, renderedText(songCount));
                            const auto iconCenter = renderedIconInkCenter(frame, window, hint);
                            if (!capture.isEmpty())
                                QVERIFY(frame.save(capture + QString("/filter-%1-%2-variant%3.png")
                                                                 .arg(dark ? "dark" : "light")
                                                                 .arg(scale)
                                                                 .arg(variant)));
                            QVERIFY2(textCenter > 0 && iconCenter > 0 &&
                                         qAbs(textCenter - iconCenter) <= 1. / ratio,
                                     qPrintable(QString("Filter icon/text ink: %1 / %2 at %3")
                                                    .arg(iconCenter)
                                                    .arg(textCenter)
                                                    .arg(scale)));
                            if (dark && scale == 1 && variant == 2) {
                                QTest::mouseMove(
                                    window,
                                    hint->mapToScene(hint->boundingRect().center()).toPoint());
                                QTRY_VERIFY(hint->property("hovered").toBool());
                                auto *background = hint->property("background").value<QObject *>();
                                QVERIFY(background);
                                QVERIFY(!background->property("active").toBool());
                                QTest::mouseMove(window, QPoint(2, 2));
                            }
                        }
                        if (!capture.isEmpty())
                            QVERIFY(window->grabWindow().save(
                                capture + QString("/playlist-%1-%2-variant%3.png")
                                              .arg(dark ? "dark" : "light")
                                              .arg(scale)
                                              .arg(variant)));
                    }
                }
            if (count == 77) {
                for (double scale : {1., 1.25}) {
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    qreal baseline = -1;
                    for (const auto &name : {QString("MAKE_LOVE"), QString("MAKE LOVE"),
                                             QString("Mingginyu"), QString("中文姓名")}) {
                        PlaylistDetailContextTestAccess::publisher(*context, name, "2021-10-03");
                        QTest::qWait(100);
                        auto *item = playlistVisual(header, "playlistCreatorName");
                        auto *label = renderedText(item);
                        const auto actual = label->mapToScene({0, label->baselineOffset()}).y();
                        if (baseline < 0)
                            baseline = actual;
                        else
                            QVERIFY2(qAbs(actual - baseline) < .01,
                                     qPrintable(QString("Name baseline moved: %1 %2 / %3")
                                                    .arg(name)
                                                    .arg(actual)
                                                    .arg(baseline)));
                        const auto frame = window->grabWindow();
                        const auto center = renderedNameBodyCenter(frame, window, item);
                        auto *avatar = playlistVisual(header, "playlistCreatorAvatar");
                        const auto reference =
                            avatar->mapRectToScene(avatar->boundingRect()).center().y();
                        const auto ratio = qreal(frame.width()) / window->width();
                        QVERIFY2(qAbs(center - reference) <= 1. / ratio,
                                 qPrintable(QString("Name body/avatar center: %1 %2 / %3")
                                                .arg(name)
                                                .arg(center)
                                                .arg(reference)));
                    }
                }
            }
            shell.resetZoom();
            PlaylistDetailContextTestAccess::headerFields(*context, "歌单介绍 Description",
                                                          "韩语,R&B,安静", 0);
        }
        for (int i = 0; i < 3; ++i) {
            router.replaceQuery({{"tab", "comments"}});
            QTest::qWait(80);
            router.replaceQuery({{"tab", "songs"}});
            QTest::qWait(80);
            QTRY_COMPARE_WITH_TIMEOUT(view->property("scrollTop").toReal(), 0., 1000);
            QCOMPARE(header->property("progress").toReal(), 0.);
        }
        const auto artifacts = qEnvironmentVariable("ECHO_DETAIL_SCROLL_ARTIFACTS");
        if (!artifacts.isEmpty() && count == 3 && height == 500) {
            QVERIFY(QDir().mkpath(artifacts));
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    router.replaceQuery({{"tab", "comments"}});
                    QTest::qWait(80);
                    router.replaceQuery({{"tab", "songs"}});
                    QTest::qWait(80);
                    QTRY_COMPARE(view->property("scrollTop").toReal(), 0.);
                    QVERIFY(window->grabWindow().save(
                        artifacts +
                        QString("/short-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
                }
            shell.resetZoom();
            QTest::qWait(40);
        }
        auto *container = view->property("pageContainer").value<QObject *>();
        QVERIFY(container);
        const auto maximum = qMax(0., list->property("contentHeight").toReal() +
                                          list->property("topMargin").toReal() +
                                          list->property("bottomMargin").toReal() - list->height());
        const auto offset = qMin(100., maximum);
        QVERIFY(QMetaObject::invokeMethod(container, "scrollTo", Q_ARG(double, offset)));
        QTRY_COMPARE(view->property("scrollTop").toReal(), offset);
        QVERIFY(QMetaObject::invokeMethod(container, "scrollTo", Q_ARG(double, 0.)));
        QTRY_COMPARE(view->property("scrollTop").toReal(), 0.);
        service.shutdown();
        router.shutdown();
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void descriptionGlyphCentersWithCountAndAction()
    {
        QTest::failOnWarning(QRegularExpression(".*(?:recursive rearrange|[Bb]inding loop).*"));
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Music
Window {
 id: window
 visible: true
 width: 1100; height: 320
 color: Theme.main
 property real sampleScale: 1
 property real samplePhase: 0
 property string introduction: ""
 property bool uniformRows: true
 Item {
  y: window.samplePhase
  width: parent.width / window.sampleScale
  height: parent.height / window.sampleScale
  scale: window.sampleScale
  transformOrigin: Item.TopLeft
  SongDetailHeader {
   anchors.left: parent.left; anchors.right: parent.right
   heading: "简介文字对齐"
   uniformMetadataRows: window.uniformRows
   description: window.introduction
   showPlaybackActions: false
   descriptionLeadingComponent: Component {
    EchoTextTagRow {
     objectName: "descriptionCount"
     alignFontBaseline: true
     text: "25 首歌曲"
     font: Theme.font(11, Theme.semiboldWeight)
     color: Theme.secondaryText
     lineHeight: 20
    }
   }
  }
 }
})",
                          QUrl("qrc:/description-glyph-centering.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        auto *action = playlistVisual(window->contentItem(), "songDetailDescriptionAction");
        auto *header = playlistVisual(window->contentItem(), "songDetailHeader");
        QVERIFY(action && header);
        QSignalSpy requested(header, SIGNAL(introRequested()));
        QVERIFY(requested.isValid());
        const auto shortIntro = QStringLiteral("简短简介");
        const auto mediumIntro = QStringLiteral("简介").repeated(24);
        const auto longIntro = QStringLiteral("较长的简介与 Latin description ").repeated(30);
        // Repeated input changes exercise the overflow boundary and both
        // intrinsic-height recipes while layouts are already mounted.
        for (bool uniform : {true, false})
            for (int width : {650, 1150, 650})
                for (const auto &text : {QString(), shortIntro, mediumIntro, longIntro}) {
                    window->setProperty("uniformRows", uniform);
                    window->resize(width, window->height());
                    window->setProperty("introduction", text);
                    QTest::qWait(30);
                    QCOMPARE(action->isVisible(),
                             text == longIntro || (text == mediumIntro && width == 650));
                    QVERIFY(header->height() > 0);
                }
        QVERIFY(QMetaObject::invokeMethod(action, "clicked"));
        QCOMPARE(requested.size(), 1);
        window->setProperty("uniformRows", true);
        window->resize(1100, window->height());
        const auto reportedWidth = qEnvironmentVariableIntValue("ECHO_HEADER_ALIGNMENT_WIDTH");
        if (reportedWidth > 0)
            window->resize(reportedWidth, window->height());
        const auto artifacts = qEnvironmentVariable("ECHO_HEADER_ALIGNMENT_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        const QStringList samples{
            QStringLiteral("在充斥着快节奏的生活里，我们难得有机会放松心情，来享受一个很慢的下午茶"
                           "。 爵士乐的慵懒与舒缓。 ")
                .repeated(8),
            QStringLiteral("轻松的节拍和快乐的旋律，往往具有治愈力。 "
                           "音乐就像良友，永远陪伴在你身边。 戴上耳机，静静欣赏。 ")
                .repeated(8),
            QStringLiteral("轻松的节拍和快乐的旋律，Enjoy happy rhythms，永远陪伴在你身边。 ")
                .repeated(8),
            QStringLiteral("2020년 1월 8일 ~ 2020년 3월 12일 현실이 비극이라는 생각이 들 때 "
                           "살아있는 것만으로도 괜찮은지 물어본다. ")
                .repeated(8)};
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                for (qreal phase : {0., .25, .5, .75})
                    for (int sample = 0; sample < samples.size(); ++sample) {
                        window->setProperty("samplePhase", phase);
                        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                        window->setProperty("sampleScale", scale);
                        window->setProperty("introduction", samples[sample]);
                        QTest::qWait(120);
                        const auto frame = window->grabWindow();
                        QVERIFY(!frame.isNull());
                        if (!artifacts.isEmpty())
                            QVERIFY(frame.save(artifacts + QString("/description-%1-%2-%3-y%4.png")
                                                               .arg(dark ? "dark" : "light")
                                                               .arg(scale)
                                                               .arg(sample)
                                                               .arg(phase)));
                        auto *count = playlistVisual(window->contentItem(), "descriptionCount");
                        auto *preview =
                            playlistVisual(window->contentItem(), "songDetailDescriptionPreview");
                        auto *action =
                            playlistVisual(window->contentItem(), "songDetailDescriptionAction");
                        QVERIFY(count && preview && action && action->isVisible());
                        QCOMPARE(preview->property("font").value<QFont>().pixelSize(),
                                 count->property("font").value<QFont>().pixelSize());
                        if (!artifacts.isEmpty() && sample == 0 && phase == 0) {
                            auto *row = preview->parentItem();
                            const auto scene =
                                row->mapRectToScene(row->boundingRect()).adjusted(0, -6, 0, 6);
                            const auto ratio = qreal(frame.width()) / window->width();
                            const auto pixels =
                                QRectF(scene.topLeft() * ratio, scene.size() * ratio)
                                    .toAlignedRect();
                            QVERIFY(frame.copy(pixels).save(artifacts +
                                                            QString("/reported-row-%1-%2.png")
                                                                .arg(dark ? "dark" : "light")
                                                                .arg(scale)));
                        }
                        const auto center = renderedInkCenter(frame, window, renderedText(preview));
                        // The reported Retina/Metal case must stay within half
                        // a device pixel. Software hinting and Latin descenders
                        // can quantize one outer edge to the adjacent pixel.
                        const auto strict =
                            QGuiApplication::platformName() == "cocoa" && sample != 2;
                        const auto tolerance =
                            (strict ? .5 : 1.) / (qreal(frame.width()) / window->width());
                        for (auto *neighbor : {count, action}) {
                            const auto adjacent =
                                renderedInkCenter(frame, window, renderedText(neighbor));
                            QVERIFY2(
                                center > 0 && adjacent > 0 && qAbs(center - adjacent) <= tolerance,
                                qPrintable(
                                    QString("Description ink %1, %2 ink %3 at scale %4 sample %5")
                                        .arg(center)
                                        .arg(neighbor->objectName())
                                        .arg(adjacent)
                                        .arg(scale)
                                        .arg(sample)));
                        }
                    }
    }

    void nativePlaylistPage()
    {
        const bool ownedLive = qEnvironmentVariableIsSet("ECHO_PLAYLIST_LIVE_OWNED_UI");
        QJsonObject identity;
        if (ownedLive) {
            const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                    std::istreambuf_iterator<char>());
            identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
            QVERIFY(!identity.isEmpty());
        }
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(ownedLive
                          ? DeviceIdentity{identity["mid"].toString(), identity["dfid"].toString(),
                                           identity["guid"].toString(), identity["mac"].toString(),
                                           identity["device_name"].toString(), "-", "-"}
                          : DeviceIdentity::temporary());
        NetworkPreferences network(prefs, api);
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        if (ownedLive)
            QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                                   identity["token"].toString(), identity["t1"].toString()));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        RouteController router;
        const bool live = qEnvironmentVariableIsSet("ECHO_PLAYLIST_LIVE_UI") || ownedLive;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, live);
        service.registerRoutes(router);
        SidebarPlaylistModel sidebar(library);
        QString global = "collection_3_2132029040_287_0";
        if (ownedLive) {
            library.fetchMore({});
            QTRY_COMPARE_WITH_TIMEOUT(library.state(), UserPlaylistModel::State::Ready, 45000);
            bool found = false;
            for (int i = 0; i < library.rowCount(); ++i) {
                const auto index = library.index(i);
                if (library.cloudIdAt(i) &&
                    index.data(UserPlaylistModel::SongCountRole).toULongLong() > 100 &&
                    index.data(UserPlaylistModel::TitleRole)
                        .toString()
                        .contains(QStringLiteral("喜欢"))) {
                    global = index.data(UserPlaylistModel::GlobalIdRole).toString();
                    found = true;
                    break;
                }
            }
            QVERIFY2(found, "Current account has no large owned favorites playlist");
        }
        ThemeStore theme(prefs);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList errors;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &warnings) {
            for (const auto &w : warnings)
                errors.append(w.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Playlists
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible:true; width:1150; height:800
 Rectangle {anchors.fill:parent;color:Theme.main}
 Item {width:parent.width/window.settings.uiScale;height:parent.height/window.settings.uiScale;scale:window.settings.uiScale;transformOrigin:Item.TopLeft
 RouteHost {objectName:"cacheTimingHost";anchors.fill:parent;router:window.router;settings:window.settings} }
})",
                          QUrl("qrc:/playlist-detail-runtime.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(router.navigate("playlist-detail", {}, global));
        auto *context = service.contextFor(router.current());
        const auto artifacts = qEnvironmentVariable("ECHO_PLAYLIST_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        if (live) {
            QTRY_VERIFY_WITH_TIMEOUT(!context->loading(), 45000);
            QVERIFY2(context->errorMessage().isEmpty(), qPrintable(context->errorMessage()));
            QVERIFY(context->complete());
            QVERIFY(context->songs()->count() > 100);
            QCOMPARE(context->owned(), ownedLive);
            QVERIFY(
                readCatalogTracks(context->songs()).first().catalogMetadata["rights"].isObject());
            QTRY_VERIFY_WITH_TIMEOUT(!PlaylistDetailContextTestAccess::completing(*context), 45000);
            if (ownedLive) {
                int originals = 0;
                for (const auto &track : readCatalogTracks(context->songs())) {
                    const auto raw = track.catalogMetadata["source_file_name"].toString();
                    QVERIFY(!raw.isEmpty());
                    if (raw.endsWith(".mp3", Qt::CaseInsensitive)) {
                        ++originals;
                        QVERIFY(!track.title.endsWith(".mp3", Qt::CaseInsensitive));
                    }
                }
                QVERIFY(originals > 100);
                const auto cover = context->detail()["cover_url"].toString();
                QVERIFY(!cover.isEmpty());
                bool matched = false;
                for (int i = 0; i < sidebar.rowCount(); ++i)
                    if (sidebar.index(i, 0).data(UserPlaylistModel::GlobalIdRole).toString() ==
                        global) {
                        QCOMPARE(
                            sidebar.index(i, 0).data(UserPlaylistModel::CoverUrlRole).toString(),
                            cover);
                        matched = true;
                    }
                QVERIFY(matched);
                qInfo("Current-account raw filename retention and detail/sidebar cover agree");
            }
        } else {
            // Exercise the actual route's full loading presentation before
            // publishing domain data. No network fixture or model swap.
            PlaylistDetailContextTestAccess::pending(*context, 9000001, 0);
            emit context->changed();
            QTRY_VERIFY(playlistVisual(window->contentItem(), "songDetailSkeleton"));
            auto *placeholder = playlistVisual(
                playlistVisual(window->contentItem(), "songDetailSkeleton"), "echoSkeleton");
            QVERIFY(placeholder);
            QTRY_VERIFY(placeholder->property("animationActive").toBool());
            theme.setMotionEnabled(false);
            QTRY_VERIFY(!placeholder->property("animationActive").toBool());
            theme.setMotionEnabled(true);
            window->hide();
            QTRY_VERIFY(!placeholder->property("animationActive").toBool());
            window->show();
            QTRY_VERIFY(placeholder->property("animationActive").toBool());
            if (!artifacts.isEmpty()) {
                for (bool dark : {false, true})
                    for (double scale : {1., 1.25}) {
                        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                        shell.resetZoom();
                        if (scale > 1.)
                            for (int i = 0; i < 5; ++i)
                                shell.zoomIn();
                        QTest::qWait(450);
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/skeleton-%1-%2.png")
                                                                      .arg(dark ? "dark" : "light")
                                                                      .arg(scale)));
                    }
                window->resize(650, 800);
                shell.resetZoom();
                QTest::qWait(200);
                QVERIFY(window->grabWindow().save(artifacts + "/skeleton-narrow.png"));
                window->resize(1150, 800);
            }
            PlaylistDetailContextTestAccess::finishPending(*context, 9000001);
            QTRY_VERIFY(!playlistVisual(window->contentItem(), "songDetailSkeleton"));
            PlaylistDetailContextTestAccess::seed(
                *context, "中文与 Latin 歌单长名称",
                QStringLiteral("中文与 Latin 的完整歌单简介，用于检查截断和查看详情入口。 ")
                    .repeated(10));
            QJsonArray songs;
            for (int i = 1; i <= 10000; ++i) {
                auto v = playlistSong(i);
                auto s = v["song"].toObject();
                s["metadata"] = v["metadata"];
                songs.append(s);
            }
            context->songs()->appendSongs(songs);
            PlaylistDetailContextTestAccess::markClosed(*context);
        }
        QTRY_VERIFY(playlistVisual(window->contentItem(), "playlistDetailPage"));
        QTRY_VERIFY(playlistVisual(window->contentItem(), "songDelegate"));
        auto *view = playlistVisual(window->contentItem(), "songCatalogView");
        QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(view->property("scrollTop").toReal(), 0., 3000);
        // Static ink/color measurements must not sample an unfinished entry.
        // The cache/navigation portion below explicitly enables motion again.
        theme.setMotionEnabled(false);
        for (bool dark : {false, true})
            for (double scale : {1., 1.25})
                for (int width : {1150, 650}) {
                    window->resize(width, 800);
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QTest::qWait(160);
                    QCOMPARE(playlistVisualCount(window->contentItem(), "songOriginalTag"), 0);
                    const auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    if (!artifacts.isEmpty())
                        QVERIFY(frame.save(artifacts + QString("/playlist-%1-%2-w%3.png")
                                                           .arg(dark ? "dark" : "light")
                                                           .arg(scale)
                                                           .arg(width)));
                    auto *header = playlistVisual(window->contentItem(), "songDetailHeader");
                    auto *list = playlistVisual(window->contentItem(), "discoverySongs");
                    QVERIFY(header && list);
                    if (!live) {
                        auto *creator = playlistVisual(header, "playlistCreatorRow");
                        auto *tags = playlistVisual(header, "playlistMetadataTags");
                        auto *description = playlistVisual(header, "songDetailDescription");
                        auto *actions = playlistVisual(header, "songDetailActions");
                        auto *title = playlistVisual(header, "songDetailTitleRow");
                        QVERIFY(creator && tags && description && actions && title);
                        const auto box = [header](QQuickItem *item) {
                            return item->mapRectToItem(header, item->boundingRect());
                        };
                        QVERIFY(box(tags).left() >
                                box(playlistVisual(header, "playlistPublishedDate")).left());
                        QCOMPARE(playlistVisual(header, "playlistSongCount")
                                     ->property("text")
                                     .toString(),
                                 QString("10000 首歌曲"));
                        const QList<qreal> gaps{box(creator).top() - box(title).bottom(),
                                                box(description).top() - box(creator).bottom(),
                                                box(actions).top() - box(description).bottom()};
                        for (auto gap : gaps) {
                            QVERIFY2(qAbs(gap - gaps.first()) <= 1.01,
                                     qPrintable(QString("Metadata gaps %1 %2 %3")
                                                    .arg(gaps[0])
                                                    .arg(gaps[1])
                                                    .arg(gaps[2])));
                            QVERIFY2(gap <= 16.01,
                                     qPrintable(QString("Compact metadata gap %1").arg(gap)));
                        }
                        for (const auto &pair :
                             {QPair<QString, QString>{"playlistSongCount",
                                                      "songDetailDescriptionPreview"},
                              {"songDetailDescriptionPreview", "songDetailDescriptionAction"},
                              {"playlistCreatorName", "playlistPublishedDate"}}) {
                            auto *left = playlistVisual(header, pair.first);
                            auto *right = playlistVisual(header, pair.second);
                            QVERIFY(left && right && left->isVisible() && right->isVisible());
                            const auto a =
                                pair.first == "playlistCreatorName"
                                    ? renderedNameBodyCenter(frame, window, left)
                                    : renderedInkCenter(frame, window, renderedText(left));
                            const auto b = renderedInkCenter(frame, window, renderedText(right));
                            if (qAbs(a - b) > .85 * scale) {
                                for (auto *item :
                                     {left, right, renderedText(left), renderedText(right)}) {
                                    const auto bounds = item->mapRectToScene(item->boundingRect());
                                    qInfo() << "Alignment probe" << item->objectName()
                                            << item->metaObject()->className() << bounds << "text"
                                            << item->property("text") << "font"
                                            << item->property("font") << "baseline"
                                            << item->property("baselineOffset");
                                }
                            }
                            QVERIFY2(a > 0 && b > 0 && qAbs(a - b) <= 0.85 * scale,
                                     qPrintable(QString("Rendered ink %1 / %2: %3 / %4 at %5")
                                                    .arg(pair.first, pair.second)
                                                    .arg(a)
                                                    .arg(b)
                                                    .arg(scale)));
                        }
                    }
                    if (!live) {
                        auto *count = playlistVisual(header, "playlistPublishedDate");
                        const auto center = renderedInkCenter(frame, window, renderedText(count));
                        const auto verifyTags = [&](auto &&self, QQuickItem *item) -> bool {
                            if (item->objectName() == "playlistMetadataTag" && item->isVisible()) {
                                const auto tagCenter =
                                    renderedInkCenter(frame, window, renderedText(item));
                                if (tagCenter <= 0 || qAbs(tagCenter - center) > .85 * scale)
                                    return false;
                            }
                            for (auto *child : item->childItems())
                                if (!self(self, child))
                                    return false;
                            return true;
                        };
                        QVERIFY(verifyTags(verifyTags, header));
                    }
                    auto *locate = playlistVisual(window->contentItem(), "discoveryLocate");
                    QVERIFY(locate);
                    QCOMPARE(locate->width(), 36.);
                    QCOMPARE(locate->height(), 36.);
                    auto *surface = playlistVisual(locate, "songLocateBackground");
                    QVERIFY(surface);
                    QTest::mouseMove(window, QPoint(2, 2));
                    QTRY_COMPARE(surface->property("color").value<QColor>(), theme.mutedSurface());
                    auto *colors = locate->property("colors").value<QObject *>();
                    QVERIFY(colors);
                    const auto center = locate->mapToScene({18, 18}).toPoint();
                    QTest::mouseMove(window, center);
                    QTRY_VERIFY(locate->property("hovered").toBool());
                    QTRY_COMPARE(surface->property("color").value<QColor>(),
                                 colors->property("hover").value<QColor>());
                    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, center);
                    QTRY_COMPARE(surface->property("color").value<QColor>(),
                                 colors->property("neutralPressed").value<QColor>());
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, center);
                    QTest::mouseMove(window, QPoint(2, 2));
                    QTRY_COMPARE(surface->property("color").value<QColor>(), theme.mutedSurface());
                    list->setProperty("contentY", 500);
                    QTRY_COMPARE(header->property("progress").toReal(), 1.);
                    if (!live) {
                        const auto tracks = readCatalogTracks(context->songs());
                        QVERIFY(tracks.size() > 12);
                        PlaybackServiceTestAccess::present(playback, tracks[12]);
                        const auto clickLocate = [&] {
                            const auto point = locate->mapToScene({18, 18}).toPoint();
                            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
                        };
                        QVERIFY(QMetaObject::invokeMethod(list, "forceLayout"));
                        QSignalSpy movements(list, SIGNAL(contentYChanged()));
                        clickLocate();
                        QCOMPARE(movements.count(), 0);
                        QCOMPARE(list->property("contentY").toReal(), 500.);
                        // At contentY=720 the current row is behind the sticky
                        // toolbar even though ListView still owns its delegate.
                        list->setProperty("contentY", 720.);
                        QVERIFY(QMetaObject::invokeMethod(list, "forceLayout"));
                        clickLocate();
                        QVERIFY(list->property("contentY").toReal() < 720.);
                        const auto located = list->property("contentY").toReal();
                        movements.clear();
                        clickLocate();
                        QCOMPARE(movements.count(), 0);
                        QCOMPARE(list->property("contentY").toReal(), located);
                        list->setProperty("contentY", 500.);
                    }
                    auto *cover = playlistVisual(header, "songDetailCoverSlot");
                    auto *title = playlistVisual(header, "songDetailTitleRow");
                    QVERIFY(cover && title);
                    QTRY_VERIFY(qAbs(cover->mapToScene({0, cover->height() / 2}).y() -
                                     title->mapToScene({0, title->height() / 2}).y()) < scale);
                    if (!artifacts.isEmpty())
                        QVERIFY(window->grabWindow().save(
                            artifacts + QString("/playlist-collapsed-%1-%2-w%3.png")
                                            .arg(dark ? "dark" : "light")
                                            .arg(scale)
                                            .arg(width)));
                    list->setProperty("contentY", -list->property("topMargin").toReal());
                    QTRY_COMPARE(header->property("progress").toReal(), 0.);
                }
        if (!live) {
            PlaylistDetailContextTestAccess::seed(*context, "中文与 Latin 歌单", "简短简介");
            auto *action = playlistVisual(window->contentItem(), "songDetailDescriptionAction");
            QVERIFY(action);
            QTRY_VERIFY(!action->isVisible());
        }
        const int rows = playlistVisualCount(window->contentItem(), "songDelegate");
        QVERIFY(rows > 0 && rows < 100);
        qInfo("Playlist %d songs: %d instantiated rows", context->songs()->totalCount(), rows);
        if (!live) {
            // Exercise the production page, not only the lifetime probe: a
            // complete catalog and its operations survive 19 other cached routes.
            theme.setMotionEnabled(true);
            auto *originalRoute = router.current();
            context->songs()->setQuery("Song");
            context->songs()->toggleSelected("13");
            context->songs()->toggleSort(1);
            const auto sortField = context->songs()->sortField();
            const auto sortDirection = context->songs()->sortDirection();
            const auto footprint = []() -> qint64 {
#ifdef Q_OS_MACOS
                task_vm_info_data_t info{};
                mach_msg_type_number_t size = TASK_VM_INFO_COUNT;
                if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info),
                              &size) == KERN_SUCCESS)
                    return static_cast<qint64>(info.phys_footprint);
#endif
                return -1;
            };
            auto *list = playlistVisual(window->contentItem(), "discoverySongs");
            QVERIFY(list);
            QVERIFY(QMetaObject::invokeMethod(list, "forceLayout"));
            list->setProperty("contentY", 500.);
            QTRY_COMPARE(list->property("contentY").toReal(), 500.);
            // Native positioning may rebase originY when the recreated view
            // starts directly at its saved row instead of laying out row zero.
            const auto savedRowPosition =
                list->property("contentY").toReal() - list->property("originY").toReal();
            QTRY_VERIFY(!originalRoute->viewState()
                             ->load("scroll:page-scroll")
                             .value("anchor")
                             .toMap()
                             .value("id")
                             .toString()
                             .isEmpty());
            QSignalSpy modelResets(context->songs(), &QAbstractItemModel::modelReset);
            QPointer<QQuickItem> retired =
                playlistVisual(window->contentItem(), "playlistDetailPage");
            for (int i = 0; i < 19; ++i) {
                QVERIFY(router.navigate("playlist-detail", {}, QString("cache-page-%1").arg(i)));
                auto *cached = service.contextFor(router.current());
                PlaylistDetailContextTestAccess::seed(*cached, QString("Cached %1").arg(i), "");
                QJsonArray values;
                for (int j = 1; j <= 100; ++j) {
                    const auto entry = playlistSong(j);
                    auto song = entry["song"].toObject();
                    song["metadata"] = entry["metadata"];
                    values.append(song);
                }
                cached->songs()->replaceSongs(values);
                PlaylistDetailContextTestAccess::markClosed(*cached);
                QTRY_VERIFY(retired.isNull());
                QTRY_VERIFY(playlistVisual(window->contentItem(), "playlistDetailPage"));
                QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"), 1);
                retired = playlistVisual(window->contentItem(), "playlistDetailPage");
            }
            QCOMPARE(router.mountedCount(), 20);
            QVERIFY(router.navigate("playlist-detail", {}, global));
            QCOMPARE(router.current(), originalRoute);
            QCOMPARE(service.contextFor(router.current()), context);
            QTRY_VERIFY(retired.isNull());
            QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"), 1);
            QTRY_VERIFY((list = playlistVisual(window->contentItem(), "discoverySongs")));
            QTRY_VERIFY(qAbs(list->property("contentY").toReal() -
                             list->property("originY").toReal() - savedRowPosition) < .5);
            QCOMPARE(context->songs()->totalCount(), 10000);
            QCOMPARE(context->songs()->query(), QString("Song"));
            QCOMPARE(context->songs()->selectedIds(), QStringList{"13"});
            QCOMPARE(context->songs()->sortField(), sortField);
            QCOMPARE(context->songs()->sortDirection(), sortDirection);
            QCOMPARE(modelResets.size(), 0);
            qInfo("20 cached catalogs / 11900 rows: one visual page, original "
                  "data/filter/selection/sort/scroll retained");
            qInfo() << "page_cache_footprint_after_fill_bytes" << footprint();
            PageReadyTiming timing;
            auto *timingHost = playlistVisual(window->contentItem(), "cacheTimingHost");
            QVERIFY(timingHost);
            QVERIFY(
                connect(timingHost, SIGNAL(pageReady(QString)), &timing, SLOT(presented(QString))));
            for (int pass = 0; pass < 3; ++pass) {
                for (int i = 0; i < 19; ++i) {
                    QPointer<QQuickItem> old =
                        playlistVisual(window->contentItem(), "playlistDetailPage");
                    timing.start();
                    QVERIFY(
                        router.navigate("playlist-detail", {}, QString("cache-page-%1").arg(i)));
                    QTRY_VERIFY(old.isNull());
                    QTRY_VERIFY(playlistVisual(window->contentItem(), "playlistDetailPage"));
                    QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"),
                                 1);
                    QTRY_VERIFY(!timing.armed);
                }
                QVERIFY(router.navigate("playlist-detail", {}, global));
                QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"), 1);
                QTRY_VERIFY((list = playlistVisual(window->contentItem(), "discoverySongs")));
                QTRY_VERIFY(qAbs(list->property("contentY").toReal() -
                                 list->property("originY").toReal() - savedRowPosition) < .5);
                QCOMPARE(service.contextFor(router.current()), context);
                QCOMPARE(modelResets.size(), 0);
                qInfo() << "page_cache_roundtrip_pass" << pass + 1 << "contexts"
                        << router.mountedCount() << "visual_pages"
                        << playlistVisualCount(window->contentItem(), "playlistDetailPage")
                        << "footprint_bytes" << footprint();
            }
            QCOMPARE(timing.samples.size(), 57);
            std::sort(timing.samples.begin(), timing.samples.end());
            qInfo() << "cached_page_ready_ms" << "samples" << timing.samples.size() << "median"
                    << timing.samples[timing.samples.size() / 2] << "p95"
                    << timing.samples[timing.samples.size() * 95 / 100] << "maximum"
                    << timing.samples.last();
            // A background catalog edit must preserve the visible song, not
            // merely the old pixel coordinate after a preceding row disappears.
            const auto removedId = context->songs()->item(0).value("resourceId").toString();
            const auto rowHeight = playlistVisual(window->contentItem(), "songDelegate")->height();
            QPointer<QQuickItem> editedVisual =
                playlistVisual(window->contentItem(), "playlistDetailPage");
            QVERIFY(router.navigate("playlist-detail", {}, "cache-page-0"));
            QTRY_VERIFY(playlistVisual(window->contentItem(), "playlistDetailPage"));
            QJsonArray changed;
            for (int j = 1; j <= 10000; ++j) {
                if (QString::number(j) == removedId)
                    continue;
                const auto entry = playlistSong(j);
                auto song = entry["song"].toObject();
                song["metadata"] = entry["metadata"];
                changed.append(song);
            }
            QSignalSpy removedRows(context->songs(), &QAbstractItemModel::rowsRemoved);
            context->songs()->replaceSongs(changed, true);
            QCOMPARE(context->songs()->totalCount(), 9999);
            QCOMPARE(removedRows.size(), 1);
            QCOMPARE(modelResets.size(), 0);
            // Loader detaches/hides immediately; Qt may defer QObject
            // deletion until this GUI turn returns. It cannot be reused.
            QVERIFY(!editedVisual || !editedVisual->isVisible());
            QVERIFY(router.navigate("playlist-detail", {}, global));
            QTRY_VERIFY(editedVisual.isNull());
            QTRY_VERIFY((list = playlistVisual(window->contentItem(), "discoverySongs")));
            // A reconstructed native view can have a rebased origin; the
            // logical row position must remain stable on repeated returns.
            QTRY_VERIFY(qAbs(list->property("contentY").toReal() -
                             list->property("originY").toReal() - (savedRowPosition - rowHeight)) <
                        .5);
            QVERIFY(router.navigate("playlist-detail", {}, "cache-page-0"));
            QTRY_VERIFY(editedVisual.isNull());
            QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"), 1);
            QVERIFY(router.navigate("playlist-detail", {}, global));
            QTRY_COMPARE(playlistVisualCount(window->contentItem(), "playlistDetailPage"), 1);
            QTRY_VERIFY((list = playlistVisual(window->contentItem(), "discoverySongs")));
            QTRY_VERIFY(qAbs(list->property("contentY").toReal() -
                             list->property("originY").toReal() - (savedRowPosition - rowHeight)) <
                        .5);
            QCOMPARE(modelResets.size(), 0);
        }
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void playlistDetailEditEntryRequiresOwnedLibraryMembership()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore preferences(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "edit-ownership-fixture"));
        PlaybackService playback(api, preferences, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService metadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, metadata, router,
                                      false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *context = service.contextFor(router.current());
        QVERIFY(context);
        PlaylistDetailContextTestAccess::seed(*context, "Owner playlist");
        UserPlaylistModelTestAccess::setKind(library, "owned");
        QCOMPARE(context->editListId(), quint64(7));
        UserPlaylistModelTestAccess::setKind(library, "collected");
        QCOMPARE(context->editListId(), quint64(0));
    }
    void ownedPlaylistOrderPopupKeepsLocalTargetThroughInvalidation()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "order-test-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        AccountService account(api);
        SharingCommands sharing(account);
        playback.songCommands()->attachSharing(sharing);
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        LibraryController controller(api, library, mutations);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.attachLibraryController(controller);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "Owner playlist");
        PlaylistDetailContextTestAccess::cloud(*context);
        context->songs()->appendSongs({playlistSong(1)["song"]});
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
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
 visible: true; width: 1000; height: 750; color: Theme.main
 Item {
  width: parent.width / window.settings.uiScale; height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/playlist-order-production.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->requestActivate();
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowActive(window));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = playlistVisual(window->contentItem(), "playlistDetailPage")));
        auto *removeOwner = page->findChild<QObject *>("playlistRemoveDialogOwner");
        QVERIFY(removeOwner);
        QVERIFY(!removeOwner->property("item").value<QObject *>());
        auto *remove = playlistVisual(page, "playlistRemoveButton");
        auto *edit = playlistVisual(page, "playlistEditButton");
        QTRY_VERIFY(remove && remove->isVisible() && edit && edit->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          remove->mapToScene(remove->boundingRect().center()).toPoint());
        QTRY_VERIFY(removeOwner->property("item").value<QObject *>());
        QPointer<QObject> removeDialog = removeOwner->property("item").value<QObject *>();
        QCOMPARE(removeDialog->property("cloudId").toULongLong(), quint64(7));
        QCOMPARE(removeDialog->property("playlistTitle").toString(),
                 context->detail().value("title").toString());
        QVERIFY(removeDialog->property("owned").toBool());
        auto *cancel = playlistVisual(window->contentItem(), "playlistRemoveCancel");
        QTRY_VERIFY(cancel && cancel->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          cancel->mapToScene(cancel->boundingRect().center()).toPoint());
        QTRY_VERIFY(removeDialog.isNull());
        QVERIFY(!removeOwner->property("item").value<QObject *>());
        UserPlaylistModelTestAccess::setKind(library, "collected");
        QTRY_VERIFY(!remove->isVisible());
        UserPlaylistModelTestAccess::setKind(library, "owned");
        UserPlaylistModelTestAccess::defaultKind(library, 1);
        QTRY_VERIFY(!remove->isVisible());
        UserPlaylistModelTestAccess::defaultKind(library, 0);
        QTRY_VERIFY(remove->isVisible());
        const auto artifacts = qEnvironmentVariable("ECHO_PLAYLIST_ACTION_ARTIFACTS");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const double scale : {1., 1.25})
                for (const int width : {1000, 710, 650}) {
                    theme.setMode(mode);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    window->resize(width, 750);
                    QTest::qWait(120);
                    const auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    const auto *content = remove->property("contentItem").value<QQuickItem *>();
                    QVERIFY(content);
                    QCOMPARE(content->property("text").toString(),
                             page->width() < 710 ? QString() : QStringLiteral("删除"));
                    auto *sort = playlistVisual(page, "playlistSongSort");
                    QVERIFY(sort && sort->isVisible());
                    auto *sortContent = sort->property("contentItem").value<QQuickItem *>();
                    QVERIFY(sortContent);
                    QCOMPARE(sortContent->property("text").toString(),
                             page->width() < 710 ? QString() : QStringLiteral("排序"));
                    QCOMPARE(sort->width(), remove->width());
                    QVERIFY(sort->mapToItem(remove, QPointF()).x() >= remove->width());
                    QVERIFY(sort->mapToScene({sort->width(), 0}).x() <= window->width());
                    QCOMPARE(remove->property("text").toString(), QStringLiteral("删除"));
                    QVERIFY2(
                        remove->mapToScene({remove->width(), 0}).x() <= window->width(),
                        qPrintable(QString("Delete outside width %1 at %2").arg(width).arg(scale)));
                    if (!artifacts.isEmpty()) {
                        QVERIFY(QDir().mkpath(artifacts));
                        QVERIFY(frame.save(artifacts + QString("/actions-%1-%2-w%3.png")
                                                           .arg(int(mode))
                                                           .arg(scale)
                                                           .arg(width)));
                    }
                }
        shell.resetZoom();
        window->resize(1000, 750);
        // Feed the production header its fully collapsed scroll position.
        auto *header = playlistVisual(page, "songDetailHeader");
        QVERIFY(header);
        header->setProperty("scrollTop", header->property("expandedHeight").toReal());
        auto *pinnedSort = playlistVisual(header, "playlistSongSort");
        auto *tabRow = playlistVisual(page, "songCatalogToolbarRow");
        QVERIFY(pinnedSort && tabRow && playlistVisual(tabRow, "discoverySongFilter") &&
                playlistVisual(tabRow, "discoveryLocate"));
        QTRY_VERIFY(pinnedSort->isVisible() && pinnedSort->isEnabled() &&
                    pinnedSort->mapToItem(tabRow, {0, pinnedSort->height()}).y() <= 0);
        auto *sortBackground = pinnedSort->property("background").value<QQuickItem *>();
        QVERIFY(sortBackground);
        QTest::mouseMove(window, {12, 12});
        QTRY_VERIFY(!sortBackground->isVisible());
        auto *collapsedRemove = playlistVisual(header, "playlistRemoveCollapsed");
        QTRY_VERIFY(collapsedRemove && collapsedRemove->isVisible());
        QTRY_VERIFY(pinnedSort->mapToItem(collapsedRemove, QPointF()).x() >=
                    collapsedRemove->width());
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            collapsedRemove->mapToScene(collapsedRemove->boundingRect().center()).toPoint());
        QTRY_VERIFY(removeOwner->property("item").value<QObject *>());
        removeDialog = removeOwner->property("item").value<QObject *>();
        cancel = playlistVisual(window->contentItem(), "playlistRemoveCancel");
        QTRY_VERIFY(cancel && cancel->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          cancel->mapToScene(cancel->boundingRect().center()).toPoint());
        QTRY_VERIFY(removeDialog.isNull());
        header->setProperty("scrollTop", 0);
        auto *owner = page->findChild<QObject *>("playlistOrderDialogOwner");
        QVERIFY(owner);
        QVERIFY(!owner->property("item").value<QObject *>());
        auto *button = playlistVisual(page, "playlistSongSort");
        QTRY_VERIFY(button && button->isVisible());
        QCOMPARE(button, pinnedSort);
        QTRY_VERIFY(sortBackground->isVisible());
        for (int round = 0; round < 3; ++round) {
            QTest::mouseClick(
                window, Qt::LeftButton, Qt::NoModifier,
                button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
            QTRY_VERIFY(owner->property("item").value<QObject *>());
            QPointer<QObject> dialog = owner->property("item").value<QObject *>();
            QTRY_COMPARE(order.mode(), 1);
            QTRY_COMPARE(order.listId(), quint64(7));
            QCOMPARE(dialog->property("tracksListId").toULongLong(), quint64(7));
            QCOMPARE(dialog->property("tracksTitle").toString(),
                     context->detail()["title"].toString());
            if (round < 2) {
                QVERIFY(QMetaObject::invokeMethod(owner, "close"));
            } else {
                context->songs()->setQuery("1");
                context->songs()->toggleSort(2);
                // Production invalidates the library and detail before saved().
                library.reload();
                emit mutations.tracksInvalidated(7);
                // Refresh retains authoritative catalog membership.
                QCOMPARE(context->orderListId(), quint64(7));
                QCOMPARE(dialog->property("tracksListId").toULongLong(), quint64(7));
                emit order.saved();
                QCOMPARE(context->songs()->query(), QString());
                QCOMPARE(context->songs()->sortField(), 0);
            }
            QTRY_VERIFY(!owner->property("item").value<QObject *>());
            QTRY_VERIFY(dialog.isNull());
        }
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void ownerRemoveSongWritesFileIdThroughSharedMutation_data()
    {
        QTest::addColumn<bool>("batch");
        QTest::newRow("single") << false;
        QTest::newRow("batch") << true;
    }
    void ownerRemoveSongWritesFileIdThroughSharedMutation()
    {
        QFETCH(bool, batch);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "owner-remove-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api);
        PlaylistMutationService mutations(api);
        RouteController router;
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService service(api, playback, library, mutations, order, songMetadata,
                                      router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("playlist-detail", {}, "cover-playlist"));
        auto *context = service.contextFor(router.current());
        PlaylistDetailContextTestAccess::seed(*context, "Owner playlist");
        PlaylistDetailContextTestAccess::cloud(*context);
        auto entry = [](int id, int file) {
            auto v = playlistSong(id);
            v["file_id"] = file;
            v["sort_index"] = id;
            return v;
        };
        const auto reply = [](int page, const QJsonArray &items) {
            return QJsonObject{
                {"user_id", 100},
                {"cloud_list_id", 7},
                {"revision", 9},
                {"page",
                 QJsonObject{{"page", page}, {"page_size", 2}, {"total", 3}, {"items", items}}}};
        };
        PlaylistDetailContextTestAccess::pending(*context, 90011, 1);
        PlaylistDetailContextTestAccess::accept(*context, 90011,
                                                reply(1, {entry(2, 20), entry(1, 10)}));
        PlaylistDetailContextTestAccess::pending(*context, 90012, 2);
        PlaylistDetailContextTestAccess::accept(*context, 90012, reply(2, {entry(3, 30)}));
        QVERIFY(context->complete());
        QVERIFY(context->owned());
        QCOMPARE(service.order(), &order);
        QCOMPARE(context->orderListId(), quint64(7));
        UserPlaylistModelTestAccess::changeOwner(library, 100, 2);
        QCOMPARE(context->orderListId(), quint64(0));
        QVERIFY(!context->removeSongs({"1", "2"}));
        UserPlaylistModelTestAccess::changeOwner(library, 200, 1);
        QCOMPARE(context->orderListId(), quint64(0));
        QVERIFY(!context->removeSongs({"1", "2"}));
        UserPlaylistModelTestAccess::changeOwner(library, 100, 1, 0);
        QCOMPARE(context->orderListId(), quint64(0));
        UserPlaylistModelTestAccess::changeOwner(library, 100, 1, 9007199254740992ULL);
        QCOMPARE(context->orderListId(), quint64(0));
        UserPlaylistModelTestAccess::changeOwner(library, 100, 1);
        QCOMPARE(context->orderListId(), quint64(7));
        // 未知歌曲不产生写入；已知歌曲把服务端 file_id 交给共享单写者。
        QVERIFY(!context->removeSong("999"));
        QVERIFY(!context->removeSongs({}));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1000; height: 750; color: Theme.main
 RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
})",
                          QUrl("qrc:/playlist-batch-runtime.qml"));
        QScopedPointer<QObject> root;
        if (batch) {
            root.reset(
                component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                       {"settings", QVariant::fromValue(&shell)}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *window = qobject_cast<QQuickWindow *>(root.data());
            QVERIFY(window && Test::prepareNativeInput(window));
            QQuickItem *page = nullptr;
            QTRY_VERIFY((page = playlistVisual(window->contentItem(), "playlistDetailPage")));
            auto *owner = page->findChild<QObject *>("discoveryBatchDrawerOwner");
            QVERIFY(owner);
            auto *header = playlistVisual(page, "songDetailHeader");
            QVERIFY(header);
            QVERIFY(QMetaObject::invokeMethod(header, "batchRequested"));
            QTRY_VERIFY(owner->property("item").value<QObject *>());
            QPointer<QObject> drawer = owner->property("item").value<QObject *>();
            QQuickItem *remove = nullptr;
            QTRY_VERIFY((remove = playlistVisual(window->contentItem(), "batchRemove")));
            QVERIFY(remove->isVisible() && !remove->isEnabled());
            UserPlaylistModelTestAccess::changeOwner(library, 200, 1);
            QTRY_VERIFY(!remove->isVisible());
            UserPlaylistModelTestAccess::changeOwner(library, 100, 1);
            QTRY_VERIFY(remove->isVisible());
            context->songs()->toggleSelected("1");
            context->songs()->toggleSelected("2");
            context->songs()->setQuery("no matching visible rows");
            QCOMPARE(context->songs()->count(), 0);
            QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
            QQuickItem *confirm = nullptr;
            QTRY_VERIFY(
                (confirm = playlistVisual(window->contentItem(), "batchRemoveConfirmAction")));
            const auto artifacts = qEnvironmentVariable("ECHO_PLAYLIST_ARTIFACTS");
            if (!artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QTest::qWait(100);
                QVERIFY(window->grabWindow().save(artifacts + "/playlist-batch-remove.png"));
            }
            QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
            QTRY_VERIFY(drawer.isNull());
        } else {
            QVERIFY(context->removeSong("1"));
        }
        const auto request =
            ApiClientTestAccess::requestForOperation(api, QStringLiteral("playlist_tracks_del"));
        QVERIFY(!request.isEmpty());
        const auto query = request.value("query").toObject();
        QCOMPARE(query.value("cloud_list_id").toInteger(), qint64(7));
        const auto files = query.value("file_ids").toArray();
        QCOMPARE(files.size(), batch ? 2 : 1);
        if (batch) {
            QVERIFY(files.contains(10));
            QVERIFY(files.contains(20));
        } else
            QCOMPARE(files.first().toInteger(), qint64(10));
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN_WRAPPER(PlaylistDetailTest, QTEST_MAIN_SETUP())
#include "PlaylistDetailTest.moc"
