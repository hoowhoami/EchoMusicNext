#include "HistoryService.h"
#include "CatalogRead.h"
#include <QSqlQuery>
#include <optional>
#include <algorithm>
#include "NativeWindow.h"
#include "NetworkPreferences.h"
#include "PlaybackRepository.h"
#include "PlaybackService.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include "RenderedInk.h"
#include <QJsonArray>
#include <QFile>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include "SettingsStore.h"
#include <QTemporaryDir>
#include <QtTest>
#include <QTcpServer>
#include <iostream>
#include <iterator>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static PlaybackRepository *repository(PlaybackService &service)
    {
        return service.m_repository.get();
    }
    static quint64 select(PlaybackService &service, const PlaybackTrack &track)
    {
        service.finishHistory();
        service.invalidate();
        service.m_track = track;
        service.m_loaded = false;
        service.m_loading = true;
        service.m_playing = false;
        service.m_autoplay = true;
        return service.m_audioSequence;
    }
    static void event(PlaybackService &service, const QJsonObject &event)
    {
        service.consumeOutputEvent(event);
    }
    static void elapsed(PlaybackService &service, qint64 ms)
    {
        service.m_listenedMs = ms;
    }
};
class ApiClientTestAccess
{
public:
    static QJsonObject request(const ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).request;
    }
};
class SongCatalogStorageTestAccess
{
public:
    static void recovering(SongCatalogModel &model, bool value)
    {
        model.m_cacheRecovering = value;
        emit model.cacheRecoveryChanged();
    }
    static int residentViews(const SongCatalogModel &model)
    {
        QSet<int> sources;
        for (const auto source : model.m_hotViews.keys())
            sources.insert(source);
        for (int i = 0; i < model.m_entries.size(); ++i)
            if (model.m_entries[i].view)
                sources.insert(i);
        return sources.size();
    }
    static bool windowReady(const SongCatalogModel &model)
    {
        return !model.m_presentedSources.isEmpty() && !model.m_loadingViews &&
               model.m_viewDemand.size() == 0 && !model.m_writing &&
               model.m_writeCursor == model.m_entries.size();
    }
    static bool wantedOnly(const SongCatalogModel &model)
    {
        for (const auto source : model.m_hotViews.keys())
            if (!model.m_presentedSources.contains(source))
                return false;
        return true;
    }
};
class HistoryOnlineSourceTestAccess
{
public:
    static bool active(const HistoryOnlineSource &s)
    {
        return s.m_active;
    }
    static bool refreshPending(const HistoryOnlineSource &s)
    {
        return s.m_refreshPending;
    }
    static SongSourceCache *cache(const HistoryOnlineSource &s)
    {
        return s.m_cache.get();
    }
    static bool noRichCloudCopies(const HistoryOnlineSource &s)
    {
        const auto empty = [](const auto &record) { return record.song.isEmpty(); };
        return std::all_of(s.m_records.cbegin(), s.m_records.cend(), empty) &&
               std::all_of(s.m_staged.cbegin(), s.m_staged.cend(), empty);
    }
    static void deliver(HistoryOnlineSource &s, quint64 id, const QJsonObject &value)
    {
        s.succeeded(id, QJsonDocument(value).toJson());
    }
    static quint64 pending(const HistoryOnlineSource &s)
    {
        return s.m_request;
    }
    static void finish(HistoryOnlineSource &s, const QJsonObject &value, bool replace = true)
    {
        s.cancel();
        s.m_replace = replace;
        s.m_publishToken = s.m_publication
                               .begin(s.m_api.sessionRevision(), QString::number(s.m_kind),
                                      s.m_songs.totalCount() > 0)
                               .token;
        s.m_revision = s.m_api.sessionRevision();
        s.m_request = s.m_api.capabilities();
        const auto id = s.m_request;
        s.succeeded(id, QJsonDocument(value).toJson());
        s.m_api.cancel(id);
    }
    static void fail(HistoryOnlineSource &s, quint64 id)
    {
        s.failed(id, R"({"kind":"transport","message":"测试读取失败","code":503})");
        s.m_api.cancel(id);
    }
};
class HistoryRecentSourceTestAccess
{
public:
    static quint64 pending(const HistoryRecentSource &s)
    {
        return s.m_request;
    }
    static void finish(HistoryRecentSource &s, bool success = true)
    {
        const auto id = s.m_request;
        if (success)
            emit s.m_api.succeeded(id, R"({"accepted":true,"cursor":"delete-ack"})");
        else
            emit s.m_api.failed(id, 503,
                                R"({"kind":"business","message":"删除被拒绝","code":503})");
        s.m_api.cancel(id);
    }
    static QHash<QString, qint64> capturedOccurrences(const HistoryRecentSource &s,
                                                      const QString &id)
    {
        QHash<QString, qint64> keys;
        const auto target = s.m_targets.constFind(id);
        if (target != s.m_targets.cend())
            for (const auto &row : target->local)
                keys.insert(row.key, row.playedAt);
        return keys;
    }
    static bool released(const HistoryRecentSource &s)
    {
        return s.m_local.isEmpty() && s.m_targets.isEmpty();
    }
    static bool noRichCopies(const HistoryRecentSource &s)
    {
        return std::all_of(s.m_local.cbegin(), s.m_local.cend(),
                           [](const auto &r) { return r.fallback.isEmpty(); });
    }
};
class HistoryServiceTestAccess
{
public:
    static void enableMetadata(HistoryService &s, bool enabled = true)
    {
        s.m_network = enabled;
        if (enabled)
            s.completeSongs();
    }
    static quint64 metadataTicket(const HistoryService &s)
    {
        return s.m_metadataRequests.isEmpty() ? 0 : s.m_metadataRequests.cbegin().key();
    }
    static void metadata(HistoryService &s, quint64 ticket, const QJsonArray &values)
    {
        s.acceptMetadata(ticket, values);
    }
    static void accept(HistoryService &s, const QJsonArray &entries)
    {
        s.accept(entries);
    }
    static QJsonArray entries(const HistoryService &s)
    {
        return s.m_entries;
    }
};
class SongMetadataServiceTestAccess
{
public:
    static void complete(SongMetadataService &s, const QStringList &ids, const QJsonArray &values)
    {
        constexpr quint64 request = 990001;
        s.m_flights.insert(request, ids);
        s.accept(request, QJsonDocument(values).toJson());
    }
    static QSet<QString> waiting(const SongMetadataService &s, quint64 ticket)
    {
        return s.m_jobs.value(ticket).waiting;
    }
};
} // namespace EchoMusic
namespace
{
PlaybackTrack historyTrack(const QString &id, const QString &title, int duration = 180000)
{
    PlaybackTrack track;
    track.id = id;
    track.hash = QString("%1").arg(qHash(id), 32, 16, QChar('0'));
    track.title = title;
    track.artist = "周杰伦";
    track.album = "魔杰座";
    track.cover = "";
    track.durationMs = quint64(duration);
    track.catalogPrivilege = 10;
    track.catalogMetadata =
        QJsonObject{{"catalog_duration_ms", duration}, {"catalog_privilege", 10}};
    return track;
}
QQuickItem *historyVisual(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *found = historyVisual(child, name))
            return found;
    return nullptr;
}
int historyVisualCount(QQuickItem *item, const QString &name)
{
    int count = item->objectName() == name;
    for (auto *child : item->childItems())
        count += historyVisualCount(child, name);
    return count;
}
QObject *historyObject(QObject *object, const QString &name)
{
    if (object->objectName() == name)
        return object;
    for (auto *child : object->children())
        if (auto *found = historyObject(child, name))
            return found;
    return nullptr;
}
} // namespace
class HistoryTest : public QObject
{
    Q_OBJECT
private slots:
    void homeDefersLocalHistoryAndReleasesRowsOnExit()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        service.registerRoutes(router);
        QVERIFY(router.registerPage({"home", "/main/home", QUrl("qrc:/not-instantiated.qml")}));
        QVERIFY(router.navigate("home"));
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        QSignalSpy reads(repository, &PlaybackRepository::historyLoaded);
        QSignalSpy writes(&playback, &PlaybackService::historyChanged);
        QVERIFY(api.setAccount(100, "offline-fixture"));
        repository->record(100, historyTrack("1", "首条记录"), 1000);
        QTRY_COMPARE(writes.size(), 1);
        QVERIFY(router.navigate("history", {{"tab", "rank"}}));
        QVERIFY(router.navigate("history", {{"tab", "album"}}));
        QVERIFY(router.navigate("home"));
        service.recent()->songs()->cacheInvalidated();
        QVERIFY(!service.loading());
        // The sidebar and photo wall can request a manifest in the same turn.
        // They must share a read without constructing the history page models.
        playback.requestHistory();
        playback.requestHistory();
        QTRY_COMPARE(reads.size(), 1);
        QCOMPARE(reads.first()[2].toJsonArray().size(), 1);
        QVERIFY(service.stats().isEmpty());
        QVERIFY(HistoryServiceTestAccess::entries(service).isEmpty());
        QCOMPARE(service.recent()->songs()->totalCount(), 0);
        QCOMPARE(service.songs()->totalCount(), 0);
        QVERIFY(router.navigate("history"));
        QTRY_COMPARE(service.songs()->totalCount(), 1);
        QCOMPARE(reads.size(), 2);
        QCOMPARE(service.stats()["totalSongs"].toInt(), 1);
        auto *recent = service.recent()->songs();
        recent->setQuery("首条");
        router.replaceQuery({{"tab", "rank"}});
        QCOMPARE(service.songs()->totalCount(), 1);
        QVERIFY(router.navigate("home"));
        QVERIFY(!service.localLoaded());
        QVERIFY(HistoryServiceTestAccess::entries(service).isEmpty());
        QCOMPARE(service.songs()->totalCount(), 0);
        QCOMPARE(recent->totalCount(), 0);
        QVERIFY(HistoryRecentSourceTestAccess::released(*service.recent()));
        router.back();
        QCOMPARE(service.songs()->totalCount(), 0);
        router.replaceQuery({{"tab", "songs"}});
        QTRY_COMPARE(recent->totalCount(), 1);
        QCOMPARE(recent->query(), QString("首条"));
        QCOMPARE(reads.size(), 3);
        QVERIFY(router.navigate("home"));
        repository->record(100, historyTrack("2", "后台新增"), 2000);
        QTRY_COMPARE(writes.size(), 2);
        QCOMPARE(reads.size(), 3);
        QCOMPARE(service.songs()->totalCount(), 0);
        router.back();
        QTRY_COMPARE(service.songs()->totalCount(), 2);
        QCOMPARE(reads.size(), 4);
        QCOMPARE(service.recent()->songs()->totalCount(), 2);
        QVERIFY(api.setAccount(200, "offline-fixture"));
        QVERIFY(service.stats().isEmpty());
        QCOMPARE(service.recent()->songs()->totalCount(), 0);
        QTRY_VERIFY(!service.loading());
        QCOMPARE(reads.size(), 5);
        QCOMPARE(service.stats()["totalSongs"].toInt(), 0);
        QVERIFY(router.navigate("home"));
        QVERIFY(api.setAccount(100, "offline-fixture"));
        QVERIFY(service.stats().isEmpty());
        QVERIFY(router.navigate("history", {{"tab", "stats"}}));
        QVERIFY(service.loading());
        QVERIFY(router.navigate("home"));
        QTRY_COMPARE(reads.size(), 6);
        QVERIFY(!service.loading());
        QVERIFY(!service.localLoaded());
        router.back();
        QTRY_COMPARE(service.stats()["totalSongs"].toInt(), 2);
        QCOMPARE(reads.size(), 7);
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void firstHistoryWindowDoesNotWaitForFullSqlIngestion()
    {
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        service.registerRoutes(router);
        QVERIFY(router.registerPage({"home", "/main/home", QUrl("qrc:/not-instantiated.qml")}));
        QVERIFY(router.navigate("history"));
        QTRY_VERIFY(!service.loading());
        QJsonArray entries;
        for (int i = 0; i < 1000; ++i) {
            auto track = historyTrack(QString::number(i + 1), QStringLiteral("历史歌曲 %1").arg(i));
            entries.append(QJsonObject{{"key", QString::number(i)},
                                       {"track", track.toDomain()},
                                       {"played_at", 1760000000000LL - i},
                                       {"play_count", 1},
                                       {"listened_ms", 1000}});
        }
        QElapsedTimer clock;
        qsizetype firstRows = 0;
        qint64 firstMs = -1;
        QObject observer;
        connect(service.recent(), &HistoryRecentSource::changed, &observer, [&] {
            if (!firstRows && service.recent()->songs()->totalCount()) {
                firstRows = service.recent()->songs()->totalCount();
                firstMs = clock.elapsed();
            }
        });
        clock.start();
        HistoryServiceTestAccess::accept(service, entries);
        QTRY_VERIFY(!service.loading());
        QCOMPARE(service.recent()->songs()->totalCount(), 1000);
        qInfo() << "history first window rows=" << firstRows << "first_ms=" << firstMs
                << "complete_ms=" << clock.elapsed();
        QVERIFY(firstRows > 0 && firstRows <= 128);
        QCOMPARE(service.stats().value("totalSongs").toInt(), 1000);
        // Exit during first-window publication. Neither the partial rows nor
        // later completions may populate the next visit to the empty ledger.
        QVERIFY(router.navigate("home"));
        router.back();
        QTRY_VERIFY(!service.loading());
        bool left = false;
        connect(service.recent(), &HistoryRecentSource::changed, &observer, [&] {
            if (!left && service.recent()->songs()->totalCount() > 0) {
                left = true;
                QVERIFY(service.loading());
                QVERIFY(router.navigate("home"));
            }
        });
        HistoryServiceTestAccess::accept(service, entries);
        QTRY_VERIFY(left);
        QVERIFY(!service.localLoaded());
        QVERIFY(HistoryRecentSourceTestAccess::released(*service.recent()));
        QCOMPARE(service.recent()->songs()->totalCount(), 0);
        router.back();
        QTRY_VERIFY(!service.loading());
        QCOMPARE(service.stats().value("totalSongs").toInt(), 0);
        QCOMPARE(service.recent()->songs()->totalCount(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void sharedHistoryKeepsRichSnapshotsInDurableSqlAndReadsThemOnDemand()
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
            HistoryService service(api, playback, metadata, router, false);
            service.registerRoutes(router);
            QVERIFY(router.navigate("history"));
            auto *repository = PlaybackServiceTestAccess::repository(playback);
            auto first = historyTrack("1", "First");
            first.catalogMetadata.insert("opaque", QJsonValue::Null);
            first.catalogMetadata.insert("resources", QJsonArray{QString(400000, 'r')});
            auto second = historyTrack("2", "Second");
            second.catalogMetadata = first.catalogMetadata;
            repository->record(100, first, 1000);
            repository->record(100, second, 2000);
            QTRY_COMPARE(service.songs()->totalCount(), 2);
            QTRY_VERIFY(!service.loading());
            QCOMPARE(service.stats().value("listenedMs").toLongLong(), qint64(3000));
            for (const auto &value : HistoryServiceTestAccess::entries(service)) {
                const auto meta =
                    value.toObject().value("track").toObject().value("metadata").toObject();
                QVERIFY(!meta.contains("resources"));
                QVERIFY(!meta.contains("opaque"));
            }
            std::optional<int> bytes;
            QVERIFY(database.submit(
                this,
                [](QSqlDatabase &db, const QString &) {
                    QSqlQuery query(db);
                    return query.exec(
                               "SELECT coalesce(sum(length(payload)),0) FROM song_payload") &&
                                   query.next()
                               ? query.value(0).toInt()
                               : -1;
                },
                [&](int value) { bytes = value; }));
            QTRY_VERIFY(bytes.has_value());
            QVERIFY(*bytes > 0 && *bytes < 50000);
            const auto tracks = readCatalogTracks(service.songs());
            QCOMPARE(tracks.size(), 2);
            for (const auto &track : tracks) {
                QVERIFY(track.catalogMetadata.value("opaque").isNull());
                QCOMPARE(
                    track.catalogMetadata.value("resources").toArray().first().toString().size(),
                    400000);
                QVERIFY(!track.catalogMetadata.value("history_key").toString().isEmpty());
            }
            // A track request and a full queue command can outlive the page.
            QVERIFY(
                router.registerPage({"other", "/main/other", QUrl("qrc:/not-instantiated.qml")}));
            PlaybackTracks queued;
            PlaybackTrack single;
            service.recent()->songs()->requestSourceTracks(this, [&](auto rows) { queued = rows; });
            service.songs()->requestTrack("1", this, [&](auto track) { single = track; });
            QVERIFY(router.navigate("other"));
            QTRY_COMPARE(queued.size(), 2);
            QTRY_COMPARE(single.id, QString("1"));
            QTRY_COMPARE(service.songs()->totalCount(), 0);
            QCOMPARE(service.recent()->songs()->totalCount(), 0);
            QVERIFY(HistoryRecentSourceTestAccess::released(*service.recent()));
            QVERIFY(service.stats().isEmpty());
            router.back();
            QTRY_COMPARE(service.songs()->totalCount(), 2);
            QTRY_VERIFY(!service.loading());
            QCOMPARE(service.stats().value("listenedMs").toLongLong(), qint64(3000));
            // Deleting ledger membership must not destroy an admitted immutable
            // source version; another account can never resolve its private key.
            QSignalSpy manifest(repository, &PlaybackRepository::historyLoaded);
            repository->loadHistory(100, 1234, true);
            QTRY_COMPARE(manifest.size(), 1);
            const auto entries = manifest.first()[2].toJsonArray();
            QStringList keys;
            for (const auto &entry : entries)
                keys.append(entry.toObject().value("payload_key").toString());
            repository->clearHistory(100);
            std::optional<QList<QJsonObject>> retained;
            repository->requestHistoryTracks(100, keys, this, [&](auto rows, auto error) {
                QVERIFY2(error.isEmpty(), qPrintable(error));
                retained = rows;
            });
            QTRY_VERIFY(retained.has_value());
            QCOMPARE(retained->size(), 2);
            QString isolation;
            repository->requestHistoryTracks(200, keys, this,
                                             [&](auto, auto error) { isolation = error; });
            QTRY_VERIFY(!isolation.isEmpty());
            QTRY_COMPARE(service.songs()->totalCount(), 0);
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
    void loadedOccurrenceImmediatelyPromotesHistoryWithoutDoubleCounting()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        service.songs()->setPresentationWindow(this, 0, 10);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        const auto first = historyTrack("1", "第一首");
        const auto second = historyTrack("2", "第二首");
        QSignalSpy writes(repository, &PlaybackRepository::historyChanged);
        QSignalSpy promotions(&service, &HistoryService::recordPromoted);
        QSignalSpy reads(&playback, &PlaybackService::historyLoaded);
        QSignalSpy failures(repository, &PlaybackRepository::failed);
        const auto loaded = [&](quint64 seq) {
            PlaybackServiceTestAccess::event(playback,
                                             {{"event", "file-loaded"}, {"seq", qint64(seq)}});
            PlaybackServiceTestAccess::event(playback, {{"event", "state-change"},
                                                        {"track_seq", qint64(seq)},
                                                        {"state", QJsonObject{{"playing", true}}}});
        };

        service.refresh();
        QTRY_VERIFY(!reads.isEmpty());
        const auto firstSeq = PlaybackServiceTestAccess::select(playback, first);
        QCOMPARE(service.songs()->count(), 0); // Selection/restoration alone is not a play.
        PlaybackServiceTestAccess::event(playback,
                                         {{"event", "file-loaded"}, {"seq", qint64(firstSeq)}});
        QCOMPARE(writes.size(), 0); // Autoplay must also reach native playing confirmation.
        loaded(firstSeq);
        QTRY_COMPARE(service.songs()->count(), 1); // No refresh, stop or first time tick.
        QCOMPARE(service.songs()->item(0)["title"].toString(), first.title);
        QCOMPARE(
            HistoryServiceTestAccess::entries(service)[0].toObject()["listened_ms"].toInteger(), 0);

        loaded(firstSeq); // Duplicate load, pause/resume and same-track source adoption.
        PlaybackServiceTestAccess::event(
            playback, {{"event", "state-change"}, {"state", QJsonObject{{"paused", true}}}});
        PlaybackServiceTestAccess::event(
            playback, {{"event", "state-change"}, {"state", QJsonObject{{"playing", true}}}});
        PlaybackServiceTestAccess::event(playback, {{"event", "source-switched"}});
        PlaybackServiceTestAccess::elapsed(playback, 1250);
        const auto secondSeq = PlaybackServiceTestAccess::select(playback, second);
        loaded(firstSeq); // Retired load cannot record the newly selected song.
        QCOMPARE(writes.size(), 1);
        PlaybackServiceTestAccess::event(playback, {{"event", "state-change"},
                                                    {"track_seq", qint64(secondSeq)},
                                                    {"state", QJsonObject{{"playing", true}}}});
        QCOMPARE(writes.size(), 1); // Playing may arrive before file-loaded.
        loaded(secondSeq);
        QTRY_COMPARE(service.songs()->count(), 2);
        QCOMPARE(service.songs()->item(0)["title"].toString(), second.title);
        auto entries = HistoryServiceTestAccess::entries(service);
        QCOMPARE(entries[1].toObject()["listened_ms"].toInteger(), 1250);
        QCOMPARE(entries[1].toObject()["play_count"].toInteger(), 1);
        const auto firstPlayedAt = entries[1].toObject()["played_at"].toInteger();

        QTest::qWait(2);
        loaded(PlaybackServiceTestAccess::select(playback, first));
        QTRY_COMPARE(service.songs()->item(0)["title"].toString(), first.title);
        entries = HistoryServiceTestAccess::entries(service);
        QCOMPARE(entries[0].toObject()["play_count"].toInteger(), 2);
        QVERIFY(entries[0].toObject()["played_at"].toInteger() > firstPlayedAt);
        QCOMPARE(writes.size(), 3);
        QCOMPARE(promotions.size(), 2);
        // Replaying the existing top row still produces one visual insertion;
        // duplicate native events and listened-time settlement do not.
        loaded(PlaybackServiceTestAccess::select(playback, first));
        QTRY_COMPARE(
            HistoryServiceTestAccess::entries(service)[0].toObject()["play_count"].toInteger(), 3);
        QCOMPARE(promotions.size(), 3);

        // Deleting the current song must survive its eventual time settlement.
        service.remove(service.songs()->item(0)["resourceId"].toString());
        QTRY_COMPARE(service.songs()->count(), 1);
        PlaybackServiceTestAccess::elapsed(playback, 900);
        PlaybackServiceTestAccess::select(playback, first); // Not loaded: no new play.
        playback.clearHistory();
        QTRY_COMPARE(service.songs()->count(), 0);
        PlaybackServiceTestAccess::elapsed(playback, 500);
        QVERIFY(api.setAccount(200, "another-offline-fixture"));
        loaded(firstSeq); // Old account/load response is retired.
        QSignalSpy stored(repository, &PlaybackRepository::historyLoaded);
        constexpr quint64 readRevision = 990001;
        repository->loadHistory(100, readRevision);
        const auto ownRead = [](const QList<QVariant> &row) {
            return row[0].toULongLong() == 100 && row[1].toULongLong() == readRevision;
        };
        QTRY_VERIFY(std::any_of(stored.cbegin(), stored.cend(), ownRead));
        const auto found = std::find_if(stored.cbegin(), stored.cend(), ownRead);
        QVERIFY(qvariant_cast<QJsonArray>((*found)[2]).isEmpty());
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        QCOMPARE(service.songs()->count(), 0);
        QCOMPARE(failures.size(), 0);
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void metadataCompletesPresentationAndStatsWithoutWritingHistory()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("history"));
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        auto original = historyTrack("1", "原歌曲");
        original.artist = "临时歌手";
        original.album.clear();
        original.catalogMetadata["filename_artist_name"] = "临时歌手";
        original.catalogMetadata["source_file_name"] = "原始.mp3";
        original.catalogMetadata["opaque"] = QJsonObject{{"fact", 42}};
        repository->record(100, original, 12345);
        repository->record(100, original, 23456);
        auto local = historyTrack("local:track", "本地歌曲");
        local.localPath = dir.filePath("local.mp3");
        repository->record(100, local, 1000);
        service.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 2, 5000);
        QTRY_COMPARE(service.stats()["totalPlays"].toInt(), 3);
        QVERIFY(!service.loading());
        const auto before = HistoryServiceTestAccess::entries(service);
        const auto statsBefore = service.stats();
        const auto trackBefore = service.songs()->trackProjection("1").value();
        service.songs()->toggleSelected("1");
        service.songs()->setQuery("正式歌手");
        QCOMPARE(service.songs()->count(), 0);
        HistoryServiceTestAccess::enableMetadata(service);
        const auto ticket = HistoryServiceTestAccess::metadataTicket(service);
        QVERIFY(ticket);
        // The local ID is filtered before any remote lookup is scheduled.
        QCOMPARE(SongMetadataServiceTestAccess::waiting(metadata, ticket), QSet<QString>{"1"});
        const QJsonArray facts{
            QJsonObject{{"id", "1"},
                        {"title", "正式歌曲"},
                        {"artists", QJsonArray{QJsonObject{{"id", 51}, {"name", "正式歌手"}}}},
                        {"album_id", "81"},
                        {"album_title", "正式专辑"},
                        {"cover_url", "https://example.test/1.jpg"},
                        {"hash", "NOT-A-SOURCE"},
                        {"duration_ms", 999000},
                        {"privilege", 0}}};
        SongMetadataServiceTestAccess::complete(metadata, {"1"}, facts);
        QTRY_COMPARE(service.songs()->count(), 1);
        QCOMPARE(HistoryServiceTestAccess::metadataTicket(service), quint64(0));
        QVERIFY(!service.loading());
        QCOMPARE(service.songs()->selectedCount(), 1);
        const auto completed = service.songs()->trackProjection("1").value();
        QCOMPARE(completed.title, QString("正式歌曲"));
        QCOMPARE(completed.album, QString("正式专辑"));
        QCOMPARE(completed.hash, trackBefore.hash);
        QCOMPARE(completed.durationMs, trackBefore.durationMs);
        QCOMPARE(completed.catalogPrivilege, trackBefore.catalogPrivilege);
        QCOMPARE(completed.catalogMetadata["history_key"],
                 trackBefore.catalogMetadata["history_key"]);
        QCOMPARE(completed.catalogMetadata["source_file_name"],
                 trackBefore.catalogMetadata["source_file_name"]);
        QCOMPARE(completed.catalogMetadata["opaque"], trackBefore.catalogMetadata["opaque"]);
        const auto after = HistoryServiceTestAccess::entries(service);
        QCOMPARE(after.size(), before.size());
        for (qsizetype i = 0; i < before.size(); ++i)
            for (const auto &key : {"key", "played_at", "play_count", "listened_ms"})
                QCOMPARE(after[i].toObject()[key], before[i].toObject()[key]);
        QCOMPARE(service.stats()["totalPlays"], statsBefore["totalPlays"]);
        QCOMPARE(service.stats()["statCards"], statsBefore["statCards"]);
        QCOMPARE(service.stats()["topSongs"].toList().first().toMap()["title"].toString(),
                 QString("正式歌曲"));
        QCOMPARE(service.stats()["topAlbum"].toMap()["name"].toString(), QString("正式专辑"));
        service.actions()->appendSong("1", false);
        QCOMPARE(playback.queue()->tracks().last().album, completed.album);
        QCOMPARE(playback.queue()->tracks().last().hash, original.hash);
        // A real SQL re-read proves completion did not record another play or
        // persist its presentation into the history row.
        HistoryServiceTestAccess::enableMetadata(service, false);
        QSignalSpy reads(&playback, &PlaybackService::historyLoaded);
        service.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!reads.isEmpty(), 5000);
        QCOMPARE(HistoryServiceTestAccess::entries(service), before);
        service.songs()->setQuery({});
        service.remove("1");
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 1, 5000);
        QCOMPARE(service.songs()->item(0)["resourceId"].toString(), QString("local:track"));
        service.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void metadataRefreshRouteAccountAndDeletionScopes()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-domain-fixture"));
        PlaybackService playback(api, prefs);
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        service.registerRoutes(router);
        QVERIFY(router.registerPage({"other", "/main/other", QUrl("qrc:/not-instantiated.qml")}));
        QVERIFY(router.navigate("history"));
        const QJsonArray entries{QJsonObject{{"key", "1:history"},
                                             {"play_count", 2},
                                             {"played_at", qint64(1000)},
                                             {"listened_ms", 1234},
                                             {"track", historyTrack("1", "歌曲").toDomain()}}};
        const QJsonArray facts{QJsonObject{{"id", "1"},
                                           {"album_id", "8"},
                                           {"album_title", "新专辑"},
                                           {"cover_url", "https://example.test/1.jpg"}}};
        HistoryServiceTestAccess::accept(service, entries);
        const auto retired = HistoryServiceTestAccess::metadataTicket(service);
        QVERIFY(retired);
        service.refresh();
        HistoryServiceTestAccess::accept(service, entries);
        HistoryServiceTestAccess::metadata(service, retired, facts);
        QVERIFY(service.songs()->trackProjection("1")->cover.isEmpty());
        QVERIFY(router.navigate("other"));
        QCOMPARE(HistoryServiceTestAccess::metadataTicket(service), quint64(0));
        SongMetadataServiceTestAccess::complete(metadata, {"1"}, facts);
        QCOMPARE(service.songs()->totalCount(), 0);
        router.back();
        // The fixture has no SQL backend. Supply the rows for the new visit.
        HistoryServiceTestAccess::accept(service, entries);
        QTRY_COMPARE(service.songs()->trackProjection("1")->cover,
                     QString("https://example.test/1.jpg"));
        HistoryServiceTestAccess::accept(service, entries);
        const auto removing = HistoryServiceTestAccess::metadataTicket(service);
        service.remove("1");
        HistoryServiceTestAccess::metadata(service, removing, facts);
        QCOMPARE(service.songs()->trackProjection("1")->cover,
                 QString("https://example.test/1.jpg"));
        HistoryServiceTestAccess::accept(service, entries);
        const auto oldSession = HistoryServiceTestAccess::metadataTicket(service);
        QVERIFY(api.setAccount(200, "other-offline-domain-fixture"));
        HistoryServiceTestAccess::metadata(service, oldSession, facts);
        QCOMPARE(service.songs()->count(), 0);
        QCOMPARE(HistoryServiceTestAccess::metadataTicket(service), quint64(0));
        service.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void readsRemovesAndClearsAccountHistory()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "history-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        SongMetadataService songMetadata(api);
        HistoryService service(api, playback, songMetadata, router, false);
        service.registerRoutes(router);
        QVERIFY(router.available("history"));
        QSignalSpy notices(&service, &HistoryService::notice);
        service.songs()->setPresentationWindow(this, 0, 10);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        QVERIFY(repository);
        repository->record(100, historyTrack("song-1", "第一首"), 12000);
        QTest::qWait(10);
        repository->record(100, historyTrack("song-2", "第二首"), 5000);
        service.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 2, 5000);
        QTRY_VERIFY(!service.loading());
        const auto stats = service.stats();
        QCOMPARE(stats.value("totalSongs").toInt(), 2);
        QCOMPARE(stats.value("totalPlays").toLongLong(), 2);
        QCOMPARE(stats.value("statCards").toList().size(), 4);
        QCOMPARE(stats.value("calendarDays").toList().size(), 35);
        QCOMPARE(stats.value("hourlyFootprint").toList().size(), 24);
        QCOMPARE(stats.value("topArtists").toList().size(), 1);
        QCOMPARE(stats.value("topArtists").toList().first().toMap().value("name").toString(),
                 QString("周杰伦"));
        QCOMPARE(stats.value("topSongs").toList().size(), 2);
        QCOMPARE(stats.value("topAlbum").toMap().value("name").toString(), QString("魔杰座"));
        QCOMPARE(service.songs()->item(0)["title"].toString(), QString("第二首"));
        const auto item = service.songs()->item(1);
        QCOMPARE(item["title"].toString(), QString("第一首"));
        QCOMPARE(item["artistText"].toString(), QString("周杰伦"));
        QVERIFY(service.songs()
                    ->trackProjection(service.songs()->item(1)["resourceId"].toString())
                    ->catalogMetadata.contains("history_key"));
        QCOMPARE(item["durationText"].toString(), QString("3:00"));
        // Removing uses the view id's history key, not a provider identity.
        service.remove(service.songs()->item(1)["resourceId"].toString());
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 1, 5000);
        QTRY_COMPARE(notices.size(), 1);
        playback.clearHistory();
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 0, 5000);
        QCOMPARE(notices.size(), 1);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void batchRemovalUsesHistoryKeysAndKeepsOtherAccounts()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-history-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        SongMetadataService metadata(api);
        HistoryService service(api, playback, metadata, router, false);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        QSignalSpy failures(&playback, &PlaybackService::historyFailed);
        QSignalSpy notices(&service, &HistoryService::notice);
        const auto first = historyTrack("1", "移除一");
        const auto second = historyTrack("2", "移除二");
        repository->record(100, first, 1000);
        repository->record(100, second, 2000);
        repository->record(100, historyTrack("3", "保留"), 3000);
        repository->record(200, first, 4000);
        repository->record(200, second, 5000);
        service.refresh();
        QTRY_COMPARE(service.songs()->totalCount(), 3);
        service.songs()->setQuery("保留");
        QCOMPARE(service.songs()->count(), 1);
        service.removeMany({});
        service.removeMany({"missing"});
        QCOMPARE(notices.size(), 0);
        // Catalog IDs are not SQLite history keys. Resolve selected source rows
        // even when a filter hides them, deduplicating before the single write.
        service.removeMany({"1", "2", "1", "missing"});
        QTRY_COMPARE(service.songs()->totalCount(), 1);
        QCOMPARE(service.songs()->item(0)["resourceId"].toString(), QString("3"));
        QCOMPARE(service.stats()["totalSongs"].toInt(), 1);
        QCOMPARE(service.stats()["totalPlays"].toInt(), 1);
        QCOMPARE(notices.size(), 1);
        QVERIFY(notices.first().first().toString().contains("2"));
        service.refresh();
        QTRY_VERIFY(!service.loading());
        QCOMPARE(service.songs()->totalCount(), 1);
        QVERIFY(api.setAccount(200, "other-offline-history-fixture"));
        service.songs()->setQuery("");
        service.refresh();
        QTRY_COMPARE(service.songs()->totalCount(), 2);
        QCOMPARE(service.stats()["totalPlays"].toInt(), 2);
        QCOMPARE(failures.size(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void statisticsRespectSnapshotSemanticsAndRenderBoundedContent()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        SongMetadataService metadata(api);
        HistoryService service(api, playback, metadata, router, false);
        const auto today = QDate::currentDate();
        const auto at = QDateTime(today, QTime(7, 0)).toMSecsSinceEpoch();
        const auto yesterday = QDateTime(today.addDays(-1), QTime(20, 0)).toMSecsSinceEpoch();
        QJsonArray entries;
        const auto append = [&](int id, int plays, qint64 time, qint64 listened) {
            entries.append(
                QJsonObject{{"key", QString::number(id)},
                            {"play_count", plays},
                            {"played_at", time},
                            {"listened_ms", listened},
                            {"track", historyTrack(QString::number(id), "歌曲").toDomain()}});
        };
        append(1, 10, at, 60000);
        append(2, 1, yesterday, 60000);
        append(3, 2, 0, -1000);
        HistoryServiceTestAccess::accept(service, entries);
        const auto stats = service.stats();
        QCOMPARE(stats["totalPlays"].toInt(), 13);
        QCOMPARE(stats["listenedMs"].toLongLong(), 120000); // Never duration * plays.
        QCOMPARE(stats["datedSongs"].toInt(), 2);           // Unknown dates are not 1970.
        QCOMPARE(stats["calendarDays"].toList().size(), 35);
        QCOMPARE(stats["hourlyFootprint"].toList().size(), 24);
        QCOMPARE(stats["hourlyFootprint"].toList()[7].toMap()["count"].toInt(), 1);
        QCOMPARE(stats["hourlyFootprint"].toList()[20].toMap()["count"].toInt(), 1);
        QCOMPARE(stats["topSongs"].toList().first().toMap()["id"].toString(), QString("1"));
        QCOMPARE(stats["replayPercent"].toInt(), 67);
        QCOMPARE(stats["statCards"].toList()[1].toMap()["value"].toString(), QString("2 分钟"));
        int dated = 0;
        for (const auto &bucket : stats["hourlyFootprint"].toList()) {
            dated += bucket.toMap()["count"].toInt();
        }
        QCOMPARE(dated, 2);
        QCOMPARE(stats["dateRangeLabel"].toString(),
                 today.addDays(-1).toString("yyyy.MM.dd") + " — " + today.toString("yyyy.MM.dd"));

        // Large snapshots keep six song tiles and at most twelve artist entries.
        entries = {};
        const QStringList titles{"海边的风", "Midnight Walk", "晴天之后",
                                 "慢慢喜欢", "Echoes",        "下一站"};
        const QStringList artists{"林间", "The Blue Hour", "山海", "白日梦", "River", "晚风",
                                  "青空", "北岸",          "远山", "星河",   "小岛",  "南风"};
        for (int i = 0; i < 1000; ++i) {
            auto track = historyTrack(QString::number(i + 1), titles[i % 6]);
            track.artist = artists[i % artists.size()];
            track.album = i % 2 ? "日常的回响" : "沿途的风景";
            QImage cover(48, 48, QImage::Format_RGB32);
            cover.fill(QColor::fromHsv(((i % 6) * 44 + 150) % 360, 95, 180));
            const auto path = dir.filePath(QString("cover-%1.png").arg(i % 6));
            QVERIFY(cover.save(path));
            track.cover = QUrl::fromLocalFile(path).toString();
            entries.append(QJsonObject{
                {"key", track.id},
                {"track", track.toDomain()},
                {"play_count", 1 + i % 8},
                {"listened_ms", 90000},
                {"played_at",
                 QDateTime(today.addDays(-i % 11), QTime(i % 24, 0)).toMSecsSinceEpoch()}});
        }
        HistoryServiceTestAccess::accept(service, entries);
        ThemeStore theme(prefs);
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
import EchoMusic.History
import EchoMusic.Theme
Window {
    id: window
    required property var stats
    visible: true
    width: 1040
    height: stage.height
    color: Theme.main
    Rectangle {
    id: stage
    objectName: "statsStage"
    color: Theme.main
    width: parent.width
    height: body.implicitHeight + 48
    HistoryStatsContent {
        id: body
        objectName: "statsBody"
        x: 24; y: 24
        width: parent.width - 48
        viewportWidth: window.width
        stats: window.stats
    }
    }
})",
                          QUrl("qrc:/statistics-render-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"stats", service.stats()}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_COMPARE(historyVisualCount(window->contentItem(), "historyTopSongRow"), 6);
        QCOMPARE(historyVisualCount(window->contentItem(), "historyTopArtistRow"), 12);
        auto *body = historyVisual(window->contentItem(), "statsBody");
        auto *bar = historyVisual(body, "historyDayBar");
        QVERIFY(body && bar);
        auto *animation = historyObject(bar, "historyBarMotion");
        QVERIFY(animation);
        const auto originalRatio = bar->property("ratio").toReal();
        bar->setProperty("ratio", 1.);
        QTest::qWait(300);
        bar->setProperty("ratio", .2);
        QTest::qWait(60);
        QVERIFY(bar->property("presentedRatio").toReal() > .2);
        QVERIFY(bar->property("presentedRatio").toReal() < 1.);
        QVERIFY(animation->property("running").toBool());
        auto *fill = historyVisual(bar, "historyBarFill");
        QVERIFY(fill && fill->height() > bar->height() * .2 && fill->height() < bar->height());
        window->hide();
        QTRY_COMPARE(bar->property("presentedRatio").toReal(), .2);
        QVERIFY(!animation->property("running").toBool());
        window->show();
        theme.setMotionEnabled(false);
        bar->setProperty("ratio", .7);
        QCOMPARE(bar->property("presentedRatio").toReal(), .7);
        bar->setProperty("ratio", originalRatio);
        theme.setMotionEnabled(true);
        QSignalSpy playRequested(body, SIGNAL(playRequested(QString)));
        auto *favoritePlay = historyVisual(body, "historyFavoritePlay");
        QVERIFY(favoritePlay && favoritePlay->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(favoritePlay, "clicked"));
        QCOMPARE(playRequested.size(), 1);
        QCOMPARE(playRequested.first().first().toString(),
                 service.stats()["topSongs"].toList().first().toMap()["id"].toString());
        const auto artifacts = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
        // An explicit local domain snapshot can render current artwork after
        // the deterministic regression above. It never opens a user database.
        const auto preview = qEnvironmentVariable("ECHO_HISTORY_RENDER_SNAPSHOT");
        if (!preview.isEmpty() && !artifacts.isEmpty()) {
            QFile input(preview);
            QVERIFY(input.open(QIODevice::ReadOnly));
            const auto document = QJsonDocument::fromJson(input.readAll());
            QVERIFY(document.isArray() && !document.array().isEmpty());
            HistoryServiceTestAccess::accept(service, document.array());
            window->setProperty("stats", service.stats());
        }
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto width : {1040, 430}) {
                window->resize(width, window->height());
                QTest::qWait(250);
                QTRY_VERIFY(body->height() > 500);
                auto *clock = historyVisual(body, "historyClockDial");
                auto *timePanel = historyVisual(body, "historyTimeCard");
                qInfo() << "clock-layout" << width << clock->x() << clock->parentItem()->width()
                        << timePanel->width()
                        << clock->mapToScene(QPointF(clock->width() / 2, 0)).x()
                        << timePanel->mapToScene(QPointF(timePanel->width() / 2, 0)).x();
                QTRY_COMPARE_WITH_TIMEOUT(body->property("pendingImages").toInt(), 0, 8000);
                if (!artifacts.isEmpty()) {
                    QVERIFY(QDir().mkpath(artifacts));
                    auto *stage = historyVisual(window->contentItem(), "statsStage");
                    auto capture = stage->grabToImage();
                    QVERIFY(capture);
                    QSignalSpy ready(capture.data(), &QQuickItemGrabResult::ready);
                    QTRY_VERIFY(!ready.isEmpty());
                    QVERIFY(capture->image().save(
                        artifacts + QString("/redesign-%1-%2.png")
                                        .arg(mode == ThemeStore::Light ? "light" : "dark")
                                        .arg(width)));
                }
            }
        }
        theme.setGlobalFontSizeScale(150);
        window->setWidth(850);
        QTRY_COMPARE(historyVisual(body, "historyStatGrid")->property("columns").toInt(), 2);
        QTRY_COMPARE(historyVisual(body, "historyActivityGrid")->property("columns").toInt(), 1);
        theme.setGlobalFontSizeScale(100);
        HistoryServiceTestAccess::accept(service, {});
        window->setProperty("stats", service.stats());
        QTRY_VERIFY(historyVisual(body, "historyStatsEmpty")->isVisible());
        QVERIFY(!historyVisual(body, "historyRankingGrid")->isVisible());
        body->setProperty("loading", true);
        QTRY_COMPARE(historyVisual(body, "historyStatsEmptyTitle")->property("text").toString(),
                     QString("正在整理听歌记录"));
        body->setProperty("loading", false);
        body->setProperty("errorMessage", "读取失败");
        auto *retry = historyVisual(body, "historyStatsRetry");
        QTRY_VERIFY(retry->isVisible());
        QSignalSpy retryRequested(body, SIGNAL(retryRequested()));
        QVERIFY(QMetaObject::invokeMethod(retry, "clicked"));
        QCOMPARE(retryRequested.size(), 1);
        QCOMPARE(service.stats()["listenedMs"].toLongLong(), 0);
        QVERIFY(service.stats()["dateRangeLabel"].toString().isEmpty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        root.reset();
        service.shutdown();
        metadata.shutdown();
        router.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void statisticsRollSummaryNumbersAndRetireHiddenPresentation()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList errors;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &warnings) {
            for (const auto &warning : warnings)
                errors.append(warning.toString());
        });
        QVariantMap stats{
            {"totalPlaysLabel", "1,597"},
            {"statCards",
             QVariantList{QVariantMap{{"value", "211"}, {"unit", "首"}, {"label", "听过的歌曲"}},
                          QVariantMap{{"value", "88 小时"}, {"unit", ""}, {"label", "已记录时长"}},
                          QVariantMap{{"value", "188"}, {"unit", "位"}, {"label", "常听歌手"}},
                          QVariantMap{{"value", "59"}, {"unit", "%"}, {"label", "复听歌曲占比"}}}}};
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.History
import EchoMusic.Theme
Window {
    id: window
    required property var stats
    visible: true
    width: 820
    height: 240
    color: Theme.main
    HistoryStatsOverview {
        objectName: "overview"
        x: 24
        y: 24
        width: parent.width - 48
        stats: window.stats
    }
})",
                          QUrl("qrc:/statistics-number-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties({{"stats", stats}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *overview = historyVisual(window->contentItem(), "overview");
        auto *total = historyVisual(overview, "historyTotalPlays");
        QVERIFY(total);
        QList<QPointer<QQuickItem>> numbers{total};
        QList<QQuickItem *> pending{overview};
        while (!pending.isEmpty()) {
            auto *item = pending.takeFirst();
            pending.append(item->childItems());
            if (item->objectName() == "historyMetricValue")
                numbers.append(item);
        }
        QCOMPARE(numbers.size(), 5);
        for (auto number : numbers) {
            QTRY_VERIFY(historyObject(number, "digitRoll"));
            QCOMPARE(historyObject(number, "digitRoll")->property("duration").toInt(), 900);
        }
        auto *roll = historyObject(total, "digitRoll");
        QPointer<QObject> presentation = roll->property("target").value<QObject *>();
        QSet<int> intermediateDigits;
        const auto artifacts = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
        bool capturedFrame = false;
        QElapsedTimer clock;
        clock.start();
        while (roll->property("running").toBool() && clock.elapsed() < 2000) {
            auto *digit = historyVisual(total, "rollingDigit-3");
            QVERIFY(digit);
            const auto value = historyObject(digit, "rollingDigitValue")->property("text").toInt();
            if (value > 0 && value < 9) {
                intermediateDigits.insert(value);
                if (!artifacts.isEmpty() && !capturedFrame) {
                    QVERIFY(QDir().mkpath(artifacts));
                    QVERIFY(window->grabWindow().save(artifacts + "/statistics-number-midway.png"));
                    capturedFrame = true;
                }
            }
            QTest::qWait(16);
        }
        QVERIFY(intermediateDigits.size() >= 2);
        for (auto number : numbers)
            QTRY_VERIFY(!historyObject(number, "digitRoll")->property("running").toBool());
        QCOMPARE(total->property("text").toString(), QString("1,597 次播放"));
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/statistics-number-final.png"));

        auto cards = stats["statCards"].toList();
        const QStringList values{"212", "89 小时", "189", "60"};
        for (int i = 0; i < cards.size(); ++i) {
            auto card = cards[i].toMap();
            card["value"] = values[i];
            cards[i] = card;
        }
        stats["statCards"] = cards;
        stats["totalPlaysLabel"] = "1,608";
        root->setProperty("stats", stats);
        QCOMPARE(roll->property("target").value<QObject *>(), presentation.data());
        for (auto number : numbers) {
            QVERIFY(number); // A snapshot refresh must retain all four delegates.
            QTRY_VERIFY(historyObject(number, "digitRoll")->property("running").toBool());
        }
        QTest::qWait(100);
        auto *units = historyVisual(total, "rollingDigit-4");
        QVERIFY(units);
        QVERIFY(units->property("position").toReal() > 7);
        QVERIFY(units->property("position").toReal() < 8);
        overview->setProperty("resourceActive", false);
        for (auto number : numbers)
            QTRY_VERIFY(!historyObject(number, "digitRoll"));
        QTRY_VERIFY(presentation.isNull());
        overview->setProperty("resourceActive", true);
        for (auto number : numbers) {
            QTRY_VERIFY(historyObject(number, "digitRoll"));
            QVERIFY(!historyObject(number, "digitRoll")->property("running").toBool());
        }
        overview->setProperty("animate", false);
        for (auto number : numbers)
            QTRY_VERIFY(!historyObject(number, "digitRoll"));
        QCOMPARE(total->property("text").toString(), QString("1,608 次播放"));
        overview->setProperty("animate", true);
        theme.setMotionEnabled(false);
        for (auto number : numbers)
            QTRY_VERIFY(!historyObject(number, "digitRoll"));
        theme.setMotionEnabled(true);
        window->hide();
        for (auto number : numbers)
            QTRY_VERIFY(!historyObject(number, "digitRoll"));
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
    }
    void conceptSourcesSeparateCloudFactsAndAccountLifetimes()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        SessionDatabase database(dir.filePath("online-session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        HistoryService service(api, playback, metadata, router, true);
        auto &cloud = *service.cloudHistory();
        auto &week = *service.weekRank();
        using A = HistoryOnlineSourceTestAccess;
        const QJsonObject one{{"id", "123"},
                              {"hash", QString(32, QChar('1'))},
                              {"title", "云端歌曲"},
                              {"metadata", QJsonObject{{"play_count", 7},
                                                       {"played_at", 1760000000000LL},
                                                       {"cloud_operation", 1}}}};
        const QJsonObject removed{{"id", "456"}, {"metadata", QJsonObject{{"cloud_operation", 0}}}};
        A::finish(cloud,
                  {{"items", QJsonArray{one, removed}}, {"cursor", "one"}, {"has_more", true}});
        QTRY_COMPARE(cloud.songs()->totalCount(), 1);
        QCOMPARE(service.songs()->totalCount(), 0);
        QCOMPARE(service.stats().value("totalPlays").toInt(), 0);
        auto older = removed;
        older["hash"] = QString(32, QChar('2'));
        older["metadata"] = QJsonObject{{"cloud_operation", 1}};
        auto updated = one;
        updated["metadata"] =
            QJsonObject{{"play_count", 9}, {"played_at", 1760000005000LL}, {"cloud_operation", 1}};
        A::finish(
            cloud,
            {{"items",
              QJsonArray{updated, older,
                         QJsonObject{{"id", "789"},
                                     {"hash", QString(32, QChar('3'))},
                                     {"metadata", QJsonObject{{"played_at", 1760000009000LL}}}}}},
             {"cursor", "two"},
             {"has_more", false}},
            false);
        QTRY_COMPARE(cloud.songs()->totalCount(), 3);
        auto snapshot = readCatalogTracks(cloud.songs());
        QCOMPARE(snapshot.size(), 3);
        QCOMPARE(snapshot[0].id, QString("789"));
        QCOMPARE(snapshot[1].id, QString("123"));
        QCOMPARE(snapshot[1].catalogMetadata.value("play_count").toInt(), 9);
        A::finish(
            cloud,
            {{"items", QJsonArray{QJsonObject{{"id", "123"},
                                              {"metadata", QJsonObject{{"cloud_operation", 0}}}}}},
             {"cursor", "three"},
             {"has_more", false}},
            false);
        QTRY_COMPARE(cloud.songs()->totalCount(), 2);
        QVERIFY(!cloud.hasMore());
        A::finish(week, {{"items",
                          QJsonArray{QJsonObject{{"id", "123"},
                                                 {"title", "排行歌曲"},
                                                 {"metadata", QJsonObject{{"listen_count", 18}}}}}},
                         {"listen_total", 1077}});
        QTRY_COMPARE(week.songs()->sourceData(0, SongCatalogModel::ExtraText).toString(),
                     QString("18次"));
        QCOMPARE(cloud.songs()->sourceData(0, SongCatalogModel::ExtraText).toString(), QString());
        cloud.setActive(true);
        cloud.refresh();
        const auto request = A::pending(cloud);
        QVERIFY(request);
        A::fail(cloud, request);
        QTRY_COMPARE(cloud.songs()->totalCount(), 2);
        QVERIFY(!cloud.errorMessage().isEmpty());
        cloud.retry();
        QVERIFY(A::pending(cloud));
        cloud.setActive(false);
        QCOMPARE(A::pending(cloud), quint64(0));
        QVERIFY(api.setAccount(900002, "new-protocol-test"));
        QCOMPARE(cloud.songs()->totalCount(), 0);
        QCOMPARE(week.songs()->totalCount(), 0);
        QVERIFY(cloud.errorMessage().isEmpty());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void cloudSyncPublishesFirstAndCompletedSnapshotsAndKeepsCachedRefresh()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(900001, "offline-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        auto &cloud = *service.cloudHistory();
        QSignalSpy published(&cloud, &HistoryOnlineSource::recordsChanged);
        using A = HistoryOnlineSourceTestAccess;
        const auto page = [](int first, bool more) {
            QJsonArray songs;
            for (int id = first; id < first + 2; ++id)
                songs.append(
                    QJsonObject{{"id", QString::number(id)},
                                {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
                                {"title", QString::number(id)},
                                {"metadata", QJsonObject{{"played_at", 1760000000000LL + id},
                                                         {"cloud_operation", 1}}}});
            return QJsonObject{
                {"items", songs}, {"cursor", QString::number(first)}, {"has_more", more}};
        };
        A::finish(cloud, page(10, true));
        QTRY_COMPARE(cloud.songs()->totalCount(), 2);
        QTRY_VERIFY(!cloud.loading());
        A::finish(cloud, page(20, true), false);
        QTRY_VERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->totalCount(), 2);
        QCOMPARE(published.size(), 1);
        QVERIFY(A::noRichCloudCopies(cloud));
        A::finish(cloud, page(30, false), false);
        QTRY_COMPARE(cloud.songs()->totalCount(), 6);
        QCOMPARE(published.size(), 2);
        QCOMPARE(service.recent()->songs()->totalCount(), 6);
        A::finish(cloud, page(70, true));
        QTRY_VERIFY(!cloud.loading());
        QCOMPARE(cloud.songs()->totalCount(), 6);
        QCOMPARE(published.size(), 2); // Refresh keeps the complete accepted list.
        cloud.removeAcknowledged({70}, 1760000001);
        A::finish(cloud, {{"items", QJsonArray{}}, {"has_more", false}}, false);
        QTRY_COMPARE(cloud.songs()->totalCount(), 1);
        const auto accepted = readCatalogTracks(cloud.songs());
        QCOMPARE(accepted.size(), 1);
        QCOMPARE(accepted.first().id, QString("71"));
        QVERIFY(api.setAccount(900002, "second-offline-fixture"));
        QObject observer;
        connect(&cloud, &HistoryOnlineSource::recordsChanged, &observer, [&] {
            if (!cloud.records().isEmpty() && api.currentAccountUserId() == 900002)
                QVERIFY(api.setAccount(900003, "reentrant-offline-fixture"));
        });
        A::finish(cloud, page(90, true));
        QTRY_COMPARE(api.currentAccountUserId(), quint64(900003));
        QCOMPARE(cloud.songs()->totalCount(), 0);
        QVERIFY(cloud.summary().isEmpty());
        QVERIFY(!cloud.hasMore());
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void mergedOccurrenceKeysSurvivePromotionAndRelease()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        PlaybackService playback(api, prefs);
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, false);
        auto *recent = service.recent();
        const auto entry = [](QString key, qint64 time) {
            auto track = historyTrack(key, key);
            track.songId = 123;
            return QJsonObject{{"track", track.toDomain()}, {"key", key}, {"played_at", time}};
        };
        HistoryServiceTestAccess::accept(service,
                                         {entry("a", 100), entry("b", 300), entry("c", 200)});
        QCOMPARE(recent->songs()->totalCount(), 1);
        const QHash<QString, qint64> expected{{"a", 100}, {"b", 300}, {"c", 200}};
        QCOMPARE(HistoryRecentSourceTestAccess::capturedOccurrences(*recent, "b"), expected);
        recent->releaseRows();
        QVERIFY(HistoryRecentSourceTestAccess::released(*recent));
        service.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    void pluginHistoryMergesAndDeletesBySongId_data()
    {
        QTest::addColumn<bool>("sql");
        QTest::newRow("session-sql") << true;
        QTest::newRow("memory") << false;
    }
    void pluginHistoryMergesAndDeletesBySongId()
    {
        QFETCH(bool, sql);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-plugin-history"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        if (sql) {
            metadata.enableSqlIndex(database);
            playback.attachMetadata(metadata);
        }
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        auto track = historyTrack("kugou:" + QString(32, 'a'), "插件歌曲");
        track.hash = QString(32, 'A');
        track.songId = 123;
        track.catalogMetadata["plugin_data"] = QJsonObject{{"song_id", "999"}};
        auto alias = track;
        alias.id = "other:" + track.hash;
        repository->record(900001, alias, 1000);
        repository->record(900001, track, 2000);
        service.refresh();
        auto &recent = *service.recent();
        QTRY_COMPARE(service.stats().value("totalPlays").toInt(), 2);
        QCOMPARE(service.stats().value("totalSongs").toInt(), 1);
        QTRY_COMPARE(recent.songs()->totalCount(), 1);
        const auto ledger = service.stats();
        const QJsonObject cloud{
            {"id", "123"},
            {"hash", track.hash.toLower()},
            {"title", track.title},
            {"metadata", QJsonObject{{"cloud_operation", 1},
                                     {"played_at", QDateTime::currentMSecsSinceEpoch()},
                                     {"play_count", 90}}}};
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{cloud}}, {"has_more", false}});
        QTRY_COMPARE(service.cloudHistory()->songs()->totalCount(), 1);
        QCOMPARE(recent.songs()->totalCount(), 1);
        QCOMPARE(service.stats(), ledger);
        const auto tracks = readCatalogTracks(recent.songs());
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.first().songId, track.songId);
        QCOMPARE(tracks.first().stableKey(), track.stableKey());
        QCOMPARE(tracks.first().catalogMetadata.value("history_key").toString(),
                 QString("catalog:123"));
        QCOMPARE(tracks.first().catalogMetadata.value("play_count").toInt(), 2);
        QCOMPARE(tracks.first().catalogMetadata.value("plugin_data"),
                 track.catalogMetadata.value("plugin_data"));
        // A provider can reuse the same row id and audio for another release.
        auto other = track;
        other.songId = 456;
        other.title = "另一个版本";
        repository->record(900001, other, 4000);
        QTRY_COMPARE(service.stats().value("totalSongs").toInt(), 2);
        QTRY_COMPARE(recent.songs()->totalCount(), 2);
        const auto versions = readCatalogTracks(recent.songs());
        QCOMPARE(versions.size(), 2);
        QString selected;
        for (int i = 0; i < versions.size(); ++i) {
            const auto id = recent.songs()->item(i).value("resourceId").toString();
            QVERIFY(!id.isEmpty());
            QCOMPARE(versions[i].id, id);
            if (versions[i].songId == 123)
                selected = id;
        }
        QVERIFY(!selected.isEmpty());
        QVERIFY(versions[0].id != versions[1].id);
        using A = HistoryRecentSourceTestAccess;
        recent.remove(selected);
        const auto request = ApiClientTestAccess::request(api, A::pending(recent));
        QCOMPARE(request.value("query").toObject().value("song_ids").toArray(), QJsonArray{123});
        QCOMPARE(service.songs()->totalCount(), 2);
        A::finish(recent);
        QTRY_VERIFY(!recent.deleting());
        QTRY_COMPARE(service.songs()->totalCount(), 1);
        QCOMPARE(service.cloudHistory()->songs()->totalCount(), 0);
        QCOMPARE(recent.songs()->totalCount(), 1);
        const auto remaining = readCatalogTracks(recent.songs());
        QCOMPARE(remaining.size(), 1);
        QCOMPARE(remaining.first().songId, other.songId);
        QCOMPARE(remaining.first().title, other.title);
        QCOMPARE(service.stats().value("totalPlays").toInt(), 1);
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void mergedHistorySharesSqlOrdersByNewestAndKeepsLocalLedger()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-merge-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        auto track = historyTrack("123", "同名歌曲");
        track.catalogMetadata.insert("source_extension", QString(6000, 'L'));
        repository->record(900001, track, 12000);
        repository->record(900001, historyTrack("456", "同名歌曲"), 3000);
        service.refresh();
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 2);
        const auto ledger = service.stats();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        auto cloudSong = [](QString id, qint64 at) {
            return QJsonObject{{"id", id},
                               {"hash", QString(32, 'b')},
                               {"title", "同名歌曲"},
                               {"metadata", QJsonObject{{"played_at", at},
                                                        {"play_count", 90},
                                                        {"cloud_operation", 1},
                                                        {"source_extension", QString(6000, 'C')}}}};
        };
        HistoryOnlineSourceTestAccess::finish(
            *service.cloudHistory(),
            {{"items", QJsonArray{cloudSong("123", now + 5000), cloudSong("789", now + 10000)}},
             {"cursor", "complete"},
             {"has_more", false}});
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 3);
        auto tracks = readCatalogTracks(service.recent()->songs());
        QCOMPARE(tracks.size(), 3);
        QCOMPARE(tracks[0].id, QString("789"));
        QCOMPARE(tracks[1].id, QString("123"));
        QCOMPARE(tracks[2].id, QString("456")); // Same title never merges versions.
        QCOMPARE(tracks[0].catalogMetadata.value("source_extension").toString(),
                 QString(6000, 'C'));
        QCOMPARE(tracks[1].catalogMetadata.value("source_extension").toString(),
                 QString(6000, 'L'));
        QCOMPARE(service.stats(), ledger); // Cloud counts/time never change the local ledger.
        QVERIFY(HistoryRecentSourceTestAccess::noRichCopies(*service.recent()));
        QVERIFY(HistoryOnlineSourceTestAccess::noRichCloudCopies(*service.cloudHistory()));
        QVERIFY(api.setAccount(900002, "other-isolated-fixture"));
        QCOMPARE(service.recent()->songs()->totalCount(), 0);
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void cloudHistoryBoundsAutomaticReadsAndRejectsCursorCycles()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-batch-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto &cloud = *service.cloudHistory();
        using C = HistoryOnlineSourceTestAccess;
        const auto page = [](const QString &cursor, bool more = true) {
            return QJsonObject{{"cursor", cursor}, {"items", QJsonArray{}}, {"has_more", more}};
        };
        C::finish(cloud, page("a"));
        C::finish(cloud, page("b"), false);
        auto loop = page("a");
        loop["items"] = QJsonArray{QJsonObject{{"id", "123"}, {"title", "重复页"}}};
        C::finish(cloud, loop, false);
        QVERIFY(!cloud.errorMessage().isEmpty());
        QVERIFY(!cloud.hasMore());
        QVERIFY(cloud.records().isEmpty());
        cloud.setActive(true);
        cloud.retry();
        QVERIFY(C::pending(cloud));
        C::deliver(cloud, C::pending(cloud), page("a"));
        QVERIFY(cloud.errorMessage().isEmpty());
        cloud.setActive(false);
        for (int i = 2; i <= 100; ++i)
            C::finish(cloud, page(QString::number(i)), false);
        QVERIFY(cloud.hasMore());
        QVERIFY(!cloud.loaded());
        QVERIFY(cloud.errorMessage().contains("100"));
        cloud.setActive(true);
        QCOMPARE(C::pending(cloud), quint64(0));
        cloud.retry();
        const auto id = C::pending(cloud);
        QVERIFY(id);
        QCOMPARE(
            ApiClientTestAccess::request(api, id).value("query").toObject().value("bp").toString(),
            QString("100"));
        C::deliver(cloud, id, page("end", false));
        QVERIFY(cloud.loaded());
        QVERIFY(cloud.errorMessage().isEmpty());
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void failedDeletionsStayIndependentUntilExplicitRetry()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-batch-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto &cloud = *service.cloudHistory();
        auto &recent = *service.recent();
        using A = HistoryRecentSourceTestAccess;
        using C = HistoryOnlineSourceTestAccess;
        QJsonArray songs;
        for (int i = 1; i <= 4; ++i)
            songs.append(QJsonObject{{"id", QString::number(i)}, {"title", QString::number(i)}});
        C::finish(cloud, {{"items", songs}, {"has_more", false}});
        const auto query = [&] {
            return ApiClientTestAccess::request(api, A::pending(recent)).value("query").toObject();
        };
        recent.removeMany({"1", "2"});
        const auto first = query();
        A::finish(recent, false);
        recent.remove("3");
        QCOMPARE(query().value("song_ids").toArray(), QJsonArray{3});
        A::finish(recent, false);
        recent.removeMany({"2", "4"});
        QCOMPARE(query().value("song_ids").toArray(), (QJsonArray{2, 4}));
        A::finish(recent);
        QCOMPARE(A::pending(recent), quint64(0));
        QVERIFY(recent.retryAvailable());
        recent.retryDeletion();
        QCOMPARE(query().value("song_ids").toArray(), QJsonArray{3});
        A::finish(recent);
        QVERIFY(recent.retryAvailable());
        QCOMPARE(A::pending(recent), quint64(0));
        recent.retryDeletion();
        QCOMPARE(query().value("song_ids").toArray(), QJsonArray{1});
        QCOMPARE(query().value("played_at"), first.value("played_at"));
        recent.releaseRows();
        A::finish(recent, false);
        QVERIFY(recent.retryAvailable());
        QVERIFY(A::released(recent));
        QCOMPARE(recent.songs()->totalCount(), 0);
        QVERIFY(api.setAccount(900002, "another-test-account"));
        QVERIFY(!recent.retryAvailable());
        recent.retryDeletion();
        QCOMPARE(A::pending(recent), quint64(0));
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void mergedDeletionWaitsForCloudAckAndKeepsLaterPlay()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-deletion-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        const auto track = historyTrack("123", "删除期间再次播放");
        repository->record(900001, track, 1000);
        service.refresh();
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 1);
        auto song = QJsonObject{
            {"id", "123"},
            {"hash", track.hash},
            {"title", track.title},
            {"metadata", QJsonObject{{"played_at", QDateTime::currentMSecsSinceEpoch() - 10000},
                                     {"cloud_operation", 1}}}};
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{song}}, {"has_more", false}});
        QTRY_COMPARE(service.cloudHistory()->songs()->totalCount(), 1);
        auto &recent = *service.recent();
        using A = HistoryRecentSourceTestAccess;
        QSignalSpy removed(&recent, &HistoryRecentSource::removed);
        recent.removeMany({"123", "123", "missing"});
        QVERIFY(recent.deleting());
        const auto first = A::pending(recent);
        QVERIFY(first);
        const auto request = ApiClientTestAccess::request(api, first);
        QCOMPARE(request.value("operation").toString(), QString("youth_playhistory_upload"));
        QCOMPARE(request.value("query").toObject().value("operation").toInt(), 0);
        QCOMPARE(request.value("query").toObject().value("song_ids").toArray(), QJsonArray{123});
        QCOMPARE(service.songs()->totalCount(), 1); // No optimistic local deletion.
        A::finish(recent, false);
        QVERIFY(!recent.deleting());
        QVERIFY(recent.retryAvailable());
        QVERIFY(recent.deletionError().contains("删除被拒绝"));
        QCOMPARE(recent.songs()->totalCount(), 1);
        QCOMPARE(removed.size(), 0);
        QCoreApplication::processEvents();
        QCOMPARE(A::pending(recent), quint64(0)); // Unknown/failed writes never replay themselves.
        recent.retryDeletion();
        QVERIFY(A::pending(recent) && A::pending(recent) != first);
        // A newly played occurrence must survive the old command's local SQL step.
        QTest::qWait(2);
        repository->record(900001, track, 2000);
        service.refresh();
        QTRY_COMPARE(service.stats().value("totalPlays").toInt(), 2);
        A::finish(recent);
        QTRY_COMPARE(removed.size(), 1);
        QTRY_VERIFY(!recent.deleting());
        QCOMPARE(service.songs()->totalCount(), 1);
        QCOMPARE(recent.songs()->totalCount(), 1);
        QCOMPARE(service.cloudHistory()->songs()->totalCount(), 0);
        // A stale cloud snapshot cannot resurrect a successfully deleted record.
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{song}}, {"has_more", false}});
        QTRY_VERIFY(!service.cloudHistory()->loading());
        QCOMPARE(service.cloudHistory()->songs()->totalCount(), 0);
        const auto deletionSecond =
            request.value("query").toObject().value("played_at").toInteger();
        auto sameSecondPlay = song;
        sameSecondPlay["metadata"] =
            QJsonObject{{"played_at", deletionSecond * 1000}, {"cloud_operation", 1}};
        const QJsonObject tombstone{{"id", "123"},
                                    {"metadata", QJsonObject{{"played_at", deletionSecond * 1000},
                                                             {"cloud_operation", 0}}}};
        HistoryOnlineSourceTestAccess::finish(
            *service.cloudHistory(),
            {{"items", QJsonArray{tombstone, sameSecondPlay}}, {"has_more", false}});
        QTRY_COMPARE(service.cloudHistory()->songs()->totalCount(), 1);
        song["metadata"] = QJsonObject{{"played_at", QDateTime::currentMSecsSinceEpoch() + 10000},
                                       {"cloud_operation", 1}};
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{song}}, {"has_more", false}});
        QTRY_COMPARE(service.cloudHistory()->songs()->totalCount(),
                     1); // A real later play may reappear.
        recent.remove("123");
        const auto late = A::pending(recent);
        QVERIFY(late);
        QVERIFY(api.setAccount(900002, "other-isolated-fixture"));
        emit api.succeeded(late, R"({"accepted":true})");
        QCOMPARE(recent.songs()->totalCount(), 0);
        QCOMPARE(removed.size(), 1);
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void acknowledgedCloudDeleteRetriesOnlyFailedLocalSql_data()
    {
        QTest::addColumn<bool>("replay");
        QTest::addColumn<bool>("refreshed");
        QTest::addColumn<bool>("retry");
        QTest::newRow("retry-original") << false << false << true;
        QTest::newRow("retry-keeps-replay") << true << true << true;
        QTest::newRow("reselect-unchanged") << false << false << false;
        QTest::newRow("reselect-after-replay") << true << true << false;
        QTest::newRow("reselect-before-refresh") << true << false << false;
    }
    void acknowledgedCloudDeleteRetriesOnlyFailedLocalSql()
    {
        QFETCH(bool, replay);
        QFETCH(bool, refreshed);
        QFETCH(bool, retry);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-local-failure"));
        const auto path = dir.filePath("playback.sqlite");
        PlaybackService playback(api, prefs, nullptr, path);
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        repository->record(900001, historyTrack("123", "本机删除失败"), 1000);
        service.refresh();
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 1);
        HistoryOnlineSourceTestAccess::finish(
            *service.cloudHistory(),
            {{"items",
              QJsonArray{QJsonObject{{"id", "123"},
                                     {"hash", QString(32, 'c')},
                                     {"metadata", QJsonObject{{"played_at", 1700000000000LL}}}}}},
             {"has_more", false}});
        QTRY_COMPARE(service.cloudHistory()->songs()->totalCount(), 1);
        const auto trigger = [&](bool create) {
            bool ok = false;
            {
                auto db = QSqlDatabase::addDatabase("QSQLITE", "isolated-delete-trigger");
                db.setDatabaseName(path);
                if (db.open()) {
                    QSqlQuery query(db);
                    ok = query.exec(create ? "CREATE TRIGGER block_history_delete BEFORE DELETE ON "
                                             "playback_history BEGIN SELECT RAISE(ABORT,'isolated "
                                             "delete failure'); END"
                                           : "DROP TRIGGER block_history_delete");
                }
                db.close();
            }
            QSqlDatabase::removeDatabase("isolated-delete-trigger");
            return ok;
        };
        QVERIFY(trigger(true));
        auto &recent = *service.recent();
        using A = HistoryRecentSourceTestAccess;
        QSignalSpy removed(&recent, &HistoryRecentSource::removed);
        recent.remove("123");
        QVERIFY(A::pending(recent));
        A::finish(recent);
        QTRY_VERIFY(!recent.deleting());
        QVERIFY(recent.deletionError().contains("云端已处理"));
        QVERIFY(recent.retryAvailable());
        QCOMPARE(service.cloudHistory()->songs()->totalCount(), 0);
        QCOMPARE(service.songs()->totalCount(), 1);
        QCOMPARE(removed.size(), 0);
        QVERIFY(trigger(false));
        if (replay) {
            QTest::qWait(2);
            QSignalSpy recorded(repository, &PlaybackRepository::historyChanged);
            repository->record(900001, historyTrack("123", "本机删除失败"), 2000);
            // Do not pump UI events in the stale-view case. Both operations go
            // through the same FIFO playback worker, with the play queued first.
            if (refreshed) {
                QTRY_VERIFY(!recorded.isEmpty());
                service.refresh();
                QTRY_COMPARE(service.stats().value("totalPlays").toInt(), 2);
            }
        }
        if (retry) {
            recent.retryDeletion();
            QCOMPARE(A::pending(recent), quint64(0));
        } else {
            recent.remove("123");
            const auto request = A::pending(recent);
            QVERIFY2(request, "Reselection must request a fresh cloud deletion");
            const auto query = ApiClientTestAccess::request(api, request).value("query").toObject();
            QCOMPARE(query.value("song_ids").toArray(), QJsonArray{123});
            QCOMPARE(query.value("operation").toInt(), 0);
            QCOMPARE(removed.size(), 0);
            QCOMPARE(service.songs()->totalCount(), 1);
            A::finish(recent);
        }
        QTRY_COMPARE(removed.size(), 1);
        // An old local selection can only delete through its captured timestamp.
        const int remaining = replay && (retry || !refreshed) ? 1 : 0;
        service.refresh();
        QTRY_COMPARE(service.songs()->totalCount(), remaining);
        QTRY_COMPARE(recent.songs()->totalCount(), remaining);
        QVERIFY(recent.deletionError().isEmpty());
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void mergedBatchDeletesOnlySelectedRowsWithBoundedRetries()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "isolated-batch-fixture"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        auto &cloud = *service.cloudHistory();
        auto &recent = *service.recent();
        using A = HistoryRecentSourceTestAccess;
        using C = HistoryOnlineSourceTestAccess;
        auto page = [](int start, int count, bool more) {
            QJsonArray items;
            for (int i = start; i < start + count; ++i)
                items.append(
                    QJsonObject{{"id", QString::number(i)},
                                {"hash", QString(32, 'a')},
                                {"title", QString("歌曲%1").arg(i)},
                                {"metadata", QJsonObject{{"played_at", 1700000000000LL + i},
                                                         {"cloud_operation", 1}}}});
            return QJsonObject{
                {"items", items}, {"cursor", QString::number(start + count)}, {"has_more", more}};
        };
        C::finish(cloud, page(1, 100, true));
        QTRY_COMPARE(recent.songs()->totalCount(), 100);
        C::finish(cloud, page(101, 100, true), false);
        QTRY_VERIFY(!cloud.loading());
        QCOMPARE(recent.songs()->totalCount(), 100); // Intermediate pages stay staged.
        C::finish(cloud, page(201, 5, false), false);
        QTRY_COMPARE(recent.songs()->totalCount(), 205);
        QStringList selected;
        for (int id = 1; id <= 205; ++id)
            selected.append(QString::number(id));
        recent.removeMany(selected);
        QTRY_VERIFY(A::pending(recent));
        // A song outside the captured selection remains even if recorded
        // while the selected rows are being deleted.
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        repository->record(900001, historyTrack("1000", "未选中的新播放"), 1000);
        service.refresh();
        QTRY_COMPARE(service.songs()->totalCount(), 1);
        QTRY_COMPARE(recent.songs()->totalCount(), 206);
        QSet<int> sent;
        for (int batch = 0; batch < 3; ++batch) {
            const auto request = ApiClientTestAccess::request(api, A::pending(recent));
            const auto ids = request.value("query").toObject().value("song_ids").toArray();
            QCOMPARE(ids.size(), batch < 2 ? 100 : 5);
            for (const auto &id : ids) {
                QVERIFY(!sent.contains(id.toInt()));
                sent.insert(id.toInt());
            }
            if (batch == 1) {
                A::finish(recent, false);
                QVERIFY(!recent.deleting());
                QCOMPARE(recent.songs()->totalCount(), 106);
                QVERIFY(recent.deletionError().contains("105"));
                QVERIFY(recent.retryAvailable());
                recent.retryDeletion();
                QVERIFY(A::pending(recent));
                QCOMPARE(ApiClientTestAccess::request(api, A::pending(recent))
                             .value("query")
                             .toObject()
                             .value("song_ids")
                             .toArray(),
                         ids);
            }
            A::finish(recent);
            if (batch < 2)
                QTRY_VERIFY(A::pending(recent));
        }
        QTRY_VERIFY(!recent.deleting());
        QCOMPARE(sent.size(), 205);
        QCOMPARE(recent.songs()->totalCount(), 1);
        QCOMPARE(service.songs()->totalCount(), 1);
        QVERIFY(!sent.contains(1000));
        QCOMPARE(cloud.songs()->totalCount(), 0);
        QVERIFY(recent.deletionError().isEmpty());
        service.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void titlebarRefreshReloadsOnlyCurrentSourceAndReusesDiskCache()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        service.registerRoutes(router);
        QVERIFY(router.registerPage({"other", "/main/other", QUrl("qrc:/not-instantiated.qml")}));
        using A = HistoryOnlineSourceTestAccess;
        auto &cloud = *service.cloudHistory();
        auto &week = *service.weekRank();
        auto &all = *service.allRank();
        auto *cache = A::cache(cloud);
        QVERIFY(cache && &cache->database() == &database);
        QJsonObject song{
            {"id", "123"},
            {"hash", QString(32, QChar('1'))},
            {"title", "第一首歌"},
            {"metadata",
             QJsonObject{{"played_at", 1760000000000LL},
                         {"cloud_operation", 1},
                         {"provider_extension",
                          QJsonObject{{"complete_source", QString(5000, QChar('x'))}}}}}};
        QVERIFY(router.navigate("history", {{"source", "cloud"}}));
        A::finish(cloud, {{"items", QJsonArray{song}}, {"cursor", "end"}, {"has_more", false}});
        QTRY_VERIFY(!cloud.loading());
        cloud.songs()->setQuery("首歌");
        cloud.setActive(true);
        QCOMPARE(A::pending(cloud), quint64(0));
        router.refresh();
        const auto first = A::pending(cloud);
        QVERIFY(first);
        QCOMPARE(ApiClientTestAccess::request(api, first).value("operation").toString(),
                 QString("youth_playhistory_get"));
        QVERIFY(ApiClientTestAccess::request(api, first)
                    .value("query")
                    .toObject()
                    .value("bp")
                    .toString()
                    .isEmpty());
        QCOMPARE(cloud.songs()->totalCount(), 1); // prior committed source remains usable
        QCOMPARE(A::cache(cloud), cache);
        QVERIFY(A::noRichCloudCopies(cloud));
        router.refresh();
        QVERIFY(A::pending(cloud) && A::pending(cloud) != first);
        A::deliver(cloud, first, {{"items", QJsonArray{}}, {"has_more", false}});
        QCOMPARE(cloud.songs()->totalCount(), 1);
        cloud.setActive(false);
        router.refresh(); // merged owner activates the cloud membership source
        QVERIFY(A::pending(cloud));
        song["title"] = "第二首歌";
        A::finish(cloud, {{"items", QJsonArray{song}}, {"cursor", "new-end"}, {"has_more", false}});
        QTRY_VERIFY(!cloud.loading());
        QTRY_VERIFY(!cloud.songs()->querying());
        auto tracks = readCatalogTracks(cloud.songs());
        QCOMPARE(tracks.size(), 1);
        QCOMPARE(tracks.first().title, QString("第二首歌"));
        QCOMPARE(tracks.first()
                     .catalogMetadata.value("provider_extension")
                     .toObject()
                     .value("complete_source")
                     .toString()
                     .size(),
                 5000);
        QCOMPARE(cloud.songs()->query(), QString("首歌"));
        QCOMPARE(A::cache(cloud), cache);
        QVERIFY(A::noRichCloudCopies(cloud));
        const auto instance = router.current()->instanceId();
        cloud.setActive(false);
        QVERIFY(router.navigate("other"));
        router.back();
        QCOMPARE(router.current()->instanceId(), instance);
        cloud.setActive(true);
        QCOMPARE(A::pending(cloud), quint64(0)); // ordinary back navigation reuses cache
        QVERIFY(!A::refreshPending(cloud));
        cloud.setActive(false);
        router.replaceQuery({{"tab", "rank"}, {"period", "week"}});
        A::finish(week, {{"items", QJsonArray{song}}});
        week.setActive(true);
        router.refresh();
        QVERIFY(A::pending(week));
        QCOMPARE(A::pending(cloud), quint64(0));
        QCOMPARE(A::pending(all), quint64(0));
        A::finish(week, {{"items", QJsonArray{song}}});
        week.setActive(false);
        router.replaceQuery({{"tab", "rank"}, {"period", "all"}});
        A::finish(all, {{"items", QJsonArray{song}}});
        all.setActive(true);
        router.refresh();
        QVERIFY(A::pending(all));
        QCOMPARE(A::pending(week), quint64(0));
        QCOMPARE(A::pending(cloud), quint64(0));
        all.setActive(false);
        router.replaceQuery({{"tab", "stats"}, {"source", "cloud"}});
        router.refresh();
        QCOMPARE(A::pending(cloud), quint64(0));
        QCOMPARE(A::pending(week), quint64(0));
        QCOMPARE(A::pending(all), quint64(0));
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void liveConceptHistoryThroughNativeBridge()
    {
        if (qEnvironmentVariable("ECHO_LIVE_CONCEPT_HISTORY") != "1")
            QSKIP(
                "Explicit current-account integration; same-value upload requires separate opt-in");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        DeviceIdentity device;
        device.mid = identity.value("mid").toString();
        device.dfid = identity.value("dfid").toString();
        device.guid = identity.value("guid").toString();
        ApiClient api(device);
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString()));
        QSignalSpy capabilityResults(&api, &ApiClient::succeeded);
        const auto capabilityRequest = api.capabilities();
        QVERIFY(capabilityRequest);
        QTRY_VERIFY_WITH_TIMEOUT(!capabilityResults.isEmpty(), 5000);
        const auto routes = QJsonDocument::fromJson(capabilityResults.first()[1].toByteArray())
                                .object()
                                .value("api_routes")
                                .toArray();
        for (const auto *route : {"/youth/listen/rank", "/youth/listen/rank/total",
                                  "/youth/playhistory/get", "/youth/playhistory/upload"})
            QVERIFY(routes.contains(QString::fromLatin1(route)));
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        for (int kind : {-1, 0, 1}) {
            HistoryOnlineSource source(api, playback, metadata, kind, true, nullptr);
            source.setActive(true);
            QTRY_VERIFY_WITH_TIMEOUT(!source.loading(), 30000);
            QVERIFY2(source.errorMessage().isEmpty(), qPrintable(source.errorMessage()));
            QVERIFY(source.songs()->totalCount() > 0);
            qInfo() << "native concept kind" << kind << "songs" << source.songs()->totalCount();
            if (kind < 0 && source.hasMore()) {
                const auto count = source.songs()->totalCount();
                source.loadMore();
                QTRY_VERIFY_WITH_TIMEOUT(!source.loading(), 30000);
                QVERIFY2(source.errorMessage().isEmpty(), qPrintable(source.errorMessage()));
                QVERIFY(source.songs()->totalCount() >= count);
                qInfo() << "native concept cloud after continuation"
                        << source.songs()->totalCount();
            }
            if (kind < 0 && qEnvironmentVariable("ECHO_LIVE_CONCEPT_HISTORY_WRITE") == "1") {
                // Re-submit an existing count=1 record at its original timestamp;
                // never manufacture a new occurrence for transport verification.
                const auto tracks = readCatalogTracks(source.songs());
                const auto found =
                    std::find_if(tracks.cbegin(), tracks.cend(), [](const auto &track) {
                        return track.songId &&
                               track.catalogMetadata.value("play_count").toInteger() == 1 &&
                               track.catalogMetadata.value("played_at").toInteger() > 0;
                    });
                QVERIFY(found != tracks.cend());
                QSignalSpy succeeded(&api, &ApiClient::succeeded), failed(&api, &ApiClient::failed);
                const auto request = api.uploadYouthHistory(
                    found->songId, found->catalogMetadata.value("played_at").toInteger() / 1000);
                QVERIFY(request);
                const auto contains = [request](const QSignalSpy &spy) {
                    return std::any_of(spy.cbegin(), spy.cend(), [request](const auto &row) {
                        return row[0].toULongLong() == request;
                    });
                };
                QTRY_VERIFY_WITH_TIMEOUT(contains(succeeded) || contains(failed), 30000);
                QVERIFY(!contains(failed));
                qInfo() << "native concept same-value upload acknowledged";
            }
        }
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void sharedCatalogFinishesSkeletonsWithoutScrolling()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SessionDatabase database(dir.filePath("session"));
        SongSourceCache source(database);
        SongCatalogModel model;
        model.enableSessionStorage(database);
        SongCatalogActions actions(model, playback);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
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
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme
Window {
 id: host
 color: Theme.main
 required property SongCatalogModel collection
 required property SongCatalogActions actions
 property bool requestLoading: true
 width:960; height:480; visible:true
 EchoPageScrollContainer {
  id: viewport; anchors.fill:parent; scrollView: catalog.listView
  CatalogSongList {
   id: catalog; anchors.fill:parent
   collection:host.collection; actions:host.actions; pageContainer:viewport
   loading:host.requestLoading
  }
 }
})",
                          QUrl("qrc:/catalog-load-without-scroll.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"collection", QVariant::fromValue(&model)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *body = historyVisual(window->contentItem(), "discoverySongs");
        QVERIFY(body);
        const auto presented = [&] {
            int ready = 0;
            QList<QQuickItem *> pending{body};
            while (!pending.isEmpty()) {
                auto *item = pending.takeLast();
                pending.append(item->childItems());
                if (item->objectName() != "songDelegate" || item->property("pooled").toBool())
                    continue;
                const auto bounds = item->mapRectToItem(body, item->boundingRect());
                if (bounds.bottom() <= 0 || bounds.top() >= body->height())
                    continue;
                // The bounded delegate pool retains its cold placeholder for reuse.
                // Check the rendered state as well as the SQL presentation flag.
                auto *skeleton = historyVisual(item, "songSkeletonRow");
                auto *content = item->property("contentItem").value<QQuickItem *>();
                if (!item->property("presentationReady").toBool() ||
                    !item->property("contentReady").toBool() || !content || !content->isVisible() ||
                    (skeleton && (skeleton->isVisible() || skeleton->property("animate").toBool())))
                    return false;
                ++ready;
            }
            return ready >= 5;
        };
        for (int phase = 0; phase < 3; ++phase) {
            // Refresh with old rows kept visible, as paginated/background reads
            // do; first-load and raw-source commits also finish without input.
            if (phase != 1)
                root->setProperty("requestLoading", true);
            QJsonArray rows;
            for (int i = 1; i <= 100; ++i)
                rows.append(QJsonObject{{"id", QString::number(phase * 100 + i)},
                                        {"hash", QString(32, 'a')},
                                        {"title", QString("phase %1 song %2").arg(phase).arg(i)}});
            if (phase < 2) {
                std::optional<QList<SongDatasetStore::CachedRow>> cached;
                source.cache(rows, this, [&](auto values, auto error) {
                    QVERIFY2(error.isEmpty(), qPrintable(error));
                    cached = std::move(values);
                });
                QTRY_VERIFY(cached);
                model.replaceCachedRows(*cached);
            } else
                model.replaceSongs(rows);
            root->setProperty("requestLoading", false);
            const auto position = body->property("contentY").toReal();
            QTRY_VERIFY(SongCatalogStorageTestAccess::windowReady(model));
            QTRY_VERIFY_WITH_TIMEOUT(presented(), 3000);
            QCOMPARE(body->property("contentY").toReal(), position);
            QVERIFY(SongCatalogStorageTestAccess::residentViews(model) < 30);
            const auto captures = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
            if (!captures.isEmpty()) {
                Test::FrameSpy frame(window);
                window->update();
                QTRY_VERIFY_WITH_TIMEOUT(!frame.isEmpty(), 1000);
                QVERIFY(window->grabWindow().save(captures +
                                                  QString("/skeleton-ready-%1.png").arg(phase)));
            }
        }
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void slowHistoryShowsHeaderAndSkeletonBeforeData_data()
    {
        QTest::addColumn<QString>("tab");
        QTest::addColumn<QString>("period");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("zoomed");
        QTest::addColumn<bool>("animate");
        for (const auto &tab : {QString("songs"), QString("week"), QString("all")})
            for (bool dark : {false, true})
                for (bool zoomed : {false, true})
                    QTest::newRow(
                        qPrintable(tab + (dark ? "-dark" : "-light") + (zoomed ? "-125" : "-100")))
                        << (tab == "songs" ? QString("songs") : QString("rank"))
                        << (tab == "all" ? QString("all") : QString("week")) << dark << zoomed
                        << false;
        QTest::newRow("songs-entry-motion")
            << QString("songs") << QString("week") << false << false << true;
        QTest::newRow("rank-entry-motion-dark")
            << QString("rank") << QString("week") << true << false << true;
    }
    void slowHistoryShowsHeaderAndSkeletonBeforeData()
    {
        QFETCH(QString, tab);
        QFETCH(QString, period);
        QFETCH(bool, dark);
        QFETCH(bool, zoomed);
        QFETCH(bool, animate);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("ui/motionEnabled", animate);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(100, "offline-loading-fixture"));
        int reads = 0;
        const auto interceptor =
            api.addInterceptor(1, [&](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
                ++reads; // Deliberately keep every network read unresolved.
                return std::function<void()>{};
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        SongMetadataService metadata(api);
        RouteController router;
        HistoryService service(api, playback, metadata, router, true);
        service.registerRoutes(router);
        const bool recent = tab == "songs";
        auto *source = recent            ? service.cloudHistory()
                       : period == "all" ? service.allRank()
                                         : service.weekRank();
        auto *model = recent ? service.recent()->songs() : source->songs();
        for (auto *catalog :
             {service.recent()->songs(), service.weekRank()->songs(), service.allRank()->songs()})
            SongCatalogStorageTestAccess::recovering(*catalog, true);
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        ShellSettings shell(prefs);
        if (zoomed)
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
  width: parent.width / window.settings.uiScale
  height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/slow-history-first-frame.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(router.navigate("history", {{"tab", tab}, {"period", period}}));
        QQuickItem *page = nullptr;
        // Hold native asynchronous object creation, independently of the HTTP
        // reads below. The route must paint while its real page does not exist.
        QQuickItem *construction = nullptr;
        QTRY_VERIFY((construction = historyVisual(window->contentItem(), "routeLoadingSurface")) &&
                    construction->isVisible());
        QVERIFY(!historyVisual(window->contentItem(), "historyPage"));
        QVERIFY(historyVisual(construction, "loadingFixedArtwork"));
        auto *loadingTitle = historyVisual(construction, "loading-songDetailTitleText");
        auto *loadingTag = historyVisual(construction, "loading-songDetailTypeTag");
        QVERIFY(loadingTitle && loadingTag);
        QTRY_COMPARE(loadingTitle->property("text").toString(),
                     recent ? QString("播放历史") : QString("听歌排行"));
        QCOMPARE(loadingTag->property("text").toString(), QString("HISTORY"));
        QVERIFY(historyVisual(construction, "loading-detailTabLabel-2"));
        for (int i = 0; i < 3; ++i) {
            auto *badge =
                historyVisual(construction, "loading-detailTabBadge-" + QString::number(i));
            QVERIFY(badge);
            QVERIFY(!badge->isVisible());
        }
        QVERIFY(historyVisual(construction, "loadingCatalogFilter"));
        QVERIFY(historyVisual(construction, "loading-songListHeader"));
        auto *loadingPlay = historyVisual(construction, "loading-catalogPlayAll");
        QVERIFY(loadingPlay && !loadingPlay->isEnabled());
        Test::FrameSpy constructionPaint(window);
        window->update();
        QTRY_VERIFY_WITH_TIMEOUT(!constructionPaint.isEmpty(), 2000);
        auto *constructionCover = historyVisual(construction, "loadingFixedArtwork");
        QVERIFY(constructionCover && constructionCover->width() > 0 &&
                constructionCover->height() > 0);
        const auto artworkPath = constructionCover->property("iconPath").toString();
        QVERIFY(!artworkPath.isEmpty());
        const auto constructionFrame = window->grabWindow();
        QVERIFY(!constructionFrame.isNull());
        const auto coverCenter = constructionCover->mapToScene(
            QPointF(constructionCover->width() / 4, constructionCover->height() / 4));
        const auto pixel = (coverCenter * window->devicePixelRatio()).toPoint();
        QVERIFY(constructionFrame.rect().contains(pixel));
        QVERIFY(constructionFrame.pixelColor(pixel) !=
                constructionFrame.pixelColor(constructionFrame.width() - 1,
                                             constructionFrame.height() - 1));
        const auto constructionArtifacts = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
        if (!constructionArtifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(constructionArtifacts));
            QVERIFY(constructionFrame.save(constructionArtifacts + "/construct-history-" +
                                           QTest::currentDataTag() + ".png"));
        }
        QPointer<QQuickItem> retiredConstruction = construction;
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return (page = historyVisual(window->contentItem(), "historyPage"));
        })());
        const auto opacity = [](QQuickItem *item) {
            qreal value = 1.;
            for (; item; item = item->parentItem())
                value *= item->isVisible() ? item->opacity() : 0.;
            return value;
        };
        // The loading surface remains under the normal entry fade. Releasing
        // it when Loader.Ready fires would expose the blank background again.
        QVERIFY(opacity(page) + (retiredConstruction ? opacity(retiredConstruction) : 0) > .99);
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
                                     incubation.incubateFor(10);
                                     return opacity(page) > .99;
                                 })(),
                                 2000);
        QTRY_VERIFY(!retiredConstruction);
        QVERIFY(reads > 0);
        QVERIFY(source->loading());
        QVERIFY(HistoryOnlineSourceTestAccess::pending(*source));
        QCOMPARE(model->totalCount(), 0);
        const auto badge = [](QQuickItem *root, int index) {
            return historyVisual(root, "detailTabBadge-" + QString::number(index));
        };
        QVERIFY(!badge(page, 0)->isVisible());
        QVERIFY(!badge(page, 1)->isVisible());
        QVERIFY(!badge(page, 2)->isVisible());
        auto *header = historyVisual(page, "songDetailHeader");
        const auto listName = recent            ? QString("catalogSongList")
                              : period == "all" ? QString("historyAllRankList")
                                                : QString("historyWeekRankList");
        auto *list = historyVisual(page, listName);
        auto *loading = list ? historyVisual(list, "catalogLoadingSongs") : nullptr;
        QVERIFY(header && opacity(header) > .99 && loading && loading->isVisible());
        auto *actualCover = historyVisual(header, "themedDetailCover");
        QVERIFY(actualCover);
        QCOMPARE(actualCover->property("iconPath").toString(), artworkPath);
        QVERIFY(historyVisual(header, "historySongCountLoading")->isVisible());
        QVERIFY(!historyVisual(header, "historySongCount")->isVisible());
        // The constructed page remains useful while the API is still pending.
        QVERIFY(historyVisual(page, "historyTabSongs")->isEnabled());
        QVERIFY(historyVisual(page, "historySongFilter")->isEnabled());
        QCOMPARE(loading->property("count").toInt(), 8);
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = historyVisual(loading, "songSkeletonRow")));
        QVERIFY(opacity(row) > .99);
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        const auto artifacts = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(frame.save(artifacts + "/slow-history-" + QTest::currentDataTag() + ".png"));
        }
        // A failed read exits skeletons. An inactive tab's recovery must not
        // keep the visible viewport waiting or prevent its position capture.
        HistoryOnlineSourceTestAccess::fail(*source,
                                            HistoryOnlineSourceTestAccess::pending(*source));
        SongCatalogStorageTestAccess::recovering(*model, false);
        QTRY_VERIFY(!loading->isVisible());
        QVERIFY(!list->property("errorMessage").toString().isEmpty());
        auto *viewport = list->property("pageContainer").value<QQuickItem *>();
        QVERIFY(viewport);
        QTRY_VERIFY(!viewport->property("dataRecovering").toBool());
        const QJsonArray songs{
            QJsonObject{{"id", "1"}, {"hash", QString(32, 'a')}, {"title", "Loaded song"}},
            QJsonObject{{"id", "2"}, {"hash", QString(32, 'b')}, {"title", "Second song"}}};
        HistoryOnlineSourceTestAccess::finish(*source, {{"items", songs}, {"has_more", false}});
        QTRY_COMPARE(model->totalCount(), 2);
        QVERIFY(!loading->isVisible());
        QTRY_COMPARE(badge(page, recent ? 0 : 1)->property("count").toString(), QString("2"));
        model->setQuery("No matching history song");
        QTRY_VERIFY(!model->querying());
        QTRY_COMPARE(model->count(), 0);
        QCOMPARE(badge(page, recent ? 0 : 1)->property("count").toString(), QString("2"));
        model->setQuery("");
        QTRY_VERIFY(!model->querying());
        QTRY_COMPARE(model->count(), 2);
        if (!artifacts.isEmpty()) {
            window->update();
            QTest::qWait(50);
            QVERIFY(window->grabWindow().save(artifacts + "/badges-history-" +
                                              QTest::currentDataTag() + ".png"));
        }
        QPointer<QQuickItem> retired = page;
        router.refresh();
        QTRY_VERIFY(!retired);
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return (page = historyVisual(window->contentItem(), "historyPage"));
        })());
        QTRY_VERIFY(([&] {
            incubation.incubateFor(10);
            return opacity(page) > .99;
        })());
        QCOMPARE(model->totalCount(), 2);
        QVERIFY(source->loading());
        auto *warmList = historyVisual(page, listName);
        QVERIFY(warmList);
        QVERIFY(!historyVisual(warmList, "catalogLoadingSongs")->isVisible());
        QCOMPARE(badge(page, recent ? 0 : 1)->property("count").toString(), QString("2"));
        if (!recent) {
            const auto otherPeriod = period == "all" ? QString("week") : QString("all");
            auto *otherSource = period == "all" ? service.weekRank() : service.allRank();
            router.replaceQuery({{"tab", "rank"}, {"period", otherPeriod}});
            QTRY_COMPARE(page->property("allTimeSelected").toBool(), otherPeriod == "all");
            QTRY_VERIFY(!badge(page, 1)->isVisible());
            HistoryOnlineSourceTestAccess::finish(*otherSource, {{"items", QJsonArray{}}});
            QTRY_COMPARE(badge(page, 1)->property("count").toString(), QString("0"));
            QVERIFY(badge(page, 1)->isVisible());
            router.replaceQuery({{"tab", "rank"}, {"period", period}});
            QTRY_COMPARE(badge(page, 1)->property("count").toString(), QString("2"));
            // Account replacement must withdraw the old accepted count.
            QVERIFY(api.setAccount(200, "other-offline-loading-fixture"));
            QTRY_VERIFY(!badge(page, 1)->isVisible());
        }
        QCOMPARE(warnings.count(), 0);
        root.reset();
        service.shutdown();
        router.shutdown();
        api.removeInterceptor(interceptor);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void productionHistoryViewportReleasesSqlPresentations_data()
    {
        QTest::addColumn<bool>("recent");
        QTest::newRow("rank") << false;
        QTest::newRow("merged-recent") << true;
    }
    void productionHistoryViewportReleasesSqlPresentations()
    {
        QFETCH(bool, recent);
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "history-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        SessionDatabase database(dir.filePath("session"));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        HistoryService service(api, playback, metadata, router, false);
        service.registerRoutes(router);
        QJsonArray rows;
        for (int i = 1; i <= 120; ++i)
            rows.append(QJsonObject{{"id", QString::number(i)},
                                    {"hash", QString(32, 'a')},
                                    {"title", QString("歌曲 %1").arg(i)},
                                    {"metadata", QJsonObject{{"listen_count", 121 - i},
                                                             {"opaque", QString(4000, 'x')}}}});
        HistoryOnlineSourceTestAccess::finish(*service.weekRank(), {{"items", rows}});
        if (recent)
            HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                                  {{"items", rows}, {"has_more", false}});
        auto *model = recent ? service.recent()->songs() : service.weekRank()->songs();
        QTRY_COMPARE(model->totalCount(), 120);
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
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.History
Window {
 id: sqlWindow
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 1150; height: 800
 RouteHost { anchors.fill: parent; router: sqlWindow.router; settings: sqlWindow.settings }
})",
                          QUrl("qrc:/history-sql-viewport.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(router.navigate(
            "history", recent ? QVariantMap{} : QVariantMap{{"tab", "rank"}, {"period", "week"}}));
        const auto listName = recent ? QString("catalogSongList") : QString("historyWeekRankList");
        QTRY_VERIFY(historyVisual(window->contentItem(), listName));
        auto *list = historyVisual(window->contentItem(), listName);
        QTRY_VERIFY(SongCatalogStorageTestAccess::windowReady(*model));
        QVERIFY(SongCatalogStorageTestAccess::residentViews(*model) > 0);
        QVERIFY(SongCatalogStorageTestAccess::residentViews(*model) < 30);
        auto *body = list->property("listView").value<QObject *>();
        QVERIFY(body);
        body->setProperty("contentY", 60. * 90);
        QTRY_VERIFY(SongCatalogStorageTestAccess::windowReady(*model));
        QTRY_VERIFY(model->data(model->index(95), SongCatalogModel::PresentationReady).toBool());
        QVERIFY(SongCatalogStorageTestAccess::wantedOnly(*model));
        QVERIFY(model->data(model->index(0), SongCatalogModel::Title).toString().isEmpty());
        QVERIFY(SongCatalogStorageTestAccess::residentViews(*model) < 30);
        // Drawer uses source order independently of the page's filtered order.
        model->setQuery("歌曲 11");
        QTRY_VERIFY(!model->querying());
        auto *page = historyVisual(window->contentItem(), "historyPage");
        auto *owner = historyObject(page, "historyBatchDrawerOwner");
        auto *header = historyVisual(page, "songDetailHeader");
        QVERIFY(owner && header);
        QVERIFY(QMetaObject::invokeMethod(header, "batchRequested"));
        QTRY_VERIFY(owner->property("item").value<QObject *>());
        auto *drawer = owner->property("item").value<QObject *>();
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = historyVisual(window->contentItem(), "batchSongRow")));
        QTRY_VERIFY(!row->property("entry").toMap().value("title").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!owner->property("item").value<QObject *>());
        router.replaceQuery({{"tab", "stats"}});
        QTRY_COMPARE(SongCatalogStorageTestAccess::residentViews(*model), 0);
        model->setQuery("");
        QTRY_VERIFY(!model->querying());
        QCOMPARE(readCatalogTracks(model).size(), 120);
        QCOMPARE(SongCatalogStorageTestAccess::residentViews(*model), 0);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void scopedHistoryRendersAndRetiresCards()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("resume.sqlite"));
        RouteController router;
        SongMetadataService metadata(api);
        HistoryService service(api, playback, metadata, router, false);
        service.registerRoutes(router);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy errors(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Shell
import EchoMusic.History
Window {
 id: host
 required property RouteController router
 required property ShellSettings settings
 visible:true; width:1040; height:740
 RouteHost {anchors.fill:parent; router:host.router; settings:host.settings}
})",
                          QUrl("qrc:/scoped-history.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        playback.preferences()->setRememberProgress(true);
        auto book = historyTrack("episode", "上次听到这里", 7200000);
        book.albumId = 17;
        playback.resume()->checkpoint("queue:audiobook:17", "有声作品", book, 3601000, 7200000);
        QVERIFY(router.navigate("history", {{"tab", "audiobook"}}));
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyResumeView"));
        auto *view = historyVisual(window->contentItem(), "historyResumeView");
        QTRY_VERIFY(view->isVisible());
        QTRY_COMPARE(view->property("count").toInt(), 1);
        QTRY_VERIFY(historyVisual(view, "resumeCard"));
        auto *card = historyVisual(view, "resumeCard");
        QCOMPARE(card->property("kind").toString(), QString("audiobook"));
        // Grab the shared card alone so an opaque window cannot mask a translucent fill.
        QTRY_VERIFY(window->isExposed() && card->width() > 100);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QColor resting;
            for (const bool hover : {false, true}) {
                const auto point = hover ? QPointF(80, 40) : QPointF(1, 1);
                QTest::mouseMove(window, card->mapToScene(point).toPoint());
                auto grab = card->grabToImage();
                QVERIFY(grab);
                QSignalSpy ready(grab.data(), &QQuickItemGrabResult::ready);
                QTRY_VERIFY(!ready.isEmpty());
                const auto image = grab->image();
                QVERIFY(!image.isNull());
                const auto fill = image.pixelColor(image.width() / 2, image.height() / 12);
                QCOMPARE(fill.alpha(), 255);
                if (hover)
                    QVERIFY(fill != resting);
                else
                    resting = fill;
            }
        }
        playback.resume()->forget("queue:audiobook:17");
        QTRY_COMPARE(view->property("count").toInt(), 0);
        QVERIFY(errors.isEmpty());
        router.shutdown();
    }
    void nativeHistoryPageAndRemovalDialogs()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(100, "history-token"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        SongMetadataService songMetadata(api);
        HistoryService service(api, playback, songMetadata, router, false);
        service.registerRoutes(router);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        repository->record(100, historyTrack("song-1", "历史歌曲一"), 12000);
        repository->record(100, historyTrack("song-2", "历史歌曲二"), 5000);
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
import EchoMusic.History
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 property real sidebarWidth: 0
 visible: true; width: 1150; height: 800
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width / window.settings.uiScale
  height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale
  transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; anchors.leftMargin: window.sidebarWidth; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/history-runtime.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(router.navigate("history"));
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyPage"));
        QTRY_COMPARE_WITH_TIMEOUT(service.songs()->count(), 2, 5000);
        QTRY_VERIFY(historyVisual(window->contentItem(), "songDelegate"));
        auto *count = historyVisual(window->contentItem(), "historySongCount");
        QVERIFY(count);
        QVERIFY(count->property("text").toString().contains("2 首歌曲"));
        auto *pageItem = historyVisual(window->contentItem(), "historyPage");
        auto *detailHeader = historyVisual(pageItem, "songDetailHeader");
        QVERIFY(detailHeader);
        QCOMPARE(detailHeader->property("heading").toString(), QString("播放历史"));
        QVERIFY(!historyVisual(pageItem, "historyStatsHero"));
        QVERIFY(!historyVisual(pageItem, "historyRankingGrid"));
        QVERIFY(!historyObject(pageItem, "historyClearDialogOwner"));
        QVERIFY(!historyVisual(pageItem, "historyClearAction"));
        auto *initialTab = historyVisual(window->contentItem(), "historyTabSongs");
        auto *rankTab = historyVisual(window->contentItem(), "historyTabRank");
        auto *statsTabButton = historyVisual(window->contentItem(), "historyTabStats");
        auto *initialIndicator = historyVisual(window->contentItem(), "detailTabIndicator");
        auto *tabRow = historyVisual(window->contentItem(), "historyTabToolbarRow");
        auto *divider = historyVisual(window->contentItem(), "historyTabDivider");
        QVERIFY(initialTab && rankTab && statsTabButton && initialIndicator && tabRow && divider);
        QCOMPARE(initialTab->property("modelData").toString(), QString("最近"));
        QCOMPARE(rankTab->property("modelData").toString(), QString("排行"));
        QCOMPARE(statsTabButton->property("modelData").toString(), QString("本机"));
        QTRY_COMPARE(initialIndicator->width(), 16.);
        QTRY_COMPARE(initialIndicator->x() + initialIndicator->width() / 2,
                     initialTab->x() + initialTab->property("titleCenter").toReal());
        QTRY_COMPARE(tabRow->height(), 56.);
        QCOMPARE(divider->mapToScene(QPointF()).y(), tabRow->mapToScene(QPointF(0, 55)).y());
        const auto artifacts = qEnvironmentVariable("ECHO_HISTORY_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QTest::qWait(200);
            QVERIFY(window->grabWindow().save(artifacts + "/history-loaded.png"));
        }
        // The same production page owns local history, cloud history and song
        // ranks. Feed typed domain values; wire mapping has separate raw tests.
        QImage artwork(180, 180, QImage::Format_RGB32);
        artwork.fill(QColor("#3674a8"));
        const auto coverFile = dir.filePath("rank-cover.png");
        QVERIFY(artwork.save(coverFile));
        QJsonArray ranked;
        for (int i = 0; i < 120; ++i) {
            ranked.append(QJsonObject{{"id", QString::number(50000 + i)},
                                      {"hash", QString(32, QChar('a'))},
                                      {"title", i == 0 ? "我的楼兰 长歌曲名与版本 Music Live"
                                                       : QString("歌曲 %1").arg(i + 1)},
                                      {"artists", QJsonArray{QJsonObject{{"name", "云朵 Music"}}}},
                                      {"album_title", "长专辑名称 Album"},
                                      {"cover_url", QUrl::fromLocalFile(coverFile).toString()},
                                      {"duration_ms", 240000},
                                      {"metadata", QJsonObject{{"listen_count", 127 - i}}}});
        }
        HistoryOnlineSourceTestAccess::finish(*service.weekRank(),
                                              {{"items", ranked}, {"listen_total", 1077}});
        auto totalRows = ranked;
        auto first = totalRows[0].toObject();
        first["metadata"] = QJsonObject{{"listen_count", 356}};
        totalRows[0] = first;
        HistoryOnlineSourceTestAccess::finish(*service.allRank(),
                                              {{"items", totalRows}, {"listen_total", 1077}});
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{first}}, {"has_more", false}});
        router.replaceQuery({{"tab", "rank"}, {"period", "week"}});
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyWeekRankList")->isVisible());
        QTRY_COMPARE(detailHeader->property("heading").toString(), QString("听歌排行"));
        auto *description = historyVisual(pageItem, "historyDescription");
        QVERIFY(description);
        QCOMPARE(description->property("text").toString(), QString("云端累计听歌 1077 次"));
        QCOMPARE(count->property("text").toString(), QString("120 首歌曲"));
        auto *hint = historyVisual(pageItem, "historyCountHint");
        QVERIFY(hint && hint->isVisible());
        QCOMPARE(hint->property("tooltipText").toString(), QString("最多展示 120 首歌曲"));
        QTRY_VERIFY(hint->mapToItem(count, QPointF()).x() - count->width() >= 0);
        QTRY_VERIFY(hint->mapToItem(count, QPointF()).x() - count->width() < 16);
        if (!artifacts.isEmpty()) {
            auto capture = detailHeader->grabToImage();
            QVERIFY(capture);
            QTRY_VERIFY(!capture->image().isNull());
            QVERIFY(capture->image().save(artifacts + "/listening-rank-header.png"));
            QVERIFY(window->grabWindow().save(artifacts + "/listening-rank.png"));
        }
        auto *weekList = historyVisual(window->contentItem(), "historyWeekRankList");
        QQuickItem *rankRow = nullptr;
        QTRY_VERIFY((rankRow = historyVisual(weekList, "songDelegate")));
        QTRY_VERIFY(!rankRow->property("trailingText").toString().isEmpty());
        QVERIFY(rankRow->property("trailingText").toString().endsWith("次"));
        QVERIFY(historyVisualCount(weekList, "songDelegate") < 50);
        QVERIFY(!historyVisual(window->contentItem(), "historyClearAction"));
        for (const auto &mode : {QString("light"), QString("dark")}) {
            theme.setMode(mode == "light" ? ThemeStore::Light : ThemeStore::Dark);
            for (double scale : {1., 1.25}) {
                shell.resetZoom();
                while (shell.uiScale() < scale - .001)
                    shell.zoomIn();
                window->resize(scale > 1 ? 850 : 1150, 800);
                QTest::qWait(150);
                auto *sourceTabs = historyVisual(window->contentItem(), "historySourceFilter");
                QVERIFY(sourceTabs && sourceTabs->isVisible());
                QVERIFY(sourceTabs->width() >= 108);
                auto *filter = historyVisual(window->contentItem(), "historySongFilter");
                QVERIFY(filter && filter->isVisible());
                QCOMPARE(historyVisual(detailHeader, "historySourceFilter"), sourceTabs);
                QCOMPARE(historyVisual(tabRow, "historySongFilter"), filter);
                QVERIFY(historyVisual(tabRow, "historyLocate"));
                QVERIFY(sourceTabs->mapToItem(tabRow, {0, sourceTabs->height()}).y() <= 0);
                QVERIFY(sourceTabs->mapToScene(QPointF(sourceTabs->width(), 0)).x() <=
                        window->width());
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/rank-%1-%2.png").arg(mode).arg(scale)));
            }
        }
        shell.resetZoom();
        window->resize(1150, 800);
        theme.setMode(ThemeStore::Light);
        auto *periodFilter = historyVisual(window->contentItem(), "historySourceFilter");
        auto *periodIndicator = historyVisual(periodFilter, "selectIndicatorAction");
        QVERIFY(periodIndicator);
        auto *arrow = periodIndicator->property("contentItem").value<QQuickItem *>();
        QVERIFY(arrow);
        QTRY_COMPARE(arrow->rotation(), 0.);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            periodFilter->mapToScene(periodFilter->boundingRect().center()).toPoint());
        QTRY_VERIFY(periodFilter->property("popupActive").toBool());
        QTRY_COMPARE(arrow->rotation(), 180.);
        auto *allTimeButton = historyVisual(window->contentItem(), "selectOption-1");
        QTRY_VERIFY((allTimeButton = historyVisual(window->contentItem(), "selectOption-1")));
        QVERIFY(allTimeButton->isVisible() && allTimeButton->width() > 40);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            allTimeButton->mapToScene(allTimeButton->boundingRect().center()).toPoint());
        QTRY_VERIFY(!periodFilter->property("popupActive").toBool());
        QTRY_COMPARE(arrow->rotation(), 0.);
        QTRY_COMPARE(router.current()->query().value("period").toString(), QString("all"));
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyAllRankList")->isVisible());
        auto *allList = historyVisual(window->contentItem(), "historyAllRankList");
        QTRY_VERIFY(historyVisual(allList, "songDelegate"));
        QTRY_VERIFY(historyVisual(allList, "songDelegate")
                        ->property("trailingText")
                        .toString()
                        .endsWith("次"));
        router.replaceQuery({{"tab", "songs"}, {"source", "cloud"}});
        QVERIFY(!historyVisual(window->contentItem(), "historyCloudList"));
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 3);
        QTRY_VERIFY(!historyVisual(window->contentItem(), "historySourceFilter"));
        QVERIFY(!historyVisual(window->contentItem(), "historyClearAction"));
        QCOMPARE(service.songs()->totalCount(), 2);
        if (!artifacts.isEmpty()) {
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(artifacts + "/merged-history.png"));
        }
        // Offline UI fixture: retire cloud records before exercising local deletion.
        HistoryOnlineSourceTestAccess::finish(*service.cloudHistory(),
                                              {{"items", QJsonArray{}}, {"has_more", false}});
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 2);
        router.replaceQuery({{"tab", "songs"}});
        QVERIFY(!historyVisual(window->contentItem(), "historyClearAction"));
        QCOMPARE(service.weekRank()->songs()->totalCount(), 120);
        // Single removal uses a disposable confirmation and the same merged
        // command as batch removal, preserving its captured row identity.
        const auto singleId = service.recent()->songs()->item(0).value("resourceId").toString();
        QVERIFY(!singleId.isEmpty());
        const auto singleTrack = service.recent()->songs()->trackProjection(singleId);
        QVERIFY(singleTrack);
        QVERIFY(QMetaObject::invokeMethod(pageItem, "showSongMenu", Q_ARG(QString, singleId),
                                          Q_ARG(double, 420.), Q_ARG(double, 340.)));
        auto *menuOwner = historyObject(pageItem, "historySongMenuOwner");
        QTRY_VERIFY(menuOwner->property("item").value<QObject *>());
        auto *menu = menuOwner->property("item").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(menu, "removeTriggered"));
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        auto *removeOwner = historyObject(pageItem, "historyRemoveDialogOwner");
        QPointer<QObject> singleDialog;
        QTRY_VERIFY((singleDialog = removeOwner->property("item").value<QObject *>()));
        QVERIFY(singleDialog->property("description").toString().contains("云端"));
        QCOMPARE(singleDialog->property("historyId").toString(), singleId);
        if (!artifacts.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(artifacts + "/history-single-remove.png"));
        }
        auto *singleConfirm = historyObject(singleDialog, "historyRemoveConfirm");
        QVERIFY(singleConfirm);
        QVERIFY(QMetaObject::invokeMethod(singleConfirm, "clicked"));
        QTRY_VERIFY(singleDialog.isNull());
        QTRY_COMPARE(service.songs()->totalCount(), 1);
        repository->record(100, *singleTrack, 5000);
        service.refresh();
        QTRY_COMPARE(service.recent()->songs()->totalCount(), 2);
        auto *batchOwner = historyObject(pageItem, "historyBatchDrawerOwner");
        QVERIFY(batchOwner);
        QVERIFY(!batchOwner->property("item").value<QObject *>());
        QVERIFY(QMetaObject::invokeMethod(detailHeader, "batchRequested"));
        QTRY_VERIFY(batchOwner->property("item").value<QObject *>());
        QPointer<QObject> batch = batchOwner->property("item").value<QObject *>();
        auto *remove = historyVisual(window->contentItem(), "batchRemove");
        QVERIFY(remove && remove->isVisible());
        QVERIFY(!remove->isEnabled());
        auto *selectAll = historyVisual(window->contentItem(), "batchSelectAll");
        QVERIFY(selectAll);
        QVERIFY(QMetaObject::invokeMethod(selectAll, "click"));
        // The native checkbox's toggled handler is the production selection command.
        QTRY_COMPARE(service.recent()->songs()->selectedCount(), 2);
        QTRY_VERIFY(remove->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
        QPointer<QObject> confirmation;
        QTRY_VERIFY((confirmation = historyObject(batch, "batchRemoveConfirm")));
        QCOMPARE(confirmation->property("heading").toString(), QString("从播放历史移除"));
        QVERIFY(confirmation->property("description").toString().contains("2 首"));
        if (!artifacts.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(artifacts + "/history-batch-remove.png"));
        }
        QVERIFY(batch->setProperty("submitted", true));
        QVERIFY(QMetaObject::invokeMethod(confirmation, "close"));
        QTRY_VERIFY(confirmation.isNull());
        QCOMPARE(service.songs()->totalCount(), 2);
        QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
        QTRY_VERIFY((confirmation = historyObject(batch, "batchRemoveConfirm")));
        QVERIFY(!batch->property("submitted").toBool());
        QQuickItem *removeConfirm = nullptr;
        QTRY_VERIFY(
            (removeConfirm = historyVisual(window->contentItem(), "batchRemoveConfirmAction")));
        QVERIFY(QMetaObject::invokeMethod(removeConfirm, "clicked"));
        QTRY_COMPARE(service.songs()->totalCount(), 0);
        QTRY_VERIFY(batch.isNull());
        QTRY_VERIFY(confirmation.isNull());
        QCOMPARE(service.stats()["totalSongs"].toInt(), 0);
        service.refresh();
        QTRY_VERIFY(!service.loading());
        QCOMPARE(service.songs()->totalCount(), 0);
        // Restore only disposable fixture history for the existing stats/clear checks.
        repository->record(100, historyTrack("song-1", "历史歌曲一"), 12000);
        repository->record(100, historyTrack("song-2", "历史歌曲二"), 5000);
        service.refresh();
        QTRY_COMPARE(service.songs()->totalCount(), 2);
        // Stats tab: bounded native panel, no placeholder charts.
        auto *statsTab = historyVisual(window->contentItem(), "historyTabStats");
        QVERIFY(statsTab);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            statsTab->mapToScene(QPointF(statsTab->width() / 2, statsTab->height() / 2)).toPoint());
        QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("stats"));
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyStatsView"));
        auto *statsView = historyVisual(window->contentItem(), "historyStatsView");
        QVERIFY(statsView->isVisible());
        // Picking statistics at the top must retain the expanded shared header.
        QTRY_COMPARE(detailHeader->property("progress").toDouble(), 0.);
        QTRY_COMPARE(detailHeader->height(), pageItem->property("expandedHeaderHeight").toReal());
        QTRY_COMPARE(statsView->property("topMargin").toReal(),
                     pageItem->property("expandedHeaderHeight").toReal() + 56 + 20);
        QTRY_COMPARE_WITH_TIMEOUT(statsView->property("opacity").toDouble(), 1., 2000);
        QTRY_COMPARE_WITH_TIMEOUT(historyVisualCount(statsView, "historyStatCard"), 4, 2000);
        QCOMPARE(historyVisualCount(statsView, "historyCalendarDay"), 35);
        QCOMPARE(historyVisualCount(statsView, "historyHourSpoke"), 24);
        QCOMPARE(historyVisualCount(statsView, "historyTopArtistRow"), 1);
        QCOMPARE(historyVisualCount(statsView, "historyTopSongRow"), 2);
        {
            QList<QQuickItem *> stack{statsView};
            QQuickItem *icon = nullptr;
            while (!stack.isEmpty() && !icon) {
                auto *item = stack.takeFirst();
                stack.append(item->childItems());
                if (item->objectName() == "iconImage" && item->isVisible())
                    icon = item;
            }
            QVERIFY(icon);
            QTRY_COMPARE(icon->property("status").toInt(), 1);
        }
        QVERIFY(!historyVisual(window->contentItem(), "historyClearAction"));
        auto *indicator = historyVisual(window->contentItem(), "detailTabIndicator");
        QVERIFY(indicator);
        QTRY_COMPARE_WITH_TIMEOUT(indicator->x() + indicator->width() / 2,
                                  statsTab->x() + statsTab->property("titleCenter").toReal(), 2000);
        QTRY_COMPARE(tabRow->height(), 56.);
        QCOMPARE(divider->mapToScene(QPointF()).y(), tabRow->mapToScene(QPointF(0, 55)).y());
        QVERIFY(indicator->mapToScene(QPointF(0, indicator->height())).y() <
                divider->mapToScene(QPointF()).y());
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto zoom : {1., 1.25}) {
                shell.resetZoom();
                if (zoom > 1.)
                    for (int step = 0; step < 5; ++step)
                        shell.zoomIn();
                // CSS media queries depend on the whole zoom-adjusted window.
                // A sidebar changes available panel space, never the breakpoint.
                auto *statGrid = historyVisual(statsView, "historyStatGrid");
                auto *activityGrid = historyVisual(statsView, "historyActivityGrid");
                auto *rankingGrid = historyVisual(statsView, "historyRankingGrid");
                auto *week = historyVisual(statsView, "historyWeekCard");
                auto *time = historyVisual(statsView, "historyTimeCard");
                auto *artists = historyVisual(statsView, "historyArtistCard");
                auto *topSongs = historyVisual(statsView, "historyTopSongsCard");
                auto *latest = historyVisual(pageItem, "historyLatestPlayed");
                auto *chart = historyVisual(statsView, "historyCalendar");
                auto *clock = historyVisual(statsView, "historyClockDial");
                auto *clockFrame = historyVisual(statsView, "historyClockFrame");
                QVERIFY(statGrid && activityGrid && rankingGrid && week && time && artists &&
                        topSongs && latest && chart && clock && clockFrame);
                for (const int viewportWidth : {639, 640, 641, 979, 980, 981, 1150}) {
                    window->resize(qRound(viewportWidth * zoom), 1000);
                    for (const int sidebarWidth : {0, 216}) {
                        window->setProperty("sidebarWidth", sidebarWidth);
                        const auto logicalWidth = window->width() / shell.uiScale();
                        const auto contentWidth = logicalWidth - sidebarWidth - 48;
                        QTRY_COMPARE(statsView->width(), contentWidth);
                        const int columns = contentWidth >= 640 ? 4 : contentWidth >= 300 ? 2 : 1;
                        QTRY_COMPARE(statGrid->property("columns").toInt(), columns);
                        QTRY_COMPARE(activityGrid->property("columns").toInt(),
                                     contentWidth < 700 ? 1 : 2);
                        QTRY_COMPARE(rankingGrid->property("columns").toInt(),
                                     contentWidth < 700 ? 1 : 2);
                        QTRY_COMPARE(latest->isVisible(), logicalWidth >= 640);
                        QTRY_COMPARE(chart->property("columns").toInt(), 7);
                        QTRY_VERIFY(qAbs(clockFrame->width() - time->width()) < .01);
                        QTRY_VERIFY2(
                            qAbs(clock->mapToScene(QPointF(clock->width() / 2, 0)).x() -
                                 time->mapToScene(QPointF(time->width() / 2, 0)).x()) *
                                    window->devicePixelRatio() <=
                                1.,
                            qPrintable(
                                QString("viewport=%1 sidebar=%2 zoom=%3 time=(%4,%5) frame=(%6,%7) "
                                        "dial=(%8,%9) parent=(%10,%11) centers=%12/%13")
                                    .arg(logicalWidth)
                                    .arg(sidebarWidth)
                                    .arg(zoom)
                                    .arg(time->x())
                                    .arg(time->width())
                                    .arg(clockFrame->x())
                                    .arg(clockFrame->width())
                                    .arg(clock->x())
                                    .arg(clock->width())
                                    .arg(clockFrame->parentItem()->x())
                                    .arg(clockFrame->parentItem()->width())
                                    .arg(clock->mapToScene(QPointF(clock->width() / 2, 0)).x())
                                    .arg(time->mapToScene(QPointF(time->width() / 2, 0)).x())));
                        if (contentWidth >= 700) {
                            QTRY_VERIFY(week->width() >= 280);
                            QTRY_VERIFY(time->width() >= 240);
                            QTRY_COMPARE(week->y(), time->y());
                            QTRY_COMPARE(week->height(), time->height());
                            QTRY_VERIFY(qAbs(week->width() + time->width() + 40 -
                                             activityGrid->width()) <= 1.);
                            QTRY_VERIFY(qAbs(artists->width() + topSongs->width() + 40 -
                                             rankingGrid->width()) <= 1.);
                            QTRY_VERIFY(qAbs(topSongs->x() - artists->width() - 40) <= 1.);
                            QTRY_COMPARE(artists->y(), topSongs->y());
                        } else {
                            QTRY_VERIFY(time->y() > week->y());
                            QTRY_VERIFY(topSongs->y() > artists->y());
                        }
                    }
                    if (!artifacts.isEmpty()) {
                        QTest::qWait(40);
                        QVERIFY(window->grabWindow().save(
                            artifacts + QString("/history-breakpoint-%1-%2-%3.png")
                                            .arg(int(mode))
                                            .arg(zoom)
                                            .arg(viewportWidth)));
                    }
                }
                window->setProperty("sidebarWidth", 0);
                window->resize(1150, 800);
                QTest::qWait(100);
                QCOMPARE(tabRow->height(), 56.);
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/history-stats-%1-%2.png")
                                        .arg(mode == ThemeStore::Light ? "light" : "dark")
                                        .arg(zoom)));
                QVERIFY(QMetaObject::invokeMethod(statsView, "positionViewAtEnd"));
                QTRY_COMPARE(detailHeader->property("progress").toDouble(), 1.);
                auto *cover = historyVisual(detailHeader, "themedDetailCover");
                QVERIFY(cover);
                QTRY_COMPARE(cover->property("status").toInt(), 1);
                QTest::qWait(80);
                const auto image = window->grabWindow();
                const auto scene = cover->mapRectToScene(cover->boundingRect());
                const double ratio = double(image.width()) / window->width();
                const QRectF pixels(scene.topLeft() * ratio, scene.size() * ratio);
                const auto ink = Test::renderedInkBounds(
                    image,
                    pixels
                        .adjusted(pixels.width() * .2, pixels.height() * .2, -pixels.width() * .2,
                                  -pixels.height() * .2)
                        .toAlignedRect(),
                    Qt::white);
                if (!artifacts.isEmpty())
                    QVERIFY(image.save(artifacts +
                                       QString("/history-sticky-%1-%2.png")
                                           .arg(mode == ThemeStore::Light ? "light" : "dark")
                                           .arg(zoom)));
                // The software scene graph cannot draw EchoRoundedImage's
                // ShaderEffect. Keep every layout/input assertion on that
                // backend; the production RHI path still requires painted ink.
                if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
                    QVERIFY(ink);
                    const double glyphFraction = ink->width() / pixels.width();
                    QVERIFY2(glyphFraction > .30 && glyphFraction < .40,
                             qPrintable(QString("collapsed clock fraction %1").arg(glyphFraction)));
                }
                QCOMPARE(detailHeader->property("heading").toString(), QString("播放历史"));
                statsView->setProperty("contentY", -statsView->property("topMargin").toReal());
                QTRY_COMPARE(detailHeader->property("progress").toDouble(), 0.);
            }
        }
        theme.setMode(ThemeStore::Light);
        shell.resetZoom();
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/history-stats.png"));
        window->resize(1778, 1000);
        QTest::qWait(250);
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/history-stats-wide.png"));
        window->resize(1150, 800);
        QTest::qWait(150);
        QMetaObject::invokeMethod(statsView, "positionViewAtEnd");
        QTest::qWait(200);
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/history-stats-bottom.png"));
        statsView->setProperty("contentY", -statsView->property("topMargin").toReal());
        // Reduced motion and hidden windows show content immediately, never at
        // a stuck transparent frame.
        window->hide();
        router.replaceQuery({{"tab", QString("songs")}});
        QTRY_VERIFY(historyVisual(window->contentItem(), "discoverySongs")->isVisible());
        auto *songsView = historyVisual(window->contentItem(), "catalogSongList");
        QVERIFY(songsView);
        QTRY_COMPARE_WITH_TIMEOUT(songsView->property("opacity").toDouble(), 1., 2000);
        window->show();
        theme.setMotionEnabled(false);
        router.replaceQuery({{"tab", QString("stats")}});
        QTRY_COMPARE_WITH_TIMEOUT(statsView->property("opacity").toDouble(), 1., 2000);
        QTRY_COMPARE_WITH_TIMEOUT(indicator->x() + indicator->width() / 2,
                                  statsTab->x() + statsTab->property("titleCenter").toReal(), 2000);
        theme.setMotionEnabled(true);
        router.replaceQuery({{"tab", QString("songs")}});
        QTRY_COMPARE_WITH_TIMEOUT(songsView->property("opacity").toDouble(), 1., 2000);
        QTRY_COMPARE_WITH_TIMEOUT(detailHeader->property("progress").toReal(), 0., 2000);
        auto *songsTab = historyVisual(window->contentItem(), "historyTabSongs");
        QVERIFY(songsTab);
        QTest::mouseClick(
            window, Qt::LeftButton, Qt::NoModifier,
            songsTab->mapToScene(QPointF(songsTab->width() / 2, songsTab->height() / 2)).toPoint());
        QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("songs"));
        auto *songBody = historyVisual(window->contentItem(), "catalogSongList");
        QVERIFY(songBody);
        auto *viewport = songBody->property("pageContainer").value<QObject *>();
        QVERIFY(viewport);
        for (int count : {0, 3, 80}) {
            QJsonArray rows;
            for (int i = 1; i <= count; ++i)
                rows.append(QJsonObject{{"id", QString::number(i)},
                                        {"title", "History " + QString::number(i)}});
            service.recent()->songs()->replaceSongs(rows);
            for (int height : {500, 800}) {
                window->resize(1150, height);
                QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
                for (int cycle = 0; cycle < 3; ++cycle) {
                    router.replaceQuery({{"tab", "stats"}});
                    QTest::qWait(40);
                    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("scrollTop").toReal(), 0., 1000);
                    router.replaceQuery({{"tab", "songs"}});
                    QTest::qWait(40);
                    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("scrollTop").toReal(), 0., 1000);
                }
                if (count == 80) {
                    QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 60.)));
                    router.replaceQuery({{"tab", "stats"}});
                    QTest::qWait(40);
                    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("scrollTop").toReal(), 60., 1000);
                    router.replaceQuery({{"tab", "songs"}});
                    QTest::qWait(40);
                    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("scrollTop").toReal(), 60., 1000);
                }
            }
        }
        QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
        window->resize(1150, 800);
        QVERIFY(!historyVisual(window->contentItem(), "historyClearAction"));
        QVERIFY(!historyVisual(window->contentItem(), "historyClearCollapsed"));
        QVERIFY(!historyObject(pageItem, "historyClearDialogOwner"));
        service.refresh();
        QTRY_VERIFY(!service.loading());
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        router.replaceQuery({{"tab", "rank"}, {"period", "week"}});
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyWeekRankList")->isVisible());
        QPointer<QQuickItem> retiredPage = historyVisual(window->contentItem(), "historyPage");
        service.weekRank()->songs()->setQuery("歌曲");
        const auto instanceBeforeRefresh = router.current()->instanceId();
        router.refresh();
        QTRY_VERIFY(!retiredPage);
        QTRY_VERIFY(historyVisual(window->contentItem(), "historyWeekRankList"));
        QVERIFY(router.current()->instanceId() != instanceBeforeRefresh);
        QTRY_VERIFY(HistoryOnlineSourceTestAccess::active(*service.weekRank()));
        QVERIFY(HistoryOnlineSourceTestAccess::refreshPending(
            *service.weekRank())); // offline UI fixture
        QCOMPARE(service.weekRank()->songs()->query(), QString("歌曲"));
        QCOMPARE(service.weekRank()->songs()->totalCount(), 120);
        QVERIFY(!historyVisual(window->contentItem(), "historyOnlineRefresh"));
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN_WRAPPER(HistoryTest, QTEST_MAIN_SETUP())
#include "HistoryTest.moc"
