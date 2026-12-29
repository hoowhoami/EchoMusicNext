#include "ApiClient.h"
#include "SessionCacheLoss.h"
#include "CatalogRead.h"
#include "FavoriteSongIndex.h"
#include "PlaylistDetailContext.h"
#include "CloudService.h"
#include "FavoritesService.h"
#include "NativeWindow.h"
#include "NetworkPreferences.h"
#include "PlaybackService.h"
#include "PlaybackLibraryActions.h"
#include "PlaylistMutationService.h"
#include "PlaylistOrderModel.h"
#include "PlaylistEditModel.h"
#include "PurchasedService.h"
#include "RouteController.h"
#include "SongCatalogModel.h"
#include "SongCatalogActions.h"
#include "SocialUserModel.h"
#include "UserPlaylistModel.h"
#include "SidebarPlaylistModel.h"
#include "ThemeStore.h"
#include "ShellSettings.h"
#include "RenderedInk.h"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickWindow>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QDir>
#include <functional>
#include <optional>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "SettingsStore.h"
#include <QSignalSpy>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QFile>
#include <QBuffer>
#include <QScopeGuard>
#include <QCryptographicHash>
#include <QUuid>
#include <QtEndian>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaylistDetailContextTestAccess
{
public:
    static void liked(PlaylistDetailContext &context)
    {
        context.m_detail = {{"global_id", "collection"}, {"title", "我喜欢的音乐"}};
        context.m_network = true;
        context.resolveSource();
        context.m_network = false;
        context.m_songs.setMetadataActive(false);
    }
    static bool hasTrackRequests(const PlaylistDetailContext &context)
    {
        return !context.m_requests.isEmpty();
    }
};
class FavoriteSongIndexTestAccess
{
public:
    static void start(FavoriteSongIndex &index, quint64 list = 7)
    {
        index.start(list);
    }
    static quint64 request(const FavoriteSongIndex &index)
    {
        return index.m_request;
    }
    static void page(FavoriteSongIndex &index, const QJsonArray &items, qint64 total,
                     qint64 version = 7)
    {
        if (!index.m_reading)
            index.start(7);
        if (index.m_request)
            index.m_api.cancel(std::exchange(index.m_request, 0));
        index.acceptPage({{"cloud_list_id", 7},
                          {"revision", version},
                          {"page", QJsonObject{{"items", items}, {"total", total}}}});
    }
    static void accept(FavoriteSongIndex &index, quint64 id, const QJsonObject &root)
    {
        index.accept(id, QJsonDocument(root).toJson());
    }
    static void failure(FavoriteSongIndex &index)
    {
        if (index.m_request)
            index.m_api.cancel(std::exchange(index.m_request, 0));
        index.fail(QStringLiteral("加载失败"));
    }
};
class PlaybackLibraryActionsTestAccess
{
public:
    static void ready(PlaybackLibraryActions &actions, ApiClient &api)
    {
        auto &index = actions.m_favorites;
        FavoriteSongIndexTestAccess::start(index);
        FavoriteSongIndexTestAccess::page(index, {}, 0);
        actions.m_revision = api.sessionRevision();
        actions.m_likedId = 7;
    }
    static quint64 favoriteRead(const PlaybackLibraryActions &actions)
    {
        return FavoriteSongIndexTestAccess::request(actions.m_favorites);
    }
    static void favorite(PlaybackLibraryActions &actions, const PlaybackTrack &track, quint64 file)
    {
        actions.m_favorites.add(
            {QJsonObject{{"song", track.toCatalog()}, {"file_id", qint64(file)}}});
    }
};
class UserPlaylistModelTestAccess
{
public:
    static void cover(UserPlaylistModel &model, const QString &url, bool custom = false)
    {
        model.m_rows[0].cover = url;
        model.m_rows[0].customCover = custom;
        emit model.dataChanged(model.index(0), model.index(0), {UserPlaylistModel::CoverUrlRole});
        emit model.changed();
    }
    static void exhaust(UserPlaylistModel &model)
    {
        model.m_state = UserPlaylistModel::State::Ready;
        model.m_exhausted = true;
    }
    static quint64 request(const UserPlaylistModel &model)
    {
        return model.m_request;
    }
    static void reject(UserPlaylistModel &model, quint64 request)
    {
        model.fail(request, "{}");
    }
    static void ready(UserPlaylistModel &model)
    {
        model.m_state = UserPlaylistModel::State::Ready;
    }
    static void setKind(UserPlaylistModel &model, const QString &kind)
    {
        model.m_rows[0].kind = kind;
        emit model.dataChanged(model.index(0), model.index(0), {UserPlaylistModel::KindRole});
        emit model.changed();
    }
    static void seed(UserPlaylistModel &model, ApiClient &api, const QString &title, quint64 source,
                     quint64 creatorListId, quint64 cloudId = 7)
    {
        model.beginResetModel();
        model.m_rows.clear();
        UserPlaylistModel::Row row;
        row.cloudId = {cloudId};
        row.globalId = "collection";
        row.kind = QStringLiteral("owned");
        row.title = title;
        row.cover = "https://example.com/cover.jpg";
        row.sourceCode = quint32(source);
        row.creatorListId = creatorListId;
        row.creatorId = api.currentAccountUserId();
        row.revision = 1;
        model.m_rows.append(row);
        model.m_sessionRevision = api.sessionRevision();
        model.endResetModel();
    }
    static void seedAlbums(UserPlaylistModel &model, ApiClient &api, int count)
    {
        model.beginResetModel();
        model.m_rows.clear();
        for (int i = 1; i <= count; ++i) {
            UserPlaylistModel::Row row;
            row.cloudId = {quint64(i)};
            row.creatorListId = quint64(i);
            row.globalId = QString::number(i);
            row.title = "Album " + QString::number(i);
            row.sourceCode = 2;
            model.m_rows.append(row);
        }
        model.m_sessionRevision = api.sessionRevision();
        model.m_state = UserPlaylistModel::State::Ready;
        model.endResetModel();
        emit model.changed();
    }
    static void seedRows(UserPlaylistModel &model, ApiClient &api,
                         const QList<QPair<QString, quint64>> &titlesToIds)
    {
        model.beginResetModel();
        model.m_rows.clear();
        for (const auto &pair : titlesToIds) {
            UserPlaylistModel::Row row;
            row.cloudId = {pair.second};
            row.globalId = "collection";
            row.kind = QStringLiteral("owned");
            row.title = pair.first;
            row.sourceCode = 1;
            row.creatorId = api.currentAccountUserId();
            row.revision = 1;
            model.m_rows.append(row);
        }
        model.m_sessionRevision = api.sessionRevision();
        model.endResetModel();
    }
};
class FavoritesServiceTestAccess
{
public:
    static quint64 classificationTicket(const FavoriteClassifications &c)
    {
        return c.m_cardRequest ? c.m_cardRequest : c.m_request;
    }
    static void holdClassificationWorker(FavoriteClassifications &c,
                                         const std::shared_ptr<QSemaphore> &gate)
    {
        c.m_worker.start([gate] { gate->acquire(); });
    }
    static bool waitForClassificationWorker(FavoriteClassifications &c)
    {
        return c.m_worker.waitForDone(5000);
    }
    static bool hasMatchedTags(const FavoriteClassifications &c, qint64 id)
    {
        const auto entry = c.m_cache.peek(id);
        return entry && std::holds_alternative<FavoriteClassifications::Tags>(*entry);
    }
    static void extendClassificationRows(FavoriteClassifications &c)
    {
        auto cards = c.m_definition["cards"].toArray();
        for (int i = 0; i < 16; ++i)
            cards.append(QJsonObject{{"type", i < 6    ? 1
                                              : i < 12 ? 2
                                                       : 3},
                                     {"name", QString("Mix %1").arg(i)},
                                     {"count", i + 1},
                                     {"first_id", QString::number(i + 1)}});
        auto groups = c.m_definition["groups"].toArray();
        groups[0] = QJsonObject{{"title", "节奏"}, {"types", QJsonArray{19}}};
        groups.insert(1, QJsonObject{{"title", "我的精选"}, {"types", QJsonArray{1}}});
        groups.insert(3, QJsonObject{{"title", "精选歌单"}, {"types", QJsonArray{2}}});
        groups.append(QJsonObject{{"title", "珍藏"}, {"types", QJsonArray{3}}});
        c.m_definition["cards"] = cards;
        c.m_definition["groups"] = groups;
        c.begin();
    }
    static void seedClassifications(FavoriteClassifications &c)
    {
        c.m_definition = QJsonDocument::fromJson(R"({
        "cards":[{"type":19,"name":"热血燃向","minimum":2},{"type":20,"name":"emo时听","minimum":2},
                 {"type":13,"name":"喜欢{n}周年","minimum":1},{"type":14,"name":"歌手甲","artist_id":"42","count":10,"version":11},
                 {"type":15,"name":"歌手","minimum":2},{"type":21,"name":"华语","minimum":10},{"type":24,"name":"日语","minimum":10},
                 {"type":26,"name":"纯音乐","minimum":2},{"type":32,"name":"摇滚","minimum":1}],
        "groups":[{"title":"节奏","types":[19,20]},{"title":"回忆珍藏","types":[13]},{"title":"歌手","types":[14,15],"limit":2},
                  {"title":"语种","types":[21,24]},{"title":"流派","types":[26,32],"limit":1}],"minimum":1,"visible":true
        })")
                             .object();
        c.m_sync = QDeadlineTimer(60000);
        for (int i = 1; i <= 101; ++i) {
            QJsonObject fact{
                {"published", i == 5   ? 0
                              : i == 3 ? 3
                                       : 1},
                {"bpm", i <= 5 ? 120 : 80},
                {"genre", i == 2 || i == 4 ? "2"
                          : i > 90         ? "4194304"
                                           : "65536"},
                {"language", i <= 50 ? "国语" : "日语"},
                {"artists", QJsonArray{QJsonObject{{"id", "42"}, {"name", "歌手甲"}},
                                       QJsonObject{{"id", "43"}, {"name", "Test & 歌手乙"}}}}};
            c.m_cache.insert(i, fact, 60000);
        }
    }
    static bool followsShareSqlSource(const FavoritesService &s)
    {
        if (!s.m_followStore || !s.m_followStore->persisted(s.m_followSource))
            return false;
        for (auto *model : {&s.m_singers, &s.m_users})
            for (const auto &record : model->m_records)
                if (record.snapshot != s.m_followSource)
                    return false;
        for (const auto &value : s.m_followRows) {
            const auto row = value.toObject();
            if (row.contains("avatar_url") || row.contains("description") ||
                row.contains("provider_extension"))
                return false;
        }
        return s.m_singers.m_hot.statistics().entries <= 64 &&
               s.m_users.m_hot.statistics().entries <= 64;
    }
    static void coolFollowRows(FavoritesService &s)
    {
        s.m_singers.m_hot.clear();
        s.m_users.m_hot.clear();
    }
    static void prepareLiked(FavoritesService &s)
    {
        FavoriteSongIndexTestAccess::start(*s.m_library.favoriteSongs(), s.likedListId());
    }
    static quint64 metadataTicket(const FavoritesService &s)
    {
        return s.m_metadataRequests.isEmpty() ? 0 : s.m_metadataRequests.cbegin().key();
    }
    static int metadataRequestedCount(const FavoritesService &s)
    {
        return s.m_metadataScheduled.size();
    }
    static void metadata(FavoritesService &s, quint64 ticket, const QJsonArray &values)
    {
        s.acceptMetadata(ticket, values);
    }
    static QJsonObject sourceEntry(const FavoritesService &s, const QString &id)
    {
        for (const auto &value : s.m_songRows)
            if (value.toObject()["song"].toObject()["id"].toString() == id)
                return value.toObject();
        return {};
    }
    static void acceptSongs(FavoritesService &s, const QJsonArray &items, qint64 total,
                            quint64 id = 900103, qint64 revision = 7)
    {
        Q_UNUSED(id);
        FavoriteSongIndexTestAccess::page(*s.m_library.favoriteSongs(), items, total, revision);
    }
    static bool complete(const FavoritesService &s)
    {
        return s.m_likedLoaded;
    }
    static quint64 songRequest(const FavoritesService &s)
    {
        return FavoriteSongIndexTestAccess::request(*s.m_library.favoriteSongs());
    }
    static void enablePaging(FavoritesService &s)
    {
        s.m_network = true;
        s.m_likedId = s.likedListId();
    }
    static int received(const FavoritesService &s)
    {
        return int(s.m_songReceived);
    }
    static bool positionsOrdered(const FavoritesService &s)
    {
        QHash<QString, qint64> positions;
        for (const auto &value : s.m_songRows) {
            const auto entry = value.toObject();
            if (entry.value("sort_index").isDouble())
                positions.insert(entry.value("song").toObject().value("id").toString(),
                                 entry.value("sort_index").toInteger());
        }
        std::optional<qint64> previous;
        for (int i = 0; i < s.m_songs.count(); ++i) {
            const auto id = s.m_songs.item(i).value("resourceId").toString();
            if (!positions.contains(id))
                continue;
            const auto current = positions[id];
            if (previous && current < *previous)
                return false;
            previous = current;
        }
        return previous.has_value();
    }
    static void acceptFollow(FavoritesService &s, const QJsonArray &users)
    {
        const quint64 id = 900101;
        s.m_followToken =
            s.m_followRefresh
                .begin(s.m_api.sessionRevision(), "favorites:follow", !s.m_followRows.isEmpty())
                .token;
        s.m_pending.insert(id, {FavoritesService::PendingKind::Follow, s.m_api.sessionRevision()});
        s.accept(id, QJsonDocument(QJsonObject{{"users", users}}).toJson(QJsonDocument::Compact));
    }
    static void acceptVideos(FavoritesService &s, const QJsonArray &items, qint64 total)
    {
        const quint64 id = 900102;
        s.m_pending.insert(id, {FavoritesService::PendingKind::Video, s.m_api.sessionRevision()});
        s.accept(id, QJsonDocument(QJsonObject{{"page", QJsonObject{{"page", 1},
                                                                    {"page_size", 30},
                                                                    {"total", total},
                                                                    {"items", items}}},
                                               {"revision", 1}})
                         .toJson(QJsonDocument::Compact));
    }
    static void rejectAfterCancellation(FavoritesService &s)
    {
        s.m_categoryRequest = 98763;
        s.m_categoryBatch = {"555"};
        s.cancelCategories();
        s.m_categoryRequest = 98764;
        s.m_categoryBatch = {"555"};
        s.accept(98763, R"({"555":2})");
        QCOMPARE(s.m_categoryRequest, 98764u);
        QVERIFY(!s.albumCountsReady());
        s.fail(98764, "{}");
    }
    static void classify(FavoritesService &s)
    {
        s.m_categoryBatch = {"555"};
        s.m_categoryRequest = 98765;
        s.accept(98765, R"({"555":2})");
    }
    static void projectAlbums(FavoritesService &s)
    {
        s.projectAlbums();
    }
};
class SongMetadataServiceTestAccess
{
public:
    static void complete(SongMetadataService &service, const QStringList &ids,
                         const QJsonArray &values)
    {
        constexpr quint64 request = 990001;
        service.m_flights.insert(request, ids);
        service.accept(request, QJsonDocument(values).toJson());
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
class CloudServiceTestAccess
{
public:
    static void beginSharedRefresh(CloudService &s)
    {
        s.m_refreshingShared = true;
        s.m_playback.cloudSources()->invalidate();
    }
    static quint64 listRequest(const CloudService &s)
    {
        return s.m_listRequest;
    }
    static void respond(CloudService &s, quint64 id, const QJsonObject &object, bool failed = false)
    {
        s.m_api.cancel(id);
        const auto bytes = QJsonDocument(object).toJson();
        if (failed)
            s.fail(id, bytes);
        else
            s.accept(id, bytes);
    }
    static void enableMetadata(CloudService &s)
    {
        s.m_network = true;
    }
    static quint64 metadataTicket(const CloudService &s)
    {
        return s.m_metadataRequests.isEmpty() ? 0 : s.m_metadataRequests.cbegin().key();
    }
    static void metadata(CloudService &s, quint64 ticket, const QJsonArray &values)
    {
        s.acceptMetadata(ticket, values);
    }
    static QJsonObject file(const CloudService &s, quint64 id)
    {
        for (const auto &item : s.m_items)
            if (quint64(item["file_id"].toInteger()) == id)
                return item;
        return {};
    }
    static void quota(CloudService &s)
    {
        s.updateCounters(
            {{"max_size", 1073741824}, {"availble_size", 805306368}, {"list_count", 80}});
        emit s.changed();
    }
    static void acceptPage(CloudService &s, const QJsonObject &page, const QJsonObject &counters)
    {
        const quint64 id = 910101;
        if (s.m_listRequest)
            s.m_api.cancel(s.m_listRequest);
        s.m_listRequest = id;
        s.m_listSession = s.m_api.sessionRevision();
        s.accept(id, QJsonDocument(QJsonObject{{"page", page}, {"counters", counters}})
                         .toJson(QJsonDocument::Compact));
    }
    static void acceptDelete(CloudService &s, const QJsonObject &counters)
    {
        const quint64 id = 910102;
        s.m_deleteRequest = id;
        s.m_deleteSession = s.m_api.sessionRevision();
        s.accept(id,
                 QJsonDocument(QJsonObject{{"counters", counters}}).toJson(QJsonDocument::Compact));
    }
    static quint64 deleteRequest(const CloudService &s)
    {
        return s.m_deleteRequest;
    }
    static QList<ApiClient::CloudDeleteTarget> deleteTargets(const CloudService &s)
    {
        return s.m_deleteTargets;
    }
};
class PurchasedServiceTestAccess
{
public:
    static bool storing(const PurchasedService &s)
    {
        return s.m_storingSongs;
    }
    static bool hasRichRefresh(const PurchasedService &s)
    {
        return !s.m_refreshSongs.isEmpty();
    }
    static void failPage(PurchasedService &s, quint64 id, quint32 page)
    {
        s.m_pending.insert(id,
                           {PurchasedService::PendingKind::Songs, s.m_api.sessionRevision(), page});
        s.fail(id, {});
    }
    static quint64 request(const PurchasedService &s, bool albums = false)
    {
        for (auto it = s.m_pending.cbegin(); it != s.m_pending.cend(); ++it)
            if (it.value().kind == (albums ? PurchasedService::PendingKind::Albums
                                           : PurchasedService::PendingKind::Songs))
                return it.key();
        return 0;
    }
    static void acceptSongs(PurchasedService &s, const QJsonArray &items, qint64 total,
                            quint32 page = 1, quint64 id = 0)
    {
        accept(s, false, items, total, page, id);
    }
    static void acceptAlbums(PurchasedService &s, const QJsonArray &items, qint64 total,
                             quint32 page = 1, quint64 id = 0)
    {
        accept(s, true, items, total, page, id);
    }
    static void accept(PurchasedService &s, bool albums, const QJsonArray &items, qint64 total,
                       quint32 page, quint64 id)
    {
        if (page == 1 && albums && !s.m_albumRefresh.active())
            s.m_albumToken = s.m_albumRefresh
                                 .begin(s.m_api.sessionRevision(), "purchased:albums",
                                        s.m_albums.totalCount() > 0)
                                 .token;
        if (!id)
            id = albums ? 920102 : 920101;
        else
            s.m_api.cancel(id);
        s.m_pending.insert(id, {albums ? PurchasedService::PendingKind::Albums
                                       : PurchasedService::PendingKind::Songs,
                                s.m_api.sessionRevision(), page});
        s.accept(id, QJsonDocument(QJsonObject{{"page", int(page)},
                                               {"page_size", 30},
                                               {"total", total},
                                               {"items", items}})
                         .toJson(QJsonDocument::Compact));
    }
    static void failSongs(PurchasedService &s, quint64 id)
    {
        s.m_api.cancel(id);
        s.fail(id, R"({"kind":"network","message":"page read failed"})");
    }
    static void loadTab(PurchasedService &s)
    {
        s.m_active = true;
        s.m_network = true;
        s.loadTab();
    }
    static QList<int> pendingKinds(const PurchasedService &s)
    {
        QList<int> kinds;
        for (const auto &pending : s.m_pending)
            kinds.append(int(pending.kind));
        return kinds;
    }
    static bool firstPagesComplete(const PurchasedService &s)
    {
        return s.m_songPage > 0 && s.m_albumPage > 0;
    }
};
class PlaylistOrderModelTestAccess
{
public:
    static quint64 request(const PlaylistOrderModel &model)
    {
        return model.m_request;
    }
    static void complete(PlaylistOrderModel &model, quint64 id, const QByteArray &payload)
    {
        model.succeed(id, payload);
    }
};
class PlaylistEditModelTestAccess
{
public:
    static quint64 request(const PlaylistEditModel &model)
    {
        return model.m_request;
    }
    static void complete(PlaylistEditModel &model, const QByteArray &bytes)
    {
        model.accept(model.m_request, bytes);
    }
    static QByteArray png(const PlaylistEditModel &model)
    {
        return model.m_png;
    }
};
class PlaylistMutationServiceTestAccess
{
public:
    static void fail(PlaylistMutationService &service, quint64 request, const QByteArray &payload)
    {
        service.fail(request, payload);
    }
    static quint64 background(PlaylistMutationService &service)
    {
        service.readRefresh();
        return service.m_refreshRequest;
    }

    static bool removingTracks(const PlaylistMutationService &service)
    {
        return service.m_kind == PlaylistMutationService::Kind::RemoveTracks;
    }
    static quint64 request(const PlaylistMutationService &service)
    {
        return service.m_request;
    }
    static void complete(PlaylistMutationService &service, quint64 id, const QByteArray &payload)
    {
        service.succeed(id, payload);
    }
};
class CloudUploadServiceTestAccess
{
public:
    static QByteArray wave(int seconds)
    {
        QByteArray wav(44 + 48000 * 4 * seconds, '\0');
        memcpy(wav.data(), "RIFF", 4);
        qToLittleEndian<quint32>(quint32(wav.size() - 8), wav.data() + 4);
        memcpy(wav.data() + 8, "WAVEfmt ", 8);
        qToLittleEndian<quint32>(16, wav.data() + 16);
        qToLittleEndian<quint16>(1, wav.data() + 20);
        qToLittleEndian<quint16>(2, wav.data() + 22);
        qToLittleEndian<quint32>(48000, wav.data() + 24);
        qToLittleEndian<quint32>(192000, wav.data() + 28);
        qToLittleEndian<quint16>(4, wav.data() + 32);
        qToLittleEndian<quint16>(16, wav.data() + 34);
        memcpy(wav.data() + 36, "data", 4);
        qToLittleEndian<quint32>(quint32(wav.size() - 44), wav.data() + 40);
        return wav;
    }
    static QString matchedId(const CloudUploadService &s, const QUrl &url)
    {
        const auto path = QFileInfo(url.toLocalFile()).canonicalFilePath();
        for (const auto &file : s.m_files)
            if (file.path == path)
                return file.match.value("id").toString();
        return {};
    }
    static void seed(CloudUploadService &s, int count, QString phase = "idle", QString path = {})
    {
        s.reset();
        s.m_session = s.m_api.sessionRevision();
        s.m_step = phase == "idle" ? "manual" : "progress";
        s.m_phase = phase;
        s.beginResetModel();
        for (int i = 0; i < count; ++i) {
            CloudUploadService::File f;
            f.title = QString("测试歌曲 %1 Song").arg(i);
            f.artist = "歌手 Artist";
            f.name = "Artist - Song.wav";
            f.path = path;
            f.ext = "wav";
            f.hash = "0123456789abcdef0123456789abcdef";
            f.hashChecked = true;
            f.standardHash = f.hash;
            f.size = 1152044;
            f.duration = 6000;
            if (!path.isEmpty()) {
                QFileInfo info(path);
                f.size = info.size();
                f.modified = info.lastModified().toMSecsSinceEpoch();
            }
            s.m_files << f;
        }
        s.endResetModel();
        s.notify();
    }
    static void candidates(CloudUploadService &s)
    {
        s.m_candidates =
            QJsonArray{QJsonObject{{"id", "32100650"},
                                   {"audio_id", 20505418},
                                   {"hash", "0123456789abcdef0123456789abcdef"},
                                   {"title", "测试歌曲 Song"},
                                   {"album_title", "测试专辑 Album"},
                                   {"duration_ms", 224653},
                                   {"artists", QJsonArray{QJsonObject{{"name", "歌手 Artist"}}}}}};
        s.notify();
    }
    static void readPart(CloudUploadService &service, int part = 1)
    {
        service.m_part = part;
        service.m_transfer = {{"host", "http://bss.kugou.com"},
                              {"authorization", "fixture-authorization"},
                              {"upload_id", "fixture-upload"}};
        service.readUploadPart();
    }
    static bool reading(const CloudUploadService &service)
    {
        return service.m_partRead.isRunning();
    }
    static void acknowledge(CloudUploadService &s)
    {
        s.m_stage = ApiClient::CloudUploadStage::Add;
        s.m_request = 999999;
        s.accept(s.m_request, QByteArrayLiteral("{}"));
    }
    static void auth(CloudUploadService &s)
    {
        s.uploadStage(ApiClient::CloudUploadStage::Auth,
                      {{"hash", "0123456789abcdef0123456789abcdef"}});
    }
    static void matchHash(CloudUploadService &s, bool clearArtist)
    {
        if (clearArtist)
            s.m_files[0].artist.clear();
        s.m_lookupKind = CloudUploadService::Hash;
        s.applyLookup(
            {{"matches",
              QJsonArray{QJsonObject{
                  {"author_name", "Matched Artist"},
                  {"audio_id", 978806},
                  {"album_audio_id", 38232532},
                  {"audio_info", QJsonObject{{"hash", "ABCDEF0123456789ABCDEF0123456789AB"}}}}}}});
    }
    static QString standardHash(CloudUploadService &s)
    {
        return s.m_files[0].standardHash;
    }
    static quint64 request(CloudUploadService &s)
    {
        return s.m_request;
    }
    static qint64 lastLookup(CloudUploadService &s)
    {
        return s.m_lastLookup;
    }
    static void complete(CloudUploadService &s, QJsonObject result)
    {
        // Part dispatch now includes an asynchronous host-owned file read.
        QVERIFY(QTest::qWaitFor([&] { return s.m_request != 0; }, 5000));
        const auto id = s.m_request;
        s.m_api.cancel(id);
        s.accept(id, QJsonDocument(result).toJson());
    }
    static void fail(CloudUploadService &s, QJsonObject error)
    {
        auto id = s.m_request;
        s.m_api.cancel(id);
        s.reject(id, QJsonDocument(error).toJson());
    }
    static void advance(CloudUploadService &s)
    {
        s.uploadNext();
    }
    static int position(CloudUploadService &s)
    {
        return s.m_index;
    }
    static void expireCooldown(CloudUploadService &s)
    {
        s.m_resumeAt = 0;
    }
    static bool acceptable(const QString &title, const QString &artist, QJsonObject candidate)
    {
        CloudUploadService::File f;
        f.title = title;
        f.artist = artist;
        candidate.insert("hash", "test");
        return !CloudUploadService::bestMatch(f, {candidate}).isEmpty();
    }
    static QJsonObject bestMatch(const CloudUploadService::File &file, const QJsonArray &items)
    {
        return CloudUploadService::bestMatch(file, items);
    }
};
class ApiClientTestAccess
{
public:
    static void challenge(ApiClient &api, quint64 id)
    {
        api.deliver(
            id, api.m_revision, 5,
            QByteArrayLiteral(
                "{\"kind\":\"challenge\",\"challenge\":{\"event_id\":\"local-fixture-event\"}}"));
    }
    static void verified(ApiClient &api, quint64 id)
    {
        QVERIFY(api.m_suspended.contains(id));
        // Verification is bound to the challenged request's account snapshot.
        const auto original = api.m_suspended.value(id);
        api.retryVerifiedEvent(original);
    }
    static bool replayExists(const ApiClient &api, quint64 logical)
    {
        for (const auto &pending : api.m_pending)
            if (pending.logicalId == logical)
                return true;
        return false;
    }

    static QJsonObject request(const ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).request;
    }
};
} // namespace EchoMusic

