#include "PlaybackService.h"
#include "PlaybackLibraryActions.h"
#include "DiscoveryService.h"
#include "AccountService.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QtTest>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <optional>
#include <iostream>
using namespace EchoMusic;
namespace EchoMusic
{
class TrackTransitionControllerTestAccess
{
public:
    static int historySize(const TrackTransitionController &controller)
    {
        return controller.m_shuffleHistory.size();
    }
};
class PlaybackServiceTestAccess
{
public:
    static void hold(PlaybackService &p)
    {
        p.m_ready = false;
    }
    static quint64 sequence(const PlaybackService &p)
    {
        return p.m_sequence;
    }
    static bool restoring(const PlaybackService &p)
    {
        return p.m_queueRestorePending;
    }
    static void persist(PlaybackService &p)
    {
        p.persist();
    }
    static PlaybackRepository *repository(PlaybackService &p)
    {
        return p.m_repository.get();
    }
    static void context(PlaybackService &p, const PlaybackTracks &tracks, int current,
                        const QString &source)
    {
        p.m_sourceKey = source;
        p.m_catalog.activate(source, source, tracks, current);
        p.m_track = current >= 0 ? tracks[current] : PlaybackTrack{};
    }
};
class DiscoverQueueControllerTestAccess
{
public:
    static quint64 request(const DiscoverQueueController &c)
    {
        return c.m_request;
    }
    static int attempts(const DiscoverQueueController &c)
    {
        return c.m_attempt;
    }
    static void complete(DiscoverQueueController &c, const QJsonArray &rows, quint64 id = 0)
    {
        if (!id)
            id = c.m_request;
        c.m_api.cancel(id);
        c.succeeded(id, QJsonDocument(QJsonObject{{"songs", rows}}).toJson());
    }
};
class DiscoveryServiceTestAccess
{
public:
    static void seed(DiscoveryService &service, const QJsonArray &rows)
    {
        service.m_networkEnabled = true;
        service.m_states[DiscoveryService::DiscoverFlow] = DiscoveryService::Ready;
        service.m_discoverFlow.replaceSongs(rows);
    }
    static quint64 request(const DiscoveryService &service)
    {
        for (auto it = service.m_pending.cbegin(); it != service.m_pending.cend(); ++it)
            if (it->part == DiscoveryService::DiscoverFlow)
                return it.key();
        return 0;
    }
    static void complete(DiscoveryService &service, const QJsonArray &rows, quint64 id = 0)
    {
        if (!id)
            id = request(service);
        service.m_api.cancel(id);
        service.succeeded(id, QJsonDocument(QJsonObject{{"songs", rows}}).toJson());
    }
};
} // namespace EchoMusic
namespace
{
PlaybackTrack track(const QString &id)
{
    PlaybackTrack result;
    result.id = result.title = id;
    result.hash =
        QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Md5).toHex());
    result.localPath = "/domain-only/" + id;
    return result;
}
PlaybackTracks tracks()
{
    return {track("a"), track("b"), track("c"), track("d"), track("e")};
}
struct Fixture
{
    QTemporaryDir dir;
    EchoMusic::SettingsStore settings{dir.filePath("prefs.ini")};
    ApiClient api{DeviceIdentity::temporary()};
    std::unique_ptr<PlaybackService> playback;
    Fixture()
    {
        settings.setValue("playback/volume", 0);
        settings.setValue("playback/transitionMode", "none");
        api.setNetworkTransport(1);
        playback = std::make_unique<PlaybackService>(api, settings);
        PlaybackServiceTestAccess::hold(*playback);
    }
};
QStringList ids(const PlaybackQueueModel &queue)
{
    QStringList result;
    for (const auto &t : queue.tracks())
        result.append(t.id);
    return result;
}
} // namespace
class QueueSemanticsTest : public QObject
{
    Q_OBJECT
private slots:
    void admittedBatchReadsSurviveQueueReplacementAndConsumerCancellation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("queue.sqlite");
        PlaybackRepository repository(path);
        PlaybackQueueModel model(this);
        model.attachRepository(&repository);
        connect(
            &repository, &PlaybackRepository::saved, &model,
            [&model](const auto &keys, const auto &lease) { model.retirePayloads(keys, lease); });
        QSignalSpy saved(&repository, &PlaybackRepository::saved);
        QSignalSpy errors(&repository, &PlaybackRepository::failed);
        PlaybackTracks originals;
        for (int i = 0; i < 300; ++i) {
            auto value = track(QString::number(i));
            value.catalogMetadata.insert("unknown", QJsonValue::Null);
            value.catalogMetadata.insert("resources",
                                         QJsonArray{QString(4096, QChar('a' + i % 26))});
            originals.append(value);
        }
        model.replace(originals);
        repository.save(0, {{"original", "Original", model.tracks(), 0, {}}}, "original");
        QTRY_COMPARE(saved.size(), 1);
        saved.clear();
        QVERIFY(!model.at(0)->payloadLoaded);
        std::optional<PlaybackTracks> result;
        QString failure;
        model.requestTracks(this, [&](auto values, auto error) {
            result = std::move(values);
            failure = error;
        });
        model.replace({track("replacement")});
        repository.save(0, {{"replacement", "Replacement", model.tracks(), 0, {}}}, "replacement");
        QTRY_COMPARE(saved.size(), 1);
        saved.clear();
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 30000);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        QCOMPARE(result->size(), originals.size());
        for (int i = 0; i < originals.size(); ++i) {
            QCOMPARE(result->at(i).catalogMetadata, originals[i].catalogMetadata);
            QVERIFY(!result->at(i).payloadLease);
        }
        result.reset();
        auto *cancelled = new QObject;
        bool delivered = false;
        model.requestTracks(cancelled, [&](auto, auto) { delivered = true; });
        delete cancelled;
        model.clear();
        repository.save(0, {}, "default");
        QTRY_COMPARE(saved.size(), 1);
        saved.clear();
        QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
        repository.load(0, 77, true);
        QTRY_COMPARE(loaded.size(), 1);
        QVERIFY(loaded.first()[2].value<PlaybackQueueStates>().isEmpty());
        QVERIFY(!delivered);
        QVERIFY(errors.isEmpty());
        QSignalSpy closed(&repository, &PlaybackRepository::closed);
        repository.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void persistentQueuePayloadsHydrateOnDemandAndSurviveThinSaves()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        const QJsonObject metadata{
            {"opaque", QJsonValue::Null},
            {"resources", QJsonArray{QJsonObject{{"quality", "flac"}, {"size", 123}}}},
            {"plugin_data", QJsonObject{{"visible", 7}}},
            {"artist_refs", QJsonArray{QJsonObject{{"name", "Original"}}}}};
        {
            PlaybackRepository repository(path);
            PlaybackQueueModel model(this);
            model.attachRepository(&repository);
            auto full = track("one");
            full.catalogMetadata = metadata;
            model.replace({full});
            QSignalSpy saved(&repository, &PlaybackRepository::saved);
            repository.save(0, {{"default", "Queue", model.tracks(), 0, {}}}, "default");
            QTRY_COMPARE(saved.size(), 1);
            model.retirePayloads(saved.first().first().toStringList(),
                                 saved.first()[1].value<PlaybackPayloadLease>());
            QVERIFY(!model.at(0)->payloadLoaded);
            QVERIFY(!model.at(0)->catalogMetadata.contains("resources"));
            QCOMPARE(model.at(0)->publicValue().value("data").toMap().value("visible").toInt(), 7);
            model.updateFacts("one", {}, {}, "Corrected artist", {});
            // The artist was already present, so use the presentation channel
            // to model a genuine accepted correction on the public fields.
            auto thin = *model.at(0);
            thin.title = "Corrected title";
            thin.catalogMetadata.insert("artist_refs",
                                        QJsonArray{QJsonObject{{"name", "Corrected"}}});
            repository.save(0, {{"default", "Queue", {thin}, 0, {}}}, "default");
            QTRY_COMPARE(saved.size(), 2);
            std::optional<PlaybackTrack> hydrated;
            QString error;
            repository.requestTrack(thin, this, [&](auto value, auto failure) {
                hydrated = value;
                error = failure;
            });
            QTRY_VERIFY(hydrated.has_value());
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QVERIFY(hydrated->payloadLoaded);
            QVERIFY(hydrated->catalogMetadata.value("opaque").isNull());
            QCOMPARE(hydrated->catalogMetadata.value("resources"), metadata.value("resources"));
            QCOMPARE(hydrated->title, QString("Corrected title"));
            QCOMPARE(hydrated->catalogMetadata.value("artist_refs")
                         .toArray()
                         .first()
                         .toObject()
                         .value("name")
                         .toString(),
                     QString("Corrected"));
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.shutdown();
            QTRY_COMPARE(closed.size(), 1);
        }
        {
            PlaybackRepository repository(path);
            QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
            repository.load(0, 1, true);
            QTRY_COMPARE(loaded.size(), 1);
            const auto states = loaded.first()[2].value<PlaybackQueueStates>();
            QVERIFY(!states.first().tracks.first().payloadLoaded);
            QVERIFY(!states.first().tracks.first().catalogMetadata.contains("opaque"));
            std::optional<PlaybackTrack> restored;
            repository.requestTrack(states.first().tracks.first(), this,
                                    [&](auto value, auto error) {
                                        QVERIFY2(error.isEmpty(), qPrintable(error));
                                        restored = value;
                                    });
            QTRY_VERIFY(restored.has_value());
            QVERIFY(restored->catalogMetadata.value("opaque").isNull());
            QCOMPARE(restored->catalogMetadata.value("resources"), metadata.value("resources"));
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.shutdown();
            QTRY_COMPARE(closed.size(), 1);
        }
    }
    void preparedAddToQueue_data()
    {
        QTest::addColumn<bool>("cut");
        QTest::addColumn<bool>("multiple");
        QTest::addColumn<int>("size");
        for (bool cut : {false, true})
            for (bool multiple : {false, true})
                for (int size : {1, 2})
                    QTest::newRow(qPrintable(
                        QString("cut-%1-multi-%2-size-%3").arg(cut).arg(multiple).arg(size)))
                        << cut << multiple << size;
    }
    void preparedAddToQueue()
    {
        QFETCH(bool, cut);
        QFETCH(bool, multiple);
        QFETCH(int, size);
        Fixture f;
        UserPlaylistModel library(f.api);
        PlaylistMutationService mutations(f.api);
        f.playback->attachLibrary(library, mutations);
        const auto list = tracks();
        PlaybackServiceTestAccess::context(*f.playback, list, 0, "local");
        auto *queue = f.playback->queue();
        queue->restoreNext({list[1].key()});
        auto *actions = f.playback->libraryActions();
        actions->prepareTracks(list.mid(2, size));
        actions->setMultiple(multiple);
        if (multiple)
            actions->selectAll(true);
        QSignalSpy completed(actions, &PlaybackLibraryActions::completed);
        QSignalSpy notice(f.playback.get(), &PlaybackService::notice);
        const auto sequence = PlaybackServiceTestAccess::sequence(*f.playback);
        QVERIFY(actions->queueActionsAvailable());
        actions->enqueuePrepared(cut);
        const QStringList priority =
            size == 1 ? QStringList{list[2].key()} : QStringList{list[2].key(), list[3].key()};
        QCOMPARE(queue->nextKeys(), cut ? priority + QStringList{list[1].key()}
                                        : QStringList{list[1].key()} + priority);
        const QStringList physical = cut ? (size == 1 ? QStringList{"a", "c", "b", "d", "e"}
                                                      : QStringList{"a", "c", "d", "b", "e"})
                                         : QStringList{"a", "b", "c", "d", "e"};
        QCOMPARE(ids(*queue), physical);
        QCOMPARE(queue->currentIndex(), 0);
        QCOMPARE(f.playback->currentTrack().id, QString("a"));
        QCOMPARE(PlaybackServiceTestAccess::sequence(*f.playback), sequence);
        QCOMPARE(completed.size(), 1);
        QCOMPARE(notice.size(), 1);
        QVERIFY(!actions->queueActionsAvailable());
        QCOMPARE(actions->selectedCount(), 0);
        actions->enqueuePrepared(cut);
        QCOMPARE(completed.size(), 1);
        actions->prepareTracks({list[4]}, false);
        QVERIFY(!actions->queueActionsVisible());
        actions->enqueuePrepared(cut);
        QCOMPARE(completed.size(), 1);
        actions->prepareTracks({list[4]});
        QVERIFY(f.api.setAccount(1, QStringLiteral("test-only-token")));
        QVERIFY(!actions->queueActionsAvailable());
        actions->enqueuePrepared(cut);
        QCOMPARE(completed.size(), 1);
    }
    void standaloneEntryUsesActiveQueue_data()
    {
        QTest::addColumn<QString>("queueMode");
        QTest::addColumn<QString>("command");
        for (const auto *mode : {"context", "single"})
            for (const auto *command : {"row", "menu", "header"})
                QTest::newRow(qPrintable(QString(mode) + "-" + command))
                    << QString(mode) << QString(command);
    }
    void standaloneEntryUsesActiveQueue()
    {
        QFETCH(QString, queueMode);
        QFETCH(QString, command);
        Fixture f;
        const auto list = tracks();
        f.playback->preferences()->setQueueMode(queueMode);
        f.playback->setPlayMode(PlaybackService::Shuffle);
        f.playback->playTracks(list.mid(0, 2), 0, "Current", "current");
        f.playback->queue()->restoreNext({list[1].key()});
        auto *catalog = f.playback->queueCatalog();
        catalog->retain("preview", "Preview", {list[4]});
        catalog->setViewIndex(catalog->rowCount() - 1);
        SongCatalogModel model;
        model.replaceSongs({list[2].toCatalog(), list[3].toCatalog()});
        SongCatalogActions actions(model, *f.playback);
        actions.setQueueContext("Standalone", "standalone");
        actions.setPlayInCurrentQueue(true);
        if (command == "menu")
            actions.playNow("c");
        else if (command == "row")
            actions.play("c", false);
        else
            actions.play();
        QCOMPARE(f.playback->sourceKey(), QString("current"));
        QCOMPARE(catalog->activeTitle(), QString("Current"));
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b", "c"}));
        QCOMPARE(f.playback->trackId(), QString("c"));
        QCOMPARE(f.playback->queue()->nextKeys(), QStringList{list[1].key()});
        QCOMPARE(ids(*catalog->modelForKey("preview")), QStringList{"e"});
        QVERIFY(!catalog->modelForKey("standalone"));
        const auto sequence = PlaybackServiceTestAccess::sequence(*f.playback);
        actions.playNow("c");
        QCOMPARE(PlaybackServiceTestAccess::sequence(*f.playback), sequence);
        QCOMPARE(f.playback->queue()->rowCount(), 3);
        QCOMPARE(f.playback->preferences()->queueMode(), queueMode);
    }
    void standaloneEntryMaterializesTheDefaultQueue()
    {
        Fixture f;
        f.playback->playInCurrentQueue(track("a"));
        QCOMPARE(f.playback->sourceKey(), QString("default"));
        QCOMPARE(ids(*f.playback->queue()), QStringList{"a"});
        QCOMPARE(f.playback->queueCatalog()->rowCount(), 1);
        f.playback->playInCurrentQueue(track("b"));
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b"}));
        QCOMPARE(f.playback->queueCatalog()->rowCount(), 1);
    }
    void standaloneEntryLeavesDynamicMembershipIntact_data()
    {
        QTest::addColumn<QString>("source");
        QTest::newRow("fm") << PersonalFmController::queueKey();
        QTest::newRow("discover") << DiscoverQueueController::queueKey();
        QTest::newRow("room") << QString("queue:listen-together");
    }
    void standaloneEntryLeavesDynamicMembershipIntact()
    {
        QFETCH(QString, source);
        Fixture f;
        PlaybackServiceTestAccess::context(*f.playback, {track("a"), track("b")}, 0, "local");
        PlaybackServiceTestAccess::context(*f.playback, {track("d")}, 0, source);
        f.playback->playInCurrentQueue(track("d"));
        QCOMPARE(f.playback->sourceKey(), QString("local"));
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b", "d"}));
        QCOMPARE(f.playback->trackId(), QString("d"));
        if (source == "queue:listen-together")
            QCOMPARE(ids(*f.playback->queueCatalog()->modelForKey(source)), QStringList{"d"});
        else
            QVERIFY(!f.playback->queueCatalog()->modelForKey(source));
    }
    void ordinaryCatalogKeepsItsSourceQueue()
    {
        Fixture f;
        f.playback->playTracks({track("a")}, 0, "Current", "current");
        SongCatalogModel model;
        model.replaceSongs({track("c").toCatalog()});
        SongCatalogActions actions(model, *f.playback);
        actions.setQueueContext("Album", "album");
        actions.playNow("c");
        QCOMPARE(f.playback->sourceKey(), QString("album"));
        QCOMPARE(ids(*f.playback->queue()), QStringList{"c"});
        QCOMPARE(ids(*f.playback->queueCatalog()->modelForKey("current")), QStringList{"a"});
    }
    void ordinaryQueuesAndPreferencesSurviveAccountSwitches()
    {
        Fixture f;
        PlaybackServiceTestAccess::context(*f.playback, tracks().mid(0, 4), 1, "shared-list");
        f.playback->queue()->restoreNext({track("d").key(), track("c").key()});
        f.playback->setVolume(37);
        f.playback->setSpeed(1.25);
        f.playback->preferences()->setDefaultQuality("flac");
        for (const auto account : {101ULL, 202ULL, 0ULL}) {
            QVERIFY(f.api.setAccount(account, account ? "offline-fixture" : ""));
            QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b", "c", "d"}));
            QCOMPARE(f.playback->sourceKey(), QString("shared-list"));
            QCOMPARE(f.playback->trackId(), QString("b"));
            QCOMPARE(f.playback->queue()->currentIndex(), 1);
            QCOMPARE(f.playback->queue()->nextKeys(),
                     (QStringList{track("d").key(), track("c").key()}));
            QVERIFY(!f.playback->playing());
            QVERIFY(!f.playback->loading());
            QCOMPARE(f.playback->volume(), 37.);
            QCOMPARE(f.playback->speed(), 1.25);
            QCOMPARE(f.playback->preferences()->defaultQuality(), QString("flac"));
        }
    }
    void accountSwitchDropsDynamicQueuesAndKeepsOrdinarySources()
    {
        Fixture f;
        for (const auto key :
             {PersonalFmController::queueKey(), DiscoverQueueController::queueKey(),
              QString("queue:listen-together")}) {
            PlaybackServiceTestAccess::context(*f.playback, {track("a"), track("b")}, 1, "default");
            PlaybackServiceTestAccess::context(*f.playback, {track("dynamic")}, 0, key);
            f.api.advanceSession();
            QVERIFY(!f.playback->queueCatalog()->modelForKey(key));
            QCOMPARE(f.playback->sourceKey(), QString("default"));
            QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b"}));
            QCOMPARE(f.playback->trackId(), QString("b"));
            QVERIFY(!f.playback->playing());
        }
    }
    void sharedQueueRestoresAfterRestartAndEarlyAccountSwitch()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        EchoMusic::SettingsStore settings(dir.filePath("prefs.ini"));
        {
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setNetworkTransport(1));
            QVERIFY(api.setAccount(101, "offline-fixture"));
            PlaybackService playback(api, settings, nullptr, path);
            QTRY_VERIFY(!PlaybackServiceTestAccess::restoring(playback));
            PlaybackServiceTestAccess::context(playback, tracks().mid(0, 4), 1, "shared-list");
            playback.queue()->restoreNext({track("d").key()});
            PlaybackServiceTestAccess::persist(playback);
            auto *repository = PlaybackServiceTestAccess::repository(playback);
            repository->record(101, track("a"), 1000);
            repository->record(202, track("c"), 2000);
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        }
        {
            ApiClient api(DeviceIdentity::temporary());
            QVERIFY(api.setNetworkTransport(1));
            PlaybackService playback(api, settings, nullptr, path);
            QSignalSpy history(&playback, &PlaybackService::historyLoaded);
            QVERIFY(PlaybackServiceTestAccess::restoring(playback));
            QVERIFY(api.setAccount(202, "offline-fixture"));
            QTRY_COMPARE(playback.trackId(), QString("b"));
            QCOMPARE(ids(*playback.queue()), (QStringList{"a", "b", "c", "d"}));
            QCOMPARE(playback.queue()->nextKeys(), QStringList{track("d").key()});
            QVERIFY(!playback.playing());
            QVERIFY(history.isEmpty());
            playback.requestHistory();
            QTRY_VERIFY(!history.isEmpty() && history.last()[0].value<QJsonArray>().size() == 1);
            QCOMPARE(history.last()[0]
                         .value<QJsonArray>()
                         .first()
                         .toObject()["track"]
                         .toObject()["title"]
                         .toString(),
                     QString("c"));
            QVERIFY(api.setAccount(0, ""));
            QCOMPARE(playback.trackId(), QString("b"));
            playback.requestHistory();
            QTRY_VERIFY(history.last()[0].value<QJsonArray>().isEmpty());
            QVERIFY(api.setAccount(101, "offline-fixture"));
            playback.requestHistory();
            QTRY_COMPARE(history.last()[0].value<QJsonArray>().size(), 1);
            QCOMPARE(history.last()[0]
                         .value<QJsonArray>()
                         .first()
                         .toObject()["track"]
                         .toObject()["title"]
                         .toString(),
                     QString("a"));
            QCOMPARE(playback.trackId(), QString("b"));
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        }
    }
    void editsBeforeStartupRestoreAreNotOverwritten()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        {
            PlaybackRepository repository(path);
            repository.save(PlaybackRepository::SharedQueueScope,
                            {{"old", "Old queue", {track("old")}, 0, {}}}, "old");
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.shutdown();
            QTRY_COMPARE(closed.size(), 1);
        }
        EchoMusic::SettingsStore settings(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        PlaybackService playback(api, settings, nullptr, path);
        QSignalSpy loaded(PlaybackServiceTestAccess::repository(playback),
                          &PlaybackRepository::loaded);
        playback.appendTracks({track("new")});
        QTRY_COMPARE(loaded.size(), 1);
        QCOMPARE(ids(*playback.queue()), QStringList{"new"});
        QVERIFY(!playback.playing());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void orderedDecisionsMatchTheUnmodifiedSourceOracle()
    {
        Fixture f;
        f.playback->discoverQueue()->shutdown();
        QFile file(QStringLiteral(ECHO_QUEUE_ORACLE));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto cases = QJsonDocument::fromJson(file.readAll()).object()["cases"].toArray();
        QCOMPARE(cases.size(), 180);
        const auto list = tracks().mid(0, 3);
        const QHash<QString, PlaybackService::PlayMode> modes{
            {"list", PlaybackService::ListLoop},
            {"single", PlaybackService::SingleLoop},
            {"sequential", PlaybackService::Sequential}};
        for (const auto &value : cases) {
            const auto row = value.toObject();
            const auto currentIndex = QStringList{"a", "b", "c"}.indexOf(row["current"].toString());
            PlaybackServiceTestAccess::context(
                *f.playback, list, currentIndex,
                row["sourceKind"] == "discover" ? "queue:home-discover" : "oracle");
            f.playback->setPlayMode(modes.value(row["mode"].toString()));
            QStringList priorities;
            for (const auto &id : row["queued"].toArray())
                priorities.append(track(id.toString()).key());
            f.playback->queue()->restoreNext(priorities);
            const auto automatic = row["automatic"].toBool();
            const int index = f.playback->transition()->nextIndex(automatic);
            const auto actual = index >= 0 ? f.playback->queue()->at(index)->id : QString();
            QVERIFY2(actual == row["target"].toString(), QJsonDocument(row).toJson().constData());
            f.playback->transition()->consumeNext(index, automatic);
            QStringList remaining;
            for (const auto &id : row["remaining"].toArray())
                remaining.append(track(id.toString()).key());
            QVERIFY2(f.playback->queue()->nextKeys() == remaining,
                     QJsonDocument(row).toJson().constData());
        }
    }
    void nativeLocalIdentityDoesNotInventOrDropCatalogIds()
    {
        PlaybackQueueModel queue(nullptr);
        PlaybackTrack first, second;
        first.localPath = "/domain-only/first.wav";
        second.localPath = "/domain-only/second.wav";
        queue.replace({first, second}, 0);
        QCOMPARE(queue.rowCount(), 2);
        queue.append({second}, true);
        QCOMPARE(queue.currentIndex(), 0);
        QCOMPARE(queue.takeNextPriority(), 1);
        QVERIFY(queue.at(0)->id.isEmpty());
        QVERIFY(queue.at(1)->id.isEmpty());
    }
    void pendingQueueNeedsAnExplicitPlayIntent()
    {
        Fixture f;
        f.playback->appendTracks(tracks());
        f.playback->next();
        QVERIFY(!f.playback->hasTrack());
        f.playback->setPlayMode(PlaybackService::Shuffle);
        f.playback->play();
        QVERIFY(f.playback->hasTrack());
        QCOMPARE(f.playback->sourceKey(), QString("default"));
        QVERIFY(ids(*f.playback->queue()).contains(f.playback->trackId()));
    }
    void singleInsertionAndPhysicalNextPreserveTheSourceQueue()
    {
        Fixture f;
        const auto list = tracks();
        f.playback->playTracks(list.mid(0, 2), 0, "Context", "context");
        f.playback->preferences()->setQueueMode("single");
        f.playback->playFromSelection(list, 2, "Context", "context", true);
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b", "c"}));
        f.playback->playFromSelection(list, 0, "Context", "context", true);
        f.playback->enqueueTracks({list[2]}, true);
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "c", "b"}));
        f.playback->enqueueTracks({list[3]}, true);
        f.playback->enqueueTracks({list[1]}, false);
        f.playback->enqueueTracks({list[4]}, false);
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "d", "c", "b", "e"}));
        const auto queued = f.playback->queue()->nextKeys();
        f.playback->enqueueTracks({list[0]}, true);
        QCOMPARE(f.playback->queue()->nextKeys(), queued);
        const auto snapshot = f.playback->queue()->tracks();
        f.playback->playTracks(snapshot, 0, "Context", "context");
        QCOMPARE(f.playback->queue()->nextKeys(), queued);
        f.playback->next();
        QCOMPARE(f.playback->trackId(), QString("d"));
        f.playback->playIndex(3); // Directly choosing a candidate consumes only that flag.
        QVERIFY(!f.playback->queue()->nextKeys().contains(track("b").key()));
        QVERIFY(f.playback->queue()->nextKeys().contains(track("c").key()));
    }
    void menuPlayNowAndQueuedTailAreIndependentOfRowPreferences()
    {
        Fixture f;
        SongCatalogModel model;
        QJsonArray rows;
        const auto list = tracks();
        for (const auto &entry : list)
            rows.append(entry.toCatalog());
        model.replaceSongs(rows);
        SongCatalogActions actions(model, *f.playback);
        actions.setQueueContext("Menu", "menu");
        f.playback->preferences()->setQueueMode("context");
        f.playback->playTracks(list.mid(0, 2), 0, "Menu", "menu");
        actions.playNow("c");
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"a", "b", "c"}));
        const auto sequence = PlaybackServiceTestAccess::sequence(*f.playback);
        actions.playNow("c");
        QCOMPARE(PlaybackServiceTestAccess::sequence(*f.playback), sequence);
        QCOMPARE(f.playback->preferences()->queueMode(), QString("context"));
        actions.appendSong("d", false);
        actions.appendSong("e", false);
        actions.appendSong("a", true);
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"b", "c", "a", "d", "e"}));
        QCOMPARE(f.playback->queue()->nextKeys(),
                 (QStringList{list[0].key(), model.trackProjection("d")->key(),
                              model.trackProjection("e")->key()}));
        const auto priorities = f.playback->queue()->nextKeys();
        f.playback->appendTracks({track("last")});
        QCOMPARE(f.playback->queue()->nextKeys(), priorities);
        QCOMPARE(f.playback->queue()->tracks().last().id, QString("last"));
    }
    void randomCyclePeeksAppendAndHistoryFollowTheSource()
    {
        Fixture f;
        const auto list = tracks();
        f.playback->playTracks(list, 0, "Random", "random");
        f.playback->setPlayMode(PlaybackService::Shuffle);
        auto *order = f.playback->transition();
        const auto next = order->nextIndex(false);
        for (int i = 0; i < 20; ++i)
            QCOMPARE(order->nextIndex(false), next);
        f.playback->appendTracks({track("extra")});
        QCOMPARE(order->nextIndex(false), next);
        QSet<QString> heard{f.playback->trackId()};
        QString previous;
        for (int i = 0; i < 5; ++i) {
            previous = f.playback->trackId();
            f.playback->next();
            QVERIFY(!heard.contains(f.playback->trackId()));
            heard.insert(f.playback->trackId());
        }
        QCOMPARE(heard.size(), 6);
        f.playback->previous();
        QCOMPARE(f.playback->trackId(), previous);
        f.playback->setPlayMode(PlaybackService::Sequential);
        f.playback->playIndex(f.playback->queue()->rowCount() - 1);
        const auto tail = f.playback->trackId();
        f.playback->next();
        QCOMPARE(f.playback->trackId(), tail);
        QVERIFY(TrackTransitionControllerTestAccess::historySize(*order) > 0);
        QVERIFY(f.api.setAccount(9, "domain-only-account"));
        QCOMPARE(TrackTransitionControllerTestAccess::historySize(*order), 0);
    }
    void externalRecommendationFeedWaitsAtTailAndRejectsOtherSources()
    {
        Fixture f;
        auto *provider = f.playback->discoverQueue();
        QObject owner;
        int requests = 0;
        const QString key = "queue:recommendation-stream:3103:9";
        f.playback->playTracks(tracks(), 2, "摇滚", key);
        provider->bindFeed(key, &owner, [&] {
            ++requests;
            return true;
        });
        QVERIFY(provider->handlesCurrent());
        QVERIFY(provider->replenish());
        QVERIFY(provider->replenish());
        QCOMPARE(requests, 1);
        f.playback->next(true);
        f.playback->next(true);
        QCOMPARE(f.playback->trackId(), QString("e"));
        f.playback->next(true); // Wait instead of wrapping to the first preview.
        QCOMPARE(f.playback->trackId(), QString("e"));
        f.playback->queueCatalog()->appendTo(key, {track("f"), track("g")});
        provider->completeFeed(&owner, true);
        QCOMPARE(f.playback->trackId(), QString("f"));
        f.playback->playTracks(tracks(), 0, "Other", "ordinary");
        QVERIFY(!provider->handlesCurrent());
        const auto before = f.playback->queue()->rowCount();
        provider->completeFeed(&owner, true);
        QCOMPARE(f.playback->queue()->rowCount(), before);
        QCOMPARE(f.playback->trackId(), QString("a"));
    }
    void externalRecommendationFeedPauseRevokesTailAdvance()
    {
        Fixture f;
        QObject owner;
        auto *provider = f.playback->discoverQueue();
        const QString key = "queue:recommendation-stream:3103:9";
        f.playback->playTracks({track("a")}, 0, "曲风", key);
        provider->bindFeed(key, &owner, [] { return true; });
        f.playback->next();
        f.playback->pause();
        f.playback->queueCatalog()->appendTo(key, {track("b")});
        provider->completeFeed(&owner, true);
        QCOMPARE(f.playback->trackId(), QString("a"));
        provider->unbindFeed(&owner);
        QVERIFY(!provider->handlesCurrent());
    }
    void classicDiscoverFallbackUsesOriginalFourSongRequest()
    {
        Fixture f;
        f.settings.setValue("discovery/freeListenMode", "classic");
        QList<QJsonObject> requests;
        const auto interceptor = f.api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone) {
                requests.append(request);
                return std::function<void()>{};
            });
        f.playback->playTracks({track("a")}, 0, "概念免费听", DiscoverQueueController::queueKey());
        QTRY_COMPARE(requests.size(), 1);
        QCOMPARE(requests.first()["operation"].toString(), QString("home_discover"));
        QCOMPARE(requests.first()["query"].toObject()["page_size"].toInt(), 4);
        auto *provider = f.playback->discoverQueue();
        DiscoverQueueControllerTestAccess::complete(
            *provider, {track("b").toCatalog(), track("c").toCatalog(), track("d").toCatalog(),
                        track("e").toCatalog()});
        QCOMPARE(f.playback->queue()->rowCount(), 5);
        QCOMPARE(f.playback->trackId(), QString("a"));
        f.api.removeInterceptor(interceptor);
    }
    void discoverReplenishesOffPageAndRejectsStaleResults()
    {
        Fixture f;
        auto *provider = f.playback->discoverQueue();
        const auto list = tracks();
        f.playback->setPlayMode(PlaybackService::SingleLoop);
        f.playback->playTracks(list, 2, "概念免费听", DiscoverQueueController::queueKey());
        QVERIFY(provider->busy());
        const auto request = DiscoverQueueControllerTestAccess::request(*provider);
        QVERIFY(provider->replenish());
        QCOMPARE(DiscoverQueueControllerTestAccess::request(*provider), request);
        f.playback->next(true);
        QCOMPARE(f.playback->trackId(), QString("d"));
        f.playback->next(true);
        QCOMPARE(f.playback->trackId(), QString("e"));
        f.playback->next(true);
        QJsonArray more;
        for (const auto &id : {"f", "g", "h", "i"})
            more.append(track(id).toCatalog());
        DiscoverQueueControllerTestAccess::complete(*provider, more);
        QCOMPARE(f.playback->queue()->rowCount(), 9);
        QCOMPARE(f.playback->trackId(), QString("f"));
        QCOMPARE(f.playback->playMode(), PlaybackService::SingleLoop);
        f.playback->enqueueTracks({track("manual")}, false);
        QVERIFY(f.playback->queue()->nextKeys().isEmpty());
        QVERIFY(!f.playback->queueCatalog()->modelForKey("default")->nextKeys().isEmpty());
        f.playback->playTracks(list, 0, "Ordinary", "ordinary");
        QVERIFY(!f.playback->queueCatalog()->modelForKey(DiscoverQueueController::queueKey()));
        DiscoverQueueControllerTestAccess::complete(*provider, more, request);
        QCOMPARE(f.playback->queue()->rowCount(), 5);
    }
    void duplicateReplenishmentIsBoundedAndPauseRevokesAdvancement()
    {
        Fixture f;
        auto *provider = f.playback->discoverQueue();
        const auto first = track("a");
        f.playback->playTracks({first}, 0, "概念免费听", DiscoverQueueController::queueKey());
        for (int attempt = 0; attempt < 3; ++attempt)
            DiscoverQueueControllerTestAccess::complete(*provider, {first.toCatalog()});
        QVERIFY(!provider->busy());
        QCOMPARE(DiscoverQueueControllerTestAccess::attempts(*provider), 3);
        f.playback->next();
        QVERIFY(provider->busy());
        f.playback->pause();
        DiscoverQueueControllerTestAccess::complete(*provider, {track("b").toCatalog()});
        QCOMPARE(f.playback->trackId(), QString("a"));
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        f.playback->previous();
        QCOMPARE(f.playback->trackId(), QString("a")); // A transient source never wraps backward.
    }
    void discoverRefreshAndReentryFollowTheActualQueueOnlyAfterPlay()
    {
        Fixture f;
        AccountService account(f.api);
        DiscoveryService service(f.api, *f.playback, account);
        const auto domain = [](const QString &id) {
            auto row = track(id).toCatalog();
            row["artists"] = QJsonArray{QJsonObject{{"name", "Artist"}, {"id", "42"}}};
            row["album_title"] = "Album";
            row["cover_url"] = "data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg'/>";
            return row;
        };
        DiscoveryServiceTestAccess::seed(service, {domain("a"), domain("b"), domain("c")});
        f.playback->preferences()->setQueueMode("single");
        service.playDiscover("b");
        QCOMPARE(f.playback->queue()->rowCount(), 3);
        QCOMPARE(service.discoverFlow()->trackProjection("b")->artist, QString("Artist"));
        QCOMPARE(service.discoverFlow()->trackProjection("b")->album, QString("Album"));
        QVERIFY(!service.discoverFlow()->trackProjection("b")->cover.isEmpty());
        const auto oldRequest = DiscoveryServiceTestAccess::request(service);
        service.loadDiscoverFlow(false);
        DiscoveryServiceTestAccess::seed(service, {domain("k"), domain("l"), domain("m")});
        f.playback->playIndex(2);
        QCOMPARE(f.playback->trackId(), QString("c"));
        QCOMPARE(service.discoverFlow()->sourceItem(0)["resourceId"].toString(), QString("k"));
        service.playDiscover("k");
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"k", "l", "m"}));
        DiscoveryServiceTestAccess::complete(service, {domain("stale")}, oldRequest);
        QCOMPARE(ids(*f.playback->queue()), (QStringList{"k", "l", "m"}));
        const auto pending = DiscoveryServiceTestAccess::request(service);
        QVERIFY(pending);
        service.setPage("home", "home", true);
        QCOMPARE(DiscoveryServiceTestAccess::request(service), pending);
        DiscoveryServiceTestAccess::complete(service, {domain("n"), domain("o"), domain("p")});
        QCOMPARE(service.discoverFlow()->count(), 6);
        service.setPage("discover-flow", "reentered", false);
        QTRY_COMPARE(service.discoverFlow()->count(), 6);
        QCOMPARE(f.playback->trackId(), QString("k"));
    }
    void retentionRecencyAndTransientHydrationMatchTheSource()
    {
        PlaybackQueueCatalog catalog(nullptr);
        for (const auto &key : {"a", "b", "c", "d"})
            catalog.activate(key, key, {track(key)}, 0);
        QCOMPARE(catalog.snapshot().size(),
                 4); // Empty Qt default placeholder occupies no source slot.
        QCOMPARE(catalog.previewCount(), 4);
        const auto activate = [&](const QString &key) {
            for (int row = 0; row < catalog.rowCount(); ++row)
                if (catalog.data(catalog.index(row), Qt::UserRole + 1).toString() == key) {
                    catalog.setViewIndex(row);
                    catalog.activateViewed();
                    return;
                }
        };
        activate("a");
        catalog.activate("e", "e", {track("e")}, 0);
        QVERIFY(catalog.modelForKey("a"));
        QVERIFY(!catalog.modelForKey(
            "b")); // Oldest-created unprotected; usage does not change eviction order.
        activate("c");
        activate("e");
        catalog.switchPreview(1);
        QCOMPARE(catalog.viewTitle(), QString("c"));
        QTemporaryDir dir;
        PlaybackRepository repository(dir.filePath("playback.sqlite"));
        QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
        repository.save(9, catalog.snapshot(), "e", "e");
        repository.load(9, 1);
        QTRY_COMPARE(loaded.size(), 1);
        PlaybackQueueCatalog restored(nullptr);
        restored.restore(loaded.first()[2].value<PlaybackQueueStates>(), "e", "e");
        restored.switchPreview(1);
        QCOMPARE(restored.viewTitle(), QString("c"));
        catalog.activate(PersonalFmController::queueKey(), "FM", {track("fm")}, 0);
        PlaybackQueueCatalog hydrated(nullptr);
        hydrated.restore(catalog.snapshot(), PersonalFmController::queueKey(), "e", true);
        QCOMPARE(hydrated.activeKey(), QString("e"));
        QVERIFY(!hydrated.modelForKey(PersonalFmController::queueKey()));
        catalog.activate(DiscoverQueueController::queueKey(), "概念免费听", {track("discover")}, 0);
        hydrated.restore(catalog.snapshot(), DiscoverQueueController::queueKey(), "e", true);
        QVERIFY(!hydrated.modelForKey(DiscoverQueueController::queueKey()));
        QVERIFY(hydrated.activeKey() != DiscoverQueueController::queueKey());
    }
    void liveDiscoverQueue()
    {
        if (!qEnvironmentVariableIsSet("ECHO_LIVE_PERSONAL_FM"))
            QSKIP("Optional real recommendation/audio probe; identity arrives on stdin.");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        const DeviceIdentity device{identity["mid"].toString(),
                                    identity["dfid"].toString(),
                                    identity["guid"].toString(),
                                    identity["mac"].toString(),
                                    identity["device_name"].toString(),
                                    "-",
                                    "-"};
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("prefs.ini"));
        settings.setValue("playback/volume", 0);
        settings.setValue("playback/transitionMode", "none");
        ApiClient api(device);
        NetworkPreferences network(settings, api);
        QVERIFY(network.transportAvailable());
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                               identity["token"].toString(), identity["t1"].toString()));
        PlaybackService playback(api, settings, nullptr, {}, &network);
        playback.setPlayMode(PlaybackService::SingleLoop);
        QSignalSpy replies(&api, &ApiClient::succeeded);
        const auto request = api.discoverRecommendations(4);
        QVERIFY(request);
        const auto response = [&] {
            for (const auto &row : replies)
                if (row[0].toULongLong() == request)
                    return row[1].toByteArray();
            return QByteArray{};
        };
        QTRY_VERIFY_WITH_TIMEOUT(!response().isEmpty(), 30000);
        PlaybackTracks list;
        for (const auto &row :
             DiscoverQueueController::songs(QJsonDocument::fromJson(response()).object())) {
            auto entry = PlaybackTrack::fromDomain(row.toObject());
            if (entry.playable())
                list.append(std::move(entry));
        }
        QVERIFY(list.size() >= 3);
        QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
        playback.playTracks(list, 0, "概念免费听", DiscoverQueueController::queueKey());
        QTRY_VERIFY_WITH_TIMEOUT(
            playback.playing() && !playback.loading() && playback.positionMs() > 500, 30000);
        playback.next();
        QCOMPARE(playback.trackId(), list[1].id);
        playback.next();
        QCOMPARE(playback.trackId(),
                 list[2].id); // Every click advances before asynchronous resolution.
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.queue()->rowCount() > list.size(), 30000);
        const auto tailIndex = playback.queue()->rowCount() - 1;
        playback.playIndex(tailIndex);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 30000);
        const auto tail = playback.trackId();
        QVERIFY(playback.durationMs() > 2000);
        playback.seek(playback.durationMs() - 1200);
        QTRY_VERIFY_WITH_TIMEOUT(
            playback.playing() && !playback.loading() && playback.trackId() != tail, 30000);
        QVERIFY(playback.queue()->currentIndex() > tailIndex);
        QCOMPARE(playback.playMode(), PlaybackService::SingleLoop);
        playback.stop();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
};
QTEST_MAIN(QueueSemanticsTest)
#include "QueueSemanticsTest.moc"
