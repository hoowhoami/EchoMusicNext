#include "PersonalFmClientPlaylist.h"
#include "PersonalFmProfile.h"
#include "PlaybackRepository_p.h"
#include "UserPlaylistModel.h"
#include "PlaylistMutationService.h"
#include "FavoriteSongIndex.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QTimer>
#include <QtTest>

using namespace EchoMusic;
namespace EchoMusic
{
class FavoriteSongIndexTestAccess
{
public:
    static void seed(FavoriteSongIndex &index, const QJsonArray &rows)
    {
        index.m_base = rows;
        index.m_complete = index.m_hasSnapshot = index.m_hadComplete = true;
        index.publish();
    }
};
} // namespace EchoMusic
namespace
{
QString hash(int n)
{
    return QString::number(n, 16).rightJustified(32, '0');
}
QJsonObject fact(int n, qint64 time = 1700000000000LL)
{
    return {{"hash", hash(n)}, {"mixsong_id", n}, {"collected_at_ms", time}};
}
QJsonObject list(const QString &key, QJsonArray tracks, bool liked = false)
{
    return {{"key", key}, {"liked", liked}, {"tracks", tracks}};
}
QJsonObject songRow(int n, qint64 seconds = 1700000000)
{
    return {{"song", QJsonObject{{"id", QString::number(n)},
                                 {"hash", hash(n)},
                                 {"title", "test"},
                                 {"duration_ms", 90000}}},
            {"collected_at_seconds", seconds},
            {"file_id", n},
            {"sort_index", n}};
}
PlaybackTrack track(int n)
{
    return PlaybackTrack::fromDomain(songRow(n).value("song").toObject());
}
QJsonObject catalog(int n, bool liked = false, bool collected = false)
{
    return {{"cloud_list_id", n},
            {"global_id", QString("G%1").arg(n)},
            {"creator_global_id", QString("PUBLIC%1").arg(n)},
            {"title", liked ? "renamed favorite" : "ordinary"},
            {"kind", collected ? "collected" : "owned"},
            {"creator_id", collected ? 900002 : 900001},
            {"source_code", collected ? 3 : 1},
            {"editable", !collected},
            {"default_kind", liked ? 2 : 0},
            {"updated_at_seconds", n},
            {"song_count", 1},
            {"revision", 1}};
}
} // namespace
class PersonalFmProfileTest : public QObject
{
    Q_OBJECT
private slots:
    void liveLikesDeduplicateHashesBeforeTakingTheRecentLimit()
    {
        ApiClient api(DeviceIdentity::temporary());
        api.setNetworkTransport(1);
        api.setAccount(900001, "offline-profile");
        UserPlaylistModel library(api);
        QJsonArray rows;
        for (int n = 1; n <= 601; ++n)
            rows.append(songRow(n, 1700000000 + n));
        for (int n = 0; n < 600; ++n) {
            auto row = songRow(601, 1700001000 + n);
            auto song = row.value("song").toObject();
            song.insert("id", QString::number(2000 + n));
            song.insert("hash", " " + hash(601).toUpper() + " ");
            row.insert("song", song);
            rows.append(row);
        }
        FavoriteSongIndexTestAccess::seed(*library.favoriteSongs(), rows);
        const auto facts = library.favoriteSongs()->fmProfileTracks();
        QVERIFY(facts.has_value());
        QCOMPARE(facts->size(), 600);
        QSet<QString> hashes;
        for (const auto &row : *facts)
            hashes.insert(row.toObject().value("song").toObject().value("hash").toString());
        QCOMPARE(hashes.size(), 600);
        QVERIFY(hashes.contains(hash(2)));
        QCOMPARE(library.favoriteSongs()->fmProfileTracks({}, 1000)->size(), 601);
        const auto related = library.favoriteSongs()->fmProfileTracks({hash(1)});
        QCOMPARE(related->size(), 601);
        api.shutdown();
    }
    void oldLikedSongInARecentOrdinaryPlaylistKeepsFavoriteFlagAndMembershipCount()
    {
        QTemporaryDir dir;
        bool stored = false;
        QObject callbacks;
        PlaybackRepository repository(dir.filePath("profile.sqlite"));
        repository.saveFmProfile(900001, {list("ordinary", {fact(1, 1800000000000LL)})},
                                 QDateTime::currentMSecsSinceEpoch(), &callbacks,
                                 [&](QString error) { stored = error.isEmpty(); });
        QTRY_VERIFY(stored);
        ApiClient api(DeviceIdentity::temporary());
        api.setNetworkTransport(1);
        api.setAccount(900001, "offline-profile");
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        QJsonArray rows;
        for (int n = 1; n <= 601; ++n)
            rows.append(songRow(n, 1700000000 + n));
        FavoriteSongIndexTestAccess::seed(*library.favoriteSongs(), rows);
        bool publishedWithoutFlag = false;
        PersonalFmProfile profile(api, library, mutations, repository);
        connect(&profile, &PersonalFmProfile::changed, &profile, [&] {
            for (const auto &value : profile.items()) {
                const auto row = value.toObject();
                if (row.value("h").toString() == hash(1) && row.value("f").toInt() != 32)
                    publishedWithoutFlag = true;
            }
        });
        const auto oldLike = [&]() {
            for (const auto &value : profile.items())
                if (value.toObject().value("h").toString() == hash(1))
                    return value.toObject();
            return QJsonObject{};
        };
        QTRY_COMPARE(oldLike().value("f").toInt(), 32);
        QCOMPARE(oldLike().value("C").toInt(), 2);
        QCOMPARE(profile.items().size(), 600);
        QVERIFY(!publishedWithoutFlag);
        profile.shutdown();
        api.shutdown();
    }
    void compactBuilderUsesActualMembershipAverageListeningAndSourceBits()
    {
        const auto now = 1514736000000LL + 604800000LL;
        auto a = fact(10, now);
        a["hash"] = "  " + hash(10).toUpper() + "  ";
        QJsonArray lists{list("a", {a, a}), list("a", {a}), list("b", {a}, true)};
        QJsonArray history{QJsonObject{{"hash", hash(1)},
                                       {"mixsong_id", 1},
                                       {"played_at", now},
                                       {"listened_ms", 180000},
                                       {"play_count", 3},
                                       {"duration_ms", 90000},
                                       {"source", 128}},
                           QJsonObject{{"hash", hash(2)},
                                       {"mixsong_id", 2},
                                       {"played_at", now + 1},
                                       {"listened_ms", 60000},
                                       {"play_count", 1},
                                       {"duration_ms", 60000},
                                       {"source", 1}}};
        const auto result = PersonalFmClientPlaylist::build(
            lists, history,
            {QJsonObject{{"hash", hash(3)}, {"removed_at_ms", now}, {"mixsong_id", 3}}}, now);
        QCOMPARE(result.size(), 4);
        const auto collect = result[0].toObject();
        QCOMPARE(collect.value("C").toInt(), 2);
        QCOMPARE(collect.value("f").toInt(), 32);
        QCOMPARE(collect.value("T").toInteger(), qint64(1));
        QCOMPARE(collect.value("h").toString(), hash(10));
        QCOMPARE(result[1].toObject().value("A").toInt(), 3);
        QCOMPARE(result[1].toObject().value("T").toInt(), 2);
        QCOMPARE(result[2].toObject().value("A").toInt(), 4);
        QCOMPARE(result[2].toObject().value("s").toInt(), 128);
        QCOMPARE(result[3].toObject().value("A").toInt(), 5);
        const auto replaced = PersonalFmClientPlaylist::build(lists, {}, {}, now, QJsonArray{});
        QCOMPARE(replaced.size(), 1);
        QCOMPARE(replaced[0].toObject().value("f").toInt(), 0);
        QCOMPARE(replaced[0].toObject().value("C").toInt(), 1);
        for (const auto &[key, bit] : QList<QPair<QString, quint32>>{{"search:0:query", 1},
                                                                     {"queue:favorites", 16},
                                                                     {"queue:playlist:liked", 2048},
                                                                     {"fm/personal", 128},
                                                                     {"queue:daily-recommend", 256},
                                                                     {"queue:album:1", 512},
                                                                     {"queue:home-discover", 4096},
                                                                     {"queue:history", 8},
                                                                     {"plugin:unknown", 0}})
            QCOMPARE(PersonalFmClientPlaylist::historySource(key), bit);
    }
    void categoriesAndRecentFactsStayWithinProtocolLimits()
    {
        QJsonArray collects, history, garbage;
        for (int n = 1; n <= 1300; ++n) {
            collects.append(fact(n, 1700000000000LL + n));
            history.append(QJsonObject{{"hash", hash(n)}, {"played_at", 1700000000000LL + n}});
            garbage.append(QJsonObject{{"hash", hash(n)}, {"removed_at_ms", 1700000000000LL + n}});
        }
        const auto items = PersonalFmClientPlaylist::build({list("a", collects)}, history, garbage,
                                                           1700000000000LL);
        QCOMPARE(items.size(), 1200);
        QCOMPARE(items[0].toObject().value("h").toString(), hash(1300));
        QCOMPARE(items[599].toObject().value("A").toInt(), 1);
        QCOMPARE(items[600].toObject().value("A").toInt(), 4);
        QCOMPARE(items[1099].toObject().value("A").toInt(), 4);
        QCOMPARE(items[1100].toObject().value("A").toInt(), 5);
        QVERIFY(!items[1100].toObject().contains("m"));
    }
    void persistentFactsHistoryAndGarbageStayAccountScopedAndOrdered()
    {
        QTemporaryDir dir;
        PlaybackStorageWorker worker;
        worker.initialize(dir.filePath("playback.sqlite"));
        QVERIFY(worker.saveFmProfile(1, {list("a", {fact(1)}, true)}, 1234).isEmpty());
        worker.record(1, track(2), 90000, 128);
        worker.record(2, track(3), 0, 1);
        for (int i = 10; i < 115; ++i)
            worker.setFmGarbage(1, track(i), false);
        auto profile = worker.fmProfile(1, std::nullopt);
        QVERIFY(profile.error.isEmpty());
        QCOMPARE(profile.fetchedAt, qint64(1234));
        QCOMPARE(profile.items.size(), 102);
        QCOMPARE(profile.items[0].toObject().value("f").toInt(), 32);
        QCOMPARE(profile.items[1].toObject().value("A").toInt(), 3);
        QCOMPARE(profile.items[1].toObject().value("s").toInt(), 128);
        worker.setFmGarbage(1, track(114), true);
        QCOMPARE(worker.fmProfile(1, std::nullopt).items.size(), 101);
        const auto other = worker.fmProfile(2, std::nullopt);
        QCOMPARE(other.items.size(), 1);
        QCOMPARE(other.items[0].toObject().value("h").toString(), hash(3));
        // A partial refresh retains only failed lists still in the catalog; removed lists retire.
        QVERIFY(worker
                    .saveFmProfile(
                        1, {QJsonObject{{"key", "a"}, {"liked", true}}, list("b", {fact(4)})}, 0)
                    .isEmpty());
        profile = worker.fmProfile(1, std::nullopt);
        QCOMPARE(profile.fetchedAt, qint64(0));
        QCOMPARE(profile.items[0].toObject().value("A").toInt(), 1);
        QCOMPARE(profile.items[1].toObject().value("A").toInt(), 1);
        worker.close();
        PlaybackStorageWorker reopened;
        reopened.initialize(dir.filePath("playback.sqlite"));
        QCOMPARE(reopened.fmProfile(1, std::nullopt).items, profile.items);
        reopened.close();
    }
    void versionEightMigrationKeepsExistingHistoryAndUnknownSource()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("old.sqlite");
        {
            PlaybackStorageWorker worker;
            worker.initialize(path);
            worker.record(1, track(5), 30000, 128);
            worker.close();
        }
        const auto name = QStringLiteral("fm-legacy");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            for (const auto *sql : {"ALTER TABLE playback_history DROP COLUMN source",
                                    "DROP TABLE playback_fm_profile",
                                    "DROP TABLE playback_fm_garbage", "PRAGMA user_version=8"})
                QVERIFY2(query.exec(sql), sql);
        }
        QSqlDatabase::removeDatabase(name);
        PlaybackStorageWorker worker;
        QSignalSpy failed(&worker, &PlaybackStorageWorker::failed);
        worker.initialize(path);
        const auto profile = worker.fmProfile(1, std::nullopt);
        QCOMPARE(failed.size(), 0);
        QVERIFY(profile.error.isEmpty());
        QCOMPARE(profile.items.size(), 1);
        QCOMPARE(profile.items[0].toObject().value("h").toString(), hash(5));
        QCOMPARE(profile.items[0].toObject().value("s").toInt(), 0);
        worker.close();
    }
    void warmupReusesCanonicalLibraryFavoritesAndPublicRouting()
    {
        QTemporaryDir dir;
        QList<QJsonObject> requests;
        ApiClient api(DeviceIdentity::temporary());
        api.setAccount(900001, "offline-profile");
        api.addInterceptor(1, [&](const QJsonObject &request, ApiInterceptNext,
                                  ApiInterceptDone done) {
            requests.append(request);
            const auto operation = request.value("operation").toString();
            QJsonObject payload;
            if (operation == "user_playlist") {
                auto namedLike = catalog(2);
                namedLike.insert("title", QStringLiteral("我喜欢的音乐"));
                payload = {{"page", QJsonObject{{"total", 3},
                                                {"items", QJsonArray{catalog(1, true), namedLike,
                                                                     catalog(3, false, true)}}}},
                           {"total_revision", 1}};
            } else if (operation == "playlist_track_all_new") {
                const auto id = request.value("query").toObject().value("cloud_list_id").toInt();
                payload = {
                    {"page", QJsonObject{{"total", 1}, {"items", QJsonArray{songRow(100 + id)}}}},
                    {"revision", 1}};
            } else if (operation == "playlist_track_all")
                payload = {{"total", 1}, {"items", QJsonArray{songRow(103)}}};
            QTimer::singleShot(0, &api, [done = std::move(done), payload] {
                done({0, QJsonDocument(payload).toJson()});
            });
            return std::function<void()>{};
        });
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackRepository repository(dir.filePath("profile.sqlite"));
        PersonalFmProfile profile(api, library, mutations, repository);
        QTRY_COMPARE_WITH_TIMEOUT(profile.items().size(), 3, 10000);
        QTRY_VERIFY(!profile.refreshing());
        QCOMPARE(library.likedRow(), 0);
        for (const auto &value : profile.items()) {
            const auto row = value.toObject();
            if (row.value("h").toString() == hash(101))
                QCOMPARE(row.value("f").toInt(), 32);
            if (row.value("h").toString() == hash(102))
                QCOMPARE(row.value("f").toInt(), 0);
        }
        int likedRequests = 0, publicRequests = 0;
        for (const auto &request : requests) {
            if (request.value("operation") == "playlist_track_all_new" &&
                request.value("query").toObject().value("cloud_list_id").toInt() == 1)
                ++likedRequests;
            if (request.value("operation") == "playlist_track_all") {
                ++publicRequests;
                QCOMPARE(request.value("query").toObject().value("page_size").toInt(), 200);
                QCOMPARE(request.value("query").toObject().value("global_id").toString(),
                         QStringLiteral("PUBLIC3"));
            }
        }
        QCOMPARE(likedRequests, 1);
        QCOMPARE(publicRequests, 1);
        const auto count = requests.size();
        profile.ensure(true);
        QTest::qWait(30);
        QCOMPARE(requests.size(), count); // fresh profile, no network re-enumeration
        profile.shutdown();
        api.shutdown();
    }
    void failedRefreshRetainsPreviousFactsWithoutRefreshingTheirAge()
    {
        QTemporaryDir dir;
        bool stored = false, read = false;
        qint64 fetchedAt = -1;
        QObject callbacks;
        PlaybackRepository repository(dir.filePath("profile.sqlite"));
        const auto oldTime = QDateTime::currentMSecsSinceEpoch() - 13 * 60 * 60 * 1000;
        repository.saveFmProfile(900001, {list("2", {fact(111)})}, oldTime, &callbacks,
                                 [&](QString error) {
                                     QVERIFY(error.isEmpty());
                                     stored = true;
                                 });
        QTRY_VERIFY(stored);
        int members = 0;
        ApiClient api(DeviceIdentity::temporary());
        api.setAccount(900001, "offline-profile");
        api.addInterceptor(1, [&](const QJsonObject &request, ApiInterceptNext,
                                  ApiInterceptDone done) {
            if (request.value("operation") == "user_playlist") {
                QTimer::singleShot(0, &api, [done = std::move(done)] {
                    done({0, QJsonDocument(
                                 QJsonObject{{"page", QJsonObject{{"items", QJsonArray{catalog(2)}},
                                                                  {"total", 1}}}})
                                 .toJson()});
                });
            } else {
                ++members;
                QTimer::singleShot(0, &api, [done = std::move(done)] {
                    done({1, R"({"kind":"business","message":"offline rejection"})"});
                });
            }
            return std::function<void()>{};
        });
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PersonalFmProfile profile(api, library, mutations, repository);
        QTRY_COMPARE(members, 1);
        QTRY_VERIFY(!profile.refreshing());
        QCOMPARE(profile.items().size(), 1);
        QCOMPARE(profile.items()[0].toObject().value("h").toString(), hash(111));
        repository.requestFmProfile(900001, std::nullopt, &callbacks,
                                    [&](QJsonArray, qint64 time, QString error) {
                                        QVERIFY(error.isEmpty());
                                        fetchedAt = time;
                                        read = true;
                                    });
        QTRY_VERIFY(read);
        QCOMPARE(fetchedAt, oldTime);
        profile.ensure(true);
        QTest::qWait(30);
        QCOMPARE(members, 1);
        profile.shutdown();
        api.shutdown();
    }
    void lateOldAccountResponseCannotPublishOrPersistIntoNewAccount()
    {
        QTemporaryDir dir;
        QList<ApiInterceptDone> held;
        ApiClient api(DeviceIdentity::temporary());
        api.setAccount(900001, "offline-old");
        api.addInterceptor(1, [&](const QJsonObject &request, ApiInterceptNext,
                                  ApiInterceptDone done) {
            if (request.value("operation") == "user_playlist") {
                const auto rows =
                    api.currentAccountUserId() == 900001 ? QJsonArray{catalog(2)} : QJsonArray{};
                QTimer::singleShot(0, &api, [done = std::move(done), rows] {
                    done({0,
                          QJsonDocument(QJsonObject{{"page", QJsonObject{{"items", rows},
                                                                         {"total", rows.size()}}}})
                              .toJson()});
                });
            } else
                held.append(std::move(done));
            return std::function<void()>{};
        });
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackRepository repository(dir.filePath("profile.sqlite"));
        PersonalFmProfile profile(api, library, mutations, repository);
        QTRY_COMPARE(held.size(), 1);
        QVERIFY(api.setAccount(900002, "offline-new"));
        QTRY_COMPARE(library.state(), UserPlaylistModel::State::Ready);
        QTRY_VERIFY(!profile.refreshing());
        held.first()(
            {0, QJsonDocument(QJsonObject{{"page", QJsonObject{{"items", QJsonArray{songRow(999)}},
                                                               {"total", 1}}}})
                    .toJson()});
        QTest::qWait(30);
        QVERIFY(profile.items().isEmpty());
        profile.shutdown();
        api.shutdown();
    }
    void largeCatalogAndPagedMembersHaveBoundedConcurrencyAndStorage()
    {
        QTemporaryDir dir;
        int active = 0, peak = 0, directoryPages = 0;
        bool read = false;
        QObject callbacks;
        ApiClient api(DeviceIdentity::temporary());
        api.setAccount(900001, "offline-large");
        api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                const auto query = request.value("query").toObject();
                QJsonObject payload;
                const bool member = request.value("operation") != "user_playlist";
                if (!member) {
                    ++directoryPages;
                    QJsonArray rows;
                    const int begin = (query.value("page").toInt() - 1) * 30;
                    for (int n = begin + 1; n <= qMin(begin + 30, 55); ++n)
                        rows.append(catalog(n));
                    payload = {{"page", QJsonObject{{"items", rows}, {"total", 55}}},
                               {"total_revision", 1}};
                } else {
                    ++active;
                    peak = qMax(peak, active);
                    const auto id = query.value("cloud_list_id").toInt();
                    const auto page = query.value("page").toInt();
                    QJsonArray rows;
                    for (int n = 0; n < 300; ++n)
                        rows.append(songRow(id * 10000 + (page - 1) * 300 + n));
                    payload = {{"page", QJsonObject{{"items", rows}, {"total", 2000}}},
                               {"revision", 1}};
                }
                QTimer::singleShot(0, &api, [&, done = std::move(done), payload, member] {
                    if (member)
                        --active;
                    done({0, QJsonDocument(payload).toJson()});
                });
                return std::function<void()>{};
            });
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackRepository repository(dir.filePath("profile.sqlite"));
        PersonalFmProfile profile(api, library, mutations, repository);
        QTRY_COMPARE_WITH_TIMEOUT(profile.items().size(), 600, 10000);
        QTRY_VERIFY(!profile.refreshing());
        QCOMPARE(directoryPages, 2);
        QVERIFY(peak <= 3);
        QCOMPARE(active, 0);
        profile.shutdown();
        repository.requestFmProfile(900001, std::nullopt, &callbacks,
                                    [&](QJsonArray items, qint64 time, QString error) {
                                        QVERIFY(error.isEmpty());
                                        QCOMPARE(items.size(), 600);
                                        QVERIFY(time > 0);
                                        read = true;
                                    });
        QTRY_VERIFY(read);
        QSignalSpy closed(&repository, &PlaybackRepository::closed);
        repository.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        const auto name = QStringLiteral("fm-profile-limits");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(dir.filePath("profile.sqlite"));
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT playlists FROM playback_fm_profile"));
            QVERIFY(query.next());
            const auto lists = QJsonDocument::fromJson(query.value(0).toByteArray()).array();
            QCOMPARE(lists.size(), 50);
            int facts = 0;
            for (const auto &row : lists) {
                const auto tracks = row.toObject().value("tracks").toArray();
                QVERIFY(tracks.size() <= 1000);
                facts += tracks.size();
            }
            QCOMPARE(facts, 6000);
        }
        QSqlDatabase::removeDatabase(name);
        api.shutdown();
    }
};
QTEST_GUILESS_MAIN(PersonalFmProfileTest)
#include "PersonalFmProfileTest.moc"