class LibraryPagesTest : public QObject
{
    Q_OBJECT
private slots:
    void favoriteRetryReloadsMissingListOnce()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "library-pages-token"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::exhaust(library);
        auto *songs = library.favoriteSongs();
        songs->ensureLoaded();
        QVERIFY(!songs->loading());
        QVERIFY(!songs->errorMessage().isEmpty());
        songs->refresh();
        const auto request = UserPlaylistModelTestAccess::request(library);
        QVERIFY(request);
        QVERIFY(songs->loading());
        api.cancel(request);
        UserPlaylistModelTestAccess::reject(library, request);
        QVERIFY(!songs->loading());
        QVERIFY(!songs->errorMessage().isEmpty());
        QCOMPARE(UserPlaylistModelTestAccess::request(library), 0u);
    }
    void favoriteClassificationRequestsAndIsolation()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        auto &source = *library.favoriteSongs();
        QJsonArray songs;
        for (int i = 1; i <= 51; ++i)
            songs.append(QJsonObject{{"song", QJsonObject{{"id", QString::number(i)}}},
                                     {"sort_index", i},
                                     {"file_id", i}});
        FavoriteSongIndexTestAccess::page(source, songs, songs.size());
        FavoriteClassifications c(api, source, nullptr);
        auto ticket = [&] { return FavoritesServiceTestAccess::classificationTicket(c); };
        auto reply = [&](const QByteArray &value) {
            const auto id = ticket();
            QVERIFY(id);
            api.cancel(id);
            emit api.succeeded(id, value);
        };
        c.start();
        QCOMPARE(ApiClientTestAccess::request(api, ticket())["operation"].toString(),
                 "youth_classify_version");
        reply(
            R"({"version":1,"sync_seconds":600,"visible":true,"cards":[{"type":14,"artist_id":"7","name":"Artist","version":9,"count":2},{"type":19,"minimum":2,"name":"Fast"}],"groups":[{"types":[14,19],"title":"Group"}]})");
        auto batch = [&] {
            return ApiClientTestAccess::request(api, ticket())["query"].toObject()["ids"].toArray();
        };
        QCOMPARE(batch().size(), 50);
        QCOMPARE(c.totalCount(), 51);
        QCOMPARE(c.processedCount(), 0);
        const auto firstBatch = ticket();
        c.open();
        c.close();
        QCOMPARE(ticket(), firstBatch);
        reply(R"({"items":[{"id":"2","published":1,"bpm":120}]})");
        QCOMPARE(batch().size(), 1);
        QCOMPARE(c.processedCount(), 50);
        QCOMPARE(batch().first().toInt(), 51);
        reply(R"({"items":[{"id":"51","published":3,"bpm":170}]})");
        QTRY_VERIFY(!c.loading());
        c.open();
        QVERIFY(!ticket());
        c.choose("19:");
        QCOMPARE(c.selectedIndices(), QList<qsizetype>({1, 50}));
        c.choose("14:7:Artist");
        const auto failed = ticket();
        QCOMPARE(c.pendingKey(), "14:7:Artist");
        QVERIFY(failed);
        api.cancel(failed);
        emit api.failed(failed, 1, R"({"kind":"business","message":"rejected"})");
        QVERIFY(c.error().isEmpty());
        QCOMPARE(c.failedKey(), "14:7:Artist");
        QVERIFY(!c.cardError().isEmpty());
        QCOMPARE(c.selectedName(), "Fast");
        QVERIFY(c.pendingKey().isEmpty());
        c.choose("14:7:Artist");
        QVERIFY(ticket() != failed);
        QCOMPARE(ApiClientTestAccess::request(api, ticket())["query"].toObject()["name"].toString(),
                 "Artist");
        reply(R"({"items":[{"id":"51"},{"id":"500"},{"id":"1"},{"id":"1"}],"version":9})");
        QCOMPARE(c.selectedIndices(), QList<qsizetype>({50, 0}));
        c.choose({});
        c.choose("14:7:Artist");
        QVERIFY(!ticket());
        QCOMPARE(c.selectedName(), "Artist");
        c.close();
        c.start();
        QVERIFY(!ticket());
        c.open();
        c.retry();
        QCOMPARE(batch().size(), 49);
        const auto retired = ticket();
        FavoriteSongIndexTestAccess::page(source, songs, songs.size(), 8);
        QCOMPARE(ticket(), retired);
        c.reset();
        emit api.succeeded(retired, R"({"items":[{"id":"1","published":1}]})");
        QVERIFY(c.rows().isEmpty());
        QVERIFY(c.selectedKey().isEmpty());
        QTRY_VERIFY(!c.loading());
        api.shutdown();
    }
    void favoriteClassificationMembership()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        favorites.registerRoutes(router);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        auto &source = *library.favoriteSongs();
        source.attachMutations(mutations);
        auto &c = *favorites.classifications();
        FavoritesServiceTestAccess::seedClassifications(c);
        QVERIFY(router.navigate("favorites"));
        const auto song = [](int i) {
            return QJsonObject{{"id", QString::number(i)},
                               {"title", QString("Song %1").arg(i)},
                               {"hash", QString::number(i, 16).rightJustified(32, '0')}};
        };
        QJsonArray input;
        for (int i : {1, 2, 3})
            input.append(QJsonObject{{"song", song(i)}, {"file_id", i}, {"sort_index", i}});
        FavoriteSongIndexTestAccess::page(source, input, input.size());
        QTRY_VERIFY(!c.organizing());
        c.open();
        c.choose("19:");
        c.close();
        auto *model = favorites.songs();
        QTRY_COMPARE(model->totalCount(), 2);
        QSignalSpy applied(&c, &FavoriteClassifications::applied);
        const auto current = song(102);
        const auto identity = FavoriteSongIndex::identity(current);
        source.beginPending(identity, current, true);
        const auto ticket = FavoritesServiceTestAccess::classificationTicket(c);
        QVERIFY(ticket);
        QCOMPARE(ApiClientTestAccess::request(api, ticket)["query"].toObject()["ids"].toArray(),
                 QJsonArray{102});
        source.add({QJsonObject{{"song", current}, {"file_id", 102}}}, {identity});
        source.finishPending();
        api.cancel(ticket);
        emit api.succeeded(ticket, R"({"items":[{"id":"102","published":1,"bpm":135}]})");
        QTRY_VERIFY(!c.organizing());
        QCOMPARE(model->totalCount(), 3);
        QCOMPARE(readCatalogTracks(model).first().id, "102");
        QVERIFY(FavoritesServiceTestAccess::hasMatchedTags(c, 102));
        QCOMPARE(c.rows().first().toMap()["cards"].toList().first().toMap()["count"].toInt(), 3);
        source.beginPending(identity, current, false);
        QCOMPARE(model->totalCount(), 2);
        QTRY_VERIFY(!c.organizing());
        source.finishPending();
        QTRY_VERIFY(!c.organizing());
        QCOMPARE(model->totalCount(), 3);
        emit mutations.trackFilesRemoved(7, {102, 3}, api.sessionRevision());
        QTRY_VERIFY(!c.organizing());
        QCOMPARE(model->totalCount(), 1);
        QCOMPARE(c.selectedKey(), "19:");
        QCOMPARE(c.selectedRow(), -1);
        QVERIFY(FavoritesServiceTestAccess::hasMatchedTags(c, 102));
        source.add({QJsonObject{{"song", current}, {"file_id", 103}}}, {identity});
        QVERIFY(!FavoritesServiceTestAccess::classificationTicket(c));
        QTRY_VERIFY(!c.organizing());
        QCOMPARE(model->totalCount(), 2);
        QCOMPARE(c.selectedRow(), 0);
        QCOMPARE(applied.size(), 0);
        favorites.shutdown();
        router.shutdown();
        metadata.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteClassificationFollowsAccount()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        favorites.registerRoutes(router);
        QVERIFY(router.registerPage({"other",
                                     "/main/other",
                                     QUrl("qrc:/not-instantiated.qml"),
                                     {},
                                     true,
                                     true,
                                     false,
                                     {}}));
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        auto &c = *favorites.classifications();
        auto ticket = [&] { return FavoritesServiceTestAccess::classificationTicket(c); };
        auto respond = [&](QByteArray bytes) {
            const auto id = ticket();
            QVERIFY(id);
            api.cancel(id);
            emit api.succeeded(id, bytes);
        };
        QJsonArray songs;
        for (int i = 1; i <= 51; ++i)
            songs.append(QJsonObject{{"song", QJsonObject{{"id", QString::number(i)}}},
                                     {"sort_index", i},
                                     {"file_id", i}});
        QVERIFY(router.navigate("favorites"));
        FavoritesServiceTestAccess::acceptSongs(favorites, songs, songs.size());
        QVERIFY(ticket());
        c.enableCache(dir.filePath("classification"));
        respond(
            R"({"version":1,"sync_seconds":600,"cards":[{"type":19,"minimum":1,"name":"Fast"}],"groups":[{"types":[19],"title":"Group"}]})");
        const auto batch = ticket();
        QVERIFY(batch);
        favorites.selectTab(1);
        QCOMPARE(favorites.tab(), 1);
        QCOMPARE(ticket(), batch);
        QVERIFY(c.organizing());
        auto completeBatch = [&] {
            const auto ids =
                ApiClientTestAccess::request(api, ticket())["query"].toObject()["ids"].toArray();
            QJsonArray items;
            for (const auto &v : ids)
                items.append(QJsonObject{
                    {"id", QString::number(v.toInt())}, {"published", 1}, {"bpm", 140}});
            respond(QJsonDocument(QJsonObject{{"items", items}}).toJson());
        };
        completeBatch();
        QCOMPARE(c.processedCount(), 50);
        const auto last = ticket();
        QVERIFY(last && last != batch);
        QVERIFY(router.navigate("other"));
        QCOMPARE(ticket(), last);
        completeBatch();
        QTRY_VERIFY(!c.organizing());
        QCOMPARE(c.rows().size(), 1);
        QCOMPARE(c.processedCount(), 51);
        QCOMPARE(c.rows().first().toMap()["cards"].toList().first().toMap()["count"].toInt(), 51);
        const auto name = QUuid::createUuid().toString();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(dir.filePath("classification/favorite-classifications-v1.sqlite"));
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT count(*) FROM entries WHERE scope=0"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 51);
        }
        QSqlDatabase::removeDatabase(name);
        // A later snapshot can be read in the background. Switching accounts
        // retires that consumer even while the favorites page is absent.
        auto gate = std::make_shared<QSemaphore>();
        const auto release = qScopeGuard([gate] { gate->release(); });
        FavoritesServiceTestAccess::holdClassificationWorker(c, gate);
        songs.append(
            QJsonObject{{"song", QJsonObject{{"id", "52"}}}, {"sort_index", 52}, {"file_id", 52}});
        FavoritesServiceTestAccess::acceptSongs(favorites, songs, songs.size(), 900103, 8);
        QVERIFY(c.organizing());
        QVERIFY(api.setAccount(200, "other-offline-fixture"));
        QVERIFY(!c.organizing());
        QVERIFY(c.rows().isEmpty());
        gate->release();
        QVERIFY(FavoritesServiceTestAccess::waitForClassificationWorker(c));
        QCoreApplication::processEvents();
        QVERIFY(!ticket());
        QVERIFY(c.rows().isEmpty());
        favorites.shutdown();
        router.shutdown();
        metadata.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteClassificationSqlCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto directory = dir.filePath("智能分类");
        const auto path = directory + "/favorite-classifications-v1.sqlite";
        auto run = [&](int account, int count, QJsonArray missing, bool personal) {
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setNetworkTransport(1));
            QVERIFY(api.setAccount(account, "offline-domain-fixture"));
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
            auto &source = *library.favoriteSongs();
            QJsonArray songs;
            for (int i = 1; i <= count; ++i)
                songs.append(QJsonObject{{"song", QJsonObject{{"id", QString::number(i)}}},
                                         {"sort_index", i},
                                         {"file_id", i}});
            FavoriteSongIndexTestAccess::page(source, songs, count);
            FavoriteClassifications c(api, source, nullptr);
            c.enableCache(directory);
            int definitions = 0, server = 0;
            QJsonArray queried;
            connect(&c, &FavoriteClassifications::changed, &c, [&] {
                const auto id = FavoritesServiceTestAccess::classificationTicket(c);
                if (!id)
                    return;
                const auto request = ApiClientTestAccess::request(api, id);
                api.cancel(id);
                const auto operation = request["operation"].toString();
                if (operation == "youth_classify_version") {
                    ++definitions;
                    emit api.succeeded(
                        id,
                        R"({"version":1,"sync_seconds":600,"cards":[{"type":14,"artist_id":"7","name":"Artist","version":9,"count":1},{"type":19,"minimum":1,"name":"Fast"}],"groups":[{"types":[14,19],"title":"Group"}]})");
                } else if (operation == "youth_audio_extend") {
                    QJsonArray items;
                    for (const auto &v : request["query"].toObject()["ids"].toArray()) {
                        queried.append(v);
                        items.append(QJsonObject{
                            {"id", QString::number(v.toInt())}, {"published", 1}, {"bpm", 140}});
                    }
                    emit api.succeeded(id, QJsonDocument(QJsonObject{{"items", items}}).toJson());
                } else {
                    QCOMPARE(operation, "youth_classify_songs");
                    ++server;
                    emit api.succeeded(id, account == 100
                                               ? R"({"version":9,"items":[{"id":"1"}]})"
                                               : R"({"version":9,"items":[{"id":"2"}]})");
                }
            });
            c.start();
            QVERIFY(c.loading());
            QTRY_VERIFY(!c.loading());
            c.open();
            QCOMPARE(definitions, personal ? 1 : 0);
            QCOMPARE(queried, missing);
            c.choose("19:");
            QCOMPARE(c.selectedIndices().size(), count);
            c.choose("14:7:Artist");
            QCOMPARE(server, personal ? 1 : 0);
            QCOMPARE(c.selectedIndices(), QList<qsizetype>({account == 100 ? 0 : 1}));
            c.close();
            c.open();
            QVERIFY(!c.loading());
            QCOMPARE(c.selectedRow(), 0);
            c.reset();
            c.start();
            QVERIFY(c.loading());
            c.reset();
            QCoreApplication::processEvents();
            QVERIFY(c.rows().isEmpty());
            api.shutdown();
        };
        run(100, 2, {1, 2}, true);
        QVERIFY(QFileInfo::exists(path));
        run(100, 2, {}, false);
        run(100, 3, {3}, false);
        run(101, 3, {}, true);
        const auto name = QUuid::createUuid().toString();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE entries SET expires=0 WHERE scope=0 AND key='2'"));
            QCOMPARE(q.numRowsAffected(), 1);
        }
        QSqlDatabase::removeDatabase(name);
        run(100, 3, {2}, false);
    }
    void favoriteSmartClassification()
    {
        const bool live = qEnvironmentVariable("ECHO_LIVE_FAVORITE_CLASSIFICATION") == "1";
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        auto device = DeviceIdentity::temporary();
        QJsonObject identity;
        if (live) {
            QFile input;
            QVERIFY(input.open(stdin, QIODevice::ReadOnly));
            identity = QJsonDocument::fromJson(input.readAll()).object();
            device.mid = identity["mid"].toString();
            device.dfid = identity["dfid"].toString();
            device.guid = identity["guid"].toString();
        }
        ApiClient api(device);
        if (!live)
            QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(live ? identity["userid"].toInteger() : 100,
                               live ? identity["token"].toString()
                                    : QStringLiteral("offline-domain-fixture")));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        favorites.registerRoutes(router);
        auto *categories = favorites.classifications();
        categories->enableCache(dir.filePath("classification"));
        auto gate = std::make_shared<QSemaphore>();
        const auto release = qScopeGuard([gate] { gate->release(); });
        if (!live) {
            FavoritesServiceTestAccess::holdClassificationWorker(*categories, gate);
            FavoritesServiceTestAccess::seedClassifications(*categories);
            UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        }
        QVERIFY(router.navigate("favorites"));
        if (!live) {
            QJsonArray input;
            for (int i = 1; i <= 101; ++i) {
                auto song = QJsonObject{
                    {"id", QString::number(i)},
                    {"cover_url", "data:image/svg+xml,%3Csvg%20xmlns='http://www.w3.org/2000/"
                                  "svg'%20width='56'%20height='56'%3E%3Crect%20width='56'%20height="
                                  "'56'%20fill='%23347abb'/%3E%3C/svg%3E"},
                    {"title", QString("Song %1").arg(i)},
                    {"hash", QString::number(i, 16).rightJustified(32, '0')}};
                input.append(QJsonObject{
                    {"song", song},
                    {"metadata", QJsonObject{{"opaque", "preserved"}}},
                    {"file_id", i + 100},
                    {"sort_index", i},
                    {"collected_at_seconds", QDateTime::currentSecsSinceEpoch() - 400LL * 86400}});
            }
            FavoritesServiceTestAccess::acceptSongs(favorites, input, input.size());
        }
        QTRY_VERIFY_WITH_TIMEOUT(
            library.favoriteSongs()->complete() || !favorites.errorMessage().isEmpty(), 45000);
        QVERIFY2(favorites.errorMessage().isEmpty(), qPrintable(favorites.errorMessage()));
        const auto total = favorites.songs()->totalCount();
        QVERIFY(total > 0);
        QVERIFY(categories->organizing() || !categories->rows().isEmpty());
        if (live) {
            qInfo() << "Smart favorites before popup" << categories->processedCount() << "of"
                    << categories->totalCount();
            int dates = 0, ids = 0;
            for (const auto &value : library.favoriteSongs()->rows()) {
                const auto row = value.toObject();
                dates += row.value("collected_at_seconds").toInteger() > 0;
                ids += row.value("song").toObject().value("id").toString().toLongLong() > 0;
            }
            qInfo() << "Smart favorites usable IDs" << ids << "collection dates" << dates;
        }
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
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
 id: host
 required property RouteController router
 required property ShellSettings settings
 flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
 opacity: Qt.platform.os === "osx" ? 0 : 1
 visible: true; width: 1050; height: 780
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width/host.settings.uiScale; height: parent.height/host.settings.uiScale
  scale: host.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
 }
})",
                          QUrl("qrc:/favorite-classification-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        std::function<QQuickItem *(QQuickItem *, const QString &)> find =
            [&](QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *match = find(child, name))
                    return match;
            return nullptr;
        };
        auto lookup = [&](const QString &name) { return find(window->contentItem(), name); };
        auto click = [&](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, {},
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto capture = [&](const QString &name) {
            const auto output = qEnvironmentVariable("ECHO_LIBRARY_TAB_ARTIFACTS");
            if (!output.isEmpty()) {
                QTest::qWait(250);
                QVERIFY(QDir().mkpath(output));
                QVERIFY(window->grabWindow().save(output + "/" + name + ".png"));
            }
        };
        QTRY_VERIFY(lookup("favoritesClassification"));
        auto *trigger = lookup("favoritesClassification");
        QTRY_VERIFY(trigger->isVisible() && trigger->width() >= 36);

        auto *tabs = lookup("favoritesTabToolbarRow");
        QVERIFY(tabs && find(tabs, "favoritesSongFilter") && find(tabs, "favoritesLocate"));
        QCOMPARE(find(lookup("songDetailHeader"), "favoritesClassification"), trigger);
        QTRY_VERIFY(trigger->mapToItem(tabs, {0, trigger->height()}).y() <= 0);
        QTest::qWait(120);
        QVERIFY(!lookup("favoriteClassificationRows"));
        if (!live) {
            auto *songs = lookup("discoverySongs");
            auto *header = lookup("songDetailHeader");
            auto *sort = lookup("favoritesSongSort");
            QVERIFY(header && songs && sort && sort->isVisible());
            QTRY_VERIFY(sort->x() >= trigger->x() + trigger->width());
            const auto label = [](QQuickItem *button) {
                return button->property("contentItem")
                    .value<QQuickItem *>()
                    ->property("text")
                    .toString();
            };
            QCOMPARE(label(sort), QStringLiteral("排序"));
            QCOMPARE(label(trigger), QStringLiteral("智能分类"));
            QCOMPARE(sort->width(), lookup("catalogBatch")->width());
            capture("favorites-actions-expanded");
            auto *sortBg = sort->property("background").value<QQuickItem *>();
            auto *filterBg = trigger->property("background").value<QQuickItem *>();
            QVERIFY(sortBg && filterBg && sortBg->isVisible() && filterBg->isVisible());
            theme.setMode(ThemeStore::Dark);
            QTest::mouseMove(window, {12, 12});
            const auto top = -songs->property("topMargin").toReal();
            songs->setProperty("contentY", top + 200);
            QTRY_COMPARE(header->property("progress").toReal(), 1.);
            QTRY_VERIFY(!sortBg->isVisible() && !filterBg->isVisible());
            QTRY_VERIFY(sort->x() >= trigger->x() + trigger->width());
            QVERIFY(label(sort).isEmpty() && label(trigger).isEmpty());
            capture("favorites-actions-pinned");
            for (auto *button : {sort, trigger}) {
                QVERIFY(button->isVisible() && button->isEnabled());
                QTest::mouseMove(window,
                                 button->mapToScene(button->boundingRect().center()).toPoint());
                QTRY_COMPARE(sortBg->isVisible(), button == sort);
                QTRY_COMPARE(filterBg->isVisible(), button == trigger);
            }
            capture("favorites-actions-hover");
            QTest::mouseMove(window, {12, 12});
            QTRY_VERIFY(!sortBg->isVisible() && !filterBg->isVisible());
            songs->setProperty("contentY", top);
            QTRY_COMPARE(header->property("progress").toReal(), 0.);
            QTRY_VERIFY(sortBg->isVisible() && filterBg->isVisible());
        }
        for (int pass = 0; pass < 3; ++pass) {
            if (pass == 1) {
                if (!live) {
                    FavoritesServiceTestAccess::extendClassificationRows(*categories);
                    QTRY_VERIFY(!categories->organizing());
                    QCOMPARE(categories->rows().size(), 13);
                }
                theme.setMode(ThemeStore::Dark);
                for (int i = 0; i < 5; ++i)
                    shell.zoomIn();
                QCOMPARE(shell.uiScale(), 1.25);
                window->resize(890, 720);
            } else if (pass == 0)
                theme.setMode(ThemeStore::Light);
            QTest::qWait(80);
            click(trigger);
            QPointer<QQuickItem> list;
            QTRY_VERIFY((list = lookup("favoriteClassificationRows")));
            if (pass == 0) {
                QTRY_VERIFY(lookup("favoriteAllSongs"));
                QVERIFY(lookup("favoriteAllSongs")->isEnabled());
                QVERIFY(lookup("favoriteAllSongs")->property("accent").toBool());
                QCOMPARE(lookup("favoriteCurrentClassification")->property("text").toString(),
                         QString("%1 首").arg(total));
                if (!live) {
                    QTRY_VERIFY(lookup("favoriteClassificationLoading"));
                    QTRY_VERIFY(lookup("favoriteClassificationProgress"));
                    QCOMPARE(lookup("favoriteClassificationProgress")->property("text").toString(),
                             "正在整理…");
                    QVERIFY(categories->organizing());
                    QVERIFY(list->isEnabled());
                    QTRY_VERIFY(lookup("favoriteClassificationCard-14:42:歌手甲"));
                    auto *serverCard = lookup("favoriteClassificationCard-14:42:歌手甲");
                    QVERIFY(serverCard->isEnabled());
                    QVERIFY(!lookup("favoriteClassificationCard-19:"));
                    QTRY_VERIFY(serverCard->width() > 0 && serverCard->height() > 0);
                    capture("smart-loading");
                    QSignalBlocker transport(&api);
                    click(serverCard);
                    const auto ticket =
                        FavoritesServiceTestAccess::classificationTicket(*categories);
                    QVERIFY(ticket);
                    api.cancel(ticket);
                    QVERIFY(categories->organizing());
                    QCOMPARE(categories->pendingKey(), "14:42:歌手甲");
                    transport.unblock();
                    emit api.failed(ticket, 1, R"({"kind":"business","message":"rejected"})");
                    QVERIFY(categories->error().isEmpty());
                    QVERIFY(serverCard->property("failed").toBool());
                    QVERIFY(serverCard->isEnabled());
                    click(lookup("favoriteAllSongs"));
                    QTRY_VERIFY(!list);
                    QVERIFY(categories->organizing());
                    QVERIFY(categories->selectedKey().isEmpty());
                    gate->release();
                    QTRY_VERIFY(!categories->organizing());
                    QCOMPARE(categories->rows().size(), 5);
                    click(trigger);
                    QTRY_VERIFY((list = lookup("favoriteClassificationRows")));
                    QVERIFY(!categories->organizing());
                } else {
                    QTRY_VERIFY_WITH_TIMEOUT(
                        !categories->rows().isEmpty() || !categories->organizing(), 30000);
                    QVERIFY(!categories->rows().isEmpty());
                    const auto key = categories->rows()
                                         .first()
                                         .toMap()["cards"]
                                         .toList()
                                         .first()
                                         .toMap()["key"]
                                         .toString();
                    QTRY_VERIFY(lookup("favoriteClassificationCard-" + key));
                    capture("smart-loading");
                    if (categories->organizing()) {
                        auto *card = lookup("favoriteClassificationCard-" + key);
                        QVERIFY(card && card->isEnabled());
                        const auto processed = categories->processedCount();
                        click(card);
                        QTRY_COMPARE_WITH_TIMEOUT(categories->selectedKey(), key, 30000);
                        QTRY_VERIFY(!list);
                        const auto tracks = readCatalogTracks(favorites.songs());
                        QVERIFY(!tracks.isEmpty());
                        qInfo() << "Smart favorites early selection at" << processed << "matches"
                                << tracks.size();
                        QTRY_VERIFY_WITH_TIMEOUT(!categories->organizing(), 60000);
                        QVERIFY(categories->error().isEmpty());
                        qInfo() << "Smart favorites completed with popup closed"
                                << categories->processedCount();
                        click(trigger);
                        QTRY_VERIFY((list = lookup("favoriteClassificationRows")));
                    }
                }
            }
            QTRY_VERIFY_WITH_TIMEOUT(!categories->loading(), 60000);
            QVERIFY2(categories->error().isEmpty(), qPrintable(categories->error()));
            QTRY_VERIFY(!lookup("favoriteClassificationLoading"));
            QVERIFY(!categories->rows().isEmpty());
            QTRY_VERIFY(list->height() > 0);
            auto *owner =
                lookup("favoritesPage")->findChild<QObject *>("favoritesClassificationOwner");
            QVERIFY(owner);
            QPointer<QObject> popup = owner->property("item").value<QObject *>();
            QVERIFY(popup);
            if (pass > 0) {
                auto *all = lookup("favoriteAllSongs");
                QVERIFY(all);
                QVERIFY(lookup("favoriteCurrentClassification"));
                QCOMPARE(lookup("favoriteCurrentClassification")->property("text").toString(),
                         categories->selectedName());
                QTRY_VERIFY(all->mapToScene({}).y() >= list->mapToScene({0, list->height()}).y());
            }
            if (pass == 0) {
                if (live) {
                    QTRY_VERIFY_WITH_TIMEOUT(
                        lookup("classificationCover") &&
                            lookup("classificationCover")->property("hasArtwork").toBool(),
                        12000);
                    QTest::qWait(500);
                }
                capture("smart-light");
                if (!live) {
                    QCOMPARE(categories->rows().size(), 5);
                    QVERIFY(!lookup("favoriteClassificationCard-15:42:歌手甲"));
                    QTRY_VERIFY(lookup("favoriteClassificationCard-13:1"));
                    QTRY_VERIFY(lookup("favoriteClassificationCard-21:"));
                }
                QString key;
                for (const auto &row : categories->rows()) {
                    for (const auto &tile : row.toMap()["cards"].toList()) {
                        const auto candidate = tile.toMap()["key"].toString();
                        if (candidate.startsWith("19:") || (live && candidate.startsWith("13:"))) {
                            key = candidate;
                            break;
                        }
                    }
                    if (!key.isEmpty())
                        break;
                }
                QVERIFY(!key.isEmpty());
                auto *tile = lookup("favoriteClassificationCard-" + key);
                if (tile &&
                    tile->mapToItem(list, tile->boundingRect().center()).y() < list->height())
                    click(tile);
                else
                    categories->choose(key);
                QTRY_COMPARE(categories->selectedKey(), key);
                const auto matches = readCatalogTracks(favorites.songs());
                QVERIFY(!matches.isEmpty());
                if (!live) {
                    QCOMPARE(matches.size(), 2);
                    QCOMPARE(matches.first().id, "1");
                    QCOMPARE(matches.last().id, "3");
                    favorites.songs()->selectAll(true);
                    QCOMPARE(readCatalogTracks(favorites.songs(), true).size(), 2);
                    favorites.songs()->clearSelection();
                    favorites.songs()->setSort(1, 2);
                    QTRY_VERIFY(!favorites.songs()->querying());
                    QCOMPARE(readCatalogTracks(favorites.songs()).first().id, "3");
                    favorites.songs()->clearSort();
                    QCOMPARE(matches.first().catalogMetadata["opaque"].toString(), "preserved");
                    favorites.songs()->setQuery("Song 3");
                    QTRY_COMPARE(favorites.songs()->count(), 1);
                    QCOMPARE(readCatalogTracks(favorites.songs()).first().id, "3");
                    favorites.songs()->setQuery({});
                    QTRY_COMPARE(favorites.songs()->count(), 2);
                }
                qInfo() << "Smart favorites total" << total << "local matches" << matches.size()
                        << "rows" << categories->rows().size();
            } else if (pass == 1) {
                capture("smart-dark-125");
                if (live) {
                    const auto key = categories->rows()
                                         .first()
                                         .toMap()["cards"]
                                         .toList()
                                         .first()
                                         .toMap()["key"]
                                         .toString();
                    categories->choose(key);
                    QTRY_VERIFY_WITH_TIMEOUT(!categories->loading(), 30000);
                    QVERIFY2(categories->error().isEmpty(), qPrintable(categories->error()));
                    QCOMPARE(categories->selectedKey(), key);
                    const auto tracks = readCatalogTracks(favorites.songs());
                    QVERIFY(!tracks.isEmpty());
                    qInfo() << "Smart favorites server matches" << tracks.size();
                } else {
                    theme.setMotionEnabled(true);
                    const auto at = list->mapToScene(list->boundingRect().center());
                    const auto scroll = [&] {
                        QWheelEvent wheel(at, window->mapToGlobal(at), {}, {0, -120}, Qt::NoButton,
                                          Qt::NoModifier, Qt::NoScrollPhase, false);
                        QCoreApplication::sendEvent(window, &wheel);
                    };
                    for (int i = 0; i < 9; ++i)
                        scroll();
                    QTest::qWait(250);
                    const auto top = [&] { return list->property("contentY").toReal(); };
                    const auto y = top();
                    QVERIFY(y > 0);
                    QTest::qWait(750);
                    QCOMPARE(top(), y);
                    // Removing song 3 hides the first group. Its reappearance
                    // on rollback must also leave the same card under the pointer.
                    auto *anchor = lookup("favoriteClassificationCard-2::Mix 10");
                    QVERIFY(anchor);
                    const auto position = anchor->mapToItem(list, QPointF{}).y();
                    auto *source = library.favoriteSongs();
                    const QJsonObject song{{"id", "3"}, {"hash", QString(31, '0') + "3"}};
                    source->beginPending(FavoriteSongIndex::identity(song), song, false);
                    QTRY_VERIFY(!categories->organizing());
                    QTest::qWait(250);
                    QCOMPARE(categories->rows().size(), 12);
                    QCOMPARE(lookup("favoriteClassificationCard-2::Mix 10"), anchor);
                    QCOMPARE(anchor->mapToItem(list, QPointF{}).y(), position);
                    source->finishPending();
                    QTRY_VERIFY(!categories->organizing());
                    QTest::qWait(250);
                    QCOMPARE(categories->rows().size(), 13);
                    QCOMPARE(lookup("favoriteClassificationCard-2::Mix 10"), anchor);
                    QCOMPARE(anchor->mapToItem(list, QPointF{}).y(), position);
                    for (int i = 0; i < 12; ++i)
                        scroll();
                    QTest::qWait(250);
                    const auto end = top();
                    QVERIFY(end > y);
                    QVERIFY(list->property("atYEnd").toBool());
                    QTest::qWait(750);
                    QCOMPARE(top(), end);
                    ulong timestamp = 1000;
                    const auto pixelScroll = [&](int pixels, Qt::ScrollPhase phase) {
                        QWheelEvent wheel(at, window->mapToGlobal(at), {0, pixels}, {0, pixels * 2},
                                          Qt::NoButton, Qt::NoModifier, phase, false,
                                          Qt::MouseEventSynthesizedBySystem);
                        wheel.setTimestamp(timestamp += 16);
                        QCoreApplication::sendEvent(window, &wheel);
                    };
                    // macOS ends a two-finger gesture after its last non-zero
                    // delta. Check actual card and thumb coordinates across that
                    // boundary: contentY alone can stay fixed while rows move.
                    const auto positions = [&] {
                        QMap<QString, qreal> result;
                        const auto visit = [&](auto &&self, QQuickItem *item) -> void {
                            if (!item->isVisible())
                                return;
                            const auto name = item->objectName();
                            if (name.startsWith("favoriteClassificationCard-") ||
                                name == "scrollThumb") {
                                const auto y = item->mapToItem(list, QPointF{}).y();
                                if (y < list->height() && y + item->height() > 0)
                                    result.insert(name, y);
                                return;
                            }
                            for (auto *child : item->childItems())
                                self(self, child);
                        };
                        visit(visit, list);
                        return result;
                    };
                    for (int direction : {1, 1, -1, -1}) {
                        QVERIFY(!categories->organizing());
                        const auto before = top();
                        pixelScroll(0, Qt::ScrollBegin);
                        for (int pixels : {4, 9, 16, 30, 38, 38, 28, 24, 17, 13, 8, 6, 1}) {
                            pixelScroll(direction * pixels, Qt::ScrollUpdate);
                            QTest::qWait(10);
                        }
                        for (int pixels : {23, 18, 14, 11, 9, 8, 5, 3, 2, 1}) {
                            pixelScroll(direction * pixels, Qt::ScrollMomentum);
                            QTest::qWait(14);
                        }
                        QTest::qWait(150);
                        const auto stopped = top();
                        QVERIFY((before - stopped) * direction > 0);
                        const auto visible = positions();
                        QVERIFY(visible.contains("scrollThumb"));
                        QVERIFY(visible.size() > 2);
                        timestamp += 150;
                        pixelScroll(0, Qt::ScrollEnd);
                        QTRY_VERIFY(!list->property("moving").toBool());
                        QTest::qWait(80);
                        QCOMPARE(top(), stopped);
                        QCOMPARE(positions(), visible);
                        QTest::qWait(450);
                        QCOMPARE(positions(), visible);
                    }
                    theme.setMotionEnabled(false);
                    QTest::keyClick(window, Qt::Key_Escape);
                }
            } else {
                auto *all = lookup("favoriteAllSongs");
                QVERIFY(all);
                if (!live) {
                    QTest::qWait(80);
                    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 8),
                                                      Q_ARG(int, 1)));
                    const auto serverTile = [&] {
                        return lookup("favoriteClassificationCard-14:42:歌手甲");
                    };
                    QTRY_VERIFY(serverTile() && serverTile()->width() > 0 &&
                                list->boundingRect().contains(serverTile()->mapToItem(
                                    list, serverTile()->boundingRect().center())));
                    QTest::qWait(50);
                    const auto height = list->height();
                    QSignalBlocker transport(&api);
                    click(serverTile());
                    const auto ticket =
                        FavoritesServiceTestAccess::classificationTicket(*categories);
                    QVERIFY(ticket);
                    api.cancel(ticket);
                    QTRY_VERIFY(lookup("favoriteCardSpinner"));
                    QCOMPARE(list->height(), height);
                    QVERIFY(all->isEnabled());
                    capture("smart-card-loading");
                    QVERIFY(categories->loading());
                    click(all);
                    transport.unblock();
                    emit api.succeeded(ticket, R"({"items":[{"id":"1"}],"version":11})");
                } else
                    click(all);
                QTRY_VERIFY(categories->selectedKey().isEmpty());
                QTRY_COMPARE(favorites.songs()->totalCount(), total);
            }
            QTRY_VERIFY(!list && !popup);
            if (pass == 0)
                capture("smart-filtered");
        }
        QCOMPARE(warnings.size(), 0);
        root.reset();
        favorites.shutdown();
        router.shutdown();
        metadata.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteFastAcknowledgementSharesPendingIngestion()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.filePath("session"));
        {
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setAccount(100, "offline-domain-fixture"));
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
            auto *source = library.favoriteSongs();
            source->enableSessionStorage(database);
            QObject callbacks;
            QSemaphore entered, release;
            QVERIFY(database.submit(
                &callbacks,
                [&](QSqlDatabase &, const QString &) {
                    entered.release();
                    release.acquire();
                    return true;
                },
                [](bool) {}));
            const auto unblock = qScopeGuard([&] { release.release(); });
            QTRY_VERIFY(entered.available() > 0);
            const QJsonObject song{{"id", "1"}, {"hash", QString(32, 'a')}, {"title", "Song"}};
            const auto identity = FavoriteSongIndex::identity(song);
            source->beginPending(identity, song, true);
            QCoreApplication::processEvents();
            const auto jobs = database.pendingJobs();
            QVERIFY(jobs >= 2);
            source->add({QJsonObject{{"song", song}, {"file_id", 91}}}, {identity});
            source->finishPending();
            QCoreApplication::processEvents();
            QCOMPARE(database.pendingJobs(), jobs);
            release.release();
            QVERIFY(source->committedContains(identity));
            QCOMPARE(source->fileId(identity), quint64(91));
            QTRY_VERIFY(source->cached());
            QCOMPARE(source->fileId(identity), quint64(91));
            SongCatalogModel model;
            model.enableSessionStorage(database);
            model.replaceCachedRows(source->cachedRows());
            const auto tracks = readCatalogTracks(&model);
            QCOMPARE(tracks.size(), 1);
            QCOMPARE(tracks.first().title, QString("Song"));
            api.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void totalLossRefetchesFavoritePagesPreservingFilterSortAndSelection()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.filePath("session"));
        {
            SettingsStore preferences(directory.filePath("prefs.ini"));
            ThemeStore theme(preferences);
            theme.setMotionEnabled(false);
            ApiClient api(DeviceIdentity::temporary());
            QTcpServer transport;
            QVERIFY(transport.listen(QHostAddress::LocalHost));
            QVERIFY(api.setNetworkTransport(transport.serverPort()));
            QVERIFY(api.setAccount(100, "offline-domain-fixture"));
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api, "我喜欢", 1, 0, 7);
            auto *source = library.favoriteSongs();
            source->enableSessionStorage(database);
            SongCatalogModel model;
            model.enableSessionStorage(database);
            QObject callbacks;
            connect(source, &FavoriteSongIndex::snapshotChanged, &callbacks, [&] {
                if (source->cached())
                    model.replaceCachedRows(source->cachedRows(), true);
                if (source->complete() || !source->errorMessage().isEmpty())
                    model.finishCacheRecovery();
            });
            const auto row = [](int id) {
                return QJsonObject{
                    {"file_id", id + 100},
                    {"sort_index", id},
                    {"song", QJsonObject{{"id", QString::number(id)},
                                         {"hash", QString::number(id).rightJustified(32, '0')},
                                         {"title", QString("Keep %1").arg(id)}}},
                    {"metadata", QJsonObject{{"opaque", QJsonValue::Null}}}};
            };
            QJsonArray all;
            for (int i = 1; i <= 160; ++i)
                all.append(row(i));
            FavoriteSongIndexTestAccess::page(*source, all, all.size());
            QTRY_COMPARE(model.totalCount(), all.size());
            model.setQuery("Keep");
            model.setSort(2, 2);
            QTRY_VERIFY(!model.querying());
            model.selectAll(true);
            const auto selected = model.selectedIds();
            PlaybackService playback(api, preferences, nullptr,
                                     directory.filePath("playback.sqlite"));
            SongCatalogActions actions(model, playback);
            QQmlEngine engine;
            theme.attachToEngine(engine);
            QSignalSpy warnings(&engine, &QQmlEngine::warnings);
            QQmlComponent component(&engine);
            component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
    required property SongCatalogModel songs
    required property SongCatalogActions commands
    visible: true; width: 900; height: 600
    SongCatalogView {
        objectName: "recoveryCatalog"; anchors.fill: parent
        collection: songs; actions: commands
        headerComponent: Component { Item { implicitHeight: 176 } }
    }
})",
                              QUrl("qrc:/cache-recovery-window.qml"));
            QScopedPointer<QObject> root(component.createWithInitialProperties(
                {{"songs", QVariant::fromValue(&model)},
                 {"commands", QVariant::fromValue(&actions)}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *window = qobject_cast<QQuickWindow *>(root.data());
            QVERIFY(window);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            auto *catalog = root->findChild<QObject *>("recoveryCatalog");
            QVERIFY(catalog);
            auto *viewport = catalog->property("pageContainer").value<QObject *>();
            QVERIFY(viewport);
            QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 1800.0)));
            QTRY_VERIFY(viewport->property("scrollTop").toDouble() > 1700);
            const auto position = viewport->property("scrollTop").toDouble();
            QSignalSpy failures(&model, &SongCatalogModel::readFailed);
            QVERIFY(loseSessionCache(database));
            QVERIFY(model.cacheRecovering());
            QVERIFY(source->loading());
            QCOMPARE(source->fileId({"1", {}, 1}), quint64(101));
            QVERIFY(FavoriteSongIndexTestAccess::request(*source));
            QCOMPARE(model.query(), QString("Keep"));
            QCOMPARE(model.sortField(), 2);
            FavoriteSongIndexTestAccess::page(*source, {row(1)}, all.size());
            QTRY_COMPARE(source->received(), quint64(1));
            QVERIFY(source->loading());
            QVERIFY(model.cacheRecovering());
            QJsonArray remaining;
            for (int i = 1; i < all.size(); ++i)
                remaining.append(all[i]);
            FavoriteSongIndexTestAccess::page(*source, remaining, all.size());
            QTRY_VERIFY(source->complete());
            QTRY_VERIFY(!model.cacheRecovering() && !model.querying());
            QCOMPARE(model.count(), all.size());
            QCOMPARE(model.query(), QString("Keep"));
            QCOMPARE(model.sortField(), 2);
            QCOMPARE(model.sortDirection(), 2);
            const auto restoredSelection = model.selectedIds();
            QCOMPARE(QSet<QString>(restoredSelection.begin(), restoredSelection.end()),
                     QSet<QString>(selected.begin(), selected.end()));
            const auto tracks = readCatalogTracks(&model);
            QCOMPARE(tracks.size(), all.size());
            QVERIFY(tracks.first().catalogMetadata.value("opaque").isNull());
            QCOMPARE(failures.size(), 0);
            QTRY_VERIFY(qAbs(viewport->property("scrollTop").toDouble() - position) < 1.0);
            QCOMPARE(warnings.size(), 0);
            api.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void favoriteSharedRecordsKeepJournalAndOpaqueDataWithoutPageCopies()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        {
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setNetworkTransport(1));
            QVERIFY(api.setAccount(100, "offline-domain-fixture"));
            UserPlaylistModel library(api);
            UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
            auto *source = library.favoriteSongs();
            source->enableSessionStorage(database);
            const auto row = [](int id, int sort) {
                const QJsonObject song{{"id", QString::number(id)},
                                       {"hash", QString::number(id, 16).rightJustified(32, '0')},
                                       {"title", QString("Favorite %1").arg(id)},
                                       {"cover_url", QString("https://example.com/%1").arg(id)}};
                const QJsonObject metadata{
                    {"opaque", QJsonValue::Null},
                    {"resources", QJsonArray{QJsonObject{{"quality", "flac"}}}}};
                return QJsonObject{{"file_id", 90 + id},
                                   {"sort_index", sort},
                                   {"collected_at_seconds", 1700000000 + id},
                                   {"song", song},
                                   {"metadata", metadata}};
            };
            FavoriteSongIndexTestAccess::page(*source, {row(1, 2), row(2, 1)}, 2);
            QTRY_VERIFY(source->complete());
            QVERIFY(source->cached());
            QVERIFY(!source->rows().first().toObject().value("song").toObject().contains("title"));
            QList<QJsonObject> slice;
            QObject wall;
            source->requestSongs(1, 1, &wall, [&](const auto &songs, const QString &error) {
                QVERIFY(error.isEmpty());
                slice = songs;
            });
            QTRY_COMPARE(slice.size(), 1);
            QCOMPARE(slice.first().value("id"),
                     source->rows().at(1).toObject().value("song").toObject().value("id"));
            QVERIFY(!slice.first().value("title").toString().isEmpty());
            QCOMPARE(slice.first().value("metadata").toObject().value("resources").toArray().size(),
                     1);
            const auto fmFacts = source->fmProfileTracks();
            QVERIFY(fmFacts.has_value());
            QCOMPARE(fmFacts->size(), 2);
            QCOMPARE(fmFacts->first().toObject().value("collected_at_seconds").toInteger(),
                     qint64(1700000002));
            QVERIFY(!fmFacts->first().toObject().contains("cache_record"));
            QCOMPARE(source->fileId({"2", {}, 2}), quint64(92));
            SongCatalogModel page;
            page.enableSessionStorage(database);
            page.replaceCachedRows(source->cachedRows());
            auto tracks = readCatalogTracks(&page);
            QCOMPARE(tracks.size(), 2);
            QCOMPARE(tracks.first().id, QString("2"));
            QVERIFY(tracks.first().catalogMetadata.value("opaque").isNull());
            std::optional<QString> cover;
            source->requestCover(this, [&](QString value) { cover = value; });
            QTRY_VERIFY(cover.has_value());
            QCOMPARE(*cover, QString("https://example.com/2"));
            source->add({row(3, 0)});
            QTRY_VERIFY(source->contains({"3", {}, 3}));
            FavoriteSongIndexTestAccess::start(*source);
            FavoriteSongIndexTestAccess::page(*source, {row(1, 2), row(2, 1)}, 2);
            QTRY_VERIFY(source->complete());
            QVERIFY(source->contains({"3", {}, 3}));
            page.replaceCachedRows(source->cachedRows());
            QCOMPARE(readCatalogTracks(&page).size(), 3);
            api.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void cloudSharedPageAndPlaybackReadOneDataset()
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
            RouteController router;
            CloudService service(api, playback, metadata, router, false);
            service.registerRoutes(router);
            QVERIFY(router.navigate("cloud"));
            auto *source = playback.cloudSources();
            const QJsonObject row{
                {"file_id", 91},
                {"audio_id", 71},
                {"hash_std", QString(32, 'b')},
                {"source_file_name", "Original.flac"},
                {"added_at_seconds", 100},
                {"sort_index", 1},
                {"song",
                 QJsonObject{{"id", "1"}, {"hash", QString(32, 'a')}, {"title", "Cloud song"}}},
                {"metadata",
                 QJsonObject{{"opaque", QJsonValue::Null}, {"resources", QJsonArray{1, 2}}}}};
            CloudAudioIndexTestAccess::page(
                *source, {{"page", QJsonObject{{"items", QJsonArray{row}}, {"total", 1}}},
                          {"counters", QJsonObject{{"used_size", 123}, {"max_size", 456}}}});
            QTRY_VERIFY(source->complete());
            QCOMPARE(service.songs()->totalCount(), 1);
            QVERIFY(CloudServiceTestAccess::file(service, 91).isEmpty());
            QVERIFY(service.canRemoveSong("1"));
            QCOMPARE(service.storageUsedBytes(), qint64(123));
            const auto tracks = readCatalogTracks(service.songs());
            QCOMPARE(tracks.size(), 1);
            QVERIFY(tracks.first().catalogMetadata.value("opaque").isNull());
            QCOMPARE(tracks.first()
                         .catalogMetadata.value("cloud_source")
                         .toObject()
                         .value("file_id")
                         .toInt(),
                     91);
            PlaybackTrack lookup;
            lookup.id = "1";
            lookup.songId = 1;
            lookup.hash = QString(32, 'c');
            QVERIFY(source->source(lookup).isEmpty());
            QVERIFY(source->loading());
            QTRY_VERIFY(!source->source(lookup).isEmpty());
            QCOMPARE(source->source(lookup).value("name").toString(), QString("Original.flac"));
            CloudServiceTestAccess::beginSharedRefresh(service);
            QCOMPARE(service.songs()->totalCount(), 1);
            QCOMPARE(service.storageUsedBytes(), qint64(123));
            CloudAudioIndexTestAccess::page(
                *source, {{"page", QJsonObject{{"items", QJsonArray{}}, {"total", 0}}}});
            QTRY_VERIFY(source->complete());
            QCOMPARE(service.songs()->totalCount(), 0);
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
    void cloudReplayAfterDeleteRejectsStaleFiles_data()
    {
        QTest::addColumn<bool>("stored");
        QTest::newRow("memory") << false;
        QTest::newRow("session-sqlite") << true;
    }
    void cloudReplayAfterDeleteRejectsStaleFiles()
    {
        QFETCH(bool, stored);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        SongMetadataService metadata(api);
        if (stored)
            metadata.enableSqlIndex(database);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        playback.attachMetadata(metadata);
        RouteController router;
        CloudService cloud(api, playback, metadata, router, false);
        cloud.registerRoutes(router);
        QVERIFY(router.navigate("cloud"));
        QJsonArray files;
        for (int id : {1, 2, 3})
            files.append(
                QJsonObject{{"file_id", id * 100},
                            {"sort_index", id},
                            {"song", QJsonObject{{"id", QString::number(id)},
                                                 {"title", QString::number(id)},
                                                 {"hash", QString(32, QChar('a' + id))}}}});
        const auto load = [&](int revision) {
            const QJsonObject page{{"items", files}, {"page", 1}, {"total", files.size()}};
            QJsonObject counters{{"list_count", files.size()}};
            if (revision)
                counters.insert("list_ver", revision);
            if (stored) {
                CloudServiceTestAccess::beginSharedRefresh(cloud);
                auto *source = playback.cloudSources();
                CloudAudioIndexTestAccess::page(*source, {{"page", page}, {"counters", counters}});
                QTRY_VERIFY(source->complete());
            } else {
                CloudServiceTestAccess::acceptPage(cloud, page, counters);
            }
        };
        const auto replay = [&] {
            const auto sequence = playback.clock().value("trackSeq");
            cloud.actions()->play();
            QTRY_VERIFY(playback.clock().value("trackSeq") != sequence);
            QCOMPARE(playback.sourceKey(), "queue:cloud");
        };
        load(9);
        replay();
        QCOMPARE(playback.queue()->rowCount(), 3);
        QVERIFY(cloud.removeSongs({"2"}));
        if (stored)
            CloudServiceTestAccess::beginSharedRefresh(cloud);
        CloudServiceTestAccess::acceptDelete(cloud, {{"list_count", 2}, {"list_ver", 10}});
        QCOMPARE(cloud.songs()->totalCount(), 2);
        QCOMPARE(cloud.totalCount(), quint64(2));
        QCOMPARE(playback.queue()->rowCount(), 3);
        for (int revision : {9, 10, 0, 10}) {
            load(revision);
            replay();
            QCOMPARE(playback.queue()->rowCount(), 2);
            QCOMPARE(playback.queue()->at(0)->id, "1");
            QCOMPARE(playback.queue()->at(1)->id, "3");
            QVERIFY(!cloud.canRemoveSong("2"));
            QCOMPARE(cloud.totalCount(), quint64(2));
        }
        auto otherUpload = files[1].toObject();
        otherUpload["file_id"] = 201;
        files.append(otherUpload);
        load(10);
        const auto tracks = readCatalogTracks(cloud.songs());
        QCOMPARE(tracks.size(), 3);
        QCOMPARE(tracks[1].catalogMetadata["cloud_source"].toObject()["file_id"].toInt(), 201);
        files.removeLast();
        load(11);
        replay();
        QCOMPARE(playback.queue()->rowCount(), 3);
        QVERIFY(cloud.canRemoveSong("2"));
        cloud.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void loadErrorWrapsAndSharesRetryAction()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &items) {
            for (const auto &item : items)
                warnings.append(item.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: window
 width: 560; height: 220; visible: true; color: Theme.main
 property int retries: 0
 EchoLoadError {
  objectName: "loadFailure"
  anchors.centerIn: parent
  width: parent.width
  message: "网络请求失败，请检查网络连接后重试。已经加载的歌曲仍可继续浏览。"
  onRetryRequested: window.retries++
 }
})",
                          QUrl("qrc:/load-error-style.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        auto *failure = root->findChild<QQuickItem *>("loadFailure");
        auto *button = root->findChild<QQuickItem *>("loadErrorRetry");
        auto *message = root->findChild<QQuickItem *>("loadErrorMessage");
        QVERIFY(failure && button && message);
        auto *copy = root->findChild<QQuickItem *>("loadErrorCopy");
        QVERIFY(copy && copy->isVisible());
        QVERIFY(
            copy->property("details").toString().endsWith(message->property("text").toString()));
        const auto artifacts = qEnvironmentVariable("ECHO_CACHE_STYLE_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (int width : {260, 560}) {
                window->resize(width, 220);
                QTRY_COMPARE(failure->width(), qreal(width));
                QTRY_VERIFY(message->height() > 0);
                QCOMPARE(button->property("text").toString(), QString("重试"));
                QCOMPARE(button->height(), qreal(36));
                QVERIFY(copy->x() + copy->width() <= button->x());
                const auto point = button->mapToItem(failure, QPointF());
                QVERIFY(point.x() >= 0 && point.x() + button->width() <= failure->width());
                QVERIFY(!message->property("truncated").toBool());
                if (width == 260)
                    QTRY_VERIFY(message->property("lineCount").toInt() > 1);
                if (!artifacts.isEmpty()) {
                    QTest::qWait(100);
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/error-%1-%2.png").arg(int(mode)).arg(width)));
                }
            }
        }
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(root->property("retries").toInt(), 1);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
    void catalogEmptyStateSeparatesSourceFilterAndPendingPages()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongCatalogModel songs;
        SongCatalogActions actions(songs, playback);
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        songs.setQuery("target");
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Music
Window {
 id: host; visible: true; width: 900; height: 600
 required property SongCatalogModel songs
 required property SongCatalogActions actions
 property bool busy: false
 property bool more: false
 property string error: ""
 property int requests: 0
 EchoPageScrollContainer {
  id: page; anchors.fill: parent; scrollView: body.listView
  CatalogSongList {
   id: body; objectName: "emptyCatalog"; anchors.fill: parent
   collection: host.songs; actions: host.actions; pageContainer: page
   loadingMore: host.busy; hasMore: host.more; errorMessage: host.error
   emptyComponent: Component { Item { objectName: "customEmpty"; implicitHeight: 200 } }
   onLoadMoreRequested: { host.requests++; host.busy = true; }
  }
 }
})",
                          QUrl("qrc:/catalog-empty-states.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"songs", QVariant::fromValue(&songs)}, {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto visual = [&](const QString &name) {
            return root->findChild<QQuickItem *>(name);
        };
        QTRY_VERIFY(visual("customEmpty")); // A query cannot turn an empty source into no matches.
        songs.replaceSongs({QJsonObject{{"id", "1"}, {"title", "Other"}}});
        QTRY_VERIFY(visual("songCatalogEmptyText") && visual("songCatalogEmptyText")->isVisible());
        QCOMPARE(visual("songCatalogEmptyText")->property("text").toString(),
                 QString("未找到匹配歌曲"));
        QTRY_VERIFY(
            !visual("customEmpty")); // Page upload/purchase prompts never replace filter feedback.
        root->setProperty("more", true);
        QTRY_COMPARE(root->property("requests").toInt(), 1);
        QVERIFY(!visual("songCatalogEmptyText")->isVisible());
        QVERIFY(visual("catalogMoreSpinner")->isVisible());
        root->setProperty("error", "Continuation failed");
        root->setProperty("busy", false);
        QTRY_VERIFY(visual("loadErrorRetry"));
        QVERIFY(!visual("songCatalogEmptyText")->isVisible());
        QTest::qWait(30);
        QCOMPARE(root->property("requests").toInt(), 1);
        root->setProperty("more", false);
        root->setProperty("error", "");
        songs.appendSongs({QJsonObject{{"id", "2"}, {"title", "Target"}}});
        QTRY_COMPARE(songs.count(), 1);
        QVERIFY(!visual("songCatalogEmptyText")->isVisible());
        QCOMPARE(warnings.count(), 0);
    }
    void songListPrefetchesShortPagesAndBeforeTheEndWithoutMovingTheAnchor()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongCatalogModel model;
        SongCatalogActions actions(model, playback);
        model.setMetadataActive(false);
        const auto rows = [](int first, int count) {
            QJsonArray values;
            for (int i = first; i < first + count; ++i)
                values.append(
                    QJsonObject{{"id", QString::number(i)}, {"title", QString("Song %1").arg(i)}});
            return values;
        };
        model.replaceSongs(rows(0, 3));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Music
Window {
 id: window
 required property SongCatalogModel collection
 required property SongCatalogActions actions
 property bool busy: false
 property string failure: ""
 property int requests: 0
 width: 900; height: 600; visible: true
 EchoPageScrollContainer {
  id: page
  anchors.fill: parent
  scrollView: body.listView
  CatalogSongList {
   id: body
   anchors.fill: parent
   collection: window.collection
   actions: window.actions
   pageContainer: page
   hasMore: true
   loadingMore: window.busy
   errorMessage: window.failure
   onLoadMoreRequested: { window.requests++; window.busy = true; }
   onRetryRequested: window.failure = ""
  }
 }
})",
                          QUrl("qrc:/catalog-preload.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"collection", QVariant::fromValue(&model)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *list = root->findChild<QQuickItem *>("discoverySongs");
        QVERIFY(list);
        QTRY_COMPARE(root->property("requests").toInt(), 1);
        model.replaceSongs(rows(0, 100));
        root->setProperty("busy", false);
        QTRY_VERIFY(list->property("contentHeight").toReal() > list->height() * 3);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("requests").toInt(), 1);
        list->setProperty("contentY",
                          list->property("contentHeight").toReal() - list->height() * 1.5);
        QVERIFY(!list->property("atYEnd").toBool());
        QTRY_COMPARE(root->property("requests").toInt(), 2);
        const auto anchor = list->property("contentY").toReal();
        model.appendSongs(rows(100, 50));
        root->setProperty("busy", false);
        QCoreApplication::processEvents();
        QCOMPARE(list->property("contentY").toReal(), anchor);
        QCOMPARE(root->property("requests").toInt(), 2);
        root->setProperty("failure", "failed page");
        list->setProperty("contentY", list->property("contentHeight").toReal() - list->height());
        QCoreApplication::processEvents();
        QCOMPARE(root->property("requests").toInt(), 2);
        QObject *retry = nullptr;
        QTRY_VERIFY((retry = root->findChild<QObject *>("loadErrorRetry")));
        QCOMPARE(retry->property("text").toString(), QString("重试"));
        QVERIFY(QMetaObject::invokeMethod(retry, "clicked"));
        QTRY_COMPARE(root->property("requests").toInt(), 3);
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void collectionSnapshotsPreserveUnchangedRows()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel model(api);
        QAbstractItemModelTester check(&model,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto row = [](int id, const QString &kind = "owned") {
            return QJsonObject{{"cloud_list_id", id},
                               {"global_id", QString::number(id)},
                               {"kind", kind},
                               {"creator_id", 100},
                               {"source_code", 1},
                               {"revision", 1},
                               {"title", QString("Playlist %1").arg(id)}};
        };
        const auto apply = [&](int revision, const QJsonArray &rows) {
            model.applyLibrarySnapshot(
                {{"user_id", 100},
                 {"total_revision", revision},
                 {"page", QJsonObject{{"items", rows}, {"total", rows.size()}}}},
                api.sessionRevision());
        };
        apply(1, {row(7), row(8)});
        SidebarPlaylistModel sidebar(model);
        const QPersistentModelIndex retained(model.index(1));
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removes(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        apply(2, {row(9, "collected"), row(7), row(8)});
        QCOMPARE(inserts.size(), 1);
        QCOMPARE(retained.row(), 2);
        QCOMPARE(retained.data(UserPlaylistModel::CloudListIdRole).toInt(), 8);
        QVERIFY(changes.isEmpty());
        apply(3, {row(7), row(8)});
        QCOMPARE(removes.size(), 1);
        QCOMPARE(retained.row(), 1);
        auto renamed = row(7);
        renamed["title"] = "Renamed";
        apply(4, {row(8), renamed});
        QCOMPARE(retained.row(), 0);
        QCOMPARE(changes.size(), 1);
        QVERIFY(changes.first()[2].value<QList<int>>().contains(UserPlaylistModel::TitleRole));
        QVERIFY(resets.isEmpty());
        auto sortedA = renamed;
        auto sortedB = row(8);
        sortedA["sort_index"] = 10;
        sortedB["sort_index"] = 20;
        apply(5, {sortedB, sortedA});
        QCOMPARE(sidebar.index(0, 0).data(UserPlaylistModel::CloudListIdRole).toInt(), 7);
        sortedB["sort_index"] = 0;
        apply(6, {sortedB, sortedA});
        QCOMPARE(sidebar.index(0, 0).data(UserPlaylistModel::CloudListIdRole).toInt(), 8);
        QVERIFY(!model.canFetchMore({}));
        apply(3, {}); // A delayed older directory cannot erase current rows.
        QCOMPARE(model.rowCount(), 2);
        const auto oldSession = api.sessionRevision();
        QVERIFY(api.setAccount(200, "new-domain-fixture"));
        model.applyLibrarySnapshot({{"user_id", 100},
                                    {"total_revision", 99},
                                    {"page", QJsonObject{{"items", QJsonArray{row(7)}}}}},
                                   oldSession);
        QCOMPARE(model.rowCount(), 0);
        connect(&model, &QAbstractItemModel::rowsInserted, &api, [&] { api.setAccount(0, {}); });
        model.applyLibrarySnapshot({{"user_id", 200},
                                    {"total_revision", 1},
                                    {"page", QJsonObject{{"items", QJsonArray{row(17)}}}}},
                                   api.sessionRevision());
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.state(), UserPlaylistModel::State::SignedOut);
        api.shutdown();
    }

    void canonicalSongAndCardSnapshotsKeepPersistentIdentity()
    {
        SongCatalogModel model;
        QAbstractItemModelTester check(&model,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto song = [](int id) {
            return QJsonObject{{"id", QString::number(id)},
                               {"title", QString("Song %1").arg(id)},
                               {"hash", QString(32, QChar('a'))}};
        };
        QJsonArray songs;
        for (int i = 1; i <= 500; ++i)
            songs.append(song(i));
        model.replaceSongs(songs);
        model.toggleSelected("250");
        const QPersistentModelIndex retained(model.index(249));
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        songs.prepend(song(501));
        model.replaceSongs(songs, true);
        QCOMPARE(retained.row(), 250);
        QCOMPARE(retained.data(SongCatalogModel::ResourceId).toString(), "250");
        QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
        QVERIFY(changes.isEmpty());
        songs.removeAt(1);
        auto renamed = song(2);
        renamed["title"] = "Changed title";
        songs[1] = renamed;
        model.replaceSongs(songs, true);
        QCOMPARE(retained.row(), 249);
        QCOMPARE(model.selectedCount(), 1);
        QCOMPARE(changes.size(), 1);
        model.replaceSongs(songs, true);
        QCOMPARE(changes.size(), 1);
        QJsonArray reversed;
        for (int i = songs.size() - 1; i >= 0; --i)
            reversed.append(songs.at(i));
        songs = reversed;
        model.replaceSongs(songs, true);
        QCOMPARE(retained.data(SongCatalogModel::ResourceId).toString(), "250");
        QVERIFY(resets.isEmpty());
        SongCatalogModel cards;
        QAbstractItemModelTester cardCheck(&cards,
                                           QAbstractItemModelTester::FailureReportingMode::QtTest);
        cards.replaceCards({song(1), song(2)});
        const QPersistentModelIndex card(cards.index(1));
        QSignalSpy cardResets(&cards, &QAbstractItemModel::modelReset);
        QSignalSpy cardChanges(&cards, &QAbstractItemModel::dataChanged);
        cards.replaceCards({song(1), song(2)});
        cards.replaceCards({song(3), song(1), song(2)});
        QCOMPARE(card.row(), 2);
        QVERIFY(cardResets.isEmpty());
        QVERIFY(cardChanges.isEmpty());
    }

    void favoritesUsesCanonicalSongArtworkAndThemedFallback()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::cover(library, {});
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.registerRoutes(router);
        QTcpServer images;
        QVERIFY(images.listen(QHostAddress::LocalHost));
        const QColor photoColor("#d34267");
        QImage photo(64, 64, QImage::Format_RGB32);
        photo.fill(photoColor);
        QByteArray png;
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(photo.save(&buffer, "PNG"));
        connect(&images, &QTcpServer::newConnection, this, [&] {
            while (auto *socket = images.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket, png] {
                    auto request = socket->property("imageRequest").toByteArray();
                    request += socket->readAll();
                    socket->setProperty("imageRequest", request);
                    if (!request.contains("\r\n\r\n"))
                        return;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                                  QByteArray::number(png.size()) + "\r\nConnection: close\r\n\r\n" +
                                  png);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        const auto imageUrl = [&](const QString &name) {
            return QString("http://127.0.0.1:%1/%2.png").arg(images.serverPort()).arg(name);
        };
        const auto cached = imageUrl("cached");
        const auto first = imageUrl("first-song");
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &values) {
            for (const auto &value : values)
                warnings.append(value.toString());
        });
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
    width: 1000; height: 800; visible: true
    color: Theme.main
    RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
})",
                          QUrl("qrc:/favorite-cover-production.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto find = [&](auto &&self, QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *found = self(self, child, name))
                    return found;
            return nullptr;
        };
        QVERIFY(router.navigate("favorites"));
        QQuickItem *cover = nullptr;
        QTRY_VERIFY((cover = find(find, window->contentItem(), "themedDetailCover")));
        const auto source = [&] { return cover->property("source").toUrl().toString(); };
        // The offscreen software backend decodes images but does not draw the
        // shared MultiEffect mask. Validate its pixels on the native backend.
        const bool pixelChecks = QGuiApplication::platformName() != "offscreen";
        const auto paintedPhoto = [&] {
            const auto frame = window->grabWindow();
            if (frame.isNull())
                return false;
            const qreal ratio = qreal(frame.width()) / window->width();
            const auto center = cover->mapToScene(cover->boundingRect().center()) * ratio;
            if (!frame.rect().contains(center.toPoint()))
                return false;
            const auto pixel = frame.pixelColor(center.toPoint());
            return qAbs(pixel.red() - photoColor.red()) + qAbs(pixel.green() - photoColor.green()) +
                       qAbs(pixel.blue() - photoColor.blue()) <
                   6;
        };
        QVERIFY(favorites.coverUrl().isEmpty());
        QTRY_VERIFY(source().startsWith("data:image/svg+xml"));
        QSignalSpy directoryChanges(&library, &UserPlaylistModel::changed);
        QSignalSpy favoriteChanges(&favorites, &FavoritesService::changed);
        library.publishAutoCover({7}, 1, cached, api.sessionRevision());
        QVERIFY(directoryChanges.isEmpty()); // Cache restoration only emits coverChanged.
        QVERIFY(!favoriteChanges.isEmpty());
        QCOMPARE(favorites.coverUrl(), cached);
        QTRY_COMPARE(source(), cached);
        QTRY_COMPARE(cover->property("status").toInt(), 1); // Image.Ready.
        QTRY_VERIFY(!pixelChecks || paintedPhoto());
        const auto entry = [](int id, int sort, const QString &cover) {
            return QJsonObject{
                {"file_id", 1000 + id},
                {"sort_index", sort},
                {"song", QJsonObject{{"id", QString::number(id)},
                                     {"title", QString("Song %1").arg(id)},
                                     {"hash", QString("%1").arg(id, 32, 16, QLatin1Char('0'))},
                                     {"cover_url", cover}}}};
        };
        FavoritesServiceTestAccess::prepareLiked(favorites);
        FavoritesServiceTestAccess::acceptSongs(
            favorites, {entry(4, 3, imageUrl("later-song")), entry(3, 2, imageUrl("middle-song"))},
            80);
        QCOMPARE(favorites.coverUrl(), cached); // Partial pages keep the previous cover.
        FavoritesServiceTestAccess::acceptSongs(favorites, {entry(2, 1, {})}, 80);
        QCOMPARE(favorites.coverUrl(), cached);
        QJsonArray last{entry(1, 0, first)};
        for (int id = 5; id <= 80; ++id)
            last.append(entry(id, id - 1, {}));
        FavoritesServiceTestAccess::acceptSongs(favorites, last, 80);
        QCOMPARE(favorites.coverUrl(), first); // Global sort, not first arrival.
        QTRY_COMPARE(source(), first);
        QTRY_COMPARE(cover->property("status").toInt(), 1);
        QTRY_VERIFY(!pixelChecks || paintedPhoto());
        const auto captures = qEnvironmentVariable("ECHO_FAVORITE_COVER_CAPTURES");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            QVERIFY(window->grabWindow().save(captures + "/favorite-cover-expanded.png"));
        }
        auto *header = find(find, window->contentItem(), "songDetailHeader");
        auto *list = find(find, window->contentItem(), "discoverySongs");
        QVERIFY(header && list);
        list->setProperty("contentY", 300);
        QTRY_VERIFY(header->property("progress").toReal() >= .999);
        QVERIFY(qAbs(cover->mapRectToScene(cover->boundingRect()).width() - 32) < .01);
        QTRY_VERIFY(!pixelChecks || paintedPhoto());
        QCOMPARE(source(), first);
        if (!captures.isEmpty()) {
            QVERIFY(window->grabWindow().save(captures + "/favorite-cover-sticky.png"));
        }
        FavoritesServiceTestAccess::acceptSongs(favorites, {}, 0, 900200, 8);
        QVERIFY(favorites.coverUrl().isEmpty());
        QTRY_VERIFY(source().startsWith("data:image/svg+xml"));
        QTRY_COMPARE(cover->property("status").toInt(), 1);
        QTRY_VERIFY(!pixelChecks || !paintedPhoto());
        const auto manual = imageUrl("manual");
        UserPlaylistModelTestAccess::cover(library, manual, true);
        library.publishAutoCover({7}, 9, first, api.sessionRevision());
        QCOMPARE(favorites.coverUrl(), manual);
        QTRY_COMPARE(source(), manual);
        const auto oldSession = api.sessionRevision();
        QVERIFY(api.setAccount(200, "other-offline-domain-fixture"));
        QVERIFY(favorites.coverUrl().isEmpty());
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::cover(library, {});
        library.publishAutoCover({7}, 99, first, oldSession);
        QVERIFY(favorites.coverUrl().isEmpty());
        QTRY_VERIFY(source().startsWith("data:image/svg+xml"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteIdentityMatchesSourceAndKeepsRemovalIdentity()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        PlaybackLibraryActionsTestAccess::ready(*actions, api);
        auto *index = library.favoriteSongs();
        const QJsonObject song{{"id", "1"}, {"title", "Song"}, {"hash", " ABC "}};
        FavoriteSongIndexTestAccess::page(
            *index,
            {QJsonObject{{"song", song}, {"file_id", 91}},
             QJsonObject{{"song", QJsonObject{{"id", "2"}, {"hash", QString(32, 'b')}}}},
             QJsonObject{{"song", QJsonObject{{"id", "local-only"}}}},
             QJsonObject{{"song", QJsonObject{{"id", "0"}}}}},
            4);
        QVERIFY(index->contains({"90", "abc", 90}));
        QVERIFY(index->contains({"1", QString(32, 'c'), 1}));
        QVERIFY(!index->contains({"1", QString(32, 'c'), 3})); // Reused view ID is not a song ID.
        QVERIFY(index->contains({"local-only", {}, 0}));
        QVERIFY(!index->contains({"", {}, 0}));
        QVERIFY(!index->contains({"0", {}, 0}));
        QVERIFY(index->contains({"2", QString(32, 'b'), 2})); // No file ID still means liked.
        QCOMPARE(index->fileId({"2", QString(32, 'b'), 2}), quint64(0));
        index->enrichIdentity({"90", "abc", 900});
        QVERIFY(index->contains({"900", QString(32, 'd'), 900}));
        QCOMPARE(index->fileId({"900", QString(32, 'd'), 900}), quint64(91));
        auto playing = PlaybackTrack::fromDomain(
            {{"id", "1"}, {"hash", QString(32, 'c')}, {"title", "Other source"}});
        QVERIFY(actions->favoriteTrack(playing));
        actions->toggleFavoriteTrack(playing);
        QVERIFY(!actions->favoriteTrack(playing));
        QVERIFY(PlaylistMutationServiceTestAccess::removingTracks(mutations));
        const auto request = ApiClientTestAccess::request(
            api, PlaylistMutationServiceTestAccess::request(mutations));
        QCOMPARE(request.value("query").toObject().value("file_ids").toArray(), QJsonArray{91});
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations), "{}");
        QVERIFY(!index->contains({"90", "abc", 90}));
        QVERIFY(!index->contains({"900", QString(32, 'd'), 900}));
        QVERIFY(index->contains({"2", QString(32, 'b'), 2}));
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoritePaginationUsesRawRowsAndNeverPublishesTruncationAsComplete()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        auto *index = library.favoriteSongs();
        const QJsonObject first{{"song", QJsonObject{{"id", "1"}, {"hash", "abc"}}},
                                {"file_id", 91}};
        const QJsonObject last{{"song", QJsonObject{{"id", "9"}, {"hash", "def"}}},
                               {"file_id", 99}};
        index->ensureLoaded();
        FavoriteSongIndexTestAccess::page(*index, {first}, 4);
        QVERIFY(index->contains({"1", "ABC", 1})); // First page is usable immediately.
        QVERIFY(!index->complete());
        FavoriteSongIndexTestAccess::page(*index, {first},
                                          4); // A duplicate-hash page is not EOF.
        QVERIFY(index->loading());
        auto query =
            ApiClientTestAccess::request(api, FavoriteSongIndexTestAccess::request(*index))["query"]
                .toObject();
        QCOMPARE(query["page"].toInt(), 3);
        FavoriteSongIndexTestAccess::page(*index, {QJsonObject{{"song", QJsonObject{{"id", "0"}}}}},
                                          4);
        QVERIFY(index->loading()); // An entirely unindexable page is not EOF either.
        FavoriteSongIndexTestAccess::page(*index, {last}, 4);
        QVERIFY(index->complete());
        QVERIFY(index->contains({"9", "def", 9}));
        index->refresh();
        FavoriteSongIndexTestAccess::page(*index, {last}, 2);
        QVERIFY(index->contains({"1", "abc", 1})); // Keep the old complete view while refreshing.
        FavoriteSongIndexTestAccess::failure(*index);
        QVERIFY(index->complete());
        QVERIFY(!index->errorMessage().isEmpty());
        QVERIFY(index->contains({"1", "abc", 1}));
        // A broken endpoint is bounded and reports partial, never a complete tiny index.
        ApiClient other(DeviceIdentity::temporary());
        QVERIFY(other.setNetworkTransport(1));
        QVERIFY(other.setAccount(200, "offline-domain-fixture"));
        UserPlaylistModel otherLibrary(other);
        UserPlaylistModelTestAccess::seed(otherLibrary, other, "我喜欢的音乐", 1, 0, 7);
        auto *partial = otherLibrary.favoriteSongs();
        partial->ensureLoaded();
        for (int page = 0; page < 50; ++page)
            FavoriteSongIndexTestAccess::page(*partial, {first}, 100);
        QVERIFY(!partial->complete());
        QVERIFY(!partial->loading());
        QVERIFY(!partial->errorMessage().isEmpty());
        QVERIFY(partial->contains({"1", "abc", 1}));
        other.shutdown();
        api.shutdown();
    }
    void favoritePageSharesReadAndRefreshesEveryHeart()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        favorites.attachPlaylistMutations(mutations);
        favorites.registerRoutes(router);
        auto *index = library.favoriteSongs();
        index->ensureLoaded();
        const auto read = FavoriteSongIndexTestAccess::request(*index);
        QVERIFY(read);
        QVERIFY(router.navigate("favorites"));
        QCOMPARE(FavoriteSongIndexTestAccess::request(*index),
                 read); // Joining the existing read.
        const auto row = [](int id) {
            return QJsonObject{{"song", QJsonObject{{"id", QString::number(id)},
                                                    {"title", QString::number(id)},
                                                    {"hash", QString(32, QChar('a' + id))}}},
                               {"file_id", 90 + id}};
        };
        const auto first = PlaybackTrack::fromDomain(row(1)["song"].toObject());
        const auto second = PlaybackTrack::fromDomain(row(2)["song"].toObject());
        QSignalSpy hearts(playback.libraryActions(), &PlaybackLibraryActions::changed);
        FavoriteSongIndexTestAccess::page(*index, {row(1)}, 1);
        QVERIFY(playback.libraryActions()->favoriteTrack(first));
        QCOMPARE(favorites.songs()->totalCount(), 1);
        QVERIFY(!hearts.isEmpty());
        favorites.refresh();
        const auto oldRead = FavoriteSongIndexTestAccess::request(*index);
        QVERIFY(oldRead);
        favorites.refresh();
        QVERIFY(FavoriteSongIndexTestAccess::request(*index) != oldRead);
        FavoriteSongIndexTestAccess::accept(
            *index, oldRead,
            {{"revision", 7}, {"page", QJsonObject{{"items", QJsonArray{row(1)}}, {"total", 1}}}});
        FavoriteSongIndexTestAccess::page(*index, {row(2)}, 1);
        QVERIFY(!playback.libraryActions()->favoriteTrack(first));
        QVERIFY(playback.libraryActions()->favoriteTrack(second));
        QCOMPARE(favorites.songs()->item(0)["resourceId"].toString(), QString("2"));
        const auto finished = FavoriteSongIndexTestAccess::request(*index);
        QCOMPARE(finished, quint64(0));
        QVERIFY(favorites.canRemoveSongs());
        favorites.refresh();
        FavoriteSongIndexTestAccess::failure(*index);
        QVERIFY(favorites.canRemoveSongs()); // A failed refresh retains the complete view.
        QVERIFY(playback.libraryActions()->favoriteTrack(second));
        index->acceptReadback({{"cloud_list_id", 7},
                               {"revision", 6},
                               {"page", QJsonObject{{"items", QJsonArray{row(1)}}, {"total", 1}}}},
                              api.sessionRevision());
        QVERIFY(playback.libraryActions()->favoriteTrack(second));
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteAlbumsTitlebarRefreshReadsCanonicalCatalog()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seedAlbums(library, api, 2);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites", {{"tab", "albums"}}));
        QCOMPARE(favorites.albums()->count(), 2);
        QCOMPARE(library.state(), UserPlaylistModel::State::Ready);
        const auto instance = router.current()->instanceId();
        router.refresh();
        QVERIFY(router.current()->instanceId() != instance);
        QCOMPARE(library.state(), UserPlaylistModel::State::Loading);
        QCOMPARE(favorites.albums()->count(), 2);
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void favoriteOptimisticRefreshAndRollback_data()
    {
        QTest::addColumn<bool>("initiallyLiked");
        QTest::addColumn<QString>("result");
        QTest::addColumn<bool>("sql");
        for (bool sql : {false, true}) {
            const QString prefix = sql ? "sql-" : "memory-";
            for (bool liked : {false, true})
                for (const auto &result : {QString("ok"), QString("failure"), QString("account")})
                    QTest::newRow(qPrintable(prefix + (liked ? "remove-" : "add-") + result))
                        << liked << result << sql;
            QTest::newRow(qPrintable(prefix + "resource-rejected"))
                << false << QString("resource") << sql;
        }
    }
    void favoriteOptimisticRefreshAndRollback()
    {
        QFETCH(bool, initiallyLiked);
        QFETCH(QString, result);
        QFETCH(bool, sql);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        if (sql)
            metadata.enableSqlIndex(database);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.attachPlaylistMutations(mutations);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites"));
        PlaylistDetailContext likedPage(api, playback, library, mutations, metadata, "collection",
                                        false, nullptr);
        PlaylistDetailContextTestAccess::liked(likedPage);
        QVERIFY(!PlaylistDetailContextTestAccess::hasTrackRequests(likedPage));
        const QJsonObject row{
            {"song", QJsonObject{{"id", "1"}, {"title", "Song"}, {"hash", QString(32, 'a')}}},
            {"file_id", 91}};
        const QJsonObject other{
            {"song", QJsonObject{{"id", "2"}, {"title", "Other"}, {"hash", QString(32, 'b')}}},
            {"file_id", 92}};
        auto *index = library.favoriteSongs();
        FavoriteSongIndexTestAccess::page(*index, initiallyLiked ? QJsonArray{row} : QJsonArray{},
                                          initiallyLiked ? 1 : 0);
        QTRY_VERIFY(index->complete());
        std::unique_ptr<ThemeStore> theme;
        std::unique_ptr<QQmlEngine> engine;
        QScopedPointer<QObject> rendered;
        if (sql && result == "ok") {
            theme = std::make_unique<ThemeStore>(prefs);
            theme->setMotionEnabled(false);
            engine = std::make_unique<QQmlEngine>();
            theme->attachToEngine(*engine);
            QQmlComponent component(engine.get());
            component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
    required property SongCatalogModel favorites
    required property SongCatalogActions favoriteActions
    required property SongCatalogModel liked
    required property SongCatalogActions likedActions
    visible: true; width: 1000; height: 500
    SongCatalogView {
        width: 500; height: 500
        collection: favorites; actions: favoriteActions
        headerComponent: Component { Item {} }
    }
    SongCatalogView {
        x: 500; width: 500; height: 500
        collection: liked; actions: likedActions
        headerComponent: Component { Item {} }
    }
})",
                              QUrl("qrc:/favorite-sync-window.qml"));
            rendered.reset(component.createWithInitialProperties(
                {{"favorites", QVariant::fromValue(favorites.songs())},
                 {"favoriteActions", QVariant::fromValue(favorites.actions())},
                 {"liked", QVariant::fromValue(likedPage.songs())},
                 {"likedActions", QVariant::fromValue(likedPage.actions())}}));
            QVERIFY2(rendered, qPrintable(component.errorString()));
            QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(rendered.data())));
        }
        const auto heartsMatch = [&](bool present) {
            if (!rendered)
                return true;
            int count = 0;
            bool matching = true;
            std::function<void(QQuickItem *)> visit = [&](QQuickItem *item) {
                if (item->objectName() == "songFavoriteAction") {
                    auto *row = item->parentItem();
                    while (row && !row->property("resourceId").isValid())
                        row = row->parentItem();
                    if (row && row->property("resourceId").toString() == "1") {
                        matching &= item->property("glyph").toString() ==
                                    (present ? "heart-filled" : "heart");
                        ++count;
                    }
                }
                for (auto *child : item->childItems())
                    visit(child);
            };
            visit(qobject_cast<QQuickWindow *>(rendered.data())->contentItem());
            if (!matching)
                return false;
            // Removed delegates may remain in the native reuse pool. Their
            // hearts must still follow membership; model counts assert removal.
            return !present || count == 2;
        };
        QTRY_VERIFY(heartsMatch(initiallyLiked));
        const auto track = PlaybackTrack::fromDomain(row["song"].toObject());
        QSignalSpy feedback(actions, &PlaybackLibraryActions::favoriteWritten);
        actions->toggleFavoriteTrack(track);
        QVERIFY(actions->busy());
        QCOMPARE(actions->favoriteTrack(track), !initiallyLiked);
        QTRY_COMPARE(favorites.songs()->totalCount(), initiallyLiked ? 0 : 1);
        QTRY_COMPARE(likedPage.songs()->totalCount(), initiallyLiked ? 0 : 1);
        QTRY_VERIFY(heartsMatch(!initiallyLiked));
        if (sql)
            QVERIFY(index->cached());
        const auto optimisticRows = index->cachedRows();
        QVERIFY(feedback.isEmpty()); // Optimistic UI never reports a successful FM action.
        const auto write = PlaylistMutationServiceTestAccess::request(mutations);
        index->refresh();
        const auto stale = FavoriteSongIndexTestAccess::request(*index);
        QJsonArray incoming{other};
        if (initiallyLiked)
            incoming.append(row);
        FavoriteSongIndexTestAccess::page(*index, incoming, incoming.size());
        QTRY_VERIFY(index->complete());
        QCOMPARE(actions->favoriteTrack(track), !initiallyLiked);
        if (result == "account") {
            QVERIFY(api.setAccount(200, "other-offline-domain-fixture"));
            PlaylistMutationServiceTestAccess::complete(mutations, write, "{}");
            FavoriteSongIndexTestAccess::accept(
                *index, stale,
                {{"revision", 7},
                 {"page", QJsonObject{{"items", incoming}, {"total", incoming.size()}}}});
            QVERIFY(!actions->favoriteTrack(track));
            QCOMPARE(favorites.songs()->totalCount(), 0);
            QCOMPARE(likedPage.songs()->totalCount(), 0);
            QVERIFY(feedback.isEmpty());
        } else {
            if (result == "failure")
                PlaylistMutationServiceTestAccess::fail(mutations, write,
                                                        R"({"message":"拒绝收藏操作"})");
            else
                PlaylistMutationServiceTestAccess::complete(
                    mutations, write,
                    result == "resource" ? R"({"outcomes":[{"resource_code":0}]})"
                                         : R"({"outcomes":[{"resource_code":1,"file_id":91}]})");
            const bool liked = result == "ok" ? !initiallyLiked : initiallyLiked;
            QCOMPARE(actions->favoriteTrack(track), liked);
            QVERIFY(!actions->busy());
            QCOMPARE(favorites.songs()->totalCount(), liked ? 2 : 1);
            QCOMPARE(likedPage.songs()->totalCount(), liked ? 2 : 1);
            QTRY_VERIFY(heartsMatch(liked));
            if (sql && result == "ok" && !initiallyLiked) {
                QVERIFY(index->cached());
                QCOMPARE(index->cachedRows().first().reference.record,
                         optimisticRows.first().reference.record);
            }
            QVERIFY(index->contains(
                {"2", QString(32, 'b'), 2})); // Unrelated new server state survives rollback.
            QCOMPARE(feedback.size(), result == "ok" ? 1 : 0);
            if (result == "ok") {
                // A stale post-ACK replica must not undo the successful operation either.
                PlaylistMutationServiceTestAccess::complete(
                    mutations, PlaylistMutationServiceTestAccess::background(mutations),
                    QJsonDocument(QJsonObject{{"cloud_list_id", 7},
                                              {"revision", 7},
                                              {"page", QJsonObject{{"items", incoming},
                                                                   {"total", incoming.size()}}}})
                        .toJson());
                QCOMPARE(actions->favoriteTrack(track), liked);
                QTRY_VERIFY(index->complete());
                QCOMPARE(favorites.songs()->totalCount(), liked ? 2 : 1);
                QCOMPARE(likedPage.songs()->totalCount(), liked ? 2 : 1);
            }
        }
        rendered.reset();
        likedPage.shutdown();
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
        QSignalSpy databaseClosed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(databaseClosed.size(), 1);
    }
    void favoriteMissingRemovalIdentityResolvesOnce_data()
    {
        QTest::addColumn<bool>("resolved");
        QTest::newRow("resolved-file") << true;
        QTest::newRow("missing-file") << false;
    }
    void favoriteMissingRemovalIdentityResolvesOnce()
    {
        QFETCH(bool, resolved);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        auto *index = library.favoriteSongs();
        QJsonObject row{
            {"song", QJsonObject{{"id", "1"}, {"title", "Song"}, {"hash", QString(32, 'a')}}}};
        FavoriteSongIndexTestAccess::page(*index, {row}, 1);
        const auto track = PlaybackTrack::fromDomain(row["song"].toObject());
        QSignalSpy notices(actions, &PlaybackLibraryActions::notice);
        actions->toggleFavoriteTrack(track);
        QVERIFY(index->loading());
        if (resolved)
            row.insert("file_id", 91);
        FavoriteSongIndexTestAccess::page(*index, {row}, 1);
        QTRY_VERIFY(!actions->favoriteLoading());
        QCOMPARE(index->loading(), false);
        if (resolved) {
            QTRY_VERIFY(actions->busy());
            QVERIFY(!actions->favoriteTrack(track));
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::request(mutations), "{}");
            QVERIFY(!actions->favoriteTrack(track));
        } else {
            QTRY_COMPARE(notices.size(), 1);
            QVERIFY(actions->favoriteTrack(track));
            QCOMPARE(PlaylistMutationServiceTestAccess::request(mutations), quint64(0));
            QVERIFY(!actions->busy());
            QCOMPARE(FavoriteSongIndexTestAccess::request(*index), quint64(0));
        }
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteSuccessfulAddSurvivesAnOlderInitialPage_data()
    {
        QTest::addColumn<bool>("throughChooser");
        QTest::newRow("add-to-liked") << true;
        QTest::newRow("heart-before-first-page") << false;
    }
    void favoriteSuccessfulAddSurvivesAnOlderInitialPage()
    {
        QFETCH(bool, throughChooser);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        auto *index = library.favoriteSongs();
        const auto row = [](int id) {
            return QJsonObject{{"song", QJsonObject{{"id", QString::number(id)},
                                                    {"title", QString::number(id)},
                                                    {"hash", QString(32, QChar('a' + id))}}},
                               {"file_id", 90 + id}};
        };
        index->ensureLoaded();
        if (throughChooser)
            FavoriteSongIndexTestAccess::page(*index, {row(1)}, 2);
        const auto oldPage = FavoriteSongIndexTestAccess::request(*index);
        QVERIFY(oldPage);
        const auto added = PlaybackTrack::fromDomain(row(3)["song"].toObject());
        QSignalSpy feedback(actions, &PlaybackLibraryActions::favoriteWritten);
        if (throughChooser) {
            actions->prepareTracks({added}, false);
            actions->choose(0);
        } else {
            QVERIFY(!actions->favoriteLoading());
            actions->toggleFavoriteTrack(added);
            QVERIFY(actions->favoriteTrack(added));
        }
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations),
            R"({"outcomes":[{"resource_code":1,"file_id":93}]})");
        QVERIFY(actions->favoriteTrack(added));
        if (!throughChooser)
            FavoriteSongIndexTestAccess::page(*index, {row(1)}, 2);
        FavoriteSongIndexTestAccess::page(*index, {row(2)}, 2);
        QVERIFY(index->complete());
        QVERIFY(actions->favoriteTrack(added));
        QVERIFY(index->contains({"1", QString(32, 'b'), 1}));
        QVERIFY(index->contains({"2", QString(32, 'c'), 2}));
        QCOMPARE(index->fileId({"3", QString(32, 'd'), 3}), quint64(93));
        QTRY_VERIFY(!actions->busy());
        QCOMPARE(feedback.size(), 1);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoritesRemovalUsesPlaylistFilesAndUpdatesMembership_data()
    {
        QTest::addColumn<bool>("batch");
        QTest::newRow("single") << false;
        QTest::newRow("batch") << true;
    }
    void favoritesRemovalUsesPlaylistFilesAndUpdatesMembership()
    {
        QFETCH(bool, batch);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        // The fixture drives each write and readback result explicitly.
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(100, "liked-removal-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        connect(&mutations, &PlaylistMutationService::tracksReconciled, &library,
                &UserPlaylistModel::applyTrackSnapshot);
        playback.attachLibrary(library, mutations);
        auto *likes = playback.libraryActions();
        PlaybackLibraryActionsTestAccess::ready(*likes, api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.attachPlaylistMutations(mutations);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites"));
        FavoritesServiceTestAccess::prepareLiked(favorites);
        const auto entry = [](int id) {
            return QJsonObject{{"file_id", 90 + id},
                               {"sort_index", id},
                               {"song", QJsonObject{{"id", QString::number(id)},
                                                    {"title", QString("喜欢歌曲 %1 Song").arg(id)},
                                                    {"hash", QString(32, QChar('a' + id))}}}};
        };
        QSignalSpy notices(&favorites, &FavoritesService::notice);
        const auto first = PlaybackTrack::fromDomain(entry(1)["song"].toObject());
        const auto second = PlaybackTrack::fromDomain(entry(2)["song"].toObject());
        const auto third = PlaybackTrack::fromDomain(entry(3)["song"].toObject());
        PlaybackLibraryActionsTestAccess::favorite(*likes, first, 91);
        PlaybackLibraryActionsTestAccess::favorite(*likes, second, 92);
        PlaybackLibraryActionsTestAccess::favorite(*likes, third, 93);
        FavoritesServiceTestAccess::acceptSongs(favorites, {entry(1), entry(2), entry(3)}, 3);
        QVERIFY(favorites.canRemoveSongs());
        UserPlaylistModelTestAccess::setKind(library, "collected");
        QVERIFY(!favorites.canRemoveSongs());
        QVERIFY(!favorites.removeSongs({"1"}));
        UserPlaylistModelTestAccess::setKind(library, "owned");
        QVERIFY(!favorites.removeSongs({"missing"}));
        mutations.trackFilesRemoved(8, {91}, api.sessionRevision());
        mutations.trackFilesRemoved(7, {91}, api.sessionRevision() + 1);
        QVERIFY(likes->favoriteTrack(first));
        QVERIFY(favorites.removeSongs({"1"}));
        PlaylistMutationServiceTestAccess::fail(
            mutations, PlaylistMutationServiceTestAccess::request(mutations),
            "{\"message\":\"denied\"}");
        QVERIFY(likes->favoriteTrack(first));
        QCOMPARE(notices.size(), 1);
        QCOMPARE(notices.first()[0].toString(), QString("denied"));
        QVERIFY(notices.first()[1].toBool());
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings settings(prefs);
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
 width: 1050; height: 800; visible: true; color: Theme.main
 RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
})",
                          QUrl("qrc:/favorites-remove.qml"));
        QScopedPointer<QObject> root;
        if (batch) {
            root.reset(component.createWithInitialProperties(
                {{"router", QVariant::fromValue(&router)},
                 {"settings", QVariant::fromValue(&settings)}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *window = qobject_cast<QQuickWindow *>(root.data());
            QVERIFY(window && Test::prepareNativeInput(window));
            std::function<QQuickItem *(QQuickItem *, const QString &)> find =
                [&](QQuickItem *item, const QString &name) -> QQuickItem * {
                if (item->objectName() == name)
                    return item;
                for (auto *child : item->childItems())
                    if (auto *found = find(child, name))
                        return found;
                return nullptr;
            };
            QPointer<QQuickItem> button;
            QTRY_VERIFY((button = find(window->contentItem(), "catalogBatch")));
            QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
            QTRY_VERIFY((button = find(window->contentItem(), "batchRemove")));
            QVERIFY(button->isVisible() && !button->isEnabled());
            favorites.songs()->toggleSelected("1");
            favorites.songs()->toggleSelected("2");
            favorites.songs()->setQuery("no visible matching rows");
            QCOMPARE(favorites.songs()->count(), 0);
            QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
            QTRY_VERIFY((button = find(window->contentItem(), "batchRemoveConfirmAction")));
            const auto capture = qEnvironmentVariable("ECHO_FAVORITES_ARTIFACTS");
            if (!capture.isEmpty()) {
                QVERIFY(QDir().mkpath(capture));
                QTest::qWait(100);
                QVERIFY(window->grabWindow().save(capture + "/favorites-batch-remove.png"));
            }
            QTRY_VERIFY((button = find(window->contentItem(), "batchRemoveConfirmAction")));
            QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        } else {
            QVERIFY(favorites.removeSongs({"1", "1"}));
        }
        QVERIFY(likes->favoriteTrack(first));
        QVERIFY(likes->favoriteTrack(second));
        const auto request = PlaylistMutationServiceTestAccess::request(mutations);
        const auto query = ApiClientTestAccess::request(api, request)["query"].toObject();
        QCOMPARE(query["cloud_list_id"].toInt(), 7);
        QCOMPARE(query["file_ids"].toArray(), batch ? QJsonArray({91, 92}) : QJsonArray({91}));
        PlaylistMutationServiceTestAccess::complete(
            mutations, request,
            QJsonDocument(
                QJsonObject{{"cloud_list_id", 7}, {"revision", 8}, {"song_count", batch ? 1 : 2}})
                .toJson());
        QVERIFY(!likes->favoriteTrack(first));
        QCOMPARE(likes->favoriteTrack(second), !batch);
        QVERIFY(likes->favoriteTrack(third));
        QCOMPARE(PlaybackLibraryActionsTestAccess::favoriteRead(*likes), quint64(0));
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::background(mutations),
            QJsonDocument(
                QJsonObject{{"cloud_list_id", 7},
                            {"revision", 8},
                            {"page", QJsonObject{{"items", batch ? QJsonArray{entry(3)}
                                                                 : QJsonArray{entry(2), entry(3)}},
                                                 {"total", batch ? 1 : 2}}}})
                .toJson());
        QCOMPARE(favorites.songs()->totalCount(), batch ? 1 : 2);
        root.reset();
        favorites.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoriteWritesReuseConfirmedPageWithoutReloadingCatalogs_data()
    {
        QTest::addColumn<bool>("throughChooser");
        QTest::newRow("heart") << false;
        QTest::newRow("add-to-liked") << true;
    }
    void favoriteWritesReuseConfirmedPageWithoutReloadingCatalogs()
    {
        QFETCH(bool, throughChooser);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        connect(&mutations, &PlaylistMutationService::tracksReconciled, &library,
                &UserPlaylistModel::applyTrackSnapshot);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        QVERIFY(actions);
        PlaybackLibraryActionsTestAccess::ready(*actions, api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.attachPlaylistMutations(mutations);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites"));
        const auto entry = [](int id) {
            return QJsonObject{{"file_id", 90 + id},
                               {"sort_index", id},
                               {"song", QJsonObject{{"id", QString::number(id)},
                                                    {"title", QString("Song %1").arg(id)},
                                                    {"hash", QString(32, QChar('a' + id))}}},
                               {"metadata", QJsonObject{}}};
        };
        FavoritesServiceTestAccess::acceptSongs(favorites, {entry(1)}, 1);
        favorites.songs()->toggleSelected("1");
        const QPersistentModelIndex retained(favorites.songs()->index(0));
        QSignalSpy songResets(favorites.songs(), &QAbstractItemModel::modelReset);
        QSignalSpy albumResets(favorites.albums(), &QAbstractItemModel::modelReset);
        QSignalSpy libraryResets(&library, &QAbstractItemModel::modelReset);
        const auto track = PlaybackTrack::fromDomain(entry(2)["song"].toObject());
        for (int step = 0; step < 2; ++step) {
            if (throughChooser && !step) {
                actions->prepareTracks({track}, false);
                actions->choose(0);
            } else
                actions->toggleFavoriteTrack(track);
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Writing);
            const QJsonObject ack{
                {"user_id", 100},
                {"cloud_list_id", 7},
                {"revision", 8 + step},
                {"song_count", step ? 1 : 2},
                {"outcomes", QJsonArray{QJsonObject{{"file_id", 92}, {"resource_code", 1}}}}};
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::request(mutations),
                QJsonDocument(ack).toJson());
            const QJsonObject readback{
                {"user_id", 100},
                {"cloud_list_id", 7},
                {"revision", 8 + step},
                {"page", QJsonObject{{"items",
                                      step ? QJsonArray{entry(1)} : QJsonArray{entry(1), entry(2)}},
                                     {"total", step ? 1 : 2}}}};
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::background(mutations),
                QJsonDocument(readback).toJson());
            QTRY_VERIFY(!actions->busy());
            QCOMPARE(actions->favoriteTrack(track), step == 0);
            QCOMPARE(PlaybackLibraryActionsTestAccess::favoriteRead(*actions), quint64(0));
            QCOMPARE(favorites.songs()->totalCount(), step ? 1 : 2);
            QVERIFY(retained.isValid());
            QCOMPARE(favorites.songs()->selectedCount(), 1);
            QVERIFY(songResets.isEmpty());
            QVERIFY(albumResets.isEmpty());
            QVERIFY(libraryResets.isEmpty());
        }
        favorites.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void favoriteActionsKeepWorkingAfterRefreshAndRequestFailures()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        PlaybackLibraryActionsTestAccess::ready(*actions, api);
        const auto track = PlaybackTrack::fromDomain(
            {{"id", "2"}, {"title", "Repeated favorite"}, {"hash", QString(32, 'a')}});
        QSignalSpy written(actions, &PlaybackLibraryActions::favoriteWritten);
        for (int step = 0; step < 8; ++step) {
            actions->toggleFavoriteTrack(track);
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Writing);
            const auto request = PlaylistMutationServiceTestAccess::request(mutations);
            PlaylistMutationServiceTestAccess::complete(
                mutations, request, R"({"outcomes":[{"resource_code":1,"file_id":92}]})");
            QCOMPARE(actions->favoriteTrack(track), step % 2 == 0);
            QVERIFY(!actions->busy());
            const auto read = PlaylistMutationServiceTestAccess::background(mutations);
            QVERIFY(read);
            PlaylistMutationServiceTestAccess::fail(
                mutations, read, R"({"kind":"transport","message":"刷新连接超时"})");
            QVERIFY(mutations.errorMessage().isEmpty());
            QVERIFY(!actions->busy());
        }
        QCOMPARE(written.size(), 8);
        actions->toggleFavoriteTrack(track);
        PlaylistMutationServiceTestAccess::fail(
            mutations, PlaylistMutationServiceTestAccess::request(mutations),
            R"({"kind":"business","code":206,"message":"这首歌曲暂时无法收藏"})");
        QVERIFY(!actions->busy());
        QVERIFY(!actions->favoriteTrack(track));
        QVERIFY(actions->errorMessage().contains(QStringLiteral("这首歌曲暂时无法收藏")));
        actions->toggleFavoriteTrack(track);
        QCOMPARE(mutations.state(), PlaylistMutationService::State::Writing);
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations),
            R"({"outcomes":[{"resource_code":1,"file_id":93}]})");
        QVERIFY(actions->favoriteTrack(track));
        QVERIFY(!actions->busy());
        QCOMPARE(written.size(), 9);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void addToLikedSharesFavoriteMembership_data()
    {
        QTest::addColumn<bool>("liked");
        QTest::addColumn<bool>("partial");
        QTest::addColumn<bool>("missingFile");
        QTest::newRow("batch-liked-and-idempotent-add") << true << false << false;
        QTest::newRow("ordinary-playlist") << false << false << false;
        QTest::newRow("partial-success") << true << true << false;
        QTest::newRow("unknown-removal-identity") << true << false << true;
    }
    void addToLikedSharesFavoriteMembership()
    {
        QFETCH(bool, liked);
        QFETCH(bool, partial);
        QFETCH(bool, missingFile);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1)); // Keep fake-account requests in the test transport.
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seedRows(library, api, {{"我喜欢的音乐", 7}, {"普通歌单", 9}});
        UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        connect(&mutations, &PlaylistMutationService::tracksReconciled, &library,
                &UserPlaylistModel::applyTrackSnapshot);
        playback.attachLibrary(library, mutations);
        auto *actions = playback.libraryActions();
        PlaybackLibraryActionsTestAccess::ready(*actions, api);
        const auto track = [](int id) {
            return PlaybackTrack::fromDomain({{"id", QString::number(id)},
                                              {"title", QString("Song %1").arg(id)},
                                              {"hash", QString(32, QChar('a' + id))}});
        };
        const PlaybackTracks songs{track(1), track(2)};
        QSignalSpy written(actions, &PlaybackLibraryActions::favoriteWritten);
        QSignalSpy resets(&library, &QAbstractItemModel::modelReset);
        // Repeating the add keeps it liked and does not emit another favorite
        // transition, even if an idempotent acknowledgement omits the file ID.
        const int rounds = liked && !partial && !missingFile ? 2 : 1;
        for (int round = 0; round < rounds; ++round) {
            actions->prepareTracks(songs, false);
            actions->choose(liked ? 0 : 1);
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Writing);
            const int notifications = written.size();
            const QJsonArray outcomes{
                QJsonObject{{"resource_code", 1}, {"file_id", missingFile || round ? 0 : 91}},
                QJsonObject{{"resource_code", partial ? 0 : 1},
                            {"file_id", missingFile || round ? 0 : 92}}};
            const QJsonObject ack{{"user_id", 100},
                                  {"cloud_list_id", liked ? 7 : 9},
                                  {"revision", 8 + round},
                                  {"song_count", partial ? 1 : 2},
                                  {"outcomes", outcomes}};
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::request(mutations),
                QJsonDocument(ack).toJson());
            QCOMPARE(written.size(), notifications + (liked && !round ? (partial ? 1 : 2) : 0));
            QJsonArray items;
            for (int i = 0; i < (partial ? 1 : 2); ++i)
                items.append(QJsonObject{
                    {"file_id", 91 + i}, {"sort_index", i}, {"song", songs[i].toCatalog()}});
            const QJsonObject readback{
                {"user_id", 100},
                {"cloud_list_id", liked ? 7 : 9},
                {"revision", 8 + round},
                {"page", QJsonObject{{"items", items}, {"total", items.size()}}}};
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::background(mutations),
                QJsonDocument(readback).toJson());
            QTRY_VERIFY(!actions->busy());
            QCOMPARE(actions->favoriteTrack(songs[0]), liked);
            QCOMPARE(actions->favoriteTrack(songs[1]), liked && !partial);
            QCOMPARE(actions->hasFailures(), partial);
            QCOMPARE(written.size(), liked ? (partial ? 1 : 2) : 0);
            // The shared readback now supplies removal identities to both page
            // and hearts, so an extra full membership reload is unnecessary.
            if (missingFile)
                QCOMPARE(
                    library.favoriteSongs()->fileId({songs[0].id, songs[0].hash, songs[0].songId}),
                    quint64(91));
            QCOMPARE(PlaybackLibraryActionsTestAccess::favoriteRead(*actions), quint64(0));
            QVERIFY(resets.isEmpty());
        }
        // The same session's confirmed file identity is retained for unlike.
        if (rounds == 2) {
            actions->toggleFavoriteTrack(songs[0]);
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Writing);
            QVERIFY(PlaylistMutationServiceTestAccess::removingTracks(mutations));
        }
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void trackWritesKeepSidebarRowsAndUpdateConfirmedCounts()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seedRows(library, api,
                                              {{"我喜欢的音乐", 7}, {"Other playlist", 8}});
        SidebarPlaylistModel sidebar(library);
        PlaylistMutationService mutations(api);
        connect(&mutations, &PlaylistMutationService::libraryInvalidated, &library,
                &UserPlaylistModel::reload);
        connect(&mutations, &PlaylistMutationService::tracksReconciled, &library,
                &UserPlaylistModel::applyTrackSnapshot);
        QSignalSpy invalidations(&mutations, &PlaylistMutationService::libraryInvalidated);
        QSignalSpy tracks(&mutations, &PlaylistMutationService::tracksInvalidated);
        QSignalSpy completed(&mutations, &PlaylistMutationService::completed);
        QSignalSpy resets(&sidebar, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&sidebar, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&sidebar, &QAbstractItemModel::rowsInserted);
        QSignalSpy changes(&library, &QAbstractItemModel::dataChanged);
        const QPersistentModelIndex liked(sidebar.index(0, 0));
        const QPersistentModelIndex other(sidebar.index(1, 0));
        const auto session = api.sessionRevision();
        for (int step = 0; step < 3; ++step) {
            const quint64 version = quint64(step + 2);
            const int count = step == 0 ? 1 : 0;
            if (step == 0)
                QVERIFY(
                    mutations.addTracks({7}, {{"Song", "0123456789abcdef0123456789abcdef", 1, 1}}));
            else if (step == 1)
                QVERIFY(mutations.removeTracks({7}, {{99}}));
            else
                QVERIFY(mutations.sortTracks({7}, 3, {{{99}, 0}}));
            const auto write = PlaylistMutationServiceTestAccess::request(mutations);
            const QJsonObject acknowledgement{{"user_id", 100},
                                              {"cloud_list_id", 7},
                                              {"revision", qint64(version)},
                                              {"song_count", count}};
            PlaylistMutationServiceTestAccess::complete(mutations, write,
                                                        QJsonDocument(acknowledgement).toJson());
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Ready);
            // Counts supplied by the server are applied immediately.
            QCOMPARE(changes.size(), step + 1);
            QJsonObject page{{"items", QJsonArray{}}};
            if (step != 2)
                page["total"] = count;
            const QJsonObject readback{{"user_id", 100},
                                       {"cloud_list_id", 7},
                                       {"revision", qint64(version)},
                                       {"page", page}};
            PlaylistMutationServiceTestAccess::complete(
                mutations, PlaylistMutationServiceTestAccess::background(mutations),
                QJsonDocument(readback).toJson());
            QCOMPARE(mutations.state(), PlaylistMutationService::State::Ready);
            QCOMPARE(completed.size(), step + 1);
            QCOMPARE(tracks.size(), step + 1);
            QCOMPARE(changes.size(), step + 1);
            QCOMPARE(liked.data(UserPlaylistModel::SongCountRole).toInt(), count);
            QCOMPARE(liked.data(UserPlaylistModel::RevisionRole).toULongLong(), version);
            QCOMPARE(other.data(UserPlaylistModel::RevisionRole).toULongLong(), quint64(1));
            QVERIFY(liked.isValid());
            QVERIFY(other.isValid());
            QCOMPARE(sidebar.rowCount(), 2);
            QVERIFY(invalidations.isEmpty());
            QVERIFY(resets.isEmpty());
            QVERIFY(removed.isEmpty());
            QVERIFY(inserted.isEmpty());
        }
        // Late snapshots, unrelated IDs and repeated facts are all no-ops.
        library.applyTrackSnapshot(7, 3, 99, session);
        library.applyTrackSnapshot(99, 100, 99, session);
        library.applyTrackSnapshot(7, 4, 0, session);
        QCOMPARE(changes.size(), 3);
        library.applyTrackSnapshot(7, 5, 3, session);
        library.applyTrackSnapshot(7, 6, -1, session);
        QCOMPARE(liked.data(UserPlaylistModel::SongCountRole).toInt(), 3);
        QCOMPARE(liked.data(UserPlaylistModel::RevisionRole).toInt(), 6);
        const auto countRoles = changes.at(3).at(2).value<QList<int>>();
        QVERIFY(countRoles.contains(UserPlaylistModel::SongCountRole));
        const auto versionRoles = changes.at(4).at(2).value<QList<int>>();
        QCOMPARE(versionRoles, QList<int>{UserPlaylistModel::RevisionRole});
        QVERIFY(api.setAccount(200, "other-offline-fixture"));
        UserPlaylistModelTestAccess::seed(library, api, "New account", 1, 0);
        library.applyTrackSnapshot(7, 100, 99, session);
        QCOMPARE(library.index(0).data(UserPlaylistModel::RevisionRole).toInt(), 1);
        QCOMPARE(library.index(0).data(UserPlaylistModel::SongCountRole).toInt(), 0);
        api.shutdown();
    }

    void playlistEditorPreservesMetadataGatesVersionAndPreparesCover()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "Original", 1, 0);
        PlaylistMutationService mutations(api);
        PlaylistEditModel editor(api, library, mutations);
        const auto row = QJsonObject{{"cloud_list_id", 7},       {"global_id", "collection"},
                                     {"creator_id", 100},        {"title", "Original"},
                                     {"kind", "owned"},          {"source_code", 1},
                                     {"sort_index", 3},          {"description_present", true},
                                     {"tags_present", true},     {"tags", "保留标签"},
                                     {"description", "保留简介"}};
        const auto payload = [&row](int version) {
            return QJsonDocument(
                       QJsonObject{{"user_id", 100},
                                   {"total_revision", version},
                                   {"page", QJsonObject{{"total", 1}, {"items", QJsonArray{row}}}}})
                .toJson();
        };
        editor.open(7);
        QVERIFY(editor.loading());
        PlaylistEditModelTestAccess::complete(editor, payload(9));
        QVERIFY(editor.loaded());
        QVERIFY(!editor.dirty());
        editor.setTitle("Renamed");
        editor.save();
        QVERIFY(editor.saving());
        const auto check = PlaylistMutationServiceTestAccess::request(mutations);
        PlaylistMutationServiceTestAccess::complete(mutations, check, payload(10));
        QVERIFY(!editor.saving());
        QVERIFY(!editor.errorMessage().isEmpty());
        QCOMPARE(editor.title(), QString("Renamed"));
        QCOMPARE(editor.tags(), QString("保留标签"));
        QCOMPARE(editor.description(), QString("保留简介"));
        QCOMPARE(mutations.state(), PlaylistMutationService::State::Ready);
        // Metadata-only saving must not upload or send a cover reference.
        editor.reload();
        PlaylistEditModelTestAccess::complete(editor, payload(9));
        editor.setTitle("Renamed");
        editor.save();
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations), payload(9));
        const auto write = PlaylistMutationServiceTestAccess::request(mutations);
        const auto command = ApiClientTestAccess::request(api, write);
        QCOMPARE(command["operation"].toString(), QString("playlist_update"));
        const auto query = command["query"].toObject();
        QVERIFY(!query.contains("cover_reference"));
        QCOMPARE(query["tags"].toString(), QString("保留标签"));
        QCOMPARE(query["description"].toString(), QString("保留简介"));
        QSignalSpy saved(&editor, &PlaylistEditModel::saved);
        PlaylistMutationServiceTestAccess::complete(
            mutations, write,
            R"({"user_id":100,"cloud_list_id":7,"total_revision":10,"playlist_count":1})");
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations), payload(10));
        QCOMPARE(saved.size(), 1);
        QVERIFY(!editor.saving());
        QVERIFY(!editor.dirty());
        QTemporaryDir dir;
        QImage image(800, 400, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("cover.png")));
        editor.selectCover(QUrl::fromLocalFile(dir.filePath("cover.png")));
        QTRY_VERIFY(!editor.selectingCover());
        const auto prepared = QImage::fromData(PlaylistEditModelTestAccess::png(editor));
        QCOMPARE(prepared.size(), QSize(400, 400));
        const auto stale = PlaylistEditModelTestAccess::request(editor);
        editor.close();
        QVERIFY(!editor.loaded());
        QVERIFY(editor.coverUrl().isEmpty());
        QVERIFY(PlaylistEditModelTestAccess::png(editor).isEmpty());
        editor.open(7);
        const auto request = PlaylistEditModelTestAccess::request(editor);
        QVERIFY(request);
        QVERIFY(api.setAccount(101, "next-account"));
        emit api.succeeded(request, payload(9));
        QVERIFY(!editor.loaded());
        Q_UNUSED(stale);
        api.shutdown();
    }

    void playlistEditorFillsAbsentFieldsAndKeepsOwnedIdentity()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "Original", 1, 0);
        PlaylistMutationService mutations(api);
        PlaylistEditModel editor(api, library, mutations);
        editor.open(7);
        const QByteArray page =
            R"({"user_id":100,"total_revision":9,"page":{"total":1,"items":[{"cloud_list_id":7,"global_id":"collection","title":"Original","kind":"owned","source_code":1,"sort_index":3,"description_present":false,"tags_present":false}]}})";
        PlaylistEditModelTestAccess::complete(editor, page);
        QVERIFY(!editor.loaded());
        const auto detailRead = PlaylistEditModelTestAccess::request(editor);
        QVERIFY(detailRead);
        QCOMPARE(ApiClientTestAccess::request(api, detailRead)["operation"].toString(),
                 QString("playlist_detail"));
        PlaylistEditModelTestAccess::complete(
            editor,
            R"([{"global_id":"collection","description":"保留的公开简介","tags":"华语,流行"}])");
        QVERIFY(editor.loaded());
        QCOMPARE(editor.description(), QString("保留的公开简介"));
        editor.setTitle("Personal name");
        editor.save();
        PlaylistMutationServiceTestAccess::complete(
            mutations, PlaylistMutationServiceTestAccess::request(mutations), page);
        const auto command = ApiClientTestAccess::request(
            api, PlaylistMutationServiceTestAccess::request(mutations));
        QCOMPARE(command["operation"].toString(), QString("playlist_update"));
        const auto query = command["query"].toObject();
        QCOMPARE(query["cloud_list_id"].toInteger(), qint64(7));
        QCOMPARE(query["kind"].toString(), QString("owned"));
        QCOMPARE(query["description"].toString(), QString("保留的公开简介"));
        QCOMPARE(query["tags"].toString(), QString("华语,流行"));
        mutations.cancel();
        editor.close();
        api.shutdown();
    }

    void collectedPlaylistsCannotEnterOrCompleteEditing()
    {
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "Original", 1, 0);
        PlaylistMutationService mutations(api);
        PlaylistEditModel editor(api, library, mutations);
        QVERIFY(editor.canEdit(7));
        editor.open(7);
        PlaylistEditModelTestAccess::complete(
            editor,
            R"({"user_id":100,"total_revision":9,"page":{"total":1,"items":[{"cloud_list_id":7,"creator_global_id":"public-creator-id","title":"Original","kind":"collected","source_code":1,"sort_index":3,"description_present":true,"tags_present":true}]}})");
        QVERIFY(!editor.loaded());
        QVERIFY(!editor.errorMessage().isEmpty());
        QCOMPARE(PlaylistEditModelTestAccess::request(editor), quint64(0));
        UserPlaylistModelTestAccess::setKind(library, "collected");
        QVERIFY(!editor.canEdit(7));
        editor.open(7);
        QVERIFY(!editor.loading());
        QVERIFY(!editor.loaded());
        editor.setTitle("Cannot write");
        editor.save();
        QCOMPARE(PlaylistEditModelTestAccess::request(editor), quint64(0));
        QCOMPARE(PlaylistMutationServiceTestAccess::request(mutations), quint64(0));
        api.shutdown();
    }

    void playlistEditorProductionDialogLifecycle()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        QTcpServer proxy;
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        // Keep transport pending while the native window settles; canonical DTO
        // injection below must not race a refused localhost connection.
        QVERIFY(api.setNetworkTransport(proxy.serverPort()));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "Original", 1, 0);
        PlaylistMutationService mutations(api);
        PlaylistEditModel editor(api, library, mutations);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &e : errors)
                warnings << e.toString();
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Library
import EchoMusic.Controls
ApplicationWindow {
 required property PlaylistEditModel editor
 visible: true; width: 900; height: 820
 EchoPopupLoader {id: owner; objectName: "editOwner"; hostItem: contentItem; sourceComponent: Component {PlaylistEditDialog {cloudId: 7}}}
 function showEditor() {owner.open({editor: editor, cloudId: 7})}
 function hideEditor() {owner.close()}
})",
                          QUrl("qrc:/playlist-editor-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"editor", QVariant::fromValue(&editor)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *owner = root->findChild<QObject *>("editOwner");
        QVERIFY(owner);
        QVERIFY(!owner->property("item").value<QObject *>());
        std::function<QQuickItem *(QQuickItem *, const QString &)> findVisual =
            [&](QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *found = findVisual(child, name))
                    return found;
            return nullptr;
        };
        std::function<QPair<int, bool>(QQuickItem *)> iconState = [&](QQuickItem *item) {
            QPair<int, bool> result{0, true};
            if (!item->isVisible())
                return result;
            if (item->objectName() == "iconImage" && !item->property("source").toUrl().isEmpty()) {
                result.first = 1;
                result.second = item->property("status").toInt() == 1;
            }
            for (auto *child : item->childItems()) {
                const auto state = iconState(child);
                result.first += state.first;
                result.second = result.second && state.second;
            }
            return result;
        };
        const auto artifacts = qEnvironmentVariable("ECHO_PLAYLIST_EDIT_ARTIFACTS");
        if (!artifacts.isEmpty())
            QDir().mkpath(artifacts);
        for (auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (double zoom : {1., 1.25})
                for (int viewportWidth : {900, 420}) {
                    window->setWidth(viewportWidth);
                    theme.setMode(mode);
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "showEditor"));
                    QPointer<QObject> popup;
                    QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
                    popup->setProperty("uiScale", zoom);
                    QTRY_VERIFY(popup->property("opened").toBool());
                    QTRY_VERIFY(popup->property("x").toReal() >= 0 &&
                                popup->property("x").toReal() +
                                        popup->property("width").toReal() * zoom <=
                                    viewportWidth + 1);
                    QSignalSpy frame(window, &QQuickWindow::afterAnimating);
                    window->requestUpdate();
                    QTRY_VERIFY(!frame.isEmpty());
                    PlaylistEditModelTestAccess::complete(
                        editor,
                        R"({"user_id":100,"total_revision":9,"page":{"total":1,"items":[{"cloud_list_id":7,"global_id":"collection","title":"我的测试歌单","kind":"owned","source_code":1,"sort_index":3,"description_present":true,"tags_present":true,"tags":"华语,流行","description":"测试简介"}]}})");
                    QVERIFY(editor.loaded());
                    QTRY_VERIFY(iconState(window->contentItem()).first >= 4 &&
                                iconState(window->contentItem()).second);
                    auto *descriptionScroll =
                        findVisual(window->contentItem(), "playlistEditDescriptionScroll");
                    QVERIFY(descriptionScroll);
                    QTRY_VERIFY(descriptionScroll->property("contentHeight").toReal() <=
                                descriptionScroll->height() + 1);
                    if (!artifacts.isEmpty())
                        QVERIFY(window->grabWindow().save(artifacts + QString("/edit-%1-%2-%3.png")
                                                                          .arg(int(mode))
                                                                          .arg(zoom)
                                                                          .arg(viewportWidth)));
                    editor.setDescription(
                        QStringLiteral("很长的歌单简介 Long description\n").repeated(30));
                    QTRY_VERIFY(descriptionScroll->property("contentHeight").toReal() >
                                descriptionScroll->height());
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "hideEditor"));
                    QTRY_VERIFY(popup.isNull());
                    QVERIFY(!editor.loaded());
                }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        api.shutdown();
    }

    void cloudMetadataCompletesEveryFileAndSurvivesPagination()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        CloudService cloud(api, playback, metadata, router, false);
        cloud.registerRoutes(router);
        QVERIFY(router.navigate("cloud"));
        CloudServiceTestAccess::enableMetadata(cloud);
        const auto file = [](int id, const QString &songId) {
            auto item = QJsonObject{
                {"song", QJsonObject{{"id", songId},
                                     {"title", "原始歌曲"},
                                     {"hash", QString(32, QChar('a' + id % 5))},
                                     {"duration_ms", 123000},
                                     {"privilege", 0}}},
                {"metadata",
                 QJsonObject{{"source_file_name", QString("文件%1.mp3").arg(id)}, {"opaque", 42}}},
                {"file_id", id},
                {"sort_index", id},
                {"added_at_seconds", 500 - id}};
            if (id == 103) {
                const QJsonArray artists{QJsonObject{{"id", 71}, {"name", "备用歌手"}}};
                auto song = item["song"].toObject();
                song["artists"] = artists;
                item["song"] = song;
                auto details = artists[0].toObject();
                details["avatar_url"] = "https://example.test/cloud-artist.jpg";
                auto metadata = item["metadata"].toObject();
                metadata["artists"] = QJsonArray{details};
                item["metadata"] = metadata;
            }
            return item;
        };
        const auto unmatchedId =
            "cloud:" + file(103, {}).value("song").toObject().value("hash").toString();
        const QJsonArray facts{
            QJsonObject{{"id", "1"},
                        {"title", "正式歌曲"},
                        {"artists", QJsonArray{QJsonObject{{"id", 51}, {"name", "正式歌手"}}}},
                        {"album_id", "81"},
                        {"album_title", "正式专辑"},
                        {"cover_url", "https://example.test/1.jpg"},
                        {"hash", "NOT-A-SOURCE"},
                        {"privilege", 10},
                        {"duration_ms", 999000}}};
        CloudServiceTestAccess::acceptPage(
            cloud,
            {{"page", 1},
             {"total", 4},
             {"items", QJsonArray{file(101, "1"), file(102, "1"), file(103, "")}}},
            {});
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->count(), 3);
        QVERIFY(cloud.songs()->trackProjection(unmatchedId));
        QCOMPARE(cloud.songs()->trackProjection(unmatchedId)->cover,
                 QString("https://example.test/cloud-artist.jpg"));
        QVERIFY(CloudServiceTestAccess::metadataTicket(cloud));
        const auto original = cloud.songs()->trackProjection("cloud-file:102").value();
        cloud.songs()->toggleSelected("cloud-file:102");
        cloud.songs()->setQuery("正式歌手");
        QCOMPARE(cloud.songs()->count(), 0);
        SongMetadataServiceTestAccess::complete(metadata, {"1"}, facts);
        QTRY_COMPARE(cloud.songs()->count(), 2);
        QCOMPARE(cloud.songs()->selectedCount(), 1);
        cloud.songs()->setQuery({});
        for (const auto &id : {QString("1"), QString("cloud-file:102")}) {
            const auto track = cloud.songs()->trackProjection(id).value();
            QCOMPARE(track.album, QString("正式专辑"));
            QCOMPARE(track.artistLinks()[0].toMap()["id"].toString(), QString("51"));
            QCOMPARE(track.catalogPrivilege, quint32(0));
        }
        const auto completed = cloud.songs()->trackProjection("cloud-file:102").value();
        QCOMPARE(completed.hash, original.hash);
        QCOMPARE(completed.durationMs, original.durationMs);
        QCOMPARE(completed.catalogMetadata["source_file_name"],
                 original.catalogMetadata["source_file_name"]);
        QCOMPARE(completed.catalogMetadata["opaque"].toInt(), 42);
        QCOMPARE(CloudServiceTestAccess::file(cloud, 102)["sort_index"].toInt(), 102);
        QVERIFY(cloud.songs()->trackProjection(unmatchedId)->album.isEmpty());
        // A repeated song on a later page consumes shared cached facts, while
        // the first two files retain their completion through re-projection.
        CloudServiceTestAccess::acceptPage(
            cloud, {{"page", 2}, {"total", 4}, {"items", QJsonArray{file(104, "1")}}}, {});
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->count(), 4);
        QTRY_COMPARE(cloud.songs()->trackProjection("cloud-file:104")->album, QString("正式专辑"));
        QCOMPARE(cloud.songs()->trackProjection("cloud-file:102")->album, QString("正式专辑"));
        QCOMPARE(cloud.songs()->trackProjection(unmatchedId)->cover,
                 QString("https://example.test/cloud-artist.jpg"));
        QCOMPARE(cloud.songs()->selectedCount(), 1);
        QCOMPARE(cloud.songs()->item(0)["resourceId"].toString(), QString("1"));
        cloud.actions()->appendSong("cloud-file:102", false);
        QCOMPARE(playback.queue()->tracks().last().hash, original.hash);
        QCOMPARE(playback.queue()->tracks().last().album, QString("正式专辑"));
        QVERIFY(cloud.removeSongs({"cloud-file:102"}));
        const auto targets = CloudServiceTestAccess::deleteTargets(cloud);
        QCOMPARE(targets.size(), 1);
        QCOMPARE(targets[0].kvId, quint64(102));
        QCOMPARE(targets[0].albumAudioId, quint64(1));
        cloud.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void cloudMetadataRefreshRouteAndAccountScopes()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs);
        SongMetadataService metadata(api);
        RouteController router;
        CloudService cloud(api, playback, metadata, router, false);
        cloud.registerRoutes(router);
        QVERIFY(router.registerPage({"other",
                                     "/main/other",
                                     QUrl("qrc:/not-instantiated.qml"),
                                     {},
                                     true,
                                     true,
                                     false,
                                     {}}));
        QVERIFY(router.navigate("cloud"));
        CloudServiceTestAccess::enableMetadata(cloud);
        const QJsonObject page{
            {"page", 1},
            {"total", 1},
            {"items",
             QJsonArray{QJsonObject{{"file_id", 101},
                                    {"song", QJsonObject{{"id", "1"}, {"title", "Song"}}}}}}};
        const QJsonArray facts{
            QJsonObject{{"id", "1"}, {"album_id", "8"}, {"album_title", "新专辑"}}};
        CloudServiceTestAccess::acceptPage(cloud, page, {});
        const auto retired = CloudServiceTestAccess::metadataTicket(cloud);
        QVERIFY(retired);
        cloud.refresh();
        CloudServiceTestAccess::metadata(cloud, retired, facts);
        QVERIFY(cloud.songs()->trackProjection("1")->album.isEmpty());
        CloudServiceTestAccess::acceptPage(cloud, page, {});
        // Leave cancels both the page read and optional consumers.
        QVERIFY(router.navigate("other"));
        QCOMPARE(CloudServiceTestAccess::metadataTicket(cloud), quint64(0));
        SongMetadataServiceTestAccess::complete(metadata, {"1"}, facts);
        QVERIFY(cloud.songs()->trackProjection("1")->album.isEmpty());
        router.back();
        QTRY_COMPARE(cloud.songs()->trackProjection("1")->album, QString("新专辑"));
        CloudServiceTestAccess::acceptPage(cloud, page, {});
        const auto oldSession = CloudServiceTestAccess::metadataTicket(cloud);
        QVERIFY(oldSession);
        QVERIFY(api.setAccount(200, "other-offline-domain-fixture"));
        CloudServiceTestAccess::metadata(cloud, oldSession, facts);
        QCOMPARE(cloud.songs()->count(), 0);
        QCOMPARE(CloudServiceTestAccess::metadataTicket(cloud), quint64(0));
        cloud.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }

    void favoritesCompletesMetadataWithoutBlockingOrLosingPageFacts()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.registerRoutes(router);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        QVERIFY(router.navigate("favorites"));
        FavoritesServiceTestAccess::enablePaging(favorites);
        const auto entry = [](int id, int position) {
            return QJsonObject{
                {"song", QJsonObject{{"id", QString::number(id)},
                                     {"hash", QString(32, QChar('0' + id))},
                                     {"title", QString("Song %1").arg(id)},
                                     {"artists", QJsonArray{QJsonObject{{"name", "临时歌手"}}}},
                                     {"duration_ms", 123000},
                                     {"privilege", 0}}},
                {"metadata", QJsonObject{{"source_file_name", QString("原始 %1.mp3").arg(id)},
                                         {"filename_artist_name", "临时歌手"},
                                         {"opaque", QJsonObject{{"provider_fact", 19}}}}},
                {"file_id", 1000 + id},
                {"sort_index", position}};
        };
        const auto presentation = [](int id) {
            return QJsonObject{
                {"id", QString::number(id)},
                {"title", QString("Song %1").arg(id)},
                {"artists", QJsonArray{QJsonObject{{"id", 500 + id},
                                                   {"name", QString("正式歌手%1").arg(id)}}}},
                {"album_id", QString::number(8000 + id)},
                {"album_title", QString("正式专辑%1").arg(id)},
                {"cover_url", QString("https://example.test/%1.jpg").arg(id)},
                {"hash", "MUST-NOT-REPLACE"},
                {"privilege", 10},
                {"duration_ms", 999000}};
        };
        FavoritesServiceTestAccess::acceptSongs(favorites, {entry(4, 3), entry(3, 2)}, 4);
        const auto nextPage = FavoritesServiceTestAccess::songRequest(favorites);
        QVERIFY(nextPage);
        QVERIFY(FavoritesServiceTestAccess::metadataTicket(favorites));
        const auto original = favorites.songs()->trackProjection("3").value();
        favorites.songs()->toggleSelected("3");
        favorites.songs()->setQuery("正式歌手3");
        QCOMPARE(favorites.songs()->count(), 0);
        SongMetadataServiceTestAccess::complete(metadata, {"3", "4"}, {presentation(3)});
        QTRY_COMPARE(favorites.songs()->count(), 1);
        QCOMPARE(favorites.songs()->trackProjection("3")->album, QString("正式专辑3"));
        QCOMPARE(favorites.songs()->selectedCount(), 1);
        favorites.songs()->setQuery({});
        api.cancel(nextPage);
        FavoritesServiceTestAccess::acceptSongs(favorites, {entry(2, 1), entry(1, 0)}, 4, nextPage);
        QVERIFY(FavoritesServiceTestAccess::complete(favorites));
        QVERIFY(!favorites.loading()); // Optional completion is not pagination/loading.
        QVERIFY(FavoritesServiceTestAccess::metadataTicket(favorites));
        QCOMPARE(favorites.songs()->count(), 4);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(favorites.songs()->item(i)["resourceId"].toString(), QString::number(i + 1));
        QCOMPARE(favorites.songs()->trackProjection("3")->album, QString("正式专辑3"));
        SongMetadataServiceTestAccess::complete(metadata, {"1", "2"},
                                                {presentation(2), presentation(1)});
        QTRY_COMPARE(FavoritesServiceTestAccess::metadataTicket(favorites), quint64(0));
        const auto completed = favorites.songs()->trackProjection("3").value();
        QCOMPARE(completed.hash, original.hash);
        QCOMPARE(completed.durationMs, original.durationMs);
        QCOMPARE(completed.catalogPrivilege, original.catalogPrivilege);
        QCOMPARE(completed.catalogMetadata["source_file_name"],
                 original.catalogMetadata["source_file_name"]);
        QCOMPARE(completed.catalogMetadata["opaque"], original.catalogMetadata["opaque"]);
        QCOMPARE(completed.artistLinks()[0].toMap()["id"].toString(), QString("503"));
        QCOMPARE(favorites.songs()->selectedCount(), 1);
        const auto source = FavoritesServiceTestAccess::sourceEntry(favorites, "3");
        QCOMPARE(source["song"].toObject()["album_title"].toString(), QString("正式专辑3"));
        QCOMPARE(source["file_id"].toInt(), 1003);
        QCOMPARE(source["sort_index"].toInt(), 2);
        QCOMPARE(library.data(library.index(0), UserPlaylistModel::CoverUrlRole).toString(),
                 QString("https://example.test/1.jpg")); // Global position, not arrival order.
        favorites.actions()->appendSong("3", false);
        const auto queued = playback.queue()->tracks().last();
        QCOMPARE(queued.album, completed.album);
        QCOMPARE(queued.hash, original.hash);
        QCOMPARE(queued.catalogMetadata["source_file_name"],
                 original.catalogMetadata["source_file_name"]);
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        order.close();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void favoritesMetadataRefreshAccountAndCacheScopes()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.registerRoutes(router);
        QVERIFY(router.registerPage({"other",
                                     "/main/other",
                                     QUrl("qrc:/not-instantiated.qml"),
                                     {},
                                     true,
                                     true,
                                     false,
                                     {}}));
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        QVERIFY(router.navigate("favorites"));
        FavoritesServiceTestAccess::enablePaging(favorites);
        const QJsonObject row{
            {"song", QJsonObject{{"id", "1"}, {"title", "Song"}, {"hash", QString(32, 'a')}}},
            {"metadata", QJsonObject{{"source_file_name", "原始.mp3"}}},
            {"sort_index", 0}};
        const QJsonArray facts{
            QJsonObject{{"id", "1"},
                        {"album_id", "8"},
                        {"album_title", "新专辑"},
                        {"artists", QJsonArray{QJsonObject{{"id", 5}, {"name", "歌手"}}}},
                        {"cover_url", "https://example.test/new.jpg"}}};
        FavoritesServiceTestAccess::acceptSongs(favorites, {row}, 1);
        const auto retired = FavoritesServiceTestAccess::metadataTicket(favorites);
        QVERIFY(retired);
        favorites.refresh();
        const auto request = FavoritesServiceTestAccess::songRequest(favorites);
        QVERIFY(request);
        api.cancel(request);
        FavoritesServiceTestAccess::acceptSongs(favorites, {row}, 1, request);
        QVERIFY(FavoritesServiceTestAccess::metadataTicket(favorites) != retired);
        FavoritesServiceTestAccess::metadata(favorites, retired, facts);
        QVERIFY(favorites.songs()->trackProjection("1")->cover.isEmpty());
        QVERIFY(router.navigate("other"));
        QCOMPARE(FavoritesServiceTestAccess::metadataTicket(favorites), quint64(0));
        SongMetadataServiceTestAccess::complete(metadata, {"1"}, facts);
        QVERIFY(favorites.songs()->trackProjection("1")->cover.isEmpty());
        router.back();
        QTRY_COMPARE(favorites.songs()->trackProjection("1")->album, QString("新专辑"));
        favorites.refresh();
        const auto refreshed = FavoritesServiceTestAccess::songRequest(favorites);
        api.cancel(refreshed);
        FavoritesServiceTestAccess::acceptSongs(favorites, {row}, 1, refreshed);
        const auto oldSession = FavoritesServiceTestAccess::metadataTicket(favorites);
        QVERIFY(oldSession);
        QVERIFY(api.setAccount(200, "other-offline-domain-fixture"));
        FavoritesServiceTestAccess::metadata(favorites, oldSession, facts);
        QCOMPARE(favorites.songs()->count(), 0);
        QCOMPARE(FavoritesServiceTestAccess::metadataTicket(favorites), quint64(0));
        favorites.shutdown();
        metadata.shutdown();
        router.shutdown();
        order.close();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }

    void cloudUploadUnreadableTagsFallBackToFilename()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("Artist - Song.mp3");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("not decodable audio"), qint64(19));
        file.close();
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        QVERIFY(api.setNetworkTransport(sink.serverPort()));
        QVERIFY(api.setAccount(123, "local-fixture-token"));
        CloudUploadService upload(api, true);
        upload.selectFiles({QUrl::fromLocalFile(path)}, true);
        QTRY_COMPARE_WITH_TIMEOUT(upload.step(), QString("manual"), 5000);
        QCOMPARE(upload.total(), 1);
        QCOMPARE(upload.failed(), 0);
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::TitleRole).toString(),
                 QString("Song"));
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::ArtistRole).toString(),
                 QString("Artist"));
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QVERIFY(!sink.hasPendingConnections());
    }
    void cloudUploadInstantKeepsOriginalFileName()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString name = "歌手 - Song.v2.FLAC";
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("audio without tags") > 0);
        file.close();
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        QVERIFY(api.setNetworkTransport(sink.serverPort()));
        QVERIFY(api.setAccount(123, "local-fixture-token"));
        CloudUploadService upload(api, true);
        upload.selectFiles({QUrl::fromLocalFile(file.fileName())}, true);
        QTRY_COMPARE(upload.step(), QString("manual"));
        QCOMPARE(upload.manualFile().value("title").toString(), QString("Song.v2"));
        CloudUploadServiceTestAccess::candidates(upload);
        upload.uploadMatch(0);
        CloudUploadServiceTestAccess::complete(upload, {{"matches", QJsonArray{}}});
        CloudUploadServiceTestAccess::complete(upload, {{"authorization", "test-proof"}});
        CloudUploadServiceTestAccess::complete(
            upload, {{"x-bss-hash", "0123456789abcdef0123456789abcdef"}});
        const auto query =
            ApiClientTestAccess::request(api, CloudUploadServiceTestAccess::request(upload))
                .value("query")
                .toObject();
        QCOMPARE(query.value("stage").toString(), QString("add"));
        const auto entry = query.value("file").toObject();
        QCOMPARE(entry.value("name").toString(), name);
        QCOMPARE(entry.value("ext").toString(), QString("flac"));
        QCOMPARE(entry.value("author_name").toString(), QString("歌手"));
        QCOMPARE(entry.value("album_audio_id").toInteger(), 32100650);
        upload.stop();
    }
    void cloudUploadLookupLimiterAndAccountIsolation()
    {
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        QVERIFY(api.setNetworkTransport(sink.serverPort()));
        QVERIFY(api.setAccount(123, "local-fixture-token"));
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 1);
        const QJsonObject candidate{{"title", "Song"},
                                    {"hash", "0123456789abcdef0123456789abcdef"},
                                    {"audio_id", 20505418},
                                    {"id", "32100650"},
                                    {"artists", QJsonArray{QJsonObject{{"name", "Artist"}}}}};
        const QJsonObject response{{"page", QJsonObject{{"items", QJsonArray{candidate}}}}};
        upload.searchManual("Song", "Artist");
        QTRY_VERIFY_WITH_TIMEOUT(CloudUploadServiceTestAccess::request(upload) != 0, 1000);
        const auto first = CloudUploadServiceTestAccess::lastLookup(upload);
        CloudUploadServiceTestAccess::complete(upload, response);
        QCOMPARE(upload.candidates().size(), 1);
        upload.searchManual("Song", "Artist");
        QTRY_VERIFY(!upload.searching());
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QCOMPARE(CloudUploadServiceTestAccess::lastLookup(upload), first);
        upload.searchManual("Another song", "Artist");
        QTest::qWait(500);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QTRY_VERIFY_WITH_TIMEOUT(CloudUploadServiceTestAccess::request(upload) != 0, 2500);
        QVERIFY(CloudUploadServiceTestAccess::lastLookup(upload) - first >= 2000);
        CloudUploadServiceTestAccess::fail(upload, {{"kind", "http"},
                                                    {"code", 429},
                                                    {"retry_after_seconds", 90},
                                                    {"message", "rate limited"}});
        QVERIFY(upload.paused());
        QVERIFY(!upload.canResume());
        upload.resume();
        QTest::qWait(100);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        upload.stop();
        CloudUploadServiceTestAccess::seed(upload, 1);
        upload.searchManual("New batch song", "Artist");
        QTest::qWait(100);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QVERIFY(upload.searching());
        api.advanceSession();
        QVERIFY(!upload.busy());
        QCOMPARE(upload.total(), 0);
        QVERIFY(upload.candidates().isEmpty());
    }
    void cloudUploadUnknownWriteNeverReplays()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("song.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(1152044, 'x'));
        file.close();
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        api.setNetworkTransport(sink.serverPort());
        api.setAccount(123, "local-fixture-token");
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 2, "uploading", file.fileName());
        CloudUploadServiceTestAccess::advance(upload);
        QVERIFY(CloudUploadServiceTestAccess::request(upload));
        CloudUploadServiceTestAccess::complete(upload, {{"authorization", "test-proof"}});
        CloudUploadServiceTestAccess::complete(
            upload, {{"upload_id", "test-session"}, {"external_host", "https://bss.kugou.com"}});
        CloudUploadServiceTestAccess::complete(upload,
                                               {{"partnumber", 1}, {"total_length", 1048576}});
        CloudUploadServiceTestAccess::complete(upload,
                                               {{"partnumber", 2}, {"total_length", 1152044}});
        CloudUploadServiceTestAccess::complete(
            upload, {{"x-bss-filename", "0123456789abcdef0123456789abcdef"}});
        const auto query =
            ApiClientTestAccess::request(api, CloudUploadServiceTestAccess::request(upload))
                .value("query")
                .toObject();
        QCOMPARE(query.value("stage").toString(), QString("add"));
        QCOMPARE(query.value("file").toObject().value("name").toString(),
                 QString("Artist - Song.wav"));
        CloudUploadServiceTestAccess::fail(upload, {{"kind", "transport"}, {"message", "timeout"}});
        QVERIFY(upload.paused());
        QCOMPARE(upload.failed(), 1);
        QCOMPARE(CloudUploadServiceTestAccess::position(upload), 1);
        upload.resume();
        QVERIFY(CloudUploadServiceTestAccess::request(upload));
        QCOMPARE(CloudUploadServiceTestAccess::position(upload), 1);
        upload.stop();
        QVERIFY(!upload.busy());
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QTest::qWait(100);
        QCOMPARE(upload.succeeded(), 0);
    }

    void cloudUploadVerificationCompletesWithoutReplay()
    {
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        api.setNetworkTransport(sink.serverPort());
        api.setAccount(123, "local-fixture-token");
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 1);
        upload.searchManual("Song", "Artist");
        QTRY_VERIFY(CloudUploadServiceTestAccess::request(upload));
        const auto id = CloudUploadServiceTestAccess::request(upload);
        ApiClientTestAccess::challenge(api, id);
        QVERIFY(upload.paused());
        QVERIFY(!upload.canResume());
        ApiClientTestAccess::verified(api, id);
        QVERIFY(upload.paused());
        QVERIFY(!ApiClientTestAccess::replayExists(api, id));
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        upload.stop();
    }
    void cloudUploadCancellationDuringVerificationStaysCancelled()
    {
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        api.setNetworkTransport(sink.serverPort());
        api.setAccount(123, "local-fixture-token");
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading");
        CloudUploadServiceTestAccess::auth(upload);
        const auto id = CloudUploadServiceTestAccess::request(upload);
        QVERIFY(id);
        ApiClientTestAccess::challenge(api, id);
        QVERIFY(upload.paused());
        upload.stop();
        QVERIFY(!upload.busy());
        QCOMPARE(upload.failed(), 0);
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::StateRole).toString(),
                 QString("cancelled"));
    }
    void cloudUploadVerifiedFileWaitsForExplicitContinue()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("test.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        api.setNetworkTransport(sink.serverPort());
        api.setAccount(123, "local-fixture-token");
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading", file.fileName());
        CloudUploadServiceTestAccess::auth(upload);
        const auto id = CloudUploadServiceTestAccess::request(upload);
        QVERIFY(id);
        ApiClientTestAccess::challenge(api, id);
        ApiClientTestAccess::verified(api, id);
        QVERIFY(upload.paused());
        QCOMPARE(upload.failed(), 0);
        QCOMPARE(CloudUploadServiceTestAccess::position(upload), 0);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QVERIFY(!ApiClientTestAccess::replayExists(api, id));
        QVERIFY(!upload.canResume());
        upload.resume();
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        CloudUploadServiceTestAccess::expireCooldown(upload);
        upload.resume();
        QVERIFY(CloudUploadServiceTestAccess::request(upload) != 0);
        QVERIFY(CloudUploadServiceTestAccess::request(upload) != id);
        upload.stop();
    }
    void cloudUploadHashMatchFillsOnlyMissingFacts()
    {
        ApiClient api;
        CloudUploadService upload(api, false);
        CloudUploadServiceTestAccess::seed(upload, 1);
        const auto name = upload.data(upload.index(0), CloudUploadService::FileNameRole);
        CloudUploadServiceTestAccess::matchHash(upload, false);
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::ArtistRole).toString(),
                 QString("歌手 Artist"));
        CloudUploadServiceTestAccess::matchHash(upload, true);
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::ArtistRole).toString(),
                 QString("Matched Artist"));
        QCOMPARE(CloudUploadServiceTestAccess::standardHash(upload),
                 QString("abcdef0123456789abcdef0123456789ab"));
        QCOMPARE(upload.data(upload.index(0), CloudUploadService::FileNameRole), name);
        QVERIFY(upload.data(upload.index(0), CloudUploadService::MatchedRole).toBool());
    }
    void cloudUploadPartsStayInHostAndRespectSnapshot()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("part.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray bytes(CloudUploadFile::PartBytes + 13, 'x');
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        const CloudUploadFile::Snapshot snapshot{
            path, bytes.size(), QFileInfo(path).lastModified().toMSecsSinceEpoch()};
        std::atomic_bool canceled{false};
        auto first = CloudUploadFile::readPart(snapshot, 1, canceled);
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        QCOMPARE(QByteArray::fromBase64(first.encoded), bytes.left(CloudUploadFile::PartBytes));
        QCOMPARE(QByteArray::fromBase64(CloudUploadFile::readPart(snapshot, 2, canceled).encoded),
                 bytes.right(13));
        QVERIFY(!CloudUploadFile::readPart(snapshot, 0, canceled).error.isEmpty());
        QVERIFY(!CloudUploadFile::readPart(snapshot, 3, canceled).error.isEmpty());
        canceled.store(true);
        QVERIFY(CloudUploadFile::readPart(snapshot, 1, canceled).encoded.isEmpty());
        canceled.store(false);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("changed");
        file.close();
        QVERIFY(!CloudUploadFile::readPart(snapshot, 1, canceled).error.isEmpty());
    }
    void cloudUploadBinaryPartReachesApiWithoutLocalPath()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("part.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray payload(1024 * 1024, 'x');
        QCOMPARE(file.write(payload), payload.size());
        file.close();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray request;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, &server,
                    [&, socket] { request += socket->readAll(); });
        });
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(server.serverPort()));
        QVERIFY(api.initializeRuntime());
        QVERIFY(api.setAccount(123, "fixture-token"));
        CloudUploadService upload(api, true);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading", path);
        CloudUploadServiceTestAccess::readPart(upload);
        QTRY_VERIFY_WITH_TIMEOUT(request.contains("\r\n\r\n") &&
                                     request.size() - request.indexOf("\r\n\r\n") - 4 >=
                                         payload.size(),
                                 10000);
        QCOMPARE(request.mid(request.indexOf("\r\n\r\n") + 4), payload);
        QVERIFY(request.startsWith("POST "));
        QVERIFY(!request.left(request.indexOf("\r\n\r\n")).contains(path.toUtf8()));
        upload.stop();
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
    }
    void cloudUploadPartCancellationAndAccountIsolation()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("part.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(1024 * 1024, 'x'));
        file.close();
        ApiClient api;
        CloudUploadService upload(api, false);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading", path);
        CloudUploadServiceTestAccess::readPart(upload);
        upload.stop();
        QTRY_VERIFY(!CloudUploadServiceTestAccess::reading(upload));
        QTest::qWait(30);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
        QCOMPARE(upload.succeeded(), 0);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading", path);
        CloudUploadServiceTestAccess::readPart(upload);
        api.setAccount(123, "fixture-session");
        QTRY_VERIFY(!CloudUploadServiceTestAccess::reading(upload));
        QTest::qWait(30);
        QCOMPARE(upload.total(), 0);
        QCOMPARE(CloudUploadServiceTestAccess::request(upload), quint64(0));
    }
    void cloudUploadSuccessDoesNotRequireOptionalRows()
    {
        ApiClient api;
        CloudUploadService upload(api, false);
        CloudUploadServiceTestAccess::seed(upload, 1, "uploading");
        CloudUploadServiceTestAccess::acknowledge(upload);
        QCOMPARE(upload.succeeded(), 1);
        QTRY_COMPARE(upload.phase(), QString("done"));
    }
    void cloudUploadMatchesEachFileByDuration_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("files") << QString("files");
        QTest::newRow("folder") << QString("folder");
        QTest::newRow("manual") << QString("manual");
    }
    void cloudUploadMatchesEachFileByDuration()
    {
        QFETCH(QString, mode);
        QTemporaryDir dir;
        QList<QUrl> files;
        for (int seconds : {6, 10}) {
            const auto folder = QString::number(seconds);
            QVERIFY(QDir(dir.path()).mkdir(folder));
            QFile file(dir.filePath(folder + "/Artist - Song.wav"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            const auto wav = CloudUploadServiceTestAccess::wave(seconds);
            QCOMPARE(file.write(wav), wav.size());
            files << QUrl::fromLocalFile(file.fileName());
        }
        QTcpServer sink;
        QVERIFY(sink.listen(QHostAddress::LocalHost));
        ApiClient api;
        QVERIFY(api.setNetworkTransport(sink.serverPort()));
        QVERIFY(api.setAccount(123, "local-fixture-token"));
        CloudUploadService upload(api, true);
        if (mode == "manual") {
            upload.selectFiles({files.last()}, true);
            QTRY_COMPARE(upload.step(), QString("manual"));
            upload.searchManual("Song", "Artist");
        } else {
            if (mode == "folder")
                upload.selectFolder(QUrl::fromLocalFile(dir.path()));
            else
                upload.selectFiles(files, false);
            QTRY_COMPARE(upload.phase(), QString("matching"));
        }
        const QJsonObject longer{
            {"id", "101"},          {"audio_id", 11},
            {"hash", "long"},       {"title", "Song (Live)"},
            {"duration_ms", 10000}, {"artists", QJsonArray{QJsonObject{{"name", "Artist"}}}}};
        auto shorter = longer;
        shorter.insert("title", "Song");
        shorter.insert("hash", "short");
        shorter.insert("id", "102");
        shorter.insert("audio_id", 12);
        shorter.insert("duration_ms", 7000);
        // Both files share the same cached page. Both versions are within five seconds.
        CloudUploadServiceTestAccess::complete(
            upload, {{"page", QJsonObject{{"items", QJsonArray{longer, shorter}}}}});
        if (mode == "manual") {
            upload.uploadMatch(1);
            QCOMPARE(CloudUploadServiceTestAccess::matchedId(upload, files.last()), QString("102"));
        } else {
            QTRY_COMPARE(upload.phase(), QString("uploading"));
            QCOMPARE(CloudUploadServiceTestAccess::matchedId(upload, files.first()),
                     QString("102"));
            QCOMPARE(CloudUploadServiceTestAccess::matchedId(upload, files.last()), QString("101"));
        }
        upload.stop();
    }
    void cloudUploadDurationRespectsIdentityAndTies()
    {
        CloudUploadService::File file;
        file.title = "Song";
        file.artist = "Artist";
        file.duration = 200000;
        const auto song = [](int ms, QString artist = "Artist") {
            return QJsonObject{{"hash", "test"},
                               {"title", "Song"},
                               {"duration_ms", ms},
                               {"artists", QJsonArray{QJsonObject{{"name", artist}}}}};
        };
        const auto first = song(204000), second = song(196000);
        const auto pick = [&](QJsonArray items) {
            return CloudUploadServiceTestAccess::bestMatch(file, items);
        };
        QCOMPARE(pick({song(200000, "Artist & Guest"), first}), first);
        QCOMPARE(pick({song(0), first}), first);
        QCOMPARE(pick({first, second}), first);
        QCOMPARE(pick({second, first}), second);
        QCOMPARE(pick({song(244000), song(221000)}), song(221000));
        file.duration = 0;
        QCOMPARE(pick({first, song(200000)}), first);
    }
    void cloudUploadMatchingRejectsUnrelatedVersions()
    {
        const auto song = [](QString title, QString artist) {
            return QJsonObject{{"title", title},
                               {"artists", QJsonArray{QJsonObject{{"name", artist}}}}};
        };
        QVERIFY(CloudUploadServiceTestAccess::acceptable("Song (Live)", "Artist",
                                                         song("Song", "Artist")));
        QVERIFY(!CloudUploadServiceTestAccess::acceptable(
            "Song", "Artist", song("Song extended completely unrelated version", "Someone")));
        QVERIFY(!CloudUploadServiceTestAccess::acceptable("Song", "Artist",
                                                          song("Another work", "Artist")));
    }

    void cloudUploadProductionDialogLifecycle()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api;
        QVERIFY(
            api.setNetworkTransport(1)); // Deterministic failed search; never use the public API.
        api.setAccount(123, "local-fixture-token");
        CloudUploadService upload(api, false);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &e : errors)
                warnings << e.toString();
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Cloud
import EchoMusic.Controls
import EchoMusic.Theme
ApplicationWindow {
 id: window
 required property CloudUploadService service
 visible: true; width: 900; height: 740
 Rectangle {anchors.fill: parent; color: Theme.main}
 EchoPopupLoader {id: owner; objectName: "uploadOwner"; hostItem: window.contentItem; sourceComponent: Component {CloudUploadDialog {service: window.service}}}
 function showUpload() {owner.open()}
 function hideUpload() {owner.close()}
 Connections {
  target: owner.item
  function onClosed() {console.info("upload surface closed",window.visible,window.visibility,window.active,window.contentItem.enabled,window.service.phase)}
 }
 onVisibleChanged: console.info("upload window visible",visible)
})",
                          QUrl("qrc:/cloud-upload-production.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"service", QVariant::fromValue(&upload)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *owner = root->findChild<QObject *>("uploadOwner");
        QVERIFY(owner);
        QVERIFY(!owner->property("item").value<QObject *>());
        const auto artifacts = qEnvironmentVariable("ECHO_CLOUD_UPLOAD_ARTIFACTS");
        if (!artifacts.isEmpty())
            QDir().mkpath(artifacts);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
            for (const double zoom : {1., 1.25}) {
                theme.setMode(mode);
                QVERIFY(QMetaObject::invokeMethod(root.data(), "showUpload"));
                QPointer<QObject> popup;
                QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
                popup->setProperty("uiScale", zoom);
                QTRY_VERIFY(popup && popup->property("opened").toBool());
                if (mode == ThemeStore::Light && zoom == 1.) {
                    for (const auto name : {"cloudUploadFileOwner", "cloudUploadFolderOwner"}) {
                        window->raise();
                        window->requestActivate();
                        QVERIFY(QTest::qWaitForWindowActive(window));
                        QVERIFY2(popup,
                                 "Upload popup closed while restoring the native picker host");
                        QPointer<QObject> pickerOwner = popup->findChild<QObject *>(name);
                        QVERIFY(pickerOwner);
                        QVERIFY(!pickerOwner->property("item").value<QObject *>());
                        for (int cycle = 0; cycle < 2; ++cycle) {
                            QVERIFY2(popup && pickerOwner,
                                     "Upload popup was disposed between native picker cycles");
                            QVERIFY(QMetaObject::invokeMethod(pickerOwner, "open"));
                            QPointer<QObject> picker;
                            QTRY_VERIFY(
                                (picker = pickerOwner->property("item").value<QObject *>()));
                            QTRY_VERIFY(picker && picker->property("visible").toBool());
                            QPointer<QObject> released = picker;
                            QVERIFY(QMetaObject::invokeMethod(pickerOwner, "close"));
                            QTRY_VERIFY(released.isNull());
                            QVERIFY2(popup,
                                     "Upload popup closed when its native picker was cancelled");
                        }
                    }
                }
                QTest::qWait(100);
                QVERIFY(popup);
                QVERIFY(popup->property("height").toReal() <= 560);
                QVERIFY(popup->property("width").toReal() <= 460);
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/pick-%1-%2.png").arg(int(mode)).arg(zoom)));
                QPointer<QObject> gone = popup;
                QVERIFY(QMetaObject::invokeMethod(root.data(), "hideUpload"));
                QTRY_VERIFY(gone.isNull());
            }
        CloudUploadServiceTestAccess::seed(upload, 10000, "matching");
        QVERIFY(QMetaObject::invokeMethod(root.data(), "showUpload"));
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
        QTRY_VERIFY(popup && popup->property("opened").toBool());
        QTest::qWait(100);
        std::function<QQuickItem *(QQuickItem *, QString)> find = [&](QQuickItem *i,
                                                                      QString n) -> QQuickItem * {
            if (i->objectName() == n)
                return i;
            for (auto *c : i->childItems())
                if (auto *v = find(c, n))
                    return v;
            return nullptr;
        };
        auto *list = find(window->contentItem(), "cloudUploadFiles");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 10000);
        std::function<int(QQuickItem *)> rows = [](QQuickItem *) { return 0; };
        rows = [&](QQuickItem *item) {
            int count = item->property("uploadState").isValid() ? 1 : 0;
            for (auto *child : item->childItems())
                count += rows(child);
            return count;
        };
        const auto delegates = rows(list);
        QVERIFY(delegates > 0 && delegates < 32);
        qInfo() << "Cloud upload model rows=10000 instantiated delegates=" << delegates;
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/progress-virtualized.png"));
        QVERIFY(popup);
        auto *backgroundOwner = popup->findChild<QObject *>("cloudUploadBackgroundOwner");
        QVERIFY(backgroundOwner);
        QVERIFY(!backgroundOwner->property("item").value<QObject *>());
        QVERIFY(QMetaObject::invokeMethod(popup, "requestDismiss"));
        QPointer<QObject> background;
        QTRY_VERIFY((background = backgroundOwner->property("item").value<QObject *>()));
        QTRY_VERIFY(background && background->property("opened").toBool());
        QTest::qWait(100); // Allow the nested popup to polish before pointer input.
        auto *check = find(window->contentItem(), "cloudUploadReminderCheck"),
             *label = find(window->contentItem(), "cloudUploadReminderLabel");
        QVERIFY(check && label);
        QTRY_VERIFY(label->width() > 100 && label->height() >= 18);
        QCOMPARE(check->width(), 18.);
        QCOMPARE(label->mapToScene({0, 0}).x() - check->mapToScene({check->width(), 0}).x(), 8.);
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/background-before-label.png"));
        qInfo() << "Reminder geometry" << check->size() << label->size()
                << label->mapToScene({label->width() / 2, label->height() / 2})
                << label->isVisible() << label->isEnabled();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          label->mapToScene({label->width() / 2, label->height() / 2}).toPoint());
        QVERIFY(popup->property("backgroundDraft").toBool());
        QPointer<QObject> nested = background;
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/background-confirm.png"));
        QPointer<QObject> gone = popup;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "hideUpload"));
        QTRY_VERIFY(gone.isNull());
        QTRY_VERIFY(nested.isNull());
        QVERIFY(upload.busy());
        QCOMPARE(upload.total(), 10000);
        upload.stop();
        QVERIFY(!upload.busy());
        upload.reset();
        CloudUploadServiceTestAccess::seed(upload, 1);
        CloudUploadServiceTestAccess::candidates(upload);
        QVERIFY(QMetaObject::invokeMethod(root.data(), "showUpload"));
        QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
        QTRY_VERIFY(popup && popup->property("opened").toBool());
        auto *form = find(window->contentItem(), "cloudUploadManualForm");
        QVERIFY(form);
        form->setProperty("querySignature", upload.manualFile().value("title").toString() + "\n" +
                                                upload.manualFile().value("artist").toString());
        auto *results = find(window->contentItem(), "cloudUploadResults");
        QVERIFY(results);
        QTRY_VERIFY(results->isVisible());
        QCOMPARE(results->property("count").toInt(), 1);
        QTest::qWait(100);
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/manual-results.png"));
        // Regression: edits in the manual form must survive the service-wide
        // `changed` emissions a manual search fires; the fields are seeded
        // from the embedded tags once, never re-bound.
        auto *titleField = find(window->contentItem(), "cloudUploadManualTitle");
        QVERIFY(titleField);
        QCOMPARE(titleField->property("text").toString(),
                 upload.manualFile().value("title").toString());
        QVERIFY(QMetaObject::invokeMethod(titleField, "forceActiveFocus"));
        for (const auto ch : QStringLiteral(" Remix"))
            QTest::keyClick(window, ch.toLatin1());
        const auto editedTitle = titleField->property("text").toString();
        QVERIFY(editedTitle != upload.manualFile().value("title").toString());
        auto *searchButton = find(window->contentItem(), "cloudUploadSearch");
        QVERIFY(searchButton);
        QVERIFY(searchButton->isEnabled());
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            searchButton->mapToScene({searchButton->width() / 2, searchButton->height() / 2})
                .toPoint());
        QVERIFY(upload.searching());
        QCOMPARE(titleField->property("text").toString(), editedTitle);
        QTRY_VERIFY(upload.paused());
        QCOMPARE(titleField->property("text").toString(), editedTitle);
        upload.stop();
        QVERIFY(!upload.busy());
        QCOMPARE(titleField->property("text").toString(), editedTitle);
        gone = popup;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "hideUpload"));
        QTRY_VERIFY(gone.isNull());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "showUpload"));
        QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
        QTRY_VERIFY(popup && popup->property("opened").toBool());
        api.advanceSession();
        gone = popup;
        QTRY_VERIFY(gone.isNull());
        QVERIFY(!upload.busy());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join("\n")));
    }

    void liveCloudUploadThroughProductionService()
    {
        if (!qEnvironmentVariableIsSet("ECHO_LIVE_CLOUD_UPLOAD"))
            QSKIP("Opt-in authorized generated-file upload with cleanup");
        QJsonObject snapshot;
        const QString connection = "cloud-upload-read-only-oracle";
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(QDir::homePath() +
                               "/Library/Application Support/echo-music/echomusic.sqlite");
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
            QVERIFY(db.open() && db.transaction());
            QSqlQuery query(db);
            query.prepare("SELECT value_json FROM app_kv WHERE key=?");
            for (const auto &key : {"pinia:user", "pinia:device"}) {
                query.bindValue(0, key);
                QVERIFY(query.exec() && query.next());
                snapshot.insert(
                    key,
                    QJsonDocument::fromJson(query.value(0).toByteArray()).object().value("info"));
                query.finish();
            }
            db.rollback();
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);
        const auto user = snapshot.value("pinia:user").toObject(),
                   device = snapshot.value("pinia:device").toObject();
        DeviceIdentity identity{device.value("mid").toVariant().toString(),
                                device.value("dfid").toString(),
                                device.value("guid").toString(),
                                device.value("mac").toString(),
                                "EchoMusicNext",
                                device.value("uuid").toString(),
                                device.value("renderFingerprint").toString()};
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(identity);
        QVERIFY(api.setAccount(user.value("userid").toVariant().toULongLong(),
                               user.value("token").toString(), user.value("t1").toString()));
        QVERIFY(api.setNetworkTimeout(60));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        auto request = [&](std::function<quint64()> submit) -> QJsonObject {
            QSignalSpy ok(&api, &ApiClient::succeeded), bad(&api, &ApiClient::failed);
            const auto id = submit();
            if (!id)
                return {};
            QElapsedTimer deadline;
            deadline.start();
            while (deadline.elapsed() < 65000) {
                for (const auto &row : ok)
                    if (row[0].toULongLong() == id)
                        return QJsonDocument::fromJson(row[1].toByteArray()).object();
                for (const auto &row : bad)
                    if (row[0].toULongLong() == id)
                        return {};
                QTest::qWait(10);
            }
            api.cancel(id);
            return {};
        };
        auto wav = CloudUploadServiceTestAccess::wave(6);
        const auto unique = QUuid::createUuid().toRfc4122();
        memcpy(wav.data() + wav.size() - 16, unique.constData(), 16);
        const QString hash =
            QString::fromLatin1(QCryptographicHash::hash(wav, QCryptographicHash::Md5).toHex());
        const QString title = "EchoMusicNextUpload " + hash.left(8);
        const QString fileName = title + ".wav";
        const auto path = dir.filePath(fileName);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(wav), wav.size());
        file.close();
        wav.clear();
        const auto generated = [&](const QJsonObject &row) {
            // Also clean up the old title-only spelling if the regression returns.
            const auto name = row.value("source_file_name").toString();
            return (name == fileName || name == title) &&
                   row.value("song").toObject().value("hash").toString().compare(
                       hash, Qt::CaseInsensitive) == 0;
        };
        bool cleaned = false;
        bool instantNameConfirmed = false;
        auto cleanup = [&] {
            QTest::qWait(2100);
            const auto list = request([&] { return api.userCloud(1, 100); });
            if (list.isEmpty())
                return false;
            QList<ApiClient::CloudDeleteTarget> targets;
            for (const auto &v : list.value("page").toObject().value("items").toArray()) {
                const auto row = v.toObject();

                if (generated(row)) {
                    instantNameConfirmed |= row.value("source_file_name").toString() == fileName;
                    targets.append(
                        {quint64(row.value("file_id").toInteger()),
                         row.value("song").toObject().value("id").toVariant().toULongLong()});
                }
            }
            if (!targets.isEmpty()) {
                QTest::qWait(2100);
                if (request([&] { return api.userCloudDelete(targets); }).isEmpty())
                    return false;
            }
            QTest::qWait(2100);
            const auto final = request([&] { return api.userCloud(1, 100); });
            if (final.isEmpty())
                return false;
            for (const auto &v : final.value("page").toObject().value("items").toArray()) {
                const auto row = v.toObject();
                if (generated(row))
                    return false;
            }
            return true;
        };
        const auto guard = qScopeGuard([&] {
            if (!cleaned && !cleanup())
                QTest::qFail("Generated upload cleanup could not be confirmed", __FILE__, __LINE__);
        });
        QList<qint64> lookups;
        CloudUploadService upload(api, true);
        connect(&upload, &CloudUploadService::changed, &upload, [&] {
            const auto t = CloudUploadServiceTestAccess::lastLookup(upload);
            if (t >= 0 && (lookups.isEmpty() || lookups.last() != t))
                lookups << t;
        });
        upload.selectFiles({QUrl::fromLocalFile(path)});
        QTRY_VERIFY_WITH_TIMEOUT(!upload.busy() || upload.paused(), 180000);
        QVERIFY2(!upload.paused(), qPrintable(upload.errorMessage()));
        QCOMPARE(upload.succeeded(), 1);
        QCOMPARE(upload.failed(), 0);
        QCOMPARE(upload.instant(), 0);
        QVERIFY(lookups.size() >= 2);
        for (int i = 1; i < lookups.size(); ++i)
            QVERIFY(lookups[i] - lookups[i - 1] >= 2000);
        QTest::qWait(2100);
        const auto listed = request([&] { return api.userCloud(1, 100); });
        QVERIFY(!listed.isEmpty());
        bool found = false;
        for (const auto &v : listed.value("page").toObject().value("items").toArray()) {
            const auto row = v.toObject();
            if (generated(row)) {
                QCOMPARE(row.value("source_file_name").toString(), fileName);
                QCOMPARE(row.value("extension").toString(), QString("wav"));
                found = true;
            }
        }
        QVERIFY(found);
        upload.selectFiles({QUrl::fromLocalFile(path)});
        QTRY_VERIFY_WITH_TIMEOUT(!upload.busy() || upload.paused(), 180000);
        QVERIFY2(!upload.paused(), qPrintable(upload.errorMessage()));
        QCOMPARE(upload.succeeded(), 1);
        QCOMPARE(upload.instant(), 1);
        cleaned = cleanup();
        QVERIFY(cleaned);
        QVERIFY(instantNameConfirmed);
        qInfo() << "LIVE cloud upload two_parts=true instant=true lookup_interval_ms>=2000 "
                   "cleanup=true";
    }
    void liveFavoritesLoadsWithoutScrolling()
    {
        if (!qEnvironmentVariableIsSet("ECHO_CATALOG_TABS_LIVE"))
            QSKIP("Opt-in current-account read-only favorites chain");
        QJsonObject snapshot;
        const auto connection = QStringLiteral("favorites-native-read-only-oracle");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(QDir::homePath() +
                               "/Library/Application Support/echo-music/echomusic.sqlite");
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
            QVERIFY(db.open() && db.transaction());
            QSqlQuery read(db);
            read.prepare("SELECT value_json FROM app_kv WHERE key=?");
            for (const auto &key : {"pinia:user", "pinia:device"}) {
                read.bindValue(0, key);
                QVERIFY(read.exec() && read.next());
                snapshot.insert(key, QJsonDocument::fromJson(read.value(0).toByteArray()).object());
                read.finish();
            }
            db.rollback();
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);
        const auto user = snapshot.value("pinia:user").toObject().value("info").toObject();
        const auto device = snapshot.value("pinia:device").toObject().value("info").toObject();
        QVERIFY(!user.value("token").toString().isEmpty());
        DeviceIdentity identity{device.value("mid").toVariant().toString(),
                                device.value("dfid").toString(),
                                device.value("guid").toString(),
                                device.value("mac").toString(),
                                "EchoMusicNext",
                                device.value("uuid").toString(),
                                device.value("renderFingerprint").toString()};
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(identity);
        QVERIFY(api.setAccount(user.value("userid").toVariant().toULongLong(),
                               user.value("token").toString(), user.value("t1").toString()));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService songMetadata(api);
        FavoritesService favorites(api, playback, library, order, songMetadata, router, true);
        favorites.registerRoutes(router);
        QSignalSpy metadataReady(&songMetadata, &SongMetadataService::completed);
        QVERIFY(router.navigate("favorites"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !favorites.loading() && FavoritesServiceTestAccess::complete(favorites), 45000);
        QVERIFY2(favorites.errorMessage().isEmpty(), qPrintable(favorites.errorMessage()));
        QVERIFY(!favorites.hasMore());
        QVERIFY(favorites.songs()->count() > 300);
        QCOMPARE(favorites.songs()->count(), FavoritesServiceTestAccess::received(favorites));
        QVERIFY(FavoritesServiceTestAccess::positionsOrdered(favorites));
        QTRY_COMPARE_WITH_TIMEOUT(FavoritesServiceTestAccess::metadataTicket(favorites), quint64(0),
                                  45000);
        QVERIFY(FavoritesServiceTestAccess::metadataRequestedCount(favorites) > 0);
        int completedFacts = 0;
        for (const auto &result : metadataReady)
            completedFacts += result[1].value<QJsonArray>().size();
        QVERIFY(completedFacts > 0);
        qInfo() << "LIVE favorites complete rows=" << favorites.songs()->count()
                << "global_positions_ordered=true without_scroll=true metadata_requested="
                << FavoritesServiceTestAccess::metadataRequestedCount(favorites)
                << "metadata_completed=" << completedFacts;
        favorites.shutdown();
        metadataReady.clear();
        CloudService cloud(api, playback, songMetadata, router, true);
        cloud.registerRoutes(router);
        QVERIFY(router.navigate("cloud"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !cloud.loading() && (!cloud.hasMore() || !cloud.errorMessage().isEmpty()), 45000);
        QVERIFY2(cloud.errorMessage().isEmpty(), qPrintable(cloud.errorMessage()));
        QVERIFY(cloud.songs()->count() > 0);
        QTRY_COMPARE_WITH_TIMEOUT(CloudServiceTestAccess::metadataTicket(cloud), quint64(0), 45000);
        int cloudFacts = 0;
        for (const auto &result : metadataReady)
            cloudFacts += result[1].value<QJsonArray>().size();
        qInfo() << "LIVE cloud complete_without_scroll rows=" << cloud.songs()->count()
                << "metadata_consumers=" << metadataReady.size()
                << "metadata_completed=" << cloudFacts;
        cloud.shutdown();
        router.shutdown();
        order.close();
        mutations.cancel();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void favoritesAutomaticallyCompletesAndOrdersAcrossPages()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "control-fixture-never-a-real-credential"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService songMetadata(api);
        FavoritesService favorites(api, playback, library, order, songMetadata, router, false);
        favorites.registerRoutes(router);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        QVERIFY(router.navigate("favorites"));
        FavoritesServiceTestAccess::enablePaging(favorites);
        const auto row = [](int id, int position) {
            return QJsonObject{
                {"song",
                 QJsonObject{{"id", QString::number(id)}, {"title", QString("Song %1").arg(id)}}},
                {"sort_index", position},
                {"metadata", QJsonObject{{"source_file_name", QString("Raw %1.mp3").arg(id)}}}};
        };
        FavoritesServiceTestAccess::acceptSongs(favorites, {row(4, 3), row(3, 2)}, 4);
        QCOMPARE(favorites.songs()->count(), 2);
        QCOMPARE(favorites.songs()->item(0).value("resourceId").toString(), QString("3"));
        QVERIFY(!FavoritesServiceTestAccess::complete(favorites));
        // No scrolling/loadMore call: accept schedules the next typed API read.
        auto request = FavoritesServiceTestAccess::songRequest(favorites);
        QVERIFY(request);
        const auto query = ApiClientTestAccess::request(api, request).value("query").toObject();
        QCOMPARE(query.value("page").toInt(), 2);
        QCOMPARE(query.value("page_size").toInt(), 300);
        api.cancel(request);
        favorites.songs()->toggleSelected("3");
        FavoritesServiceTestAccess::acceptSongs(favorites, {row(2, 1), row(1, 0)}, 4, request);
        QVERIFY(FavoritesServiceTestAccess::complete(favorites));
        QVERIFY(!favorites.hasMore());
        QCOMPARE(favorites.songs()->count(), 4);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(favorites.songs()->item(i).value("resourceId").toString(),
                     QString::number(i + 1));
        QCOMPARE(favorites.songs()->selectedCount(), 1);
        api.advanceSession();
        QCOMPARE(favorites.songs()->count(), 0);
        favorites.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void pendingLibraryReadsKeepHeadersAndSharedSkeletonsVisible_data()
    {
        QTest::addColumn<QString>("route");
        QTest::addColumn<QString>("tab");
        for (const auto &tab : {"songs", "singers", "users", "albums", "audiobooks", "videos"})
            QTest::newRow(qPrintable(QString("favorites-") + tab))
                << QString("favorites") << QString(tab);
        QTest::newRow("cloud-songs") << QString("cloud") << QString("songs");
        QTest::newRow("purchased-songs") << QString("purchased") << QString("songs");
        QTest::newRow("purchased-albums") << QString("purchased") << QString("albums");
    }
    void pendingLibraryReadsKeepHeadersAndSharedSkeletonsVisible()
    {
        QFETCH(QString, route);
        QFETCH(QString, tab);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("ui/motionEnabled", false);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-loading-fixture"));
        int reads = 0;
        const auto interceptor =
            api.addInterceptor(1, [&](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
                ++reads;
                return std::function<void()>{};
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, "我喜欢的音乐", 1, 0, 7);
        if (route != "favorites" || (tab != "albums" && tab != "audiobooks"))
            UserPlaylistModelTestAccess::ready(library);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService metadata(api);
        FavoritesService favorites(api, playback, library, order, metadata, router, true);
        CloudService cloud(api, playback, metadata, router, true);
        PurchasedService purchased(api, playback, router, true);
        favorites.registerRoutes(router);
        cloud.registerRoutes(router);
        purchased.registerRoutes(router);
        ThemeStore theme(prefs);
        ShellSettings shell(prefs);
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
 RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
})",
                          QUrl("qrc:/pending-library-loading.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        std::function<QQuickItem *(QQuickItem *, const QString &)> find =
            [&](QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *match = find(child, name))
                    return match;
            return nullptr;
        };
        QVERIFY(router.navigate(route, {{"tab", tab}}));
        QQuickItem *page = nullptr;
        QQuickItem *construction = nullptr;
        QTRY_VERIFY((construction = find(window->contentItem(), "routeLoadingSurface")));
        QVERIFY(construction->isVisible());
        QVERIFY(!find(window->contentItem(), route + "Page"));
        QCOMPARE(construction->property("cards").toBool(), tab != "songs");
        QCOMPARE(construction->property("artistCards").toBool(),
                 tab == "singers" || tab == "users");
        QCOMPARE(construction->property("videoCards").toBool(), tab == "videos");
        QVERIFY(find(construction, "loading-songDetailTypeTag"));
        QVERIFY(find(construction, "loadingCatalogTabs"));
        const bool showBatch = route == "favorites" || tab == "songs";
        auto *loadingBatch = find(construction, "loading-catalogBatch");
        QVERIFY(loadingBatch);
        QCOMPARE(loadingBatch->isVisible(), showBatch);
        QVERIFY(!loadingBatch->isEnabled());
        if (tab == "songs") {
            QVERIFY(find(construction, "loading-songListHeader"));
            QVERIFY(find(construction, "loading-catalogPlayAll"));
        }
        Test::FrameSpy constructionPaint(window);
        window->update();
        QTRY_VERIFY_WITH_TIMEOUT(!constructionPaint.isEmpty(), 2000);
        auto *cover =
            find(construction, route == "favorites" ? "construction-songDetailInitialCoverSkeleton"
                                                    : "loadingFixedArtwork");
        QVERIFY(cover && cover->width() > 0 && cover->height() > 0);
        const auto constructionFrame = window->grabWindow();
        QVERIFY(!constructionFrame.isNull());
        const auto artifactsBeforePage = qEnvironmentVariable("ECHO_LIBRARY_TAB_ARTIFACTS");
        if (!artifactsBeforePage.isEmpty()) {
            QVERIFY(QDir().mkpath(artifactsBeforePage));
            QVERIFY(constructionFrame.save(artifactsBeforePage + "/construct-" +
                                           QTest::currentDataTag() + ".png"));
        }
        QPointer<QQuickItem> retiredConstruction = construction;
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return (page = find(window->contentItem(), route + "Page"));
        })());
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return !retiredConstruction;
        })());
        const auto presented = [page] {
            qreal opacity = 1.;
            for (auto *item = page; item; item = item->parentItem())
                opacity *= item->isVisible() ? item->opacity() : 0.;
            return opacity > .99;
        };
        QTRY_VERIFY(presented());
        QTRY_VERIFY(reads > 0);
        QVERIFY(find(page, "songDetailHeader"));
        auto *batch = find(page, "catalogBatch");
        QVERIFY(batch);
        QCOMPARE(batch->isVisible(), showBatch);
        QVERIFY(!batch->isEnabled());
        if (tab == "songs") {
            auto *body = find(page, "catalogLoadingSongs");
            QVERIFY(body && body->isVisible());
            QCOMPARE(body->property("count").toInt(), 8);
        } else {
            const auto name = route == "purchased" ? QString("purchasedAlbumsGrid")
                              : tab == "singers"   ? QString("favoritesSingersGrid")
                              : tab == "users"     ? QString("favoritesUsersGrid")
                              : tab == "albums" || tab == "audiobooks"
                                  ? QString("favoritesAlbumsGrid")
                                  : QString("favoritesVideosGrid");
            auto *body = find(page, name);
            QVERIFY(body && body->isVisible());
            QVERIFY(body->property("initialLoading").toBool());
            QCOMPARE(body->property("count").toInt(), body->property("columns").toInt() * 2);
        }
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        const auto artifacts = qEnvironmentVariable("ECHO_LIBRARY_TAB_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(frame.save(artifacts + "/pending-" + QTest::currentDataTag() + ".png"));
        }
        QCOMPARE(warnings.count(), 0);
        root.reset();
        favorites.shutdown();
        cloud.shutdown();
        purchased.shutdown();
        metadata.shutdown();
        router.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void nativeLibraryTabRulesAndRows()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-tabs-test-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        RouteController router;
        SongMetadataService songMetadata(api);
        FavoritesService favorites(api, playback, library, order, songMetadata, router, false);
        favorites.registerRoutes(router);
        CloudService cloud(api, playback, songMetadata, router, false);
        cloud.registerRoutes(router);
        PurchasedService purchased(api, playback, router, false);
        purchased.registerRoutes(router);
        QJsonArray songs;
        for (int i = 1; i <= 80; ++i)
            songs.append(
                QJsonObject{{"id", QString::number(i)}, {"title", QString("歌曲 %1 Song").arg(i)}});
        cloud.songs()->replaceSongs(songs);
        CloudServiceTestAccess::quota(cloud);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &values) {
            for (const auto &value : values)
                warnings.append(value.toString());
        });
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
 visible: true; width: 1150; height: 800
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width/window.settings.uiScale; height: parent.height/window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/library-tabs-production.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto requestedWidth = qEnvironmentVariableIntValue("ECHO_LIBRARY_TAB_WIDTH");
        if (requestedWidth > 0)
            window->resize(requestedWidth, 800);
        std::function<QQuickItem *(QQuickItem *, const QString &)> find =
            [&](QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *match = find(child, name))
                    return match;
            return nullptr;
        };
        const auto artifacts = qEnvironmentVariable("ECHO_LIBRARY_TAB_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        theme.setMotionEnabled(true);
        QVERIFY(router.navigate("favorites", {{"tab", "songs"}}));
        QQuickItem *coldPage = nullptr;
        QTRY_VERIFY((coldPage = find(window->contentItem(), "favoritesPage")));
        QTest::qWait(350);
        auto *coldHeader = find(coldPage, "songDetailHeader");
        QVERIFY(coldHeader);
        QCOMPARE(coldHeader->property("scrollTop").toReal(), 0.);
        QJsonArray firstPage;
        for (int i = 30; i < songs.size(); ++i)
            firstPage.append(songs[i]);
        favorites.songs()->replaceSongs(firstPage);
        QTest::qWait(350);
        QCOMPARE(coldHeader->property("scrollTop").toReal(), 0.);
        favorites.songs()->replaceSongs(songs);
        QTest::qWait(350);
        QCOMPARE(coldHeader->property("scrollTop").toReal(), 0.);
        theme.setMotionEnabled(false);
        // Begin each route on a nonzero tab too: no click or index change may
        // be required to give its initially selected delegate a rendered rule.
        const QList<QPair<QString, QStringList>> routes{
            {"favorites", {"users", "albums", "audiobooks", "videos", "singers", "songs"}},
            {"purchased", {"albums", "songs"}},
            {"cloud", {"songs"}}};
        for (const auto &[route, tabs] : routes)
            for (const auto &tab : tabs) {
                QVERIFY(router.navigate(route, {{"tab", tab}}));
                if (route == "purchased" && purchased.songs()->totalCount() == 0)
                    PurchasedServiceTestAccess::acceptSongs(purchased, songs, 80);
                QQuickItem *page = nullptr;
                QTRY_VERIFY((page = find(window->contentItem(), route + "Page")));
                auto *songList = find(page, "discoverySongs");
                QVERIFY(songList);
                if (route != "cloud")
                    QCOMPARE(songList->property("topMargin").toReal(), 276.);
                auto *row = find(page, route + "TabToolbarRow");
                auto *divider = find(page, route + "TabDivider");
                auto *rule = find(page, "detailTabIndicator");
                QVERIFY(row && divider && rule);
                for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                    theme.setMode(mode);
                    for (const auto zoom : {1., 1.25}) {
                        shell.resetZoom();
                        if (zoom > 1.)
                            for (int step = 0; step < 5; ++step)
                                shell.zoomIn();
                        QTRY_COMPARE(row->height(), 56.);
                        QTRY_COMPARE(rule->width(), 16.);
                        QTRY_COMPARE(divider->mapToScene(QPointF()).y(),
                                     row->mapToScene(QPointF(0, 55)).y());
                        QVERIFY(rule->mapToScene(QPointF(0, rule->height())).y() <
                                divider->mapToScene(QPointF()).y());
                        const auto tabIndex = route == "favorites"   ? page->property("tabOrder")
                                                                           .value<QList<int>>()
                                                                           .indexOf(favorites.tab())
                                              : route == "purchased" ? purchased.tab()
                                                                     : 0;
                        auto *label = find(page, QString("detailTabLabel-%1").arg(tabIndex));
                        auto *badge = find(page, QString("detailTabBadge-%1").arg(tabIndex));
                        QVERIFY(label && badge);
                        auto *textBox = label->property("textBox").value<QQuickItem *>();
                        QVERIFY(textBox);
                        if (badge->isVisible()) {
                            QTRY_VERIFY(
                                qAbs(textBox->mapToScene({0, textBox->height() / 2 - 1}).y() -
                                     badge->mapToScene({0, badge->height() / 2}).y()) < .001);
                            const auto bounds = badge->mapRectToItem(label, badge->boundingRect());
                            QVERIFY(bounds.left() >= -.001);
                            QVERIFY(bounds.right() <= label->width() + .001);
                            QVERIFY(qAbs(bounds.left() - textBox->width() - 3) < .001);
                        }
                        if (route == "cloud") {
                            if (mode == ThemeStore::Light && zoom == 1.) {
                                auto *entry = find(page, "cloudUploadEntry");
                                QVERIFY(entry && entry->isVisible());
                                auto *owner = page->findChild<QObject *>("cloudUploadOwner");
                                QVERIFY(owner);
                                QVERIFY(!owner->property("item").value<QObject *>());
                                QTest::mouseClick(
                                    window, Qt::LeftButton, Qt::NoModifier,
                                    entry->mapToScene({entry->width() / 2, entry->height() / 2})
                                        .toPoint());
                                QObject *popup = nullptr;
                                QTRY_VERIFY((popup = owner->property("item").value<QObject *>()));
                                QTRY_VERIFY(popup->property("opened").toBool());
                                QPointer<QObject> released = popup;
                                QVERIFY(QMetaObject::invokeMethod(popup, "requestDismiss"));
                                QTRY_VERIFY(released.isNull());
                            }
                            auto *capacity = find(page, "cloudCapacityTrack");
                            QVERIFY(capacity);
                            QTRY_COMPARE(capacity->width(), 232.);
                            auto *count = find(page, "cloudDetailCount");
                            auto *quota = find(page, "cloudCapacity");
                            auto *title = find(page, "songDetailTitleRow");
                            auto *actions = find(page, "songDetailActions");
                            QVERIFY(count && quota && title && actions);
                            const auto top = [](QQuickItem *item) {
                                return item->mapToScene({0, 0}).y();
                            };
                            const auto bottom = [](QQuickItem *item) {
                                return item->mapToScene({0, item->height()}).y();
                            };
                            qInfo()
                                << "Cloud metadata geometry" << zoom << top(title) << bottom(title)
                                << top(count) << bottom(count) << top(quota) << bottom(quota)
                                << top(actions) << "items" << count->size() << quota->size();
                            // Count and quota are independent rows in the evenly spaced area.
                            // Qt Layout rounds spacer sizes to logical pixels.
                            QTRY_VERIFY(qAbs((top(count) - bottom(title)) -
                                             (top(quota) - bottom(count))) < 1.01 * zoom);
                            QTRY_VERIFY(qAbs((top(quota) - bottom(count)) -
                                             (top(actions) - bottom(quota))) < 1.01 * zoom);
                            QVERIFY(top(quota) - bottom(count) > 6 * zoom);
                        }
                        if (route == "favorites") {
                            auto *filter = find(row, tab == "songs"     ? "favoritesSongFilter"
                                                     : tab == "singers" ? "favoritesSingerFilter"
                                                     : tab == "users" || tab == "videos"
                                                         ? "favoritesUserVideoFilter"
                                                         : "favoritesAlbumFilter");
                            auto *locate = find(row, tab == "songs" ? "favoritesLocate"
                                                                    : "favoritesCardLocate");
                            QVERIFY(filter && locate);
                            QTRY_VERIFY(filter->isVisible() && locate->isVisible());
                            QTRY_COMPARE(filter->width(), 160.);
                            QTRY_COMPARE(locate->x() - filter->x() - filter->width(),
                                         row->property("spacing").toReal());
                        }
                        if (route == "favorites" && tab != "songs") {
                            auto *grid = find(page, tab == "users"     ? "favoritesUsersGrid"
                                                    : tab == "singers" ? "favoritesSingersGrid"
                                                    : tab == "albums" || tab == "audiobooks"
                                                        ? "favoritesAlbumsGrid"
                                                        : "favoritesVideosGrid");
                            QVERIFY(grid);
                            QCOMPARE(grid->property("topMargin").toReal(), 248.);
                            auto *actions = find(page, "songDetailActions");
                            QVERIFY(actions);
                            auto *batch = find(actions, "catalogBatch");
                            QVERIFY(batch && batch->isVisible());
                            auto *play = find(actions, "catalogPlayAll");
                            QVERIFY(play && !play->isVisible());
                            QVERIFY(!find(row, "favoritesCardBatch"));
                            QTRY_VERIFY(batch->mapToScene({0, batch->height()}).y() <=
                                        row->mapToScene({0, 0}).y());
                        }
                        if (route == "purchased" && tab == "albums") {
                            auto *grid = find(page, "purchasedAlbumsGrid");
                            QVERIFY(grid);
                            QCOMPARE(grid->property("topMargin").toReal(), 248.);
                        }
                        if (!artifacts.isEmpty()) {
                            QTest::qWait(50);
                            QVERIFY(window->grabWindow().save(
                                artifacts + QString("/%1-%2-%3-%4.png")
                                                .arg(route, tab)
                                                .arg(mode == ThemeStore::Light ? "light" : "dark")
                                                .arg(zoom)));
                        }
                        if (QGuiApplication::platformName() != "offscreen" && badge->isVisible()) {
                            const auto image = window->grabWindow();
                            const auto titleInk = Test::renderedInkCenter(
                                image, window, textBox, label->property("color").value<QColor>());
                            const auto badgeInk = Test::renderedInkCenter(
                                image, window, badge,
                                badge->property("foreground").value<QColor>());
                            QVERIFY(titleInk && badgeInk);
                            QVERIFY2(qAbs(*titleInk - *badgeInk - zoom) <= zoom,
                                     qPrintable(QString("%1/%2 title ink %3 badge ink %4")
                                                    .arg(route, tab)
                                                    .arg(*titleInk)
                                                    .arg(*badgeInk)));
                        }
                        if (tab == "songs") {
                            auto *list = find(page, "discoverySongs");
                            auto *header = find(page, "songDetailHeader");
                            auto *cover = find(page, "themedDetailCover");
                            QVERIFY(list && header && cover);
                            list->setProperty("contentY",
                                              120 - list->property("topMargin").toReal());
                            QTRY_COMPARE(header->property("progress").toReal(), 1.);
                            const auto scale = header->property("coverScale").toReal();
                            QVERIFY(qAbs(cover->property("cornerRadius").toReal() * scale - 6.) <
                                    .01);
                            if (!artifacts.isEmpty())
                                QVERIFY(window->grabWindow().save(artifacts +
                                                                  QString("/%1-collapsed-%2-%3.png")
                                                                      .arg(route)
                                                                      .arg(int(mode))
                                                                      .arg(zoom)));
                            list->setProperty("contentY", -list->property("topMargin").toReal());
                            QTRY_COMPARE(header->property("progress").toReal(), 0.);
                        }
                    }
                }
            }
        QVERIFY(router.navigate("favorites", {{"tab", "singers"}}));
        QJsonArray followed;
        for (int i = 1; i <= 80; ++i)
            followed.append(
                QJsonObject{{"key", QString("artist:%1").arg(i)},
                            {"user_id", i},
                            {"artist_id", i},
                            {"nickname", QString("Artist %1").arg(i, 2, 10, QChar('0'))},
                            {"identity_facts", QJsonObject{{"identity_type", 1}}}});
        FavoritesServiceTestAccess::acceptFollow(favorites, followed);
        favorites.setCardSort(2);
        QQuickItem *favoritesPage = nullptr;
        QTRY_VERIFY((favoritesPage = find(window->contentItem(), "favoritesPage")));
        auto *grid = find(favoritesPage, "favoritesSingersGrid");
        auto *expanded = find(favoritesPage, "catalogBatch");
        auto *collapsed = find(favoritesPage, "catalogBatchCollapsed");
        QVERIFY(grid && expanded && collapsed);
        favorites.setSingerQuery("missing");
        QTRY_VERIFY(!expanded->isEnabled());
        for (bool sticky : {false, true}) {
            favorites.setSingerQuery(sticky ? "" : "Artist 7");
            if (sticky)
                grid->setProperty("contentY", 120 - grid->property("topMargin").toReal());
            auto *action = sticky ? collapsed : expanded;
            auto *cardSort = find(favoritesPage, "favoritesCardSort");
            auto *tabRow = find(favoritesPage, "favoritesTabToolbarRow");
            QVERIFY(cardSort && tabRow && find(tabRow, "favoritesSingerFilter") &&
                    find(tabRow, "favoritesCardLocate"));
            QTRY_VERIFY(cardSort->isVisible() &&
                        cardSort->mapToItem(tabRow, {0, cardSort->height()}).y() <= 0);
            QTRY_VERIFY(action->isVisible() && action->isEnabled() && action->width() > 0);
            QVERIFY(!(sticky ? expanded : collapsed)->isVisible());
            QVERIFY(!find(window->contentItem(), "batchRemove"));
            if (!artifacts.isEmpty()) {
                QTest::qWait(50);
                QVERIFY(window->grabWindow().save(
                    artifacts + (sticky ? "/singers-sticky.png" : "/singers-filtered.png")));
            }
            QTest::mouseClick(window, Qt::LeftButton, {},
                              action->mapToScene(action->boundingRect().center()).toPoint());
            QPointer<QQuickItem> remove;
            QTRY_VERIFY((remove = find(window->contentItem(), "batchRemove")));
            QCOMPARE(remove->property("text").toString(), QString("取消关注"));
            QCOMPARE(favorites.batchCards()->count(), sticky ? 80 : 10);
            QCOMPARE(favorites.batchCards()->item(0)["resourceId"].toString(),
                     sticky ? "80" : "79");
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!remove);
            QTRY_COMPARE(favorites.batchCards()->count(), 0);
        }
        // Audit every sibling tab with both short and scrollable collections.
        // Model updates intentionally happen while some target views are hidden.
        for (int count : {0, 3, 80})
            for (int height : {500, 800}) {
                window->resize(1150, height);
                shell.resetZoom();
                if (height == 500)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                theme.setMode(height == 500 ? ThemeStore::Dark : ThemeStore::Light);
                QJsonArray rows, cards, people;
                for (int i = 1; i <= count; ++i) {
                    rows.append(QJsonObject{{"id", QString::number(i)},
                                            {"title", "Song " + QString::number(i)}});
                    cards.append(QJsonObject{{"id", QString::number(i)},
                                             {"title", "Album " + QString::number(i)}});
                    people.append(QJsonObject{{"key", QString::number(i)},
                                              {"user_id", i},
                                              {"artist_id", i},
                                              {"nickname", "Artist"}});
                }
                for (const auto &route : {QString("favorites"), QString("purchased")}) {
                    QVERIFY(router.navigate(route, {{"tab", "songs"}}));
                    auto *model = route == "favorites" ? favorites.songs() : purchased.songs();
                    model->replaceSongs(rows);
                    if (route == "favorites") {
                        UserPlaylistModelTestAccess::seedAlbums(library, api, count);
                        favorites.videos()->replaceCards(cards);
                        favorites.singers()->replace(people);
                        favorites.users()->replace(people);
                    } else
                        purchased.albums()->replaceCards(cards);
                    auto *page = find(window->contentItem(), route + "Page");
                    QVERIFY(page);
                    auto *body = find(page, "catalogSongList");
                    QVERIFY(body);
                    auto *viewport = body->property("pageContainer").value<QObject *>();
                    QVERIFY(viewport);
                    QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
                    const auto tabs =
                        route == "favorites"
                            ? QStringList{"singers", "users", "albums", "videos", "songs"}
                            : QStringList{"albums", "songs"};
                    for (int cycle = 0; cycle < 2; ++cycle)
                        for (const auto &tab : tabs) {
                            router.replaceQuery({{"tab", tab}});
                            QTest::qWait(40);
                            QTRY_COMPARE_WITH_TIMEOUT(viewport->property("scrollTop").toReal(), 0.,
                                                      1000);
                        }
                    if (count == 80) {
                        QVERIFY(
                            QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 60.)));
                        QTRY_COMPARE(viewport->property("scrollTop").toReal(), 60.);
                        for (const auto &tab : tabs) {
                            router.replaceQuery({{"tab", tab}});
                            QTest::qWait(40);
                            QTRY_VERIFY2_WITH_TIMEOUT(
                                qAbs(viewport->property("scrollTop").toReal() - 60.) < .01,
                                qPrintable(route + ":" + tab + ":" + QString::number(height)),
                                1000);
                        }
                    }
                    QCOMPARE(model->count(), count);
                }
            }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        favorites.shutdown();
        cloud.shutdown();
        purchased.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoritesSplitFollowProjectsAlbumsAndVideos()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        FavoritesService favorites(api, playback, library, order, songMetadata, router, false);
        favorites.registerRoutes(router);
        QVERIFY(router.available("favorites"));

        UserPlaylistModelTestAccess::ready(library);
        // Album cards: only source_code == 2 rows project, id = creatorListId.
        UserPlaylistModelTestAccess::seed(library, api, QStringLiteral("收藏专辑"), 2, 555);
        FavoritesServiceTestAccess::projectAlbums(favorites);
        QCOMPARE(favorites.albums()->count(), 1);
        QCOMPARE(favorites.albums()->item(0).value("resourceId").toString(), QString("555"));
        QVERIFY(!favorites.albumCountsReady());
        FavoritesServiceTestAccess::rejectAfterCancellation(favorites);
        QVERIFY(favorites.albumCountsReady());
        QCOMPARE(favorites.albums()->count(), 1);
        QCOMPARE(favorites.audiobooks()->count(), 0);
        FavoritesServiceTestAccess::classify(favorites);
        QVERIFY(favorites.albumCountsReady());
        QCOMPARE(favorites.albums()->count(), 0);
        QCOMPARE(favorites.audiobooks()->count(), 1);
        QCOMPARE(favorites.audiobooks()->item(0).value("resourceId").toString(), QString("555"));
        UserPlaylistModelTestAccess::seed(library, api, QStringLiteral("自建歌单"), 1, 556);
        FavoritesServiceTestAccess::projectAlbums(favorites);
        QCOMPARE(favorites.albums()->count(), 0);

        // Split followed singers using singerid and iden_type == 1.
        const QJsonArray follow{
            QJsonObject{{"key", "user:900001"},
                        {"user_id", 900001},
                        {"nickname", "用户甲"},
                        {"identity_facts", QJsonObject{{"identity_type", 0}}}},
            QJsonObject{{"key", "artist:810483"},
                        {"user_id", 900002},
                        {"artist_id", 810483},
                        {"nickname", "歌手乙"},
                        {"identity_facts", QJsonObject{{"identity_type", 1}}}},
            QJsonObject{{"key", "artist:3520"},
                        {"user_id", 0},
                        {"artist_id", 3520},
                        {"nickname", "歌手丙"},
                        {"identity_facts", QJsonObject{{"identity_type", 1}}}},
        };
        FavoritesServiceTestAccess::acceptFollow(favorites, follow);
        QCOMPARE(favorites.singers()->count(), 2);
        QCOMPARE(favorites.singerTotal(), 2);
        favorites.setSingerQuery("missing");
        QCOMPARE(favorites.singers()->count(), 0);
        QCOMPARE(favorites.singerTotal(), 2);
        favorites.setSingerQuery("");
        QCOMPARE(favorites.singers()->count(), 2);
        QCOMPARE(favorites.users()->count(), 1);
        QCOMPARE(favorites.users()
                     ->data(favorites.users()->index(0), EchoMusic::SocialUserModel::UserId)
                     .toLongLong(),
                 900001);

        favorites.setUserQuery("missing");
        QCOMPARE(favorites.users()->count(), 0);
        QCOMPARE(favorites.userTotal(), 1);
        QCOMPARE(favorites.singers()->count(), 2);
        favorites.setUserQuery("用户");
        QCOMPARE(favorites.users()->count(), 1);

        // Collected videos project into the shared card model, duration included.
        const QJsonArray videos{
            QJsonObject{{"id", 590810},
                        {"title", "视频一"},
                        {"artist", "提供方"},
                        {"cover_url", "https://example.com/v1.jpg"},
                        {"duration_ms", 224653}},
            QJsonObject{{"id", 590811},
                        {"title", "视频二"},
                        {"artist", ""},
                        {"cover_url", ""},
                        {"duration_ms", 0}},
        };
        FavoritesServiceTestAccess::acceptVideos(favorites, videos, 42);
        QCOMPARE(favorites.videoTotal(), 42u);
        QCOMPARE(favorites.videos()->count(), 2);
        QCOMPARE(favorites.videos()->item(0).value("durationText").toString(), QString("3:44"));
        QVERIFY(!favorites.hasMore());
    }

    void cloudAutomaticallyLoadsWithoutScrollingAndCancelsContinuation()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        CloudService cloud(api, playback, metadata, router, true);
        cloud.registerRoutes(router);
        QVERIFY(router.registerPage({"other",
                                     "/main/other",
                                     QUrl("qrc:/not-instantiated.qml"),
                                     {},
                                     true,
                                     true,
                                     false,
                                     {}}));
        const auto page = [](int number, int first, int count, int total) {
            QJsonArray items;
            for (int i = first; i < first + count; ++i)
                items.append(QJsonObject{
                    {"file_id", i},
                    {"sort_index", i},
                    {"added_at_seconds", 1},
                    {"song", QJsonObject{{"id", QString::number(i)},
                                         {"hash", QString(32, 'A')},
                                         {"title", QString("Cloud Song %1").arg(i)},
                                         {"album_id", "1"},
                                         {"album_title", "Album"},
                                         {"duration_ms", 180000},
                                         {"cover_url", "https://example.invalid/cover.jpg"},
                                         {"artists", QJsonArray{QJsonObject{{"id", "1"},
                                                                            {"name", "Artist"}}}}}},
                    {"metadata", QJsonObject{}}});
            return QJsonObject{
                {"page", QJsonObject{{"page", number}, {"total", total}, {"items", items}}}};
        };
        const auto respond = [&](const QJsonObject &object) {
            CloudServiceTestAccess::respond(cloud, CloudServiceTestAccess::listRequest(cloud),
                                            object);
        };
        QVERIFY(router.navigate("cloud"));
        QVERIFY(cloud.loading());
        respond(page(1, 1, 100, 205));
        QCOMPARE(cloud.songs()->count(),
                 100); // First screen is published before the next read.
        cloud.songs()->toggleSelected("1");
        const QPersistentModelIndex retained(cloud.songs()->index(0));
        QSignalSpy resets(cloud.songs(), &QAbstractItemModel::modelReset);
        for (int number = 2; number <= 3; ++number) {
            QTRY_VERIFY(cloud.loading()); // No scroll or explicit loadMore call.
            const auto request = CloudServiceTestAccess::listRequest(cloud);
            cloud.loadMore();
            cloud.loadMore();
            QCOMPARE(CloudServiceTestAccess::listRequest(cloud),
                     request); // One request at a time.
            respond(page(number, (number - 1) * 100 + 1, number == 2 ? 100 : 5, 205));
        }
        QCOMPARE(cloud.songs()->count(), 205);
        QVERIFY(!cloud.hasMore());
        QTest::qWait(25);
        QVERIFY(!cloud.loading());
        QVERIFY(retained.isValid());
        QCOMPARE(retained.row(), 0);
        QCOMPARE(retained.data(SongCatalogModel::ResourceId).toString(), "1");
        QCOMPARE(cloud.songs()->selectedCount(), 1);
        QVERIFY(resets.isEmpty());
        cloud.songs()->setQuery("Cloud Song 205");
        QCOMPARE(cloud.songs()->count(), 1); // Search sees later pages without scrolling.
        cloud.songs()->setQuery({});

        cloud.refresh();
        respond(page(1, 1, 100, 205));
        QVERIFY(router.navigate("other")); // Leave before the queued second-page read.
        QTest::qWait(25);
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->count(), 100);
        QVERIFY(router.navigate("cloud"));
        QTRY_VERIFY(cloud.loading()); // Resume from the first accepted page.
        CloudServiceTestAccess::respond(cloud, CloudServiceTestAccess::listRequest(cloud),
                                        {{"kind", "transport"}, {"message", "offline"}}, true);
        QTest::qWait(25);
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.errorMessage(), "offline");
        QCOMPARE(cloud.songs()->count(), 100);
        cloud.loadMore(); // Explicit retry continues, keeping accepted rows.
        QVERIFY(cloud.loading());
        respond(page(2, 0, 0, 205)); // EOF also stops when a counter is stale.
        QTest::qWait(25);
        QVERIFY(!cloud.hasMore());
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->count(), 100);

        cloud.refresh();
        const auto stale = CloudServiceTestAccess::listRequest(cloud);
        respond(page(1, 1, 100, 205));
        QVERIFY(api.setAccount(101, "offline-domain-fixture-next"));
        QCOMPARE(cloud.songs()->count(), 0);
        QVERIFY(cloud.loading());
        const auto current = CloudServiceTestAccess::listRequest(cloud);
        CloudServiceTestAccess::respond(cloud, stale, page(2, 101, 100, 205));
        QCOMPARE(CloudServiceTestAccess::listRequest(cloud), current);
        QCOMPARE(cloud.songs()->count(), 0);
        respond(page(1, 500, 1, 1));
        QTest::qWait(25);
        QVERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->count(), 1);
        QCOMPARE(cloud.songs()->item(0)["resourceId"].toString(), "500");

        cloud.refresh();
        respond(page(1, 1, 100, 205));
        cloud.shutdown(); // Queued continuation cannot revive a closed service.
        QTest::qWait(25);
        QVERIFY(!cloud.loading());
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void cloudPagesSortDeleteAndReportCounters()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        SongMetadataService songMetadata(api);
        CloudService cloud(api, playback, songMetadata, router, false);
        cloud.registerRoutes(router);
        QVERIFY(router.available("cloud"));
        QSignalSpy notices(&cloud, &CloudService::notice);

        const auto song = [](const QString &id, const QString &title, qint64 added) {
            return QJsonObject{{"song", QJsonObject{{"id", id},
                                                    {"hash", QString(32, QLatin1Char('A'))},
                                                    {"title", title},
                                                    {"artists", QJsonArray{}},
                                                    {"album_id", "1"},
                                                    {"cover_url", ""},
                                                    {"duration_ms", 224653}}},
                               {"file_id", qint64(id.toULongLong())},
                               {"added_at_seconds", added},
                               {"sort_index", 0},
                               {"metadata", QJsonObject{}}};
        };
        const QJsonObject counters{{"list_count", 3},
                                   {"list_ver", 9},
                                   {"used_size", 865199039},
                                   {"availble_size", qint64(63559310401)},
                                   {"max_size", qint64(64424509440)},
                                   {"user_type", 0},
                                   {"type_size", QJsonObject{}}};
        auto missingFile = song("333", "缺少文件标识", 50);
        missingFile.insert(QStringLiteral("file_id"), 0);
        CloudServiceTestAccess::acceptPage(
            cloud,
            QJsonObject{{"page", 1},
                        {"page_size", 100},
                        {"total", 3},
                        {"items", QJsonArray{song("111", "较早", 100), song("222", "较新", 200),
                                             missingFile}}},
            counters);
        QCOMPARE(cloud.songs()->count(), 3);
        QCOMPARE(cloud.totalCount(), quint64(3));
        QCOMPARE(cloud.storageUsedBytes(), qint64(865199039));
        QCOMPARE(cloud.storageAvailableBytes(), qint64(63559310401));
        QCOMPARE(cloud.storageCapacityBytes(), qint64(64424509440));
        // Default order: added time desc.
        QCOMPARE(cloud.songs()->item(0).value("resourceId").toString(), QString("222"));
        QVERIFY(!cloud.hasMore());

        // Deletion requires a non-zero cloud file ID (kv_id).
        QVERIFY(cloud.canRemoveSong(QStringLiteral("222")));
        QVERIFY(!cloud.canRemoveSong(QStringLiteral("333")));
        QVERIFY(!cloud.canRemoveSong(QStringLiteral("absent")));

        QVERIFY(cloud.removeSongs({QStringLiteral("222")}));
        QVERIFY(CloudServiceTestAccess::deleteRequest(cloud) != 0);
        const auto targets = CloudServiceTestAccess::deleteTargets(cloud);
        QCOMPARE(targets.size(), 1);
        QCOMPARE(targets.first().kvId, quint64(222));
        QCOMPARE(targets.first().albumAudioId, quint64(222));
        CloudServiceTestAccess::acceptDelete(cloud, QJsonObject{{"list_count", 1},
                                                                {"list_ver", 10},
                                                                {"used_size", 100},
                                                                {"availble_size", 200},
                                                                {"max_size", 300}});
        QCOMPARE(cloud.songs()->count(), 2);
        QCOMPARE(notices.size(), 1);
        QCOMPARE(notices.first().first().toString(), QString("已从云盘删除"));

        // Refuse entirely ineligible selections before requesting.
        // Mixed batches skip ineligible rows and report the skip.
        QVERIFY(!cloud.removeSongs({QStringLiteral("333")}));
        QCOMPARE(notices.size(), 2);
        QCOMPARE(notices.last().first().toString(), QString("缺少云盘文件标识，无法删除"));
        QVERIFY(notices.last().at(1).toBool());
        QCOMPARE(cloud.songs()->count(), 2);
        QVERIFY(cloud.removeSongs({QStringLiteral("333"), QStringLiteral("111")}));
        const auto mixedTargets = CloudServiceTestAccess::deleteTargets(cloud);
        QCOMPARE(mixedTargets.size(), 1);
        QCOMPARE(mixedTargets.first().kvId, quint64(111));
        CloudServiceTestAccess::acceptDelete(cloud, QJsonObject{{"list_count", 1},
                                                                {"list_ver", 11},
                                                                {"used_size", 100},
                                                                {"availble_size", 200},
                                                                {"max_size", 300}});
        QCOMPARE(cloud.songs()->count(), 1);
        QCOMPARE(notices.size(), 3);
        QCOMPARE(notices.last().first().toString(), QString("已从云盘删除 1 首，1 首缺少文件标识"));
        QVERIFY(notices.last().at(1).toBool());
    }

    void purchasedBackgroundPaginationWaitsForSlowSessionWrites()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(101, "backpressure-test-only-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        SessionDatabase database(dir.filePath("session"));
        {
            PurchasedService purchased(api, playback, router, true);
            purchased.songs()->enableSessionStorage(database);
            purchased.registerRoutes(router);
            QVERIFY(router.navigate("purchased"));
            const auto firstRequest = PurchasedServiceTestAccess::request(purchased);
            const auto albums = PurchasedServiceTestAccess::request(purchased, true);
            QVERIFY(firstRequest && albums);
            PurchasedServiceTestAccess::acceptAlbums(purchased, {}, 0, 1, albums);
            auto gate = std::make_shared<QSemaphore>();
            struct Release
            {
                std::shared_ptr<QSemaphore> gate;
                ~Release()
                {
                    gate->release();
                }
            } release{gate};
            QVERIFY(database.submit(
                this, [gate](QSqlDatabase &, const QString &) { return gate->tryAcquire(1, 5000); },
                [](bool) {}));
            QJsonArray first, last;
            for (int i = 1; i <= 35; ++i) {
                const QJsonObject value{{"id", QString::number(i)},
                                        {"hash", "0123456789ABCDEF0123456789ABCDEF"},
                                        {"title", QString("Song %1").arg(i)}};
                (i <= 30 ? first : last).append(value);
            }
            PurchasedServiceTestAccess::acceptSongs(purchased, first, 35, 1, firstRequest);
            QCOMPARE(purchased.songs()->totalCount(), 30);
            QVERIFY(!purchased.songs()->storageReady());
            QCoreApplication::sendPostedEvents(&purchased, QEvent::MetaCall);
            QVERIFY(!PurchasedServiceTestAccess::request(purchased));
            gate->release();
            quint64 next = 0;
            QTRY_VERIFY((next = PurchasedServiceTestAccess::request(purchased)));
            QCOMPARE(ApiClientTestAccess::request(api, next)
                         .value("query")
                         .toObject()
                         .value("page")
                         .toInt(),
                     2);
            PurchasedServiceTestAccess::acceptSongs(purchased, last, 35, 2, next);
            QTRY_VERIFY(purchased.songs()->storageReady());
            QCOMPARE(purchased.songs()->totalCount(), 35);
            QVERIFY(!purchased.hasMore());
            QVERIFY(!PurchasedServiceTestAccess::request(purchased));
            purchased.shutdown();
            router.shutdown();
        }
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void purchasedWarmRefreshRetainsCompleteSnapshot_data()
    {
        QTest::addColumn<bool>("sql");
        QTest::newRow("standalone") << false;
        QTest::newRow("session-sql") << true;
    }
    void purchasedWarmRefreshRetainsCompleteSnapshot()
    {
        QFETCH(bool, sql);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "isolated-test-token"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        if (sql)
            playback.attachMetadata(metadata);
        RouteController router;
        PurchasedService purchased(api, playback, router, false);
        purchased.registerRoutes(router);
        QVERIFY(router.navigate("purchased"));
        auto *route = router.current();
        const auto page = [](int first, int last) {
            QJsonArray rows;
            for (int i = first; i <= last; ++i)
                rows.append(
                    QJsonObject{{"id", QString::number(i)},
                                {"title", QString("Song %1").arg(i)},
                                {"hash", QString(32, 'a')},
                                {"metadata", QJsonObject{{"opaque", QJsonArray{1, 2, 3}}}}});
            return rows;
        };
        PurchasedServiceTestAccess::acceptSongs(purchased, page(1, 35), 35);
        QTRY_VERIFY(purchased.songs()->storageReady());
        purchased.songs()->toggleSelected("2");
        const QPersistentModelIndex retained(purchased.songs()->index(1));
        QSignalSpy resets(purchased.songs(), &QAbstractItemModel::modelReset);
        const auto instance = route->instanceId();
        router.refresh();
        QVERIFY(router.current()->instanceId() != instance);
        QCOMPARE(purchased.songs()->totalCount(), 35);
        PurchasedServiceTestAccess::acceptSongs(purchased, page(2, 31), 34);
        QTRY_VERIFY(!PurchasedServiceTestAccess::storing(purchased));
        QCOMPARE(purchased.songs()->totalCount(), 35);
        if (sql)
            QVERIFY(!PurchasedServiceTestAccess::hasRichRefresh(purchased));
        PurchasedServiceTestAccess::failPage(purchased, 998001, 2);
        QCOMPARE(purchased.songs()->totalCount(), 35);
        QVERIFY(!purchased.errorMessage().isEmpty());
        router.refresh();
        PurchasedServiceTestAccess::acceptSongs(purchased, page(2, 35), 34);
        QTRY_COMPARE(purchased.songs()->totalCount(), 34);
        QVERIFY(retained.isValid());
        QCOMPARE(retained.row(), 0);
        QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
        QCOMPARE(resets.count(), 0);
        const auto tracks = readCatalogTracks(purchased.songs());
        QCOMPARE(tracks.size(), 34);
        QCOMPARE(tracks.first().catalogMetadata.value("opaque"), QJsonValue(QJsonArray{1, 2, 3}));
        QVERIFY(api.setAccount(200, "other-test-token"));
        QCOMPARE(purchased.songs()->totalCount(), 0);
        purchased.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void favoritePeopleShareOneSqlSnapshotThroughFiltering()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "isolated-test-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites", {{"tab", "singers"}}));
        QJsonArray people;
        for (int i = 1; i <= 300; ++i)
            people.append(QJsonObject{{"key", QString::number(i)},
                                      {"artist_id", i % 2 ? i : 0},
                                      {"user_id", i},
                                      {"nickname", QString("Person %1").arg(i)},
                                      {"avatar_url", "https://example.test/avatar.jpg"},
                                      {"description", QString(500, 'x')},
                                      {"identity_facts", QJsonObject{{"identity_type", i % 2}}},
                                      {"provider_extension", QJsonObject{{"opaque", i}}}});
        FavoritesServiceTestAccess::acceptFollow(favorites, people);
        QCOMPARE(favorites.singers()->count(), 150);
        QCOMPARE(favorites.users()->count(), 150);
        QTRY_VERIFY(FavoritesServiceTestAccess::followsShareSqlSource(favorites));
        favorites.setSingerQuery("Person 299");
        QCOMPARE(favorites.singers()->count(), 1);
        QCOMPARE(favorites.singerTotal(), 150);
        QVERIFY(FavoritesServiceTestAccess::followsShareSqlSource(favorites));
        FavoritesServiceTestAccess::coolFollowRows(favorites);
        QJsonObject loaded;
        favorites.singers()->readEntry("299", [&](auto row) { loaded = row; });
        QTRY_VERIFY(!loaded.isEmpty());
        QCOMPARE(loaded.value("description").toString().size(), 500);
        QCOMPARE(loaded.value("provider_extension").toObject().value("opaque").toInt(), 299);
        router.refresh();
        QCOMPARE(favorites.singers()->count(), 1);
        connect(favorites.singers(), &QAbstractItemModel::modelReset, &api, [&] {
            if (api.currentAccountUserId() == 100)
                QVERIFY(api.setAccount(200, "other-test-token"));
        });
        FavoritesServiceTestAccess::acceptFollow(favorites, people);
        QCOMPARE(favorites.singers()->count(), 0);
        QCOMPARE(favorites.users()->count(), 0);
        favorites.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void collectedVideoAckCannotReturnThroughRefreshOrLazyPages()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "isolated-test-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService metadata(api);
        RouteController router;
        FavoritesService favorites(api, playback, library, order, metadata, router, false);
        favorites.registerRoutes(router);
        QVERIFY(router.navigate("favorites", {{"tab", "videos"}}));
        const auto video = [](int id) {
            return QJsonObject{{"id", QString::number(id)}, {"title", QString("Video %1").arg(id)}};
        };
        FavoritesServiceTestAccess::acceptVideos(favorites, {video(1), video(2)}, 2);
        QCOMPARE(favorites.videos()->totalCount(), 2);
        auto *route = router.current();
        const auto instance = route->instanceId();
        router.refresh();
        QVERIFY(router.current()->instanceId() != instance);
        QCOMPARE(favorites.videos()->totalCount(), 2);
        favorites.invalidateVideos("1", false);
        QCOMPARE(favorites.videos()->totalCount(), 1);
        FavoritesServiceTestAccess::acceptVideos(favorites, {video(1), video(2)}, 31);
        QCOMPARE(favorites.videos()->totalCount(), 1);
        FavoritesServiceTestAccess::acceptVideos(favorites, {video(1), video(3)}, 31);
        QCOMPARE(favorites.videos()->totalCount(), 2);
        FavoritesServiceTestAccess::acceptVideos(favorites, {}, 31);
        QCOMPARE(favorites.videos()->totalCount(), 2);
        router.refresh();
        FavoritesServiceTestAccess::acceptVideos(favorites, {video(1), video(2)}, 2);
        QCOMPARE(favorites.videos()->totalCount(), 1);
        favorites.invalidateVideos("1", true);
        FavoritesServiceTestAccess::acceptVideos(favorites, {video(1), video(2)}, 2);
        QCOMPARE(favorites.videos()->totalCount(), 2);
        QVERIFY(api.setAccount(200, "other-test-token"));
        QCOMPARE(favorites.videos()->totalCount(), 0);
        favorites.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void purchasedDomainRowsPopulateSongsAndAlbumCards()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        PurchasedService purchased(api, playback, router, false);
        purchased.registerRoutes(router);
        QVERIFY(router.available("purchased"));
        QVERIFY(router.navigate("purchased"));
        PurchasedServiceTestAccess::acceptSongs(purchased, {}, 0);
        QCOMPARE(purchased.songs()->count(), 0);
        QVERIFY(!purchased.hasMore());
        // Canonical Rust domain rows, not fabricated upstream goods fixtures.
        const QJsonObject song{
            {"id", "123"},
            {"hash", "0123456789ABCDEF0123456789ABCDEF"},
            {"title", "Purchased title"},
            {"artists", QJsonArray{QJsonObject{{"id", QJsonValue::Null}, {"name", "Artist"}}}},
            {"album_id", "456"},
            {"album_title", "Album"},
            {"duration_ms", 250409},
            {"cover_url", "https://example.test/400/cover.jpg"}};
        PurchasedServiceTestAccess::acceptSongs(purchased, {song}, 2);
        QCOMPARE(purchased.songs()->count(), 1);
        QCOMPARE(purchased.songs()->item(0).value("title").toString(), QString("Purchased title"));
        QCOMPARE(purchased.songs()->item(0).value("albumId").toString(), QString("456"));
        QCOMPARE(purchased.songs()->trackProjection("123")->durationMs, quint64(250409));
        QVERIFY(purchased.songs()->trackProjection("123")->playable());
        QCOMPARE(purchased.songsTotal(), quint64(2));
        QVERIFY(purchased.hasMore());
        PurchasedServiceTestAccess::acceptSongs(purchased, {}, 2, 2);
        QCOMPARE(purchased.songs()->count(), 1);
        QVERIFY(!purchased.hasMore());
        purchased.selectTab(1);
        PurchasedServiceTestAccess::acceptAlbums(
            purchased,
            {QJsonObject{{"id", 789},
                         {"title", "Bought album"},
                         {"artists", QJsonArray{QJsonObject{{"name", "Singer"}}}},
                         {"cover_url", "https://example.test/album.jpg"}}},
            2);
        QCOMPARE(purchased.albums()->count(), 1);
        QCOMPARE(purchased.albums()->item(0).value("resourceId").toString(), QString("789"));
        QCOMPARE(purchased.albums()->item(0).value("artistText").toString(), QString("Singer"));
        QVERIFY(purchased.hasMore());
        PurchasedServiceTestAccess::acceptAlbums(
            purchased, {QJsonObject{{"id", 790}, {"title", "Second album"}}}, 2, 2);
        QCOMPARE(purchased.albums()->count(), 2);
        QCOMPARE(purchased.albums()->item(0).value("resourceId").toString(), QString("789"));
        QVERIFY(!purchased.hasMore());
        purchased.refresh();
        QCOMPARE(purchased.songsTotal(), quint64(2));
        QCOMPARE(purchased.albumsTotal(), quint64(2));
        QCOMPARE(purchased.songs()->count(), 1);
        QCOMPARE(purchased.albums()->count(), 2);
    }
    void purchasedSongsContinueInBackgroundAndFenceCanceledPages()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        router.registerPage(
            {"home", "/home", QUrl("qrc:/test-unused.qml"), {}, true, true, false, {}});
        PurchasedService purchased(api, playback, router, true);
        purchased.registerRoutes(router);
        // Constructing the owner, registering the route and changing accounts
        // elsewhere must not preload purchased music.
        QVERIFY(!purchased.loading());
        QVERIFY(router.navigate("home"));
        QVERIFY(api.setAccount(101, "inactive-page-test-token"));
        QVERIFY(!PurchasedServiceTestAccess::request(purchased));
        QVERIFY(!PurchasedServiceTestAccess::request(purchased, true));
        QVERIFY(router.navigate("purchased"));
        const auto songRequest = PurchasedServiceTestAccess::request(purchased);
        const auto albumRequest = PurchasedServiceTestAccess::request(purchased, true);
        QVERIFY(songRequest && albumRequest);
        PurchasedServiceTestAccess::acceptAlbums(purchased, {}, 0, 1, albumRequest);
        QJsonArray first, last;
        for (int i = 1; i <= 35; ++i) {
            const QJsonObject row{{"id", QString::number(i)},
                                  {"title", QString("Domain song %1").arg(i)},
                                  {"hash", "0123456789ABCDEF0123456789ABCDEF"}};
            (i <= 30 ? first : last).append(row);
        }
        PurchasedServiceTestAccess::acceptSongs(purchased, first, 35, 1, songRequest);
        QCOMPARE(purchased.songs()->count(), 30);
        QVERIFY(purchased.songsLoading());
        // No scroll or loadMore call: the owner schedules exactly one next page.
        quint64 next = 0;
        QCoreApplication::sendPostedEvents(&purchased, QEvent::MetaCall);
        QVERIFY((next = PurchasedServiceTestAccess::request(purchased)));
        QCOMPARE(
            ApiClientTestAccess::request(api, next).value("query").toObject().value("page").toInt(),
            2);
        purchased.songs()->toggleSelected("1");
        PurchasedServiceTestAccess::failSongs(purchased, next);
        QCOMPARE(purchased.songs()->count(), 30);
        QVERIFY(!purchased.songsLoading());
        QVERIFY(!purchased.errorMessage().isEmpty());
        QVERIFY(router.navigate("home"));
        router.back();
        QVERIFY(!PurchasedServiceTestAccess::request(purchased));
        purchased.loadMore(); // Explicit retry resumes page 2, preserving page 1.
        next = PurchasedServiceTestAccess::request(purchased);
        QVERIFY(next);
        QCOMPARE(
            ApiClientTestAccess::request(api, next).value("query").toObject().value("page").toInt(),
            2);
        PurchasedServiceTestAccess::acceptSongs(purchased, last, 35, 2, next);
        QCOMPARE(purchased.songs()->count(), 35);
        QCOMPARE(purchased.songs()->selectedCount(), 1);
        QVERIFY(!purchased.hasMore());
        QVERIFY(!purchased.songsLoading());
        purchased.refresh();
        const auto retry = PurchasedServiceTestAccess::request(purchased);
        QVERIFY(retry);
        PurchasedServiceTestAccess::acceptSongs(purchased, first, 35, 1, retry);
        QVERIFY(router.navigate("home")); // Cancel before the queued next-page callback.
        QCoreApplication::sendPostedEvents();
        QVERIFY(!PurchasedServiceTestAccess::request(purchased));
        QCOMPARE(purchased.songs()->count(), 35);
        router.back();
        QCoreApplication::sendPostedEvents(&purchased, QEvent::MetaCall);
        QVERIFY(PurchasedServiceTestAccess::request(purchased));
        QVERIFY(api.setAccount(200, "another-test-only-token"));
        QCOMPARE(purchased.songs()->count(), 0);
        QCOMPARE(purchased.albums()->count(), 0);
        QCOMPARE(purchased.songsTotal(), quint64(0));
        purchased.shutdown();
        QVERIFY(!purchased.loading());
    }

    void contentGridFilteredEmptyKeepsAutomaticContinuation()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        SongCatalogModel cards;
        QJsonArray rows;
        for (int i = 0; i < 30; ++i)
            rows.append(QJsonObject{{"id", i + 1}, {"title", QString("Album %1").arg(i)}});
        cards.replaceCards(rows);
        cards.setQuery("missing keyword");
        QCOMPARE(cards.count(), 0);
        QCOMPARE(cards.totalCount(), 30);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
 id: host; visible: true; width: 800; height: 600
 required property SongCatalogModel cards
 property int requests: 0
 ContentGrid {
  id: grid; objectName: "filteredGrid"; anchors.fill: parent
  sourceModel: host.cards; loadedItemCount: host.cards.totalCount
  hasMore: true
  onLoadMoreRequested: { host.requests++; loadingMore = true; }
 }
})",
                          QUrl("qrc:/filtered-grid-continuation.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"cards", QVariant::fromValue(&cards)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        QTRY_COMPARE(root->property("requests").toInt(), 1);
        auto *grid = root->findChild<QQuickItem *>("filteredGrid");
        QVERIFY(grid);
        QCOMPARE(grid->property("count").toInt(), 0);
        auto *spinner = grid->findChild<QQuickItem *>("gridMoreSpinner");
        QVERIFY(spinner && spinner->isVisible());
        grid->setProperty("errorMessage", "read failed");
        grid->setProperty("loadingMore", false);
        QTest::qWait(40);
        QCOMPARE(root->property("requests").toInt(), 1);
        grid->setProperty("hasMore", false);
        grid->setProperty("errorMessage", "");
        cards.setQuery("");
        QTRY_COMPARE(grid->property("count").toInt(), 30);
        QCOMPARE(warnings.count(), 0);
    }
    void contentGridLoadingTransitionsKeepDelegateRoles_data()
    {
        QTest::addColumn<bool>("artist");
        QTest::addColumn<bool>("video");
        QTest::addColumn<bool>("initialLoading");
        QTest::newRow("album-ready") << false << false << false;
        QTest::newRow("album-loading") << false << false << true;
        QTest::newRow("artist-ready") << true << false << false;
        QTest::newRow("artist-loading") << true << false << true;
        QTest::newRow("video-ready") << false << true << false;
        QTest::newRow("video-loading") << false << true << true;
    }
    void contentGridLoadingTransitionsKeepDelegateRoles()
    {
        QFETCH(bool, artist);
        QFETCH(bool, video);
        QFETCH(bool, initialLoading);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        SongCatalogModel cards, replacement;
        const auto rows = [](int revision) {
            QJsonArray result;
            for (int i = 0; i < 300; ++i)
                result.append(QJsonObject{{"id", 789 + revision * 1000 + i},
                                          {"title", QString("Card %1-%2").arg(revision).arg(i)},
                                          {"creator", QString("Artist %1").arg(revision)}});
            return result;
        };
        cards.replaceCards(rows(0));
        replacement.replaceCards(rows(9));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
 id: host
 required property SongCatalogModel cards
 property bool initialLoading: false
 property bool artistMode: false
 property bool videoMode: false
 property real zoom: 1
 visible: true; width: 800; height: 600
 Item {
  width: parent.width / host.zoom
  height: parent.height / host.zoom
  scale: host.zoom; transformOrigin: Item.TopLeft
  ContentGrid {
   objectName: "transitionGrid"; anchors.fill: parent; sourceModel: host.cards
   loading: host.initialLoading; artist: host.artistMode; video: host.videoMode
   navigationAvailable: true
  }
 }
})",
                          QUrl("qrc:/content-grid-transitions.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"cards", QVariant::fromValue(&cards)},
                                                   {"initialLoading", initialLoading},
                                                   {"artistMode", artist},
                                                   {"videoMode", video}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *grid = root->findChild<QQuickItem *>("transitionGrid");
        QVERIFY(grid);
        auto firstCard = [&]() -> QQuickItem * {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(grid, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(int, 0));
            return item;
        };
        for (int cycle = 1; cycle <= 6; ++cycle) {
            QTRY_VERIFY(firstCard());
            const auto retainedId = firstCard()->property("resourceId").toString();
            QSignalSpy modelChanges(grid, SIGNAL(modelChanged()));
            QVERIFY(grid->setProperty("loading", true));
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(firstCard());
            QCOMPARE(firstCard()->property("resourceId").toString(), retainedId);
            QCOMPARE(modelChanges.count(), 0);
            cards.clear();
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(firstCard() && !firstCard()->property("resourceId").isValid());
            theme.setMode(cycle % 2 ? ThemeStore::Dark : ThemeStore::Light);
            window->setWidth(cycle % 2 ? 520 : 800);
            root->setProperty("zoom", cycle % 2 ? 1.25 : 1.0);
            QCoreApplication::processEvents();
            cards.replaceCards(rows(cycle));
            QVERIFY(grid->setProperty("loading", false));
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(firstCard());
            QCOMPARE(firstCard()->property("title").toString(), QString("Card %1-0").arg(cycle));
            QCOMPARE(firstCard()->property("resourceId").toString(),
                     QString::number(789 + cycle * 1000));
            QCOMPARE(firstCard()->property("artistText").toString(),
                     QString("Artist %1").arg(cycle));
            QSignalSpy open(grid, SIGNAL(openRequested(QString)));
            QVERIFY(QMetaObject::invokeMethod(firstCard(), "clicked"));
            QCOMPARE(open.count(), 1);
            QCOMPARE(open.first().first().toString(), QString::number(789 + cycle * 1000));
            int delegates = 0;
            std::function<void(QQuickItem *)> count = [&](QQuickItem *item) {
                if (item->objectName() == "contentDelegate")
                    ++delegates;
                for (auto *child : item->childItems())
                    count(child);
            };
            count(grid);
            QVERIFY2(delegates < 80, qPrintable(QString("Unbounded delegates: %1").arg(delegates)));
            QVERIFY(grid->property("reuseItems").toBool());
        }
        // Search/routes can detach and replace a catalog without a loading phase.
        QVERIFY(grid->setProperty("sourceModel", QVariant::fromValue(&replacement)));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_VERIFY(firstCard());
        QCOMPARE(firstCard()->property("title").toString(), QString("Card 9-0"));
        QCOMPARE(firstCard()->property("resourceId").toString(), QString("9789"));
        QVERIFY(grid->setProperty("sourceModel", QVariant()));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_COMPARE(grid->property("count").toInt(), 0);
        QVERIFY(grid->setProperty("sourceModel", QVariant::fromValue(&cards)));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_VERIFY(firstCard());
        QCOMPARE(firstCard()->property("title").toString(), QString("Card 6-0"));
        cards.clear();
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_COMPARE(grid->property("count").toInt(), 0);
        cards.replaceCards(rows(7));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_VERIFY(firstCard());
        QCOMPARE(firstCard()->property("title").toString(), QString("Card 7-0"));
        QCOMPARE(warnings.count(), 0);
    }

    void contentCardCreatesOnlyApplicableDetails()
    {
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
import EchoMusic.Music
Window {
 visible: true; width: 400; height: 400
 ContentCard {
  objectName: "probe"; width: 200; height: 260
  title: "音乐"; artistText: "歌手"; extraText: "推荐"; coverUrl: ""
  durationText: "03:20"; resourceId: "1"
 }
})",
                          QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *card = root->findChild<QQuickItem *>("probe");
        QVERIFY(card);
        const auto find = [](auto &&self, QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *hit = self(self, child, name))
                    return hit;
            return nullptr;
        };
        const auto detail = [&](const QString &name) { return find(find, card, name); };
        QVERIFY(!detail("contentCardVideoDetails"));
        QVERIFY(!detail("contentCardFocusFrame"));
        card->setProperty("video", true);
        QTRY_VERIFY(detail("contentCardVideoDetails"));
        QPointer<QQuickItem> details = detail("contentCardVideoDetails");
        card->setProperty("resourceActive", false);
        QTRY_VERIFY(details.isNull());
        card->setProperty("resourceActive", true);
        QTRY_VERIFY(detail("contentCardVideoDetails"));
        card->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(detail("contentCardFocusFrame"));
        QPointer<QQuickItem> focus = detail("contentCardFocusFrame");
        card->setProperty("resourceActive", false);
        QTRY_VERIFY(focus.isNull());
        card->setProperty("video", false);
        card->setProperty("resourceActive", true);
        QVERIFY(!detail("contentCardVideoDetails"));
        QCOMPARE(warnings.size(), 0);
    }

    void contentArtworkLiftKeepsCaptionsAndHitTargets_data()
    {
        QTest::addColumn<QString>("kind");
        for (const auto &kind : {"playlist", "video", "artist", "user", "directory"})
            QTest::newRow(kind) << QString(kind);
    }
    void contentArtworkLiftKeepsCaptionsAndHitTargets()
    {
        QFETCH(QString, kind);
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Local event regression; no desktop pointer interaction");
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        const bool person = kind == "artist" || kind == "user" || kind == "directory";
        const auto type = kind == "user"        ? "FavoriteUserCard"
                          : kind == "directory" ? "ArtistDirectoryAvatar"
                                                : "ContentCard";
        const auto fields =
            kind == "user" ? QString("nickname: \"用户名称\"; avatarUrl: \"\"; metaText: "
                                     "\"个人简介\"; singer: true; targetId: \"42\"")
            : kind == "directory"
                ? QString("title: \"歌手名称\"; coverUrl: \"\"; resourceId: \"42\"")
                : QString("title: \"再听亿遍！好听到破圈的国风歌曲与漫长的故事\"; artistText: "
                          "\"歌手名称\"; extraText: \"创作者 · 30 首歌曲\"; coverUrl: \"\"; "
                          "durationText: \"03:20\"; resourceId: \"42\"; video: %1; artist: %2")
                      .arg(kind == "video" ? "true" : "false", kind == "artist" ? "true" : "false");
        QQmlComponent component(&engine);
        component.setData(QString(R"(
import QtQuick
import EchoMusic.Music
import EchoMusic.Favorites
Window {
 visible: true; width: 500; height: 500
 %1 { objectName: "probe"; x: 30; y: 30; width: 200; height: implicitHeight
      navigationAvailable: true; %2 }
})")
                              .arg(type, fields)
                              .toUtf8(),
                          QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        auto *card = root->findChild<QQuickItem *>("probe");
        QVERIFY(window && card);
        const auto find = [](auto &&self, QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name)
                return item;
            for (auto *child : item->childItems())
                if (auto *hit = self(self, child, name))
                    return hit;
            return nullptr;
        };
        auto *media =
            find(find, card, kind == "directory" ? "artistDirectoryAvatar" : "contentCardMedia");
        auto *caption =
            find(find, card, kind == "directory" ? "artistDirectoryCaption" : "contentCardCaption");
        QVERIFY(media && caption);
        if (kind == "artist") {
            // SearchModel keeps artist counts in extraText, with no creator.
            card->setProperty("artistText", "");
            card->setProperty("extraText", "120 歌曲 • 8 专辑");
            auto *secondary = find(find, card, "contentCardSecondary");
            QVERIFY(secondary);
            QCOMPARE(secondary->property("text").toString(), QString("120 歌曲 • 8 专辑"));
        }
        QTest::mouseMove(window, QPoint(450, 450));
        QTest::qWait(30);
        const auto beforeMedia = media->mapToScene(QPointF());
        const auto beforeCaption = caption->mapToScene(QPointF());
        const auto beforeCard = card->mapRectToScene(card->boundingRect());
        QSignalSpy opened(card, SIGNAL(openRequested(QString)));
        // The gallery reserves a lift gutter and may centre a smaller circle.
        auto *artwork = media->findChild<QQuickItem *>("coverImage");
        const auto area = artwork ? artwork->mapRectToItem(card, artwork->boundingRect())
                                  : media->mapRectToItem(card, media->boundingRect());
        const auto inset = person ? 0.1 * area.width() : 1.;
        for (const auto corner :
             {area.topLeft() + QPointF(inset, inset), area.bottomRight() - QPointF(inset, inset)}) {
            QVERIFY(!card->contains(corner));
            const auto point = card->mapToScene(corner).toPoint();
            QTest::mouseMove(window, point);
            QVERIFY(!card->property("hovered").toBool());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QCOMPARE(opened.size(), 0);
        }
        const auto textPoint = caption->mapToScene(caption->boundingRect().center()).toPoint();
        QTest::mouseMove(window, textPoint);
        QTRY_VERIFY(card->property("hovered").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, textPoint);
        QCOMPARE(opened.size(), 1);
        opened.clear();
        const auto target = card->mapToScene(QPointF(100, 60)).toPoint();
        QTest::mouseMove(window, target);
        QTRY_VERIFY(card->property("hovered").toBool());
        QTRY_VERIFY(qAbs(media->mapToScene(QPointF()).y() - beforeMedia.y() + 4) < .01);
        QCOMPARE(caption->mapToScene(QPointF()), beforeCaption);
        QCOMPARE(card->mapRectToScene(card->boundingRect()), beforeCard);
        if (!person) {
            auto *title = find(find, card, "contentCardTitle");
            QVERIFY(title);
            QCOMPARE(title->property("maximumLineCount").toInt(), 2);
            QCOMPARE(title->property("lineCount").toInt(), 2);
        }
        if (kind == "video") {
            auto *play = find(find, card, "contentCardPlayIndicator");
            QVERIFY(play && play->isVisible());
            QVERIFY(play->mapRectToScene(play->boundingRect())
                        .intersects(media->mapRectToScene(media->boundingRect())));
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, target);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first().first().toString(), QString("42"));
        card->setProperty("resourceActive", false);
        QTRY_VERIFY(qAbs(media->mapToScene(QPointF()).y() - beforeMedia.y()) < .01);
        QCOMPARE(caption->mapToScene(QPointF()), beforeCaption);
        theme.setMotionEnabled(false);
        card->setProperty("resourceActive", true);
        QCOMPARE(media->mapToScene(QPointF()).y(), beforeMedia.y() - 4);
        QTest::mouseMove(window, QPoint(450, 450));
        QTRY_VERIFY(!card->property("hovered").toBool());
        QCOMPARE(media->mapToScene(QPointF()), beforeMedia);
        if (kind == "user") {
            card->setProperty("singer", false);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, target);
            QCOMPARE(opened.size(), 1); // Followed users still have no target route.
        }
        theme.setMotionEnabled(true);
        QTest::mouseMove(window, QPoint(450, 450));
        QTest::mouseMove(window, target);
        QTest::qWait(20);
        auto *animation = card->findChild<QObject *>("contentArtworkLift");
        QVERIFY(animation && animation->property("running").toBool());
        window->hide();
        QTRY_VERIFY(!animation->property("running").toBool());
        QCOMPARE(warnings.size(), 0);
    }

    void fixedSongListModelReplacementKeepsRoles()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        SongCatalogModel firstModel, secondModel;
        auto rows = [](int revision) {
            QJsonArray result;
            for (int i = 0; i < 300; ++i)
                result.append(QJsonObject{{"id", revision * 1000 + i + 1},
                                          {"title", QString("Song %1-%2").arg(revision).arg(i)}});
            return result;
        };
        firstModel.replaceCards(rows(0));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
 id: host
 required property var source
 property bool allowReuse: true
 property int focusedRow: 2
 property real scrollOffset: 0
 visible: true; width: 800; height: 600
 SongList { objectName: "fixedSongList"; anchors.fill: parent; model: host.source; reuseItems: host.allowReuse
  currentIndex: host.focusedRow; contentY: host.scrollOffset
  highlightFollowsCurrentItem: false
 }
})",
                          QUrl("qrc:/fixed-song-list-model-replacement.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"source", QVariant::fromValue(&firstModel)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *view = root->findChild<QQuickItem *>("fixedSongList");
        QVERIFY(view);
        if (qEnvironmentVariableIsSet("ECHO_POOL_GUARD_BASELINE")) {
            auto *guard = view->findChild<QObject *>("viewPoolGuard");
            QVERIFY(guard);
            guard->setProperty("ready", false); // Test-only reproduction of native pooling.
        }
        auto first = [&]() -> QQuickItem * {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(view, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(int, 0));
            return item;
        };
        for (int cycle = 1; cycle <= 6; ++cycle) {
            // Populate the reuse pool before a route-like model detach/replace.
            root->setProperty("scrollOffset", 2000.0);
            QVERIFY(QMetaObject::invokeMethod(view, "forceLayout"));
            QCoreApplication::processEvents();
            root->setProperty("scrollOffset", 0.0);
            QVERIFY(QMetaObject::invokeMethod(view, "forceLayout"));
            if (cycle % 2 == 0) {
                QVERIFY(root->setProperty("source", QVariant()));
                QVERIFY(QMetaObject::invokeMethod(view, "forceLayout"));
                QCOMPARE(view->property("count").toInt(), 0);
            }
            auto &next = cycle % 2 ? secondModel : firstModel;
            next.replaceCards(rows(cycle));
            QVERIFY(root->setProperty("source", QVariant::fromValue(&next)));
            QVERIFY(QMetaObject::invokeMethod(view, "forceLayout"));
            const auto expected = QString("Song %1-0").arg(cycle);
            QTRY_VERIFY(first() && first()->property("title").toString() == expected);
            QCOMPARE(first()->property("resourceId").toString(), QString::number(cycle * 1000 + 1));
            QCOMPARE(view->property("currentIndex").toInt(), 2);
            root->setProperty("focusedRow", 3);
            QTRY_COMPARE(view->property("currentIndex").toInt(), 3);
            root->setProperty("focusedRow", 2);
            root->setProperty("scrollOffset", 120.0);
            QTRY_COMPARE(view->property("contentY").toReal(), 120.0);
            root->setProperty("scrollOffset", 0.0);
            QTRY_COMPARE(view->property("contentY").toReal(), 0.0);
            root->setProperty("allowReuse", false);
            QVERIFY(!view->property("reuseItems").toBool());
            root->setProperty("allowReuse", true);
            QVERIFY(view->property("reuseItems").toBool());
        }
        // Also cover imperative replacement, which removes the old QML binding.
        QVERIFY(view->setProperty("model", QVariant::fromValue(&secondModel)));
        QVERIFY(QMetaObject::invokeMethod(view, "forceLayout"));
        QTRY_VERIFY(first() && first()->property("title").toString() == QString("Song 5-0"));
        QCOMPARE(warnings.count(), 0);
    }

    void favoriteUserGridLoadingTransitionsKeepDelegateRoles_data()
    {
        QTest::addColumn<bool>("singer");
        QTest::addColumn<bool>("initialLoading");
        QTest::newRow("singers-ready") << true << false;
        QTest::newRow("singers-loading") << true << true;
        QTest::newRow("users-ready") << false << false;
        QTest::newRow("users-loading") << false << true;
    }
    void favoriteUserGridLoadingTransitionsKeepDelegateRoles()
    {
        QFETCH(bool, singer);
        QFETCH(bool, initialLoading);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        SocialUserModel people(nullptr);
        auto rows = [](int revision) {
            QJsonArray result;
            for (int i = 0; i < 300; ++i)
                result.append(
                    QJsonObject{{"key", QString::number(i)},
                                {"artist_id", 1000 + i},
                                {"user_id", 2000 + i},
                                {"nickname", QString("Person %1-%2").arg(revision).arg(i)},
                                {"avatar_url", ""},
                                {"description", QString("Description %1").arg(revision)}});
            return result;
        };
        people.replace(rows(0));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Favorites
Window {
    id: host
    required property var people
    property bool initialLoading: false
    property bool singer: false
    property real zoom: 1
    visible: true; width: 800; height: 600
    Item {
        width: parent.width / host.zoom
        height: parent.height / host.zoom
        scale: host.zoom
        transformOrigin: Item.TopLeft
        FavoriteUserGrid {
            objectName: "userTransitionGrid"
            anchors.fill: parent
            collection: host.people
            loading: host.initialLoading
            singer: host.singer
            navigationAvailable: true
        }
    }
})",
                          QUrl("qrc:/favorite-user-grid-transitions.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"people", QVariant::fromValue(&people)},
                                                   {"singer", singer},
                                                   {"initialLoading", initialLoading}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *grid = root->findChild<QQuickItem *>("userTransitionGrid");
        QVERIFY(grid);
        auto first = [&]() -> QQuickItem * {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(grid, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(int, 0));
            return item;
        };
        for (int cycle = 1; cycle <= 6; ++cycle) {
            QTRY_VERIFY(first());
            const auto retained = first()->property("nickname");
            QSignalSpy changes(grid, SIGNAL(modelChanged()));
            QVERIFY(grid->setProperty("loading", true));
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(first());
            QCOMPARE(first()->property("nickname"), retained);
            QCOMPARE(changes.count(), 0);
            people.replace({});
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(first() && !first()->property("nickname").isValid());
            window->setWidth(cycle % 2 ? 520 : 800);
            root->setProperty("zoom", cycle % 2 ? 1.25 : 1.0);
            theme.setMode(cycle % 2 ? ThemeStore::Dark : ThemeStore::Light);
            QCoreApplication::processEvents();
            people.replace(rows(cycle));
            QVERIFY(grid->setProperty("loading", false));
            QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
            QTRY_VERIFY(first());
            QCOMPARE(first()->property("nickname").toString(), QString("Person %1-0").arg(cycle));
            QCOMPARE(first()->property("avatarUrl").toString(), QString());
            QCOMPARE(first()->property("metaText").toString(),
                     QString("Description %1").arg(cycle));
            QCOMPARE(first()->property("artistId").toLongLong(), qint64(1000));
            QCOMPARE(first()->property("userId").toLongLong(), qint64(2000));
            QCOMPARE(first()->property("targetId").toString(),
                     singer ? QString("1000") : QString("2000"));
            QSignalSpy open(grid, SIGNAL(openRequested(QString)));
            QVERIFY(QMetaObject::invokeMethod(first(), "clicked"));
            QCOMPARE(open.count(), singer ? 1 : 0);
            if (singer)
                QCOMPARE(open.first().first().toString(), QString("1000"));
            int delegates = 0;
            std::function<void(QQuickItem *)> count = [&](QQuickItem *item) {
                if (item->objectName() == "favoriteUserCard")
                    ++delegates;
                for (auto *child : item->childItems())
                    count(child);
            };
            count(grid);
            QVERIFY2(delegates < 80, qPrintable(QString("Unbounded delegates: %1").arg(delegates)));
        }
        QVERIFY(grid->setProperty("loading", true));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        people.replace({});
        QVERIFY(grid->setProperty("loading", false));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_COMPARE(grid->property("count").toInt(), 0);
        QVERIFY(!first());
        people.replace(rows(7));
        QVERIFY(QMetaObject::invokeMethod(grid, "forceLayout"));
        QTRY_VERIFY(first());
        QCOMPARE(first()->property("nickname").toString(), QString("Person 7-0"));
        QCOMPARE(warnings.count(), 0);
    }

    void purchasedLiveCurrentAccountRendersSongsAndAlbums_data()
    {
        QTest::addColumn<QString>("initialTab");
        QTest::newRow("songs-first") << QString("songs");
        QTest::newRow("albums-first") << QString("albums");
    }
    void purchasedLiveCurrentAccountRendersSongsAndAlbums()
    {
        const auto helper = qEnvironmentVariable("ECHO_PURCHASED_LIVE_SNAPSHOT");
        if (helper.isEmpty())
            QSKIP("Explicit current-account read-only sampling only");
        QFETCH(QString, initialTab);
        QProcess snapshot;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_PLUGIN_PATH",
                           QDir::currentPath() + "/build/qt-official/6.12.1/macos/plugins");
        snapshot.setProcessEnvironment(environment);
        snapshot.start(helper, {});
        QVERIFY(snapshot.waitForFinished(5000));
        QCOMPARE(snapshot.exitCode(), 0);
        const auto accountSnapshot =
            QJsonDocument::fromJson(snapshot.readAllStandardOutput()).object();
        const auto user = accountSnapshot.value("user").toObject();
        const auto device = accountSnapshot.value("device").toObject();
        DeviceIdentity identity{device.value("mid").toString(),
                                device.value("dfid").toString(),
                                device.value("guid").toString(),
                                device.value("mac").toString(),
                                device.value("serverDev").toString(),
                                device.value("uuid").toString(),
                                device.value("renderFingerprint").toString()};
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(identity);
        QVERIFY(api.setAccount(quint64(user.value("userid").toInteger()),
                               user.value("token").toString(), user.value("t1").toString()));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        SongMetadataService metadata(api);
        RouteController router;
        PurchasedService purchased(api, playback, router, true);
        purchased.songs()->attachMetadata(&metadata);
        purchased.registerRoutes(router);
        QFile probe(dir.filePath("AlbumProbe.qml"));
        QVERIFY(probe.open(QIODevice::WriteOnly));
        probe.write("import EchoMusic.Shell\nRoutePage { objectName: \"albumNavigationProbe\" }\n");
        probe.close();
        router.registerPage({"album-detail",
                             "/album/:id",
                             QUrl::fromLocalFile(probe.fileName()),
                             {},
                             true,
                             true,
                             false,
                             {}});
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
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
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1150; height: 800
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width/host.settings.uiScale; height: parent.height/host.settings.uiScale
  scale: host.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
 }
})",
                          QUrl("qrc:/purchased-live-host.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        std::function<QQuickItem *(QQuickItem *, const QString &)> find =
            [&](QQuickItem *item, const QString &name) -> QQuickItem * {
            if (item->objectName() == name && item->isVisible())
                return item;
            for (auto *child : item->childItems())
                if (auto *result = find(child, name))
                    return result;
            return nullptr;
        };
        QVERIFY(router.navigate("purchased", {{"tab", initialTab}}));
        QTRY_VERIFY_WITH_TIMEOUT(PurchasedServiceTestAccess::firstPagesComplete(purchased), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(!purchased.loading(), 30000);
        QVERIFY2(purchased.errorMessage().isEmpty(),
                 "Current-account purchased API reported an error");
        if (!purchased.songsTotal() || !purchased.albumsTotal())
            QSKIP("Non-empty visual coverage requires current-account songs and albums; do not "
                  "select another saved account");
        QCOMPARE(quint64(purchased.songs()->count()), purchased.songsTotal());
        QCOMPARE(quint64(purchased.albums()->count()), purchased.albumsTotal());
        QQuickItem *songView = nullptr;
        QQuickItem *initialView = nullptr;
        QTRY_VERIFY(
            (initialView = find(window->contentItem(),
                                initialTab == "songs" ? "discoverySongs" : "purchasedAlbumsGrid")));
        QTRY_VERIFY(qAbs(initialView->property("contentY").toReal() -
                         initialView->property("originY").toReal() +
                         initialView->property("topMargin").toReal()) < .5);
        QQuickItem *firstRow = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(initialView, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, firstRow),
                                              Q_ARG(int, 0)) &&
                    firstRow);
        const auto firstRowBounds = firstRow->mapRectToScene(firstRow->boundingRect());
        QVERIFY(firstRowBounds.top() >= 0 && firstRowBounds.bottom() <= window->height());
        qInfo() << "Live purchased account: songs" << purchased.songsTotal() << "albums"
                << purchased.albumsTotal();
        const auto captures = qEnvironmentVariable("ECHO_PURCHASED_ARTIFACTS");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const bool scaled : {false, true}) {
                shell.resetZoom();
                if (scaled)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                for (const int tab : {0, 1}) {
                    purchased.selectTab(tab);
                    QTRY_COMPARE(purchased.tab(), tab);
                    QTRY_VERIFY(find(window->contentItem(), "purchasedPage"));
                    QTest::qWait(160);
                    if (tab == 0) {
                        QTRY_VERIFY((songView = find(window->contentItem(), "discoverySongs")));
                        QVERIFY(qAbs(songView->property("contentY").toReal() -
                                     songView->property("originY").toReal() +
                                     songView->property("topMargin").toReal()) < .5);
                    }
                    if (!captures.isEmpty())
                        QVERIFY(window->grabWindow().save(captures +
                                                          QString("/%1-purchased-%2-%3-%4.png")
                                                              .arg(initialTab)
                                                              .arg(tab)
                                                              .arg(int(mode))
                                                              .arg(scaled)));
                }
            }
        }
        purchased.albums()->setQuery("does-not-match-any-purchased-album-20261028");
        QCOMPARE(purchased.albums()->count(), 0);
        purchased.albums()->setQuery({});
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(window->contentItem(), "contentDelegate")));
        const auto albumId = card->property("resourceId").toString();
        QVERIFY(!albumId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(card, "clicked"));
        QTRY_COMPARE(router.current()->name(), QString("album-detail"));
        QCOMPARE(router.current()->resourceId(), albumId);
        QTRY_VERIFY(find(window->contentItem(), "albumNavigationProbe"));
        router.back();
        QTRY_COMPARE(router.current()->name(), QString("purchased"));
        QCOMPARE(quint64(purchased.songs()->count()), purchased.songsTotal());
        QCOMPARE(warnings.size(), 0);
        router.shutdown();
        root.reset();
        purchased.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void likedRowFollowsSourceLookupOrder()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        RouteController router;
        UserPlaylistModel library(api);
        UserPlaylistModelTestAccess::seed(library, api, QStringLiteral("默认收藏"), 1, 0);
        QCOMPARE(library.likedRow(), 0);
        // The exact '我喜欢的音乐' title wins over the pass-3 fallback.
        UserPlaylistModelTestAccess::seedRows(
            library, api, {{QStringLiteral("默认收藏"), 7}, {QStringLiteral("我喜欢的音乐"), 8}});
        QCOMPARE(library.likedRow(), 1);
    }

    void favoritesTracksOrderLoadsSavesAndValidates()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "library-pages-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        FavoritesService favorites(api, playback, library, order, songMetadata, router, false);
        favorites.registerRoutes(router);

        // Hide reordering when no liked playlist resolves.
        QVERIFY(!favorites.canAdjustSongOrder());
        QCOMPARE(favorites.likedListId(), quint64(0));
        UserPlaylistModelTestAccess::seed(library, api, QStringLiteral("收藏专辑"), 2, 555);
        QVERIFY(!favorites.canAdjustSongOrder());
        UserPlaylistModelTestAccess::seed(library, api, QStringLiteral("我喜欢的音乐"), 1, 0, 7);
        QVERIFY(favorites.canAdjustSongOrder());
        QCOMPARE(favorites.likedListId(), quint64(7));
        QCOMPARE(favorites.likedTitle(), QStringLiteral("我喜欢的音乐"));

        // The same editor now also serves other owned playlist detail pages.
        // Their saves must not clear the cached favorites catalog.
        favorites.songs()->replaceSongs(
            {QJsonObject{{"id", "31"}, {"title", "Retained favorite"}}});
        order.openTracks(99, "Other playlist");
        emit order.saved();
        QCOMPARE(favorites.songs()->totalCount(), 1);
        order.close();

        order.openTracks(favorites.likedListId(), favorites.likedTitle());
        QCOMPARE(order.mode(), 1);
        QCOMPARE(order.listId(), quint64(7));
        const auto load = PlaylistOrderModelTestAccess::request(order);
        QVERIFY(load);
        PlaylistOrderModelTestAccess::complete(
            order, load,
            QByteArray(
                R"({"user_id":100,"cloud_list_id":7,"revision":9,"page":{"page":1,"page_size":300,"total":3,"items":[)"
                R"({"song":{"id":"31","title":"甲","artists":[{"id":1,"name":"唱甲"}]},"metadata":{},"file_id":101,"sort_index":0},)"
                R"({"song":{"id":"32","title":"","artists":[]},"metadata":{"source_file_name":"乙.mp3"},"file_id":102,"sort_index":1},)"
                R"({"song":{"id":"33","title":"未知歌曲","artists":[]},"metadata":{},"file_id":103,"sort_index":2}]}})"));
        QVERIFY(order.errorMessage().isEmpty());
        // Hidden (unknown) rows keep their slot but stay out of the editor.
        QCOMPARE(order.rowCount(), 2);
        QCOMPARE(order.data(order.index(0), PlaylistOrderModel::Title).toString(), QString("甲"));
        QCOMPARE(order.data(order.index(0), PlaylistOrderModel::Subtitle).toString(),
                 QString("唱甲"));
        QCOMPARE(order.data(order.index(1), PlaylistOrderModel::Title).toString(), QString("乙"));
        QVERIFY(!order.dirty());

        order.move(1, 0);
        QVERIFY(order.dirty());
        // Version re-read happens before the write; a changed revision aborts.
        order.save();
        const auto stale = PlaylistOrderModelTestAccess::request(order);
        QVERIFY(stale);
        PlaylistOrderModelTestAccess::complete(
            order, stale,
            QByteArray(
                R"({"user_id":100,"cloud_list_id":7,"revision":99,"page":{"page":1,"page_size":1,"total":3,"items":[{"file_id":101}]}})"));
        QVERIFY(order.errorMessage().contains(QStringLiteral("其他位置更新")));
        QVERIFY(order.dirty());
        QVERIFY(!order.saving());

        QSignalSpy saved(&order, &PlaylistOrderModel::saved);
        QSignalSpy notices(&order, &PlaylistOrderModel::notice);
        order.save();
        const auto check = PlaylistOrderModelTestAccess::request(order);
        QVERIFY(check);
        PlaylistOrderModelTestAccess::complete(
            order, check,
            QByteArray(
                R"({"user_id":100,"cloud_list_id":7,"revision":9,"page":{"page":1,"page_size":1,"total":3,"items":[{"file_id":101}]}})"));
        QVERIFY(order.saving());
        const auto sortRequest = PlaylistMutationServiceTestAccess::request(mutations);
        QVERIFY(sortRequest);
        const auto query = ApiClientTestAccess::request(api, sortRequest).value("query").toObject();
        QCOMPARE(query.value("cloud_list_id").toInteger(), qint64(7));
        QCOMPARE(query.value("revision").toInteger(), qint64(9));
        const auto positions = query.value("positions").toArray();
        // Hidden 103 keeps its original slot; visible rows follow the edit.
        QCOMPARE(positions.size(), 3);
        QCOMPARE(positions[0].toObject().value("file_id").toInteger(), qint64(102));
        QCOMPARE(positions[1].toObject().value("file_id").toInteger(), qint64(101));
        QCOMPARE(positions[2].toObject().value("file_id").toInteger(), qint64(103));

        // Sorting completes from the write acknowledgement; refresh is independent.
        PlaylistMutationServiceTestAccess::complete(
            mutations, sortRequest,
            QByteArray(R"({"user_id":100,"cloud_list_id":7,"revision":10,"song_count":3})"));
        QCOMPARE(int(mutations.state()), int(PlaylistMutationService::State::Ready));
        const auto reconcile = PlaylistMutationServiceTestAccess::background(mutations);
        QVERIFY(reconcile);
        PlaylistMutationServiceTestAccess::complete(
            mutations, reconcile,
            QByteArray(
                R"({"user_id":100,"cloud_list_id":7,"revision":10,"page":{"page":1,"page_size":300,"total":3,"items":[{"file_id":102},{"file_id":101},{"file_id":103}]}})"));
        QCOMPARE(saved.count(), 1);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(notices.last().first().toString(), QString("顺序已保存到酷狗"));
        QVERIFY(!notices.last().at(1).toBool());
        QCOMPARE(int(mutations.state()), int(PlaylistMutationService::State::Ready));
        QVERIFY(!order.dirty());
        QVERIFY(!order.saving());
    }

    void songCatalogClearSortRestoresModelOrder()
    {
        SongCatalogModel model;
        const auto seedSong = [](const QString &id, const QString &title) {
            return QJsonObject{{"id", id},
                               {"hash", QString(32, QLatin1Char('A'))},
                               {"title", title},
                               {"artists", QJsonArray{}},
                               {"album_id", "1"},
                               {"cover_url", ""},
                               {"duration_ms", 224653}};
        };
        model.replaceSongs(QJsonArray{seedSong("1", "Zeta"), seedSong("2", "Alpha")});
        QCOMPARE(model.item(0).value("title").toString(), QString("Zeta"));
        QSignalSpy changed(&model, &SongCatalogModel::changed);
        model.toggleSort(1);
        QVERIFY(!changed.isEmpty());
        QCOMPARE(model.sortField(), 1);
        changed.clear();
        model.clearSort();
        QCOMPARE(model.sortField(), 0);
        QCOMPARE(model.sortDirection(), 0);
        // The model falls back to its own arrival order.
        QCOMPARE(model.item(0).value("title").toString(), QString("Zeta"));
        QVERIFY(!changed.isEmpty());
    }
};

QTEST_MAIN(LibraryPagesTest)
#include "LibraryPagesTest.moc"
