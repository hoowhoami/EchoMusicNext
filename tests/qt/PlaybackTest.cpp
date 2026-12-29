#include "PlaybackQueueCatalog.h"
#include "PlaybackRepository.h"
#include "PlaybackDuration.h"
#include "SongMetadataService.h"
#include "SessionDatabase.h"
#include "AudioEngine.h"
#include "PlaybackService.h"
#include "PlaybackOutputController.h"
#include "PlaybackSourcePlan.h"
#include "AudioEffectCatalogCache.h"
#include "SongCommands.h"
#include "SongShareText.h"
#include "ShareTarget.h"
#include <QClipboard>
#include <QSignalBlocker>
#include <QGuiApplication>
#include <QApplication>
#include <QFileDialog>
#include <QJsonDocument>
#include <iostream>
#include "LyricModel.h"
#include "LyricExtensions.h"
#include "LyricTextController.h"
#include "SleepTimer.h"
#include <QAbstractItemModelTester>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QJsonArray>
#include <QDataStream>
#include <QFile>
#include <QImage>
#include <QSqlQuery>
#include <QTcpServer>
#include <QtTest>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QTimer>
using namespace EchoMusic;
namespace EchoMusic
{
class MembershipServiceTestAccess
{
public:
    static quint64 begin(MembershipService &service, ApiClient &api)
    {
        service.m_revision = api.sessionRevision();
        return service.m_request = api.capabilities(); // No-network domain/lifecycle seam.
    }
    static void finish(MembershipService &service, quint64 id, const QJsonObject &domain)
    {
        service.succeed(id, QJsonDocument(domain).toJson(QJsonDocument::Compact));
    }
};
class TrackTransitionControllerTestAccess
{
public:
    static QString formatNotice(const QJsonObject &event)
    {
        return TrackTransitionController::formatNotice(event);
    }
    static void seedResolved(TrackTransitionController &transition)
    {
        transition.m_resolved = {{"urls", QJsonArray{"domain-only-prepared-source"}}};
        transition.m_prepared = true;
    }
    static qint64 incomingSequence(const TrackTransitionController &transition)
    {
        return qint64(transition.m_sequence);
    }
    static bool prepared(TrackTransitionController &transition)
    {
        return transition.m_prepared;
    }
    static quint64 revision(TrackTransitionController &transition)
    {
        return transition.m_revision;
    }
};
class AudioEffectCatalogTestAccess
{
public:
    static bool ready(AudioEffectCatalog &catalog)
    {
        catalog.m_cache->load();
        return catalog.m_cacheReady;
    }
    static void finish(AudioEffectCatalog &catalog, ApiClient &api, const QJsonObject &domain)
    {
        catalog.cancel();
        catalog.m_revision = api.sessionRevision();
        catalog.m_request = api.capabilities();
        catalog.succeeded(catalog.m_request, QJsonDocument(domain).toJson());
    }
};
class PlaybackClimaxModelTestAccess
{
public:
    static quint64 pending(const PlaybackClimaxModel &model)
    {
        return model.m_request;
    }
    static quint64 begin(PlaybackClimaxModel &model, ApiClient &api, qint64 duration)
    {
        model.clear();
        model.m_duration = duration;
        model.m_revision = api.sessionRevision();
        return model.m_request = api.capabilities(); // No-network lifecycle seam.
    }
    static void finish(PlaybackClimaxModel &model, quint64 id, const QJsonArray &domain)
    {
        model.succeed(id, QJsonDocument(domain).toJson(QJsonDocument::Compact));
    }
};
class PlaybackServiceTestAccess
{
public:
    static bool hydrated(const PlaybackService &p)
    {
        return p.hasTrack() && p.m_track.payloadLoaded;
    }
    static bool hasAudioSource(const PlaybackService &p)
    {
        return p.m_loaded || p.m_loading || !p.m_urls.isEmpty();
    }
    static PlaybackRepository *repository(PlaybackService &p)
    {
        return p.m_repository.get();
    }
    static qint64 pendingSeek(const PlaybackService &p)
    {
        return p.m_seekCheckpoint;
    }
    static void savePosition(PlaybackService &p)
    {
        p.savePosition();
    }
    static bool ready(const PlaybackService &p)
    {
        return p.m_ready && !p.m_queueRestorePending;
    }
    static void holdNativeEvents(PlaybackService &p)
    {
        QObject::disconnect(&p.m_engine, &AudioEngine::eventReceived, &p,
                            &PlaybackService::onEvent);
    }
    static AudioEngine &engine(PlaybackService &p)
    {
        return p.m_engine;
    }
    static bool loaded(const PlaybackService &p)
    {
        return p.m_loaded;
    }
    static bool pauseFadePending(const PlaybackService &p)
    {
        return p.m_pauseFadePending;
    }
    static bool nativePlaying(const PlaybackService &p)
    {
        return p.m_playing;
    }
    static int publishedMediaPlaying(const PlaybackService &p)
    {
        const auto published = p.m_outputController->m_publishedPlaying;
        return published ? int(*published) : -1;
    }
    static quint64 audioSequence(const PlaybackService &p)
    {
        return p.m_audioSequence;
    }
    static void outputFormatChanged(PlaybackService &p, quint64 sequence)
    {
        p.consumeOutputEvent({{"event", "output-format-changed"}, {"track_seq", qint64(sequence)}});
    }
    static void nativeSequence(PlaybackService &p, quint64 sequence)
    {
        p.m_audioSequence = sequence;
    }
    static void acknowledge(PlaybackService &p, bool playing, quint64 sequence = 0)
    {
        p.consumeOutputEvent({{"event", "state-change"},
                              {"track_seq", qint64(sequence ? sequence : p.m_audioSequence)},
                              {"state", QJsonObject{{"playing", playing}, {"paused", !playing}}}});
    }
    static void loaded(PlaybackService &p)
    {
        p.consumeOutputEvent({{"event", "file-loaded"},
                              {"seq", qint64(p.m_audioSequence)},
                              {"track_seq", qint64(p.m_audioSequence)}});
    }
    static void prepareHistoryStart(PlaybackService &p, const PlaybackTrack &track,
                                    const QString &kind, bool autoplay)
    {
        p.finishHistory();
        p.m_track = track;
        p.m_sourceKind = kind;
        p.m_loaded = p.m_playing = false;
        p.m_loading = true;
        p.m_startPending = false;
        p.m_autoplay = autoplay;
        p.m_audioSequence += 2;
    }
    static void failSource(PlaybackService &p)
    {
        emit p.m_source.failed(QStringLiteral("fixture source failure"));
    }
    static bool mediaTick(PlaybackService &p)
    {
        return QMetaObject::invokeMethod(&p.m_mediaTimer, "timeout", Qt::DirectConnection);
    }
    static void refreshMedia(PlaybackService &p)
    {
        p.publishMedia();
    }
    static ListeningReporter &listening(PlaybackService &p)
    {
        return p.m_listening;
    }
    static void resolvedQuality(PlaybackService &playback, const QString &quality)
    {
        playback.m_resolvedQuality = quality;
        emit playback.changed();
    }
    static void advanceListening(PlaybackService &playback, const QString &sourceKind, double time)
    {
        PlaybackTrack track;
        track.id = QStringLiteral("1");
        track.hash = QString(32, 'a');
        track.songId = 1;
        track.durationMs = 60000;
        playback.m_track = track;
        playback.m_sourceKind = sourceKind;
        playback.m_ready = true;
        playback.m_loaded = true;
        playback.m_loading = false;
        playback.m_playing = true;
        playback.m_error.clear();
        playback.consumeOutputEvent({{"event", "time-update"}, {"time", time}});
    }
    static void offerBackupUrl(PlaybackService &playback, const QString &url)
    {
        playback.m_urls = {url};
        playback.m_urlIndex = 0;
        playback.m_loaded = true;
        playback.m_seamless = false;
    }
    static void outputEvent(PlaybackService &playback, const QJsonObject &event)
    {
        playback.consumeOutputEvent(event);
    }
};
class PlaybackAudioControlsTestAccess
{
public:
    static void pendingOutput(PlaybackAudioControls &controls, quint64 revision)
    {
        controls.m_outputRevision = revision;
        controls.m_outputPending = true;
    }
};
class LyricSourceControllerTestAccess
{
public:
    static quint64 search(LyricSourceController &sources, ApiClient &api,
                          const PlaybackTrack &track)
    {
        sources.clear();
        if (sources.m_cacheTrack != track.key()) {
            sources.m_cache.clear();
            sources.m_cacheTrack = track.key();
        }
        sources.m_track = track;
        sources.m_revision = api.sessionRevision();
        sources.m_search = api.capabilities();
        sources.m_activatePending = true;
        return sources.m_search;
    }
    static void succeed(LyricSourceController &sources, quint64 id, const QByteArray &bytes)
    {
        const auto object = QJsonDocument::fromJson(bytes).object();
        if (id == sources.m_download && object.contains("lines")) {
            sources.m_download = 0;
            sources.acceptParsed(object);
        } else
            sources.succeeded(id, bytes);
    }
    static void rememberOffer(LyricSourceController &sources, const QString &key)
    {
        sources.m_manualId = key;
        sources.m_currentId.clear();
        sources.m_activatePending = false;
    }
    static void seedCandidates(LyricSourceController &sources)
    {
        if (sources.m_search)
            sources.m_api.cancel(sources.m_search);
        sources.m_search = 0;
        sources.m_catalogReady = true;
        sources.beginResetModel();
        sources.m_candidates = {
            {"a", "", "First", "Artist", "官方推荐歌词", "中文", 4000, 60, true, true},
            {"b", "", "Second", "Artist", "ugc", "中文", 4000, 40, true, true}};
        sources.m_selected = 0;
        sources.endResetModel();
    }
    static quint64 searchRequest(const LyricSourceController &s)
    {
        return s.m_search;
    }
    static quint64 defaultRequest(const LyricSourceController &s)
    {
        return s.m_defaultSearch;
    }
    static quint64 downloadRequest(const LyricSourceController &s)
    {
        return s.m_download;
    }
    static void fail(LyricSourceController &s, quint64 id)
    {
        s.failed(id, 0, R"({"message":"test failure"})");
    }
    static void seedPreview(LyricSourceController &sources, quint64 request, const QString &id)
    {
        sources.m_download = request;
        sources.m_downloadId = id;
        sources.m_error.clear();
    }
};
class ListeningReporterTestAccess
{
public:
    static QSet<quint64> uploads(const ListeningReporter &r)
    {
        return r.m_historyRequests;
    }
    static bool historyCommitted(const ListeningReporter &r)
    {
        return r.m_historyCommitted;
    }
    static void tick(ListeningReporter &r, qint64 now, qint64 position, double speed = 1,
                     bool advancing = true, const QString &track = "catalog/1", quint64 song = 1,
                     bool eligible = true)
    {
        r.tickAt(track, song, eligible, advancing, position, speed, now);
    }
    static qint64 duration(const ListeningReporter &r)
    {
        return r.m_duration;
    }
    static qint64 pending(const ListeningReporter &r)
    {
        return r.m_pendingMs;
    }
    static int queued(const ListeningReporter &r)
    {
        return r.m_events.size();
    }
    static quint64 eventRequest(const ListeningReporter &r)
    {
        return r.m_eventRequest;
    }
    static quint64 gradeRequest(const ListeningReporter &r)
    {
        return r.m_gradeRequest;
    }
    static quint64 ledger(const ListeningReporter &r)
    {
        return r.m_ledger;
    }
    static QVariantMap tail(const ListeningReporter &r)
    {
        if (r.m_events.isEmpty())
            return {};
        const auto &e = r.m_events.last();
        return {{"song", qulonglong(e.song)},
                {"duration", e.duration},
                {"completed", e.completed},
                {"end", e.kind == ApiClient::ListeningEvent::End}};
    }
    static void finish(ListeningReporter &r, quint64 id, const QJsonObject &value)
    {
        r.m_api.cancel(id);
        r.succeed(id, QJsonDocument(value).toJson());
    }
    static void fail(ListeningReporter &r, quint64 id, const char *kind)
    {
        r.m_api.cancel(id);
        r.fail(id, QJsonDocument(QJsonObject{{"kind", kind}}).toJson());
    }
    static void expireShutdown(ListeningReporter &r)
    {
        r.reset();
    }
};
class ApiClientTestAccess
{
public:
    static bool replayable(const ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).automaticVerification;
    }
    static QJsonObject query(const ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).request.value("query").toObject();
    }
};
} // namespace EchoMusic
class PlaybackTest : public QObject
{
    Q_OBJECT
    static PlaybackTrack track(int i)
    {
        PlaybackTrack t;
        t.id = QString::number(i);
        t.localPath = QStringLiteral("/music/%1.wav").arg(i);
        t.title = QStringLiteral("曲目 %1").arg(i);
        t.durationMs = 4000;
        return t;
    }
    static void writeTone(const QString &path, int seconds, int hz, int amplitude)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);
        const quint32 bytes = 48000 * seconds * 2 * 2;
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + bytes);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
               << quint16(4) << quint16(16);
        stream.writeRawData("data", 4);
        stream << bytes;
        for (int i = 0; i < 48000 * seconds; ++i) {
            const auto sample =
                qint16(std::sin(double(i) * 2. * 3.141592653589793 * hz / 48000) * amplitude);
            stream << sample << sample;
        }
        file.close();
    }
    static void completeLyricPreview(LyricSourceController &sources, ApiClient &api,
                                     const QByteArray &lyrics)
    {
        if (const auto request = LyricSourceControllerTestAccess::downloadRequest(sources)) {
            api.cancel(request);
            LyricSourceControllerTestAccess::succeed(sources, request, lyrics);
        }
        QVERIFY(sources.preview()->rowCount() > 0);
    }
    static bool has(const QSignalSpy &spy, const QString &kind, quint64 sequence = 0)
    {
        for (const auto &entry : spy) {
            const auto event = entry[0].toJsonObject();
            if (event.value("event").toString() == kind &&
                (!sequence || quint64(event.value("seq").toDouble()) == sequence))
                return true;
        }
        return false;
    }
    static double position(const QSignalSpy &spy)
    {
        for (auto it = spy.crbegin(); it != spy.crend(); ++it) {
            const auto event = (*it)[0].toJsonObject();
            if (event.value("event").toString() == "time-update")
                return event.value("time").toDouble();
        }
        return -1;
    }
private slots:
    void multiSourceTransportAndClock()
    {
        QTemporaryDir dir;
        QStringList sources;
        for (int seconds : {3, 1, 5}) {
            QFile file(dir.filePath(QString("lane%1.wav").arg(seconds)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QDataStream stream(&file);
            stream.setByteOrder(QDataStream::LittleEndian);
            const quint32 bytes = 48000 * seconds * 4;
            stream.writeRawData("RIFF", 4);
            stream << quint32(36 + bytes);
            stream.writeRawData("WAVEfmt ", 8);
            stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
                   << quint16(4) << quint16(16);
            stream.writeRawData("data", 4);
            stream << bytes;
            file.write(QByteArray(bytes, '\0'));
            sources.append(file.fileName());
        }
        EchoMusic::SettingsStore settings(dir.filePath("preferences.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService player(api, settings, nullptr, dir.filePath("playback.sqlite"));
        QSignalSpy closed(&player, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(player), 15000);
        auto primary = track(42);
        primary.localPath = sources.first();
        QVERIFY(!player.loadLanes(primary, {sources.first()}));
        QVERIFY(!player.setStemBalance(0.));
        QVERIFY(player.loadStems(primary, sources[0], sources[1], sources[2], 0., false));
        QCOMPARE(player.laneVolume(0), 100.);
        QCOMPARE(player.laneVolume(1), 0.);
        QCOMPARE(player.laneVolume(2), 0.);
        QVERIFY(player.setStemBalance(-0.375));
        QCOMPARE(player.laneVolume(0), 62.5);
        QCOMPARE(player.laneVolume(1), 37.5);
        QVERIFY(player.setStemBalance(0.));
        QTRY_VERIFY_WITH_TIMEOUT(!player.loading() && player.laneState(2).has_value(), 10000);
        QCOMPARE(player.durationMs(), 3000);
        QCOMPARE(player.clock().value("durationMs").toInt(), 3000);
        QVERIFY(player.laneState(1)->paused);
        QVERIFY(player.setLaneVolume(2, 150));
        QCOMPARE(player.laneVolume(2), 150.);
        QCOMPARE(player.laneVolume(0), 100.);
        QVERIFY(!player.setLaneVolume(3, 50));
        QVERIFY(player.replaceLane(1, sources.last()));
        QTRY_COMPARE(player.laneState(1)->durationSeconds, 5.);
        QCOMPARE(player.positionMs(), 0);
        player.seek(1500);
        QTRY_VERIFY_WITH_TIMEOUT(player.positionMs() >= 1490, 5000);
        player.play();
        QTRY_VERIFY_WITH_TIMEOUT(player.playing() && player.positionMs() > 1550, 8000);
        QVERIFY(player.setStemBalance(1.));
        QCOMPARE(player.laneVolume(2), 100.);
        QCOMPARE(player.laneVolume(0), 0.);
        QVERIFY(!player.setStemBalance(1.1));
        QVERIFY(player.setLaneVolume(2, 150));
        QVERIFY(player.setLaneVolume(1, 0));
        QCOMPARE(player.laneVolume(1), 0.);
        player.pause();
        QTRY_VERIFY(player.laneState(0)->paused);
        QVERIFY(player.replaceLane(0, sources.last()));
        QTRY_COMPARE(player.durationMs(), 5000);
        QCOMPARE(player.laneVolume(2), 150.);
        player.setPlayMode(PlaybackService::SingleLoop);
        player.setSpeed(1.5);
        QVERIFY(player.abLoop()->configure(1000, 2200, true));
        QSignalSpy seeks(&player, &PlaybackService::seekCompleted);
        player.play();
        QVERIFY(player.setStemBalance(-0.5));
        QTRY_VERIFY_WITH_TIMEOUT(seeks.size() >= 3, 8000);
        QCOMPARE(player.laneVolume(1), 50.);
        QCOMPARE(player.speed(), 1.5);
        QCOMPARE(player.playMode(), PlaybackService::SingleLoop);
        QVERIFY(player.abLoop()->enabled());
        player.stop();
        QVERIFY(!player.abLoop()->enabled());
        QVERIFY(!player.multiSource());
        QVERIFY(!player.laneState(0));
        player.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void durationIncludesHours()
    {
        QCOMPARE(playbackDuration(59), QString("0:59"));
        QCOMPARE(playbackDuration(3599), QString("59:59"));
        QCOMPARE(playbackDuration(3600), QString("1:00:00"));
        QCOMPARE(playbackDuration(3671), QString("1:01:11"));
        QCOMPARE(playbackDuration(90000), QString("25:00:00"));
    }
    void scopedResumeStorage()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackPreferences prefs(settings);
        PlaybackRepository repo(dir.filePath("resume.sqlite"));
        PlaybackResume resume(prefs);
        QSignalSpy failures(&repo, &PlaybackRepository::failed);
        QSignalSpy loaded(&repo, &PlaybackRepository::resumeLoaded);
        resume.attach(&repo, 42);
        PlaybackTrack song;
        song.id = "track";
        song.albumId = 17;
        song.durationMs = 90000;
        song.title = "Chapter";
        const QString album = "queue:album:17", other = "queue:playlist:8",
                      audio = "queue:audiobook:17";
        resume.checkpoint(album, "Album", song, 10000, 90000);
        QCOMPARE(resume.count(), 0);
        prefs.setRememberProgress(true);
        QTRY_COMPARE(loaded.size(), 1);
        resume.checkpoint(album, "Album", song, 10000, 29000);
        QCOMPARE(resume.count(), 0);
        resume.checkpoint(album, "Album", song, 10000, 90000);
        resume.checkpoint(other, "List", song, 45000, 90000);
        QCOMPARE(resume.count(), 1);
        QCOMPARE(resume.start(album, song), 7000);
        QCOMPARE(resume.start(other, song), 42000);
        QCOMPARE(resume.start("queue:search", song), -1);
        QCOMPARE(resume.cards({}, "chapter").size(), 2);
        QCOMPARE(resume.cards({}, "Chapter 1").size(), 2);
        QVERIFY(resume.playbackCards("18", {}, "queue:playlist:12").isEmpty());
        QCOMPARE(resume.playbackCards("17", {}, "queue:search").size(), 1);
        QCOMPARE(resume.playbackCards({}, {}, other).size(), 1);
        song.catalogMetadata.insert("artist_refs", QJsonArray{QJsonObject{{"id", "4"}}});
        resume.checkpoint("queue:artist:4", "Artist", song, 5000, 90000);
        const QVariantList artists{QVariantMap{{"id", "4"}}, QVariantMap{{"id", "4"}}};
        const auto hits = resume.playbackCards("17", artists, other);
        QCOMPARE(hits.size(), 3);
        QCOMPARE(hits[0].toMap()["key"].toString(), album);
        QCOMPARE(hits[1].toMap()["key"].toString(), QString("queue:artist:4"));
        QCOMPARE(hits[2].toMap()["key"].toString(), other);
        resume.locate(album);
        QVERIFY(!resume.located(album));
        prefs.setResumeOption("autoPlay", 1);
        resume.locate(other);
        QVERIFY(resume.located(other));
        resume.switchAccount(99);
        QTRY_COMPARE(loaded.size(), 2);
        QCOMPARE(resume.count(), 0);
        QCOMPARE(resume.start(album, song), -1);
        resume.switchAccount(42);
        QTRY_COMPARE(loaded.size(), 3);
        QCOMPARE(resume.start(album, song), 7000);
        resume.checkpoint(audio, "Book", song, 89800, 90000);
        QCOMPARE(resume.count(), 0);
        QCOMPARE(resume.start(audio, song), -1);
        resume.setKind("audiobook");
        QCOMPARE(resume.count(), 1);
        resume.forget(audio);
        resume.checkpoint(audio, "Book", song, 8000, 90000);
        QCOMPARE(resume.count(), 0);
        resume.start(audio, song);
        resume.checkpoint(audio, "Book", song, 9000, 90000);
        QCOMPARE(resume.count(), 1);
        auto another = song;
        another.id = "other-chapter";
        resume.complete(audio, another);
        QCOMPARE(resume.count(), 1);
        resume.complete(audio, song);
        QCOMPARE(resume.count(), 0);
        resume.switchAccount(42);
        QTRY_COMPARE(loaded.size(), 4);
        QCOMPARE(resume.start(audio, song), -1);
        QCOMPARE(resume.start(other, song), 42000);
        prefs.setRememberProgress(false);
        QCOMPARE(resume.count(), 0);
        QVERIFY(failures.isEmpty());
    }
    void ordinaryResumeUsesOneSlotPerAccount()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackPreferences prefs(settings);
        prefs.setRememberProgress(true);
        PlaybackRepository repo(dir.filePath("resume.sqlite"));
        QSignalSpy loaded(&repo, &PlaybackRepository::resumeLoaded);
        QSignalSpy failures(&repo, &PlaybackRepository::failed);
        auto a = track(1), b = track(2);
        a.durationMs = b.durationMs = 180000;
        a.albumId = 1;
        const QString search = "queue:search", album = "queue:album:1";
        const auto legacy = "single:" + a.stableKey();
        repo.updateResume(42, legacy,
                          {{"key", legacy},
                           {"kind", "single"},
                           {"track", a.id},
                           {"position", 167000},
                           {"duration", 180000}});
        PlaybackResume resume(prefs);
        resume.attach(&repo, 42);
        QTRY_COMPARE(loaded.count(), 1);
        QVERIFY(loaded.last()[2].toJsonArray().isEmpty());
        QCOMPARE(resume.start(search, a), -1);
        resume.checkpoint(album, "Album", a, 30000, 180000);
        resume.checkpoint(search, {}, a, 167004, 180000);
        QCOMPARE(resume.start(search, a), 164000);
        resume.checkpoint(search, {}, b, 10000, 180000);
        QCOMPARE(resume.start(search, a), -1);
        QCOMPARE(resume.start(search, b), 7000);
        QCOMPARE(resume.start(album, a), 27000);
        resume.switchAccount(43);
        QTRY_COMPARE(loaded.count(), 2);
        QCOMPARE(resume.start(search, b), -1);
        resume.switchAccount(42);
        QTRY_COMPARE(loaded.count(), 3);
        QCOMPARE(loaded.last()[2].toJsonArray().size(), 2);
        QCOMPARE(resume.start(search, a), -1);
        QCOMPARE(resume.start(search, b), 7000);
        resume.checkpoint(album, "Album", a, 400, 180000);
        QCOMPARE(resume.start(search, b), -1);
        QCOMPARE(resume.start(album, a), 27000);
        resume.checkpoint(search, {}, a, 12000, 180000);
        resume.checkpoint(album, "Album", b, 12000, 180000);
        QCOMPARE(resume.start(search, b), 9000); // b does not belong to album 1.
        QCOMPARE(resume.start(album, a), 27000);
        resume.checkpoint(search, {}, a, 3000, 29000);
        resume.switchAccount(42);
        QTRY_COMPARE(loaded.count(), 4);
        QCOMPARE(loaded.last()[2].toJsonArray().size(), 1);
        QCOMPARE(resume.start(search, a), -1);
        QCOMPARE(resume.start(album, a), 27000);
        QVERIFY(failures.isEmpty());
    }
    void abLoopClockHorizonAndEnd()
    {
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService p(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(p), 15000);
        A::holdNativeEvents(p);
        auto song = track(1);
        song.durationMs = 60000;
        p.playTracks({song}, 0, "AB", "queue:ab");
        A::loaded(p);
        A::acknowledge(p, true);
        auto *loop = p.abLoop();
        auto *deadline = loop->findChild<QTimer *>();
        QVERIFY(deadline && loop->available());
        p.seek(60000);
        loop->mark(false);
        QCOMPARE(loop->startMs(), 59999);
        A::outputEvent(p, {{"event", "seeked"}, {"time", 60.}});
        loop->mark(true);
        QCOMPARE(loop->endMs(), 60000);
        loop->mark(false);
        QCOMPARE(loop->startMs(), 59999);
        p.setSpeed(2.);
        QVERIFY(loop->configure(50000, 60000, true));
        A::outputEvent(p, {{"event", "seeked"}, {"time", 50.}});
        // One millisecond beyond the maximum projection. Even a late
        // reschedule must wait for a new clock anchor instead of polling.
        A::outputEvent(p, {{"event", "time-update"}, {"time", 57.999}});
        QTest::qWait(20);
        loop->schedule();
        QVERIFY(!deadline->isActive());
        A::outputEvent(p, {{"event", "time-update"}, {"time", 58.}});
        QVERIFY(deadline->isActive());
        A::acknowledge(p, false);
        QVERIFY(!deadline->isActive());
        A::acknowledge(p, true);
        A::outputEvent(p, {{"event", "time-update"}, {"time", 59.}});
        QVERIFY(deadline->isActive());
        QSignalSpy ended(&p, &PlaybackService::playbackEnded);
        A::outputEvent(p, {{"event", "playback-end"}, {"reason", "eof"}});
        QVERIFY(!deadline->isActive());
        QCOMPARE(A::pendingSeek(p), 50000);
        QVERIFY(ended.isEmpty());
        const auto generation = p.clock().value("generation");
        A::outputEvent(p, {{"event", "playback-end"}, {"reason", "eof"}});
        QCOMPARE(p.clock().value("generation"), generation);
        A::outputEvent(p, {{"event", "seeked"}, {"time", 50.}});
        A::outputEvent(p, {{"event", "time-update"}, {"time", 59.9}});
        QTRY_COMPARE_WITH_TIMEOUT(A::pendingSeek(p), 50000, 1000);
        QVERIFY(!deadline->isActive());
        QSignalSpy closed(&p, &PlaybackService::closed);
        p.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void abLoopOwnsAutomaticBoundary_data()
    {
        QTest::addColumn<QString>("mode");
        for (const auto *mode : {"none", "gapless", "fade", "automix-basic", "automix-pro"})
            QTest::newRow(mode) << QString(mode);
    }
    void abLoopOwnsAutomaticBoundary()
    {
        QFETCH(QString, mode);
        using A = PlaybackServiceTestAccess;
        using T = TrackTransitionControllerTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService p(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(p), 15000);
        A::holdNativeEvents(p);
        auto &transition = *p.transition();
        transition.setMode(mode);
        PlaybackTracks tracks;
        for (int i = 1; i <= 2; ++i) {
            auto t = track(i);
            t.localPath.clear();
            t.songId = quint64(i);
            t.hash = QString(32, QChar('a' + i));
            t.durationMs = 60000;
            tracks.append(t);
        }
        p.playTracks(tracks, 0, "AB", "queue:ab");
        A::loaded(p);
        A::acknowledge(p, true);
        A::outputEvent(p, {{"event", "time-update"}, {"time", 52.}});
        transition.tick();
        const auto seq = T::incomingSequence(transition);
        QVERIFY(seq > 0);
        const auto rev = T::revision(transition);
        T::seedResolved(transition);
        auto *loop = p.abLoop();
        QVERIFY(loop->configure(51000, 60000, true));
        QVERIFY(!T::prepared(transition));
        QVERIFY(T::revision(transition) > rev);
        A::outputEvent(p, {{"event", "seeked"}, {"time", 51.}});
        transition.tick();
        QCOMPARE(T::incomingSequence(transition), 0);
        QVERIFY(!transition.commit(true));
        QCOMPARE(transition.mode(), mode);
        // Removing the override immediately permits normal preparation again.
        QVERIFY(loop->configure(51000, 60000, false));
        transition.tick();
        QVERIFY(T::incomingSequence(transition) > seq);
        QVERIFY(loop->configure(51000, 60000, true));
        QSignalSpy ended(&p, &PlaybackService::playbackEnded);
        QSignalSpy notices(&transition, &TrackTransitionController::notice);
        A::outputEvent(p, {{"event", "file-loaded"}, {"seq", seq}, {"time", 3.6}});
        QCOMPARE(p.currentTrack().id, tracks[0].id);
        QCOMPARE(p.queue()->currentIndex(), 0);
        QCOMPARE(p.positionMs(), 51000);
        QVERIFY(loop->enabled());
        QCOMPARE(notices.size(), 0);
        QCOMPARE(ended.size(), 0);
        QCOMPARE(transition.mode(), mode);
        QSignalSpy closed(&p, &PlaybackService::closed);
        p.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void replayAfterQueueChange_data()
    {
        QTest::addColumn<QString>("boundary");
        QTest::addColumn<bool>("remember");
        QTest::addColumn<qint64>("expected");
        QTest::newRow("automatic-overlap") << QString("overlap") << true << qint64(0);
        QTest::newRow("natural-end") << QString("eof") << true << qint64(0);
        QTest::newRow("return-before-load") << QString("unloaded") << true << qint64(164000);
        QTest::newRow("manual-interruption") << QString("manual") << true << qint64(0);
        QTest::newRow("next-previous") << QString("skip") << true << qint64(0);
        QTest::newRow("memory-disabled") << QString("manual") << false << qint64(0);
    }
    void replayAfterQueueChange()
    {
        QFETCH(QString, boundary);
        QFETCH(bool, remember);
        QFETCH(qint64, expected);
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        playback.preferences()->setRememberProgress(remember);
        playback.transition()->setMode("fade");
        PlaybackTracks tracks;
        for (int i = 1; i <= 2; ++i) {
            auto t = track(i);
            t.localPath.clear();
            t.songId = quint64(i);
            t.hash = QString(32, QChar('a' + i));
            t.durationMs = 178916;
            tracks.append(t);
        }
        playback.playTracks(tracks, 0, "Queue", "queue:search");
        A::loaded(playback);
        A::acknowledge(playback, true);
        // The periodic save predates the audible boundary.
        A::outputEvent(playback, {{"event", "time-update"}, {"time", 160.0}});
        A::savePosition(playback);
        A::outputEvent(playback, {{"event", "time-update"}, {"time", 167.004}});
        QCOMPARE(playback.positionMs(), 167004);
        if (boundary == "overlap") {
            playback.transition()->tick();
            const auto seq =
                TrackTransitionControllerTestAccess::incomingSequence(*playback.transition());
            QVERIFY(seq > 0);
            A::outputEvent(playback,
                           {{"event", "duration-change"}, {"track_seq", seq}, {"duration", 202.5}});
            QCOMPARE(playback.durationMs(), 178916);
            A::outputEvent(playback, {{"event", "file-loaded"}, {"seq", seq}, {"time", 3.6}});
            QCOMPARE(playback.durationMs(), 202500);
            QCOMPARE(playback.positionMs(), 3600);
        } else if (boundary == "eof") {
            A::acknowledge(playback, false);
            A::outputEvent(playback, {{"event", "playback-end"}, {"reason", "eof"}});
        } else {
            if (boundary == "skip")
                playback.next();
            else
                playback.playViewedIndex(1);
            QCOMPARE(playback.positionMs(), 0);
            if (boundary != "unloaded") {
                A::loaded(playback);
                A::acknowledge(playback, true);
                A::outputEvent(playback, {{"event", "time-update"}, {"time", 10.0}});
                QVERIFY(A::mediaTick(playback));
            }
        }
        QCOMPARE(playback.currentTrack().id, tracks[1].id);
        if (boundary == "skip")
            playback.previous();
        else
            playback.playViewedIndex(0);
        QCOMPARE(playback.currentTrack().id, tracks[0].id);
        QCOMPARE(playback.positionMs(), expected);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void startupProgressAndUnloadedSeek_data()
    {
        QTest::addColumn<bool>("remember");
        QTest::addColumn<bool>("autoplay");
        QTest::addColumn<bool>("manualSeek");
        QTest::addColumn<qint64>("savedPosition");
        QTest::addColumn<bool>("stopBeforePlay");
        QTest::newRow("default-paused") << false << false << false << qint64(12300) << false;
        QTest::newRow("remember-paused") << true << false << false << qint64(12300) << false;
        QTest::newRow("manual-default") << false << false << true << qint64(12300) << false;
        QTest::newRow("manual-overrides-remembered")
            << true << false << true << qint64(12300) << false;
        QTest::newRow("autoplay-from-start") << false << true << false << qint64(12300) << false;
        QTest::newRow("autoplay-remembered") << true << true << false << qint64(12300) << false;
        QTest::newRow("first-three-seconds") << true << false << false << qint64(3200) << false;
        QTest::newRow("last-second") << true << false << false << qint64(29200) << false;
        QTest::newRow("completed-song") << true << false << false << qint64(30000) << false;
        QTest::newRow("out-of-range") << true << false << false << qint64(50000) << false;
        QTest::newRow("stop-retires-position") << true << false << true << qint64(12300) << true;
    }
    void startupProgressAndUnloadedSeek()
    {
        QFETCH(bool, remember);
        QFETCH(bool, autoplay);
        QFETCH(bool, manualSeek);
        QFETCH(qint64, savedPosition);
        QFETCH(bool, stopBeforePlay);
        QTemporaryDir dir;
        const auto path = dir.filePath("silence.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);
        constexpr quint32 bytes = 48000 * 30 * 4;
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + bytes);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
               << quint16(4) << quint16(16);
        stream.writeRawData("data", 4);
        stream << bytes;
        stream.writeRawData(QByteArray(bytes, 0).constData(), int(bytes));
        file.close();
        auto song = track(1);
        song.localPath = path;
        song.durationMs = 30000;
        const auto database = dir.filePath("queue.sqlite");
        {
            PlaybackRepository repository(database);
            QSignalSpy failed(&repository, &PlaybackRepository::failed);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.save(PlaybackRepository::SharedQueueScope,
                            {{"default", "Queue", {song}, 0, {}}}, "default", "default",
                            savedPosition);
            repository.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 5000);
            QVERIFY(failed.isEmpty());
        }
        SettingsStore settings(dir.filePath("settings.ini"));
        {
            PlaybackPreferences preferences(settings);
            QVERIFY(!preferences.rememberProgress());
            preferences.setRememberProgress(remember);
            preferences.setAutoPlayOnLaunch(autoplay);
        }
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, database);
        playback.setVolume(0);
        playback.preferences()->setAutoNext(false);
        QCOMPARE(playback.preferences()->rememberProgress(), remember);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(playback) && playback.hasTrack(),
                                 15000);
        const qint64 initial = remember && savedPosition == 12300 ? 9000 : 0;
        if (!autoplay) {
            QVERIFY(!playback.playing());
            QVERIFY(!PlaybackServiceTestAccess::loaded(std::as_const(playback)));
            QCOMPARE(playback.positionMs(), initial);
            QCOMPARE(playback.clock().value("positionMs").toLongLong(), initial);
            if (manualSeek) {
                playback.seek(6100);
                playback.seek(7300); // Latest edit wins before any decoder exists.
                QCOMPARE(playback.positionMs(), 7300);
                QCOMPARE(playback.clock().value("positionMs").toLongLong(), 7300);
                QVERIFY(playback.clock().value("displayState") != "seeking");
                QVERIFY(!playback.playing());
            }
            if (stopBeforePlay) {
                playback.stop();
                QCOMPARE(playback.positionMs(), 0);
            }
            playback.play();
        }
        const qint64 target = stopBeforePlay ? 0 : manualSeek ? 7300 : initial;
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading() &&
                                     playback.positionMs() >= target + 50,
                                 15000);
        QVERIFY2(playback.positionMs() < target + 2000, "First play lost the selected timeline");
        playback.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!PlaybackServiceTestAccess::nativePlaying(playback), 5000);
        const auto finalPosition = playback.positionMs();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        {
            PlaybackRepository repository(database);
            QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
            repository.load(PlaybackRepository::SharedQueueScope, 10);
            QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 1, 5000);
            QCOMPARE(loaded.first()[5].toLongLong(), remember ? finalPosition : 0);
        }
        api.shutdown();
    }
    void restoredSelectionKeepsCachedArtworkBeforePlay_data()
    {
        QTest::addColumn<bool>("sql");
        QTest::newRow("memory") << false;
        QTest::newRow("session-sql") << true;
    }
    void restoredSelectionKeepsCachedArtworkBeforePlay()
    {
        QFETCH(bool, sql);
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        auto song = track(1);
        song.localPath.clear();
        song.hash = QString(32, 'a');
        song.id = "cloud:" + song.hash;
        song.catalogMetadata = {{"source_kind", "cloud"},
                                {"cloud_source", QJsonObject{{"hash", song.hash}}}};
        const auto database = dir.filePath("queue.sqlite");
        {
            PlaybackRepository repository(database);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.save(0, {{"default", "Queue", {song}, 0, {}}}, "default", "default");
            repository.shutdown();
            QTRY_COMPARE(closed.count(), 1);
        }
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        SessionDatabase session(dir.filePath("session"));
        SongMetadataService metadata(api);
        if (sql)
            metadata.enableSqlIndex(session);
        metadata.enableCoverCache(dir.filePath("covers"));
        QImage image(32, 32, QImage::Format_RGB32);
        image.fill(QColor("#20b060"));
        const auto file = dir.filePath("reader.png");
        QVERIFY(image.save(file));
        metadata.publishEmbeddedCover(song.toCatalog(), file);
        const auto cached = [&] {
            return metadata.complete(song.toCatalog())["cover_url"].toString();
        };
        QTRY_VERIFY(!cached().isEmpty());
        const auto cover = cached();
        PlaybackService playback(api, settings, nullptr, database);
        playback.setStartupHeld(true);
        playback.attachMetadata(metadata);
        bool lostCover = false;
        QObject observations;
        connect(&playback, &PlaybackService::changed, &observations, [&] {
            if (A::hydrated(playback) && playback.cover().isEmpty())
                lostCover = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback) && A::hydrated(playback), 15000);
        QVERIFY(!lostCover);
        QCOMPARE(playback.cover(), cover);
        QCOMPARE(playback.currentTrack().catalogMetadata["embedded_cover_url"].toString(), cover);
        QCOMPARE(playback.currentTrack().toDomain()["cover"].toString(), QString());
        QVERIFY(!A::hasAudioSource(playback));
        QTRY_VERIFY(!playback.coverPng().isEmpty());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QSignalSpy picturesClosed(&metadata, &SongMetadataService::closed);
        metadata.shutdown();
        QTRY_COMPARE(picturesClosed.size(), 1);
        QSignalSpy sessionClosed(&session, &SessionDatabase::closed);
        session.shutdown();
        QTRY_COMPARE(sessionClosed.size(), 1);
        api.shutdown();
    }

    void restoredMetadataLoadsWithoutPlaying_data()
    {
        QTest::addColumn<bool>("releaseBeforeRestore");
        QTest::addColumn<bool>("changeSession");
        QTest::newRow("release-before-restore") << true << false;
        QTest::newRow("restore-before-release") << false << false;
        QTest::newRow("session-change-before-release") << false << true;
    }
    void restoredMetadataLoadsWithoutPlaying()
    {
        QFETCH(bool, releaseBeforeRestore);
        QFETCH(bool, changeSession);
        QTemporaryDir directory;
        const auto path = directory.filePath("paused.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);
        constexpr quint32 bytes = 16000 * 60 * 2;
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + bytes);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(1) << quint32(16000) << quint32(32000)
               << quint16(2) << quint16(16);
        stream.writeRawData("data", 4);
        stream << bytes;
        stream.writeRawData(QByteArray(bytes, 0).constData(), int(bytes));
        file.close();
        auto song = track(1);
        song.localPath = path;
        song.hash = QString(32, QLatin1Char('a'));
        song.durationMs = 60000;
        const auto database = directory.filePath("playback.sqlite");
        {
            PlaybackRepository repository(database);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.save(0, {{"default", "Queue", {song}, 0, {}}}, "default", "default", 6000);
            repository.shutdown();
            QTRY_COMPARE(closed.count(), 1);
        }
        SettingsStore settings(directory.filePath("settings.ini"));
        PlaybackPreferences preferences(settings);
        preferences.setRememberProgress(true);
        preferences.setAutoPlayOnLaunch(false);
        QMap<QString, int> requests;
        QStringList operations;
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [&](const QJsonObject &request, ApiInterceptNext,
                                    ApiInterceptDone done) {
            const auto operation = request.value("operation").toString();
            operations.append(operation);
            QByteArray payload;
            if (operation == "search_lyric") {
                ++requests[operation];
                payload =
                    R"([{"source_id":"restored","access_key":"test","title":"Restored","artist":"Artist","duration_ms":60000,"word_timed":false,"scrollable":true}])";
            } else if (operation == "lyric") {
                ++requests[operation];
                payload =
                    QJsonDocument(
                        QJsonObject{
                            {"format", "lrc"},
                            {"encoding", "base64"},
                            {"content", QString::fromLatin1(
                                            QByteArray("[00:01.00]恢复但不播放\n[00:10.00]第二句")
                                                .toBase64())}})
                        .toJson();
            } else if (operation == "song_climax") {
                ++requests[operation];
                payload = R"([{"start_ms":10000,"end_ms":20000}])";
            }
            if (!payload.isEmpty())
                QTimer::singleShot(0, &api,
                                   [done = std::move(done), payload] { done({0, payload}); });
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, database);
        playback.setStartupHeld(true);
        playback.setVolume(0);
        playback.preferences()->setAutoNext(false);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        QVERIFY(repository);
        QSignalSpy history(repository, &PlaybackRepository::historyChanged);
        if (releaseBeforeRestore)
            playback.setStartupHeld(false);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(playback) &&
                                     PlaybackServiceTestAccess::hydrated(playback),
                                 15000);
        if (!releaseBeforeRestore) {
            playback.ensureLyrics();
            QCOMPARE(requests.size(), 0);
            if (changeSession) {
                QVERIFY(api.setDeviceIdentity(DeviceIdentity::temporary()));
                QTRY_VERIFY(PlaybackServiceTestAccess::hydrated(playback));
                QCOMPARE(requests.size(), 0);
            }
            playback.setStartupHeld(false);
        }
        QTRY_COMPARE(playback.lyricState(), QString("ready"));
        QTRY_COMPARE(playback.climax()->rowCount(), 1);
        QCOMPARE(playback.lyrics()->lineAt(0).value("lineText").toString(),
                 QStringLiteral("恢复但不播放"));
        QCOMPARE(playback.positionMs(), 3000);
        // Persisting a restored but unplayed queue must not compound the rewind.
        QSignalSpy snapshots(repository, &PlaybackRepository::loaded);
        PlaybackServiceTestAccess::savePosition(playback);
        repository->load(PlaybackRepository::SharedQueueScope, 200);
        QTRY_COMPARE(snapshots.count(), 1);
        QCOMPARE(snapshots.first()[5].toLongLong(), 6000);
        QVERIFY(!playback.playing());
        QVERIFY(!PlaybackServiceTestAccess::hasAudioSource(playback));
        QCOMPARE(history.count(), 0);
        QVERIFY(!operations.contains(QStringLiteral("song_url_auth_merge")));
        QCOMPARE(requests.value("song_climax"), 1);
        const auto before = requests;
        playback.setStartupHeld(false);
        playback.ensureLyrics();
        QTest::qWait(50);
        QCOMPARE(requests, before);
        // Starting the restored selection keeps its already-loaded metadata and
        // still waits for an explicit transport command before decoding/playing.
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        QCOMPARE(playback.lyricState(), QString("ready"));
        QCOMPARE(playback.climax()->rowCount(), 1);
        QCOMPARE(requests, before);
        playback.pause();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 15000);
        api.shutdown();
    }
    void positionCheckpointsAreGuardedAndDoNotRewriteQueues()
    {
        QTemporaryDir directory;
        PlaybackRepository repository(directory.filePath("playback.sqlite"));
        QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
        QSignalSpy saved(&repository, &PlaybackRepository::saved);
        QSignalSpy failed(&repository, &PlaybackRepository::failed);
        PlaybackQueueStates states{{"default", "Queue", {track(1), track(2)}, 0, {}}};
        repository.save(0, states, "default", "default", 2000);
        repository.load(0, 1);
        QTRY_COMPARE(loaded.size(), 1);
        repository.savePosition(0, "default", 0, track(1).key(), 3100);
        repository.load(0, 2);
        QTRY_COMPARE(loaded.size(), 2);
        QCOMPARE(loaded.last()[5].toLongLong(), 3100);
        // An old row/key or a different queue cannot update the current occurrence.
        repository.savePosition(0, "default", 1, track(2).key(), 3500);
        repository.savePosition(0, "default", 0, track(2).key(), 3500);
        repository.savePosition(0, "other", 0, track(1).key(), 3500);
        repository.load(0, 3);
        QTRY_COMPARE(loaded.size(), 3);
        QCOMPARE(loaded.last()[5].toLongLong(), 3100);
        QCOMPARE(saved.size(), 1); // Checkpoints do not rewrite or retire queue payloads.
        const auto restored = qvariant_cast<PlaybackQueueStates>(loaded.last()[2]);
        QCOMPARE(restored.first().tracks.size(), 2);
        QCOMPARE(restored.first().current, 0);
        QVERIFY(failed.isEmpty());
    }
    void playbackPositionUpgradesVersionSix()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.sqlite");
        {
            PlaybackRepository repository(path);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.save(0, {{"default", "Queue", {track(1)}, 0, {}}}, "default");
            repository.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 5000);
        }
        const auto name = QStringLiteral("playback-position-upgrade");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("ALTER TABLE playback_accounts DROP COLUMN position_ms"));
            QVERIFY(query.exec("ALTER TABLE playback_history DROP COLUMN source"));
            QVERIFY(query.exec("DROP TABLE playback_queue_usage"));
            QVERIFY(query.exec("DROP TABLE playback_fm_profile"));
            QVERIFY(query.exec("DROP TABLE playback_fm_garbage"));
            QVERIFY(query.exec("PRAGMA user_version=6"));
        }
        QSqlDatabase::removeDatabase(name);
        PlaybackRepository repository(path);
        QSignalSpy failed(&repository, &PlaybackRepository::failed);
        QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
        repository.load(0, 1);
        QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 1, 5000);
        QVERIFY(failed.isEmpty());
        QCOMPARE(loaded.first()[5].toLongLong(), 0);
        QCOMPARE(qvariant_cast<PlaybackQueueStates>(loaded.first()[2]).first().tracks.first().id,
                 track(1).id);
        repository.save(0, {{"default", "Queue", {track(1)}, 0, {}}}, "default", "default", 1500);
        repository.load(0, 2);
        QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 2, 5000);
        QCOMPARE(loaded.last()[5].toLongLong(), 1500);
    }
    void liveCapabilitiesGateSeekAndResumeWithoutReplacingQueueItem()
    {
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        playback.preferences()->setVolumeFade(false);
        auto first = track(1);
        first.localPath.clear();
        first.hash = QString(32, 'a');
        playback.playTracks({first}, 0, "Radio", "radio");
        A::nativeSequence(playback, 7);
        const auto loaded = [&](const char *kind, bool seekable, quint64 sequence) {
            A::outputEvent(playback, {{"event", "file-loaded"},
                                      {"seq", qint64(sequence)},
                                      {"track_seq", qint64(sequence)},
                                      {"capabilities", QJsonObject{{"timelineKind", kind},
                                                                   {"seekable", seekable}}}});
        };
        loaded("live", false, 7);
        A::acknowledge(playback, true);
        QVERIFY(playback.live());
        QVERIFY(!playback.seekable());
        QCOMPARE(playback.durationMs(), 0);
        const auto identity = playback.clock().value("trackSeq");
        const auto trackId = playback.trackId();
        playback.seek(5000);
        QVERIFY(playback.clock().value("displayState") != "seeking");
        loaded("finite", true, 6); // Late old source must not change capabilities.
        QVERIFY(playback.live());
        playback.pause();
        A::acknowledge(playback, false);
        QVERIFY(!A::loaded(static_cast<const PlaybackService &>(playback)));
        playback.play();
        QCOMPARE(playback.trackId(), trackId);
        QCOMPARE(playback.clock().value("trackSeq"), identity);
        QVERIFY(playback.loading());
        // The next ordinary input restores seeking; no URL suffix classification in UI.
        loaded("finite", true, A::audioSequence(playback));
        QVERIFY(!playback.live());
        QVERIFY(playback.seekable());
        // EOF arrives after native Paused; it must reconnect the radio rather
        // than selecting the next queue item or restoring an old seek point.
        loaded("live", false, A::audioSequence(playback));
        A::acknowledge(playback, true);
        A::acknowledge(playback, false);
        A::outputEvent(playback, {{"event", "playback-end"},
                                  {"reason", "eof"},
                                  {"track_seq", qint64(A::audioSequence(playback))}});
        QCOMPARE(playback.trackId(), trackId);
        QVERIFY(playback.loading());
        playback.stop();
    }

    void cloudDurationSurvivesReloadAndOutputRetry_data()
    {
        QTest::addColumn<bool>("knownDuration");
        QTest::newRow("known-before-reload") << true;
        QTest::newRow("first-known-on-output-restart") << false;
    }
    void cloudDurationSurvivesReloadAndOutputRetry()
    {
        QFETCH(bool, knownDuration);
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(
            100, [&api](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request["operation"] == "user_cloud_url")
                    QTimer::singleShot(0, &api, [done = std::move(done)] {
                        done({0, R"({"urls":["/missing-cloud-test.wav"]})"});
                    });
                return std::function<void()>([] {});
            });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        auto song = track(1);
        song.localPath.clear();
        song.hash = QString(32, 'a');
        song.id = "cloud:" + song.hash;
        song.durationMs = knownDuration ? 298000 : 0;
        song.catalogMetadata = {{"source_kind", "cloud"},
                                {"cloud_source", QJsonObject{{"hash", song.hash}}}};
        playback.playTracks({song}, 0, "Cloud", "cloud");
        const auto first = playback.audioSequence();
        QTRY_VERIFY(playback.audioSequence() != first);
        QCOMPARE(playback.durationMs(), qint64(song.durationMs));
        if (knownDuration)
            A::outputEvent(playback, {{"event", "duration-change"}, {"duration", 297.5}});
        A::loaded(playback);
        A::acknowledge(playback, true);
        A::outputEvent(playback, {{"event", "time-update"}, {"time", 84.0}});
        const auto before = qint64(playback.audioSequence());
        A::outputEvent(playback, {{"event", "stalled"}, {"track_seq", before}});
        QTRY_VERIFY(qint64(playback.audioSequence()) != before);
        A::outputEvent(playback, {{"event", "duration-change"}, {"duration", 0.0}});
        A::loaded(playback);
        QCOMPARE(A::pendingSeek(playback), 84000);
        A::acknowledge(playback, true);
        A::outputEvent(playback, {{"event", "seeked"}, {"time", 84.0}});
        QCOMPARE(A::pendingSeek(playback), -1);
        A::outputEvent(playback, {{"event", "error"},
                                  {"error_code", "output-device-unavailable"},
                                  {"message", "WASAPI device error"}});
        QCOMPARE(playback.durationMs(), knownDuration ? 297500 : 0);
        const auto retained = playback.audioSequence();
        playback.play();
        QCOMPARE(playback.audioSequence(), retained);
        A::outputEvent(playback,
                       {{"event", "state-change"},
                        {"track_seq", qint64(retained)},
                        {"state", QJsonObject{{"playing", true},
                                              {"paused", false},
                                              {"duration", knownDuration ? 0.0 : 297.5}}}});
        QVERIFY(playback.playing());
        QCOMPARE(playback.positionMs(), 84000);
        QCOMPARE(playback.durationMs(), 297500);
        A::outputEvent(playback,
                       {{"event", "duration-change"}, {"track_seq", before}, {"duration", 5.0}});
        QCOMPARE(playback.durationMs(), 297500);
        A::outputEvent(playback, {{"event", "duration-change"}, {"duration", 296.0}});
        QCOMPARE(playback.durationMs(), 296000);
        A::outputEvent(playback, {{"event", "source-switched"}, {"time", 85.0}, {"duration", 0.0}});
        QCOMPARE(playback.durationMs(), 296000);
        QCOMPARE(playback.positionMs(), 85000);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void outputFailureKeepsLoadedReaderAndDoesNotSkip_data()
    {
        QTest::addColumn<QString>("code");
        for (const auto &code : {"output-runtime", "output-stream", "output-device-unavailable",
                                 "output-exclusive", "output-config"})
            QTest::newRow(code) << QString(code);
    }
    void outputFailureKeepsLoadedReaderAndDoesNotSkip()
    {
        QFETCH(QString, code);
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        playback.preferences()->setAutoNext(true);
        playback.preferences()->setAutoNextDelaySeconds(1);
        playback.enginePreferences()->setPlayResumeTimeout(0.05);
        auto first = track(1), second = track(2);
        first.localPath.clear();
        first.hash = QString(32, 'a');
        second.localPath.clear();
        second.hash = QString(32, 'b');
        playback.playTracks({first, second}, 0, "Output failure", "output-failure");
        A::nativeSequence(playback, 7);
        A::loaded(playback);
        A::acknowledge(playback, true);
        const auto sequence = playback.audioSequence();
        const auto revision = playback.sourceRevision();
        QSignalSpy notices(&playback, &PlaybackService::failureNotice);
        A::outputEvent(playback, {{"event", "error"},
                                  {"track_seq", qint64(sequence)},
                                  {"error_code", code},
                                  {"message", "WASAPI device error"}});
        QTRY_COMPARE(notices.size(), 1);
        QVERIFY(!notices.first().first().toString().contains("下一首"));
        QVERIFY(notices.first().first().toString().contains("输出"));
        A::acknowledge(playback, true); // Late acknowledgement of the failed attempt.
        QVERIFY(!playback.playing());
        QTest::qWait(1100); // Cross both the source-recovery and auto-skip deadlines.
        QVERIFY(!playback.playing());
        QVERIFY(!playback.loading());
        QCOMPARE(playback.queue()->currentIndex(), 0);
        QCOMPARE(playback.sourceRevision(), revision);
        QCOMPARE(playback.audioSequence(), sequence);
        playback.play();
        QVERIFY(playback.loading());
        QCOMPARE(playback.sourceRevision(), revision);
        QCOMPARE(playback.audioSequence(), sequence);
        A::acknowledge(playback, true);
        QVERIFY(playback.playing());
        QVERIFY(playback.errorMessage().isEmpty());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void resumeRecoveryWaitsForNativeOutputAttempt_data()
    {
        QTest::addColumn<bool>("outputAlreadyRestarting");
        QTest::addColumn<QString>("completion");
        for (const bool restarting : {false, true})
            for (const auto &completion :
                 {QString("playing"), QString("no-ack"), QString("pause"), QString("stop")})
                QTest::newRow(qPrintable((restarting ? "already-" : "new-") + completion))
                    << restarting << completion;
    }
    void resumeRecoveryWaitsForNativeOutputAttempt()
    {
        QFETCH(bool, outputAlreadyRestarting);
        QFETCH(QString, completion);
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        playback.preferences()->setAutoNext(false);
        playback.enginePreferences()->setPlayResumeTimeout(0.05);
        auto song = track(1);
        song.localPath.clear();
        song.hash = QString(32, 'a');
        playback.playTracks({song}, 0, "Resume coordination", "resume-coordination");
        A::nativeSequence(playback, 7);
        A::loaded(playback);
        A::acknowledge(playback, true);
        playback.pause();
        A::acknowledge(playback, false);
        const auto revision = playback.sourceRevision();
        quint64 eventId = 0;
        const auto core = [&](const QString &state, quint64 sequence) {
            A::outputEvent(playback, {{"event", "core-state-change"},
                                      {"track_seq", qint64(sequence)},
                                      {"event_id", qint64(++eventId)},
                                      {"generation", 1},
                                      {"core_state", state}});
        };
        if (outputAlreadyRestarting)
            core("output-reconfig", playback.audioSequence());
        playback.play();
        QVERIFY(playback.loading());
        QSignalSpy failures(&playback, &PlaybackService::failureNotice);
        if (!outputAlreadyRestarting)
            core("output-reconfig", playback.audioSequence());
        // A retired track cannot end the current output wait. Cross the real
        // configured recovery deadline without injecting a timer callback.
        core("paused", playback.audioSequence() + 1);
        A::outputEvent(playback, {{"event", "core-state-change"},
                                  {"track_seq", qint64(playback.audioSequence())},
                                  {"event_id", 0},
                                  {"generation", 1},
                                  {"core_state", "paused"}});
        QTest::qWait(120);
        QCOMPARE(playback.sourceRevision(), revision);
        QVERIFY(playback.loading());
        QCOMPARE(failures.size(), 0);
        if (completion == "pause")
            playback.pause();
        else if (completion == "stop")
            playback.stop();
        const auto finalRevision = playback.sourceRevision();
        core("paused", playback.audioSequence());
        if (completion == "playing")
            A::acknowledge(playback, true);
        if (completion == "no-ack") {
            QTRY_VERIFY(playback.sourceRevision() > finalRevision);
            QVERIFY(playback.loading()); // The existing source recovery still runs.
        } else {
            QTest::qWait(120);
            QCOMPARE(playback.sourceRevision(), finalRevision);
            QVERIFY(!playback.loading());
            QCOMPARE(playback.playing(), completion == "playing");
        }
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void manualSkipRetainsNativeSessionWhileResolvingNextTrack()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("silence.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);
        constexpr quint32 bytes = 48000 * 10 * 4;
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + bytes);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
               << quint16(4) << quint16(16);
        stream.writeRawData("data", 4);
        stream << bytes;
        stream.writeRawData(QByteArray(bytes, 0).constData(), int(bytes));
        file.close();
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        playback.preferences()->setAutoNext(false);
        playback.setVolume(0);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(playback), 15000);
        auto local = track(1), online = track(2);
        local.localPath = path;
        local.durationMs = 10000;
        online.localPath.clear();
        online.songId = 2;
        online.hash = QString(32, 'a');
        playback.playTracks({local, online}, 0, "Native skip", "native-skip");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 50, 15000);

        auto &engine = PlaybackServiceTestAccess::engine(playback);
        QSignalSpy snapshots(&engine, &AudioEngine::spectrumReceived);
        constexpr quint64 revision = 10000;
        const auto snapshot = [&snapshots](quint64 request) {
            for (const auto &entry : snapshots)
                if (entry[1].toULongLong() == revision && entry[2].toULongLong() == request)
                    return entry;
            return QList<QVariant>();
        };
        playback.next(); // Hold the next URL request; do not inject native ACKs.
        QVERIFY(playback.loading());
        // This real native request runs after the transport commands. A frame
        // exists only while a session exists, so the old full Stop fails here.
        engine.spectrumSnapshot(revision, 10001);
        QTRY_VERIFY_WITH_TIMEOUT(!snapshot(10001).isEmpty(), 5000);
        QVERIFY(snapshot(10001)[3].value<QSharedPointer<const RawSpectrumFrame>>());
        QCOMPARE(PlaybackServiceTestAccess::publishedMediaPlaying(playback), 1);
        playback.playIndex(0);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 50, 15000);
        playback.next();
        playback.playIndex(0); // A newer load cancels an unresolved manual skip.
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 50, 15000);
        playback.next();
        PlaybackServiceTestAccess::failSource(playback);
        engine.spectrumSnapshot(revision, 10003);
        QTRY_VERIFY_WITH_TIMEOUT(!snapshot(10003).isEmpty(), 5000);
        QVERIFY(!snapshot(10003)[3].value<QSharedPointer<const RawSpectrumFrame>>());
        playback.playIndex(0);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 50, 15000);
        playback.stop();
        engine.spectrumSnapshot(revision, 10002);
        QTRY_VERIFY_WITH_TIMEOUT(!snapshot(10002).isEmpty(), 5000);
        QVERIFY(!snapshot(10002)[3].value<QSharedPointer<const RawSpectrumFrame>>());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void systemMediaStaysPlayingAcrossTrackLoadingAndHonorsTerminalStates()
    {
        using A = PlaybackServiceTestAccess;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("queue.sqlite"));
        QTRY_VERIFY_WITH_TIMEOUT(A::ready(playback), 15000);
        A::holdNativeEvents(playback);
        playback.preferences()->setMvAudioFallbackEnabled(false);
        playback.preferences()->setAutoNext(false);
        PlaybackTracks tracks;
        for (int i = 1; i <= 3; ++i) {
            auto t = track(i);
            t.localPath.clear();
            t.songId = quint64(i);
            t.hash = QString(32, QChar('a' + i));
            tracks.append(t);
        }

        // Observe the value submitted by the production publication boundary,
        // while controlling source/native ACK order independently of hardware.
        playback.playTracks(tracks, 0, "Media state", "media-state");
        QVERIFY(playback.loading());
        QVERIFY(!playback.playing());
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::loaded(playback);
        QVERIFY(playback.loading()); // Still waiting for the native Play ACK.
        A::acknowledge(playback, false);
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::acknowledge(playback, true);
        QVERIFY(playback.playing());
        QVERIFY(!playback.loading());

        // Real native EOF order is draining -> paused state -> playback-end.
        // Protect the state-change before the queue has begun loading next.
        A::outputEvent(playback, {{"event", "core-state-change"},
                                  {"core_state", "draining"},
                                  {"reason", "playback-end"},
                                  {"track_seq", qint64(A::audioSequence(playback))},
                                  {"event_id", 100},
                                  {"generation", 1}});
        A::acknowledge(playback, false);
        QVERIFY(!playback.playing());
        QVERIFY(!playback.loading());
        QVERIFY(A::mediaTick(playback));
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::outputEvent(playback, {{"event", "playback-end"}, {"reason", "eof"}});
        QVERIFY(playback.loading());
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::loaded(playback);
        A::acknowledge(playback, true);

        const auto first = A::audioSequence(playback);
        playback.next();
        QVERIFY(playback.loading());
        QVERIFY(!playback.playing());
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        QVERIFY(A::mediaTick(playback));
        A::refreshMedia(playback); // Covers/artwork may arrive during loading.
        A::acknowledge(playback, false);
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        const auto second = A::audioSequence(playback);
        playback.next(); // Supersede a track that has not finished loading.
        A::acknowledge(playback, true, first);
        A::acknowledge(playback, false, second);
        QVERIFY(!playback.playing());
        QCOMPARE(A::publishedMediaPlaying(playback), 1);

        playback.toggle(); // Explicit pause while resolving the third track.
        QCOMPARE(A::publishedMediaPlaying(playback), 0);
        playback.toggle();
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        playback.pause();
        QCOMPARE(A::publishedMediaPlaying(playback), 0);
        playback.play(); // Resume before file-loaded must restore media intent.
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::loaded(playback);
        QVERIFY(playback.loading());
        QVERIFY(A::mediaTick(playback));
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        playback.pause(); // Cancel while waiting for the Play ACK.
        QVERIFY(!playback.loading());
        QCOMPARE(A::publishedMediaPlaying(playback), 0);

        playback.setPlayMode(PlaybackService::Sequential);
        playback.playIndex(2);
        A::loaded(playback);
        A::acknowledge(playback, true);
        A::outputEvent(playback, {{"event", "core-state-change"},
                                  {"core_state", "draining"},
                                  {"reason", "playback-end"},
                                  {"track_seq", qint64(A::audioSequence(playback))},
                                  {"event_id", 101},
                                  {"generation", 1}});
        A::acknowledge(playback, false);
        QCOMPARE(A::publishedMediaPlaying(playback), 1);
        A::outputEvent(playback, {{"event", "playback-end"}, {"reason", "eof"}});
        QVERIFY(!playback.loading());
        QCOMPARE(A::publishedMediaPlaying(playback), 0); // End of sequential queue.

        playback.playIndex(0);
        A::loaded(playback);
        A::acknowledge(playback, true);
        playback.pause();
        A::acknowledge(playback, false);
        QCOMPARE(A::publishedMediaPlaying(playback), 0);

        playback.playIndex(1);
        A::failSource(playback);
        QVERIFY(!playback.loading());
        QCOMPARE(A::publishedMediaPlaying(playback), 0);
        playback.playIndex(2);
        A::loaded(playback);
        A::outputEvent(
            playback,
            {{"event", "error"}, {"error_code", "device"}, {"message", "fixture output failure"}});
        QVERIFY(!playback.loading());
        QCOMPARE(A::publishedMediaPlaying(playback), 0);

        playback.playIndex(0);
        const auto stopped = A::audioSequence(playback);
        playback.stop();
        A::acknowledge(playback, true, stopped);
        QVERIFY(!playback.playing());
        QVERIFY(A::mediaTick(playback));
        QCOMPARE(A::publishedMediaPlaying(playback), 0);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }

    void localFilePickerReturnsImmediatelyAndCancelsOnSessionOrShutdown()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService player(api, settings);
        QSignalSpy closed(&player, &PlaybackService::closed);
        auto visibleDialog = []() -> QFileDialog * {
            for (auto *widget : QApplication::topLevelWidgets())
                if (auto *dialog = qobject_cast<QFileDialog *>(widget);
                    dialog && dialog->isVisible())
                    return dialog;
            return nullptr;
        };
        player.openLocalFiles();
        QTRY_VERIFY(visibleDialog());
        QPointer<QFileDialog> first = visibleDialog();
        player.openLocalFiles();
        QCOMPARE(visibleDialog(), first.data());
        QVERIFY(api.setAccount(900001, "lifecycle-test-only"));
        QTRY_VERIFY(first.isNull());
        QVERIFY(!player.hasTrack());
        player.openLocalFiles();
        QTRY_VERIFY(visibleDialog());
        QPointer<QFileDialog> second = visibleDialog();
        player.shutdown();
        QVERIFY(second.isNull());
        QTRY_COMPARE(closed.size(), 1);
        player.openLocalFiles();
        QVERIFY(!visibleDialog());
        api.shutdown();
    }
    void conceptHistoryUploadAtPlaybackStartAndNoReplay()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        report.observeHistory("one", 123, false, false);
        QVERIFY(A::uploads(report).isEmpty());
        report.observeHistory("one", 123, true, false);
        QVERIFY(A::uploads(report).isEmpty());
        report.observeHistory("one", 123, false, true);
        QVERIFY(A::uploads(report).isEmpty());
        report.observeHistory("one", 123, true, true);
        QCOMPARE(A::uploads(report).size(), 1);
        auto id = *A::uploads(report).cbegin();
        QCOMPARE(ApiClientTestAccess::query(api, id).value("song_id").toInteger(), 123);
        QVERIFY(!ApiClientTestAccess::replayable(api, id));
        A::fail(report, id, "transport");
        QVERIFY(A::uploads(report).isEmpty());
        report.observeHistory("one", 123, true, true);
        QVERIFY(A::uploads(report).isEmpty());
        report.flush(); // a new occurrence, including repeating the same song
        report.observeHistory("one", 123, true, true);
        QCOMPARE(A::uploads(report).size(), 1);
        id = *A::uploads(report).cbegin();
        QSignalSpy uploaded(&report, &ListeningReporter::historyUploaded);
        QVERIFY(api.setAccount(900002, "next-protocol-test"));
        QVERIFY(A::uploads(report).isEmpty());
        A::finish(report, id, {{"accepted", true}});
        QCOMPARE(uploaded.size(), 0);
        report.observeHistory("short", 456, true, true);
        QCOMPARE(A::uploads(report).size(), 1);
        id = *A::uploads(report).cbegin();
        QSignalSpy drained(&report, &ListeningReporter::drained);
        report.shutdown();
        QCOMPARE(drained.size(), 0);
        A::finish(report, id, {{"accepted", true}});
        QCOMPARE(uploaded.size(), 1);
        QCOMPARE(drained.size(), 1);
        api.shutdown();
    }
    void historyAndDurationReportsAreIndependent()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        // Three settled minutes and the CSCC start/end path cannot upload history.
        for (int second = 0; second <= 180; ++second) {
            A::tick(report, second * 1000, second * 1000);
            if (const auto baseline = A::gradeRequest(report)) {
                A::finish(report, baseline, {{"listening_seconds", 1000}});
                const auto write = A::gradeRequest(report);
                QVERIFY(write);
                QCOMPARE(
                    ApiClientTestAccess::query(api, write).value("increment_seconds").toInteger(),
                    60);
                A::finish(report, write, {{"accepted", true}});
            }
        }
        QCOMPARE(A::ledger(report), quint64(1180));
        QCOMPARE(A::pending(report), 0);
        QVERIFY(A::uploads(report).isEmpty());
        QVERIFY(!A::historyCommitted(report));
        report.flush();
        report.observeHistory("catalog/1", 1, true, true);
        QCOMPARE(A::uploads(report).size(), 1);
        QCOMPARE(A::pending(report), 0); // History never adds listened seconds.
        // The first duration tick opens its own ledger after the history write.
        A::tick(report, 181000, 0);
        QVERIFY(A::historyCommitted(report));
        A::tick(report, 182000, 1000);
        QCOMPARE(A::duration(report), 1000);
        QCOMPARE(A::pending(report), 1000);
        // Ending/reopening a CSCC segment (e.g. source kind) is not a new play.
        A::tick(report, 183000, 2000, 1, true, "catalog/1", 1, false);
        QVERIFY(A::historyCommitted(report));
        report.observeHistory("catalog/1", 1, true, true);
        QCOMPARE(A::uploads(report).size(), 1);
    }
    void cloudHistoryStartsOnNativePlaybackConfirmation_data()
    {
        QTest::addColumn<bool>("playingFirst");
        QTest::addColumn<qint64>("duration");
        QTest::addColumn<QString>("sourceKind");
        QTest::addColumn<bool>("autoplay");
        for (bool first : {false, true})
            for (qint64 duration : {qint64(0), qint64(5000), qint64(240000)})
                QTest::newRow(qPrintable(
                    QString("%1-%2").arg(first ? "playing-first" : "loaded-first").arg(duration)))
                    << first << duration << QString("catalog") << true;
        QTest::newRow("paused-load") << false << qint64(240000) << QString("catalog") << false;
        for (const auto &kind : {QString("cloud"), QString("mv"), QString("local")})
            QTest::newRow(qPrintable(kind)) << false << qint64(240000) << kind << true;
    }
    void cloudHistoryStartsOnNativePlaybackConfirmation()
    {
        QFETCH(bool, playingFirst);
        QFETCH(qint64, duration);
        QFETCH(QString, sourceKind);
        QFETCH(bool, autoplay);
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("prefs.ini"));
        settings.setValue("playback/volume", 0.);
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::ready(playback));
        PlaybackServiceTestAccess::holdNativeEvents(playback);
        PlaybackTrack song;
        song.id = "123";
        song.songId = 123;
        song.hash = QString(32, 'a');
        song.durationMs = duration;
        PlaybackServiceTestAccess::prepareHistoryStart(playback, song, sourceKind, autoplay);
        auto &report = PlaybackServiceTestAccess::listening(playback);
        using A = ListeningReporterTestAccess;
        const auto oldSequence = PlaybackServiceTestAccess::audioSequence(playback) - 1;
        PlaybackServiceTestAccess::acknowledge(playback, true, oldSequence);
        QVERIFY(A::uploads(report).isEmpty());
        if (playingFirst)
            PlaybackServiceTestAccess::acknowledge(playback, true);
        else
            PlaybackServiceTestAccess::loaded(playback);
        QVERIFY(A::uploads(report).isEmpty());
        if (playingFirst)
            PlaybackServiceTestAccess::loaded(playback);
        else
            PlaybackServiceTestAccess::acknowledge(playback, true);
        QCOMPARE(playback.positionMs(), 0); // No time-update or EOF is needed.
        QCOMPARE(A::uploads(report).size(), sourceKind == "catalog" ? 1 : 0);
        if (sourceKind == "catalog") {
            const auto id = *A::uploads(report).cbegin();
            QCOMPARE(ApiClientTestAccess::query(api, id).value("song_id").toInteger(), 123);
            A::finish(report, id, {{"accepted", true}});
            PlaybackServiceTestAccess::acknowledge(playback, false);
            PlaybackServiceTestAccess::acknowledge(playback, true);
            PlaybackServiceTestAccess::outputEvent(playback, {{"event", "source-switched"}});
            QVERIFY(A::uploads(report).isEmpty());
            PlaybackServiceTestAccess::prepareHistoryStart(playback, song, sourceKind, true);
            PlaybackServiceTestAccess::loaded(playback);
            PlaybackServiceTestAccess::acknowledge(playback, true);
            QCOMPARE(A::uploads(report).size(), 1); // A real repeat is a new occurrence.
            A::finish(report, *A::uploads(report).cbegin(), {{"accepted", true}});
        }
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void listeningEventsCountOnlyAdvancingAudioAndNeverReplayAcrossAccounts()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        A::tick(report, 0, 0);
        const auto start = A::eventRequest(report);
        QVERIFY(start);
        QCOMPARE(ApiClientTestAccess::query(api, start).value("event").toString(), "start");
        QVERIFY(!ApiClientTestAccess::replayable(api, start));
        A::tick(report, 1000, 1000);
        QCOMPARE(A::duration(report), 1000);
        A::tick(report, 2000, 3000, 2);
        QCOMPARE(A::duration(report), 2000);
        A::tick(report, 3000, 30000); // seek discontinuity
        QCOMPARE(A::duration(report), 2000);
        A::tick(report, 4000, 30000); // stalled
        QCOMPARE(A::duration(report), 2000);
        A::tick(report, 12000, 38000); // suspend/long gap
        QCOMPARE(A::duration(report), 2000);
        A::tick(report, 13000, 39000, 1, false); // paused
        A::tick(report, 24000, 40000);
        QCOMPARE(A::duration(report), 2000);
        A::tick(report, 25000, 41000);
        QCOMPARE(A::duration(report), 3000);
        report.flush(true);
        QCOMPARE(A::queued(report), 1);
        QCOMPARE(A::tail(report).value("duration").toLongLong(), 3000);
        QVERIFY(A::tail(report).value("completed").toBool());
        A::fail(report, start, "transport");
        QCOMPARE(A::eventRequest(report), quint64(0));
        QCOMPARE(A::queued(report), 1); // end survives failed start; spacing still applies
        A::tick(report, 26000, 0, 1, true, "catalog/2", 2);
        QCOMPARE(A::queued(report), 2);
        QVERIFY(api.setAccount(900002, "next-protocol-test"));
        QCOMPARE(A::queued(report), 0);
        QCOMPARE(A::pending(report), 0);
        A::finish(report, start, {{"accepted", true}}); // old result is inert
        QCOMPARE(A::queued(report), 0);
        A::tick(report, 27000, 0, 1, true, "local", 1, false);
        QCOMPARE(A::queued(report), 0);
        QSignalSpy drained(&report, &ListeningReporter::drained);
        report.shutdown();
        QCOMPARE(drained.size(), 1);
        api.shutdown();
    }
    void listeningScopeIsOnlineCatalogOnly()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("listening.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        PlaybackService playback(api, settings);
        auto &report = PlaybackServiceTestAccess::listening(playback);
        using A = ListeningReporterTestAccess;
        for (const auto &kind : {QString("cloud"), QString("mv")}) {
            PlaybackServiceTestAccess::advanceListening(playback, kind, 0);
            PlaybackServiceTestAccess::advanceListening(playback, kind, 1);
            QCOMPARE(A::duration(report), qint64(0));
            QCOMPARE(A::eventRequest(report), quint64(0));
            QCOMPARE(A::queued(report), 0);
        }
        PlaybackServiceTestAccess::advanceListening(playback, "catalog", 2);
        QVERIFY(A::eventRequest(report));
    }
    void recoverableMediaErrorKeepsListeningSegment()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("backup.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream stream(&file);
        stream.setByteOrder(QDataStream::LittleEndian);
        constexpr quint32 bytes = 48000 * 2 * 2;
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + bytes);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
               << quint16(4) << quint16(16);
        stream.writeRawData("data", 4);
        stream << bytes;
        stream.writeRawData(QByteArray(bytes, 0).constData(), int(bytes));
        file.close();
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        EchoMusic::SettingsStore settings(directory.filePath("listening.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        PlaybackService playback(api, settings);
        playback.setVolume(0);
        auto &report = PlaybackServiceTestAccess::listening(playback);
        using A = ListeningReporterTestAccess;
        A::tick(report, 0, 0);
        A::tick(report, 1000, 1000);
        QCOMPARE(A::duration(report), qint64(1000));
        PlaybackServiceTestAccess::offerBackupUrl(playback, path);
        PlaybackServiceTestAccess::outputEvent(
            playback, {{"event", "error"}, {"message", "decode"}, {"error_code", "decode"}});
        QCOMPARE(A::duration(report), qint64(1000));
    }
    void listeningGradeWindowAnchorsToSixtyListenedSeconds()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        // Playback starts after the reporter exists, so the construction-time
        // grade window is not aligned to the first full minute of listening.
        for (int time = 500; time <= 60000; time += 500)
            A::tick(report, time, time);
        QCOMPARE(A::pending(report), 59500);
        QVERIFY(!A::gradeRequest(report));
        A::tick(report, 60500, 60500);
        QCOMPARE(A::pending(report), 60000);
        QVERIFY(A::gradeRequest(report));
    }
    void listeningGradeBaselineTransportRetriesOncePerWindow()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        for (int i = 0; i <= 60; ++i)
            A::tick(report, i * 1000, i * 1000);
        const auto first = A::gradeRequest(report);
        QVERIFY(first);
        A::fail(report, first, "transport");
        QCOMPARE(A::pending(report), 60000); // baseline failure keeps the minute
        const auto retry = A::gradeRequest(report);
        QVERIFY(retry);
        QVERIFY(retry != first);
        A::fail(report, retry, "transport");
        QCOMPARE(A::pending(report), 60000);
        QCOMPARE(A::gradeRequest(report), quint64(0)); // only one free retry
        for (int i = 61; i <= 120; ++i)
            A::tick(report, i * 1000, i * 1000);
        QVERIFY(A::gradeRequest(report)); // next window can retry again
        api.shutdown();
    }
    void listeningMinuteLedgerSeparatesGradeAndDropsUncertainWrites()
    {
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        QVERIFY(api.setAccount(900001, "protocol-test-only"));
        ListeningReporter report(api);
        using A = ListeningReporterTestAccess;
        for (int i = 0; i <= 60; ++i)
            A::tick(report, i * 1000, i * 1000);
        QCOMPARE(A::pending(report), 60000);
        auto grade = A::gradeRequest(report);
        QVERIFY(grade);
        QVERIFY(!ApiClientTestAccess::replayable(api, grade));
        A::finish(report, grade, {{"listening_seconds", 1000}});
        grade = A::gradeRequest(report);
        QVERIFY(grade);
        QCOMPARE(ApiClientTestAccess::query(api, grade).value("baseline_seconds").toInteger(),
                 1000);
        QCOMPARE(ApiClientTestAccess::query(api, grade).value("increment_seconds").toInteger(), 60);
        QVERIFY(!ApiClientTestAccess::replayable(api, grade));
        A::finish(report, grade, {{"listening_seconds", 1000}}); // settlement lags
        QCOMPARE(A::ledger(report), 1060);
        QCOMPARE(A::pending(report), 0);
        for (int i = 61; i <= 120; ++i)
            A::tick(report, i * 1000, i * 1000);
        A::finish(report, A::gradeRequest(report), {{"listening_seconds", 1001}});
        grade = A::gradeRequest(report);
        QCOMPARE(ApiClientTestAccess::query(api, grade).value("baseline_seconds").toInteger(),
                 1060);
        A::fail(report, grade, "transport");
        QCOMPARE(A::pending(report), 0); // possibly committed, no replay
        for (int i = 121; i <= 180; ++i)
            A::tick(report, i * 1000, i * 1000);
        A::finish(report, A::gradeRequest(report), {{"listening_seconds", 1120}});
        A::fail(report, A::gradeRequest(report), "business");
        QCOMPARE(A::pending(report), 60000); // definite rejection can await next minute
        QSignalSpy drained(&report, &ListeningReporter::drained);
        report.shutdown();
        QCOMPARE(drained.size(), 0);
        A::expireShutdown(report);
        QCOMPARE(drained.size(), 1);
        QCOMPARE(A::queued(report), 0);
        api.shutdown();
    }
    void nonWordLyricsPreserveSecondaryTextAndDisableRuby()
    {
        LyricModel model(nullptr);
        QJsonObject line{{"text", "原词 AB"},     {"start_ms", 1000},
                         {"duration_ms", 3000},   {"words", QJsonArray{}},
                         {"translation", "翻译"}, {"romanization", "yuan ci AB"}};
        QVERIFY(model.replace({{"lines", QJsonArray{line}}}));
        QVERIFY(!model.lineAt(0).value("wordTimed").toBool());
        QVERIFY(model.rubyAt(0).isEmpty());
        QCOMPARE(model.lineAt(0).value("romanization").toString(), "yuan ci AB");
        for (const auto &unit : model.verticalAt(0))
            QVERIFY(!unit.toMap().value("wordTimed").toBool());
        line.insert("words", QJsonArray{QJsonObject{
                                 {"text", "原词 AB"}, {"start_ms", 1000}, {"duration_ms", 3000}}});
        QVERIFY(model.replace({{"lines", QJsonArray{line}}}));
        QVERIFY(model.lineAt(0).value("wordTimed").toBool());
        QVERIFY(!model.rubyAt(0).isEmpty()); // a single genuinely timed word is valid
        line.insert("words", QJsonArray{QJsonObject{
                                 {"text", "原词 AB"}, {"start_ms", 0}, {"duration_ms", 0}}});
        QVERIFY(model.replace({{"lines", QJsonArray{line}}}));
        QVERIFY(!model.lineAt(0).value("wordTimed").toBool());
    }
    void climaxLoadReusesRequestsAndRetriesFailures()
    {
        int requests = 0;
        ApiInterceptDone pending;
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(
            100, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                if (request.value("operation") == "song_climax") {
                    ++requests;
                    pending = std::move(done);
                }
                return std::function<void()>([] {});
            });
        PlaybackClimaxModel model(api);
        PlaybackTrack selected;
        selected.hash = QString(32, QLatin1Char('a'));
        model.load(selected, 0);
        QTRY_COMPARE(requests, 1);
        model.load(selected, 60000);
        QCOMPARE(requests, 1);
        pending({0, R"([{"start_ms":10000,"end_ms":20000}])"});
        QTRY_COMPARE(model.rowCount(), 1);
        selected.hash = selected.hash.toUpper();
        model.load(selected, 120000);
        QCOMPARE(requests, 1);
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::Start).toDouble(),
                 10000. / 120000);
        selected.hash = QString(32, QLatin1Char('b'));
        model.load(selected, 60000);
        QTRY_COMPARE(requests, 2);
        pending({0, "[]"});
        QTRY_COMPARE(PlaybackClimaxModelTestAccess::pending(model), quint64(0));
        model.load(selected, 60000);
        QCOMPARE(requests, 2); // Successful empty metadata is reusable too.
        selected.hash = QString(32, QLatin1Char('c'));
        model.load(selected, 60000);
        QTRY_COMPARE(requests, 3);
        pending({1, R"({"message":"fixture failure"})"});
        QTRY_COMPARE(PlaybackClimaxModelTestAccess::pending(model), quint64(0));
        model.load(selected, 60000);
        QTRY_COMPARE(requests, 4);
        const auto retired = pending;
        QVERIFY(api.setDeviceIdentity(DeviceIdentity::temporary()));
        model.load(selected, 60000);
        QTRY_COMPARE(requests, 5);
        retired({0, R"([{"start_ms":1000,"end_ms":2000}])"});
        QTest::qWait(20);
        QCOMPARE(model.rowCount(), 0);
        pending({0, R"([{"start_ms":10000,"end_ms":20000}])"});
        QTRY_COMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::Start).toDouble(), 10000. / 60000);
        api.shutdown();
    }
    void climaxDomainDurationAndSessionIsolation()
    {
        ApiClient api(DeviceIdentity::temporary());
        PlaybackClimaxModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QJsonArray domain{QJsonObject{{"start_ms", 81000}, {"end_ms", 117100}},
                                QJsonObject{{"start_ms", 81400}, {"end_ms", 118000}},
                                QJsonObject{{"start_ms", 81800}, {"end_ms", 119000}}};
        const auto old = PlaybackClimaxModelTestAccess::begin(model, api, 240000);
        const auto current = PlaybackClimaxModelTestAccess::begin(model, api, 0);
        PlaybackClimaxModelTestAccess::finish(model, old, domain);
        QCOMPARE(model.rowCount(), 0);
        PlaybackClimaxModelTestAccess::finish(model, current, domain);
        QCOMPARE(model.rowCount(), 0); // Keep metadata while native duration is unknown.
        model.setDuration(240000);
        QCOMPARE(model.rowCount(), 1); // Source compares adjacent sorted entries.
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::Start).toDouble(),
                 81000. / 240000);
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::End).toDouble(), 117100. / 240000);
        model.setDuration(100000);
        // Normalized spacing grows when duration shrinks; all three now exceed 0.2%.
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::End).toDouble(), 1.);
        model.setDuration(81000);
        QCOMPARE(model.rowCount(), 0);
        model.setDuration(240000);
        QCOMPARE(model.rowCount(), 1);
        const auto retired = PlaybackClimaxModelTestAccess::begin(model, api, 240000);
        QVERIFY(api.setDeviceIdentity(DeviceIdentity::temporary()));
        PlaybackClimaxModelTestAccess::finish(model, retired, domain);
        QCOMPARE(model.rowCount(), 0);
        PlaybackTrack local;
        local.localPath = "/test/local-without-hash.wav";
        model.load(local, 240000);
        QCOMPARE(model.rowCount(), 0);
        QSignalSpy closed(&api, &ApiClient::closed);
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 10000);
    }

    void climaxPartialRecordsDoNotRejectRemainingMarkersOrLargeArrays()
    {
        ApiClient api(DeviceIdentity::temporary());
        PlaybackClimaxModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        QJsonArray domain{QJsonObject{{"end_ms", 500}}, QJsonObject{{"hash", "known-only"}}};
        for (int i = 1; i <= 300; ++i)
            domain.append(QJsonObject{{"start_ms", i * 3000}, {"end_ms", QJsonValue::Null}});
        const auto id = PlaybackClimaxModelTestAccess::begin(model, api, 1000000);
        PlaybackClimaxModelTestAccess::finish(model, id, domain);
        QCOMPARE(model.rowCount(), 300);
        QCOMPARE(model.data(model.index(0), PlaybackClimaxModel::Start).toDouble(), 0.003);
        QCOMPARE(model.data(model.index(299), PlaybackClimaxModel::End).toDouble(), 0.9);
        QSignalSpy closed(&api, &ApiClient::closed);
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 10000);
    }

    void progressBusyRejectsStaleDiagnosticStreams()
    {
        PlaybackProgressState state;
        const auto event = [](const char *kind, int id, int generation, QJsonObject fields = {}) {
            fields.insert("event", kind);
            fields.insert("event_id", id);
            fields.insert("track_seq", 7);
            fields.insert("generation", generation);
            return fields;
        };
        const auto core = [&](int id, int generation, const char *value) {
            state.observe(event("core-state-change", id, generation, {{"core_state", value}}));
        };
        const auto ao = [&](int id, int generation, bool paused, QJsonValue percent) {
            state.observe(event("ao-state-change", id, generation,
                                {{"ao_paused", paused}, {"ao_buffering_state", percent}}));
        };
        core(10, 1, "buffering");
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        ao(11, 1, true, 30);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Buffering);
        QCOMPARE(state.reason(true, false), PlaybackProgressState::Ready);
        QCOMPARE(state.reason(false, true), PlaybackProgressState::Ready);
        ao(12, 1, false, 30);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        ao(13, 1, true, 100);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        ao(14, 1, true, QJsonValue());
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        // Coalescing may deliver this newer output tick BEFORE both snapshots.
        state.observe(event("time-update", 30, 1, {{"time", 1.0}}));
        core(28, 1, "buffering");
        ao(29, 1, true, 20);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        ao(31, 1, true, 20);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Buffering);
        // A context-free confirmation does not stand for actual output progress.
        state.observe({{"event", "time-update"}, {"time", 9.}});
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Buffering);
        state.observe(event("seek", 32, 2, {{"time", 3.}}));
        QCOMPARE(state.reason(true, false), PlaybackProgressState::Seeking);
        state.observe(event("seeked", 33, 1, {{"time", 3.}}));
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Seeking);
        core(34, 2, "seeking");
        state.observe(event("seeked", 35, 2, {{"time", 3.}}));
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        // Both snapshots must belong to the latest generation.
        core(36, 3, "buffering");
        ao(37, 2, true, 30);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        ao(38, 3, true, 30);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Buffering);
        core(39, 3, "error");
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        state.observe(event("seek", 40, 4, {{"time", 7.}}));
        // Decoder reopen can publish a newer AO context before seeked arrives.
        ao(41, 5, true, 0);
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Seeking);
        state.observe(event("seeked", 42, 4, {{"time", 7.}}));
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Seeking);
        state.observe(event("seeked", 43, 5, {{"time", 7.}}));
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
        state.reset();
        QCOMPARE(state.reason(true, true), PlaybackProgressState::Ready);
    }

    void volumeDefaultsPreserveSavedLevelsAndMuteRecovery_data()
    {
        QTest::addColumn<bool>("saved");
        QTest::addColumn<double>("initial");
        QTest::addColumn<double>("restored");
        QTest::newRow("fresh") << false << 50. << 50.;
        QTest::newRow("saved-muted") << true << 0. << 50.;
        QTest::newRow("saved-custom") << true << 37.5 << 37.5;
        QTest::newRow("saved-full") << true << 100. << 100.;
    }
    void volumeDefaultsPreserveSavedLevelsAndMuteRecovery()
    {
        QFETCH(bool, saved);
        QFETCH(double, initial);
        QFETCH(double, restored);
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("volume.ini"));
        if (saved)
            settings.setValue("playback/volume", initial);
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        QCOMPARE(playback.volume(), initial);
        QCOMPARE(settings.contains("playback/volume"), saved);
        if (initial > 0) {
            playback.toggleMute();
            QCOMPARE(playback.volume(), 0.);
        }
        playback.toggleMute();
        QCOMPARE(playback.volume(), restored);
        QCOMPARE(settings.value("playback/volume").toDouble(), restored);
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void sharedMembershipCacheDeduplicatesAndRejectsOldAccountFacts()
    {
        ApiClient api;
        MembershipService membership(api);
        QSignalSpy settled(&membership, &MembershipService::settled);
        membership.ensure();
        QVERIFY(membership.facts().known);
        QVERIFY(!membership.facts().superVip);
        QCOMPARE(settled.size(), 1);
        QVERIFY(api.setAccount(900001, "domain-only-test"));
        QVERIFY(!membership.facts().known);
        const auto request = MembershipServiceTestAccess::begin(membership, api);
        QVERIFY(request);
        membership.ensure();
        QVERIFY(membership.loading());
        QCOMPARE(settled.size(), 1);
        const QJsonObject conceptMembership{
            {"user_id", 900001},
            {"user_type_code", 0},
            {"vip_type_code", 0},
            {"products", QJsonArray{QJsonObject{{"product", "svip"}, {"active", true}}}}};
        MembershipServiceTestAccess::finish(membership, request, conceptMembership);
        QVERIFY(membership.facts().known);
        QVERIFY(membership.facts().conceptVip);
        QVERIFY(!membership.facts().superVip);
        membership.ensure();
        QVERIFY(!membership.loading());
        QCOMPARE(settled.size(), 3);
        const auto older = MembershipServiceTestAccess::begin(membership, api);
        QVERIFY(api.setAccount(900002, "domain-only-next-account"));
        QVERIFY(!membership.facts().known);
        MembershipServiceTestAccess::finish(membership, older, conceptMembership);
        QVERIFY(!membership.facts().known);
        QVERIFY(membership.domain().isEmpty());
        const auto current = MembershipServiceTestAccess::begin(membership, api);
        MembershipServiceTestAccess::finish(membership, current, conceptMembership);
        // Session/request ownership rejects stale callbacks above. A successful
        // current request does not require a response echo of the account ID.
        QVERIFY(membership.facts().known);
        QVERIFY(!membership.loading());
        QVERIFY(membership.errorMessage().isEmpty());
        const auto valid = MembershipServiceTestAccess::begin(membership, api);
        MembershipServiceTestAccess::finish(membership, valid,
                                            {{"user_id", 900002},
                                             {"user_type_code", 16},
                                             {"vip_type_code", 0},
                                             {"products", QJsonArray{}}});
        QVERIFY(membership.facts().superVip);
        QVERIFY(membership.facts().conceptVip);
        QVERIFY(api.setAccount(0, {}));
        QVERIFY(!membership.facts().known);
        membership.ensure();
        QVERIFY(membership.facts().known);
        QVERIFY(!membership.facts().conceptVip);
        QSignalSpy closed(&api, &ApiClient::closed);
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void resolvedQualityPresentationAndMembershipChangesInvalidatePreparedSources()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("preferences.ini"));
        ApiClient api;
        QVERIFY(api.setAccount(900001, "domain-only-test"));
        PlaybackService playback(api, settings);
        playback.preferences()->setViperQualityEnabled(true);
        playback.setQuality("viper_tape");
        QCOMPARE(playback.effectiveQuality(), QString("viper_tape"));
        PlaybackServiceTestAccess::resolvedQuality(playback, "hi_res");
        QCOMPARE(playback.effectiveQuality(), QString("hi_res"));
        QCOMPARE(playback.quality(), QString("viper_tape"));
        QCOMPARE(playback.preferences()->defaultQuality(), QString("viper_tape"));
        auto &membership = *playback.memberships();
        auto &transition = *playback.transition();
        const QJsonObject superVip{{"user_id", 900001},
                                   {"user_type_code", 16},
                                   {"vip_type_code", 0},
                                   {"products", QJsonArray{}}};
        QSignalSpy factsChanged(&membership, &MembershipService::factsChanged);
        const auto initial = MembershipServiceTestAccess::begin(membership, api);
        const auto before = TrackTransitionControllerTestAccess::revision(transition);
        MembershipServiceTestAccess::finish(membership, initial, superVip);
        // Initial lookup must not cancel the source which is waiting for it.
        QCOMPARE(TrackTransitionControllerTestAccess::revision(transition), before);
        QCOMPARE(factsChanged.size(), 1);
        TrackTransitionControllerTestAccess::seedResolved(transition);
        const auto unchanged = MembershipServiceTestAccess::begin(membership, api);
        MembershipServiceTestAccess::finish(membership, unchanged, superVip);
        QVERIFY(TrackTransitionControllerTestAccess::prepared(transition));
        QCOMPARE(factsChanged.size(), 1);
        auto nonVip = superVip;
        nonVip["user_type_code"] = 0;
        const auto changed = MembershipServiceTestAccess::begin(membership, api);
        MembershipServiceTestAccess::finish(membership, changed, nonVip);
        QVERIFY(!TrackTransitionControllerTestAccess::prepared(transition));
        QVERIFY(TrackTransitionControllerTestAccess::revision(transition) > before);
        QCOMPARE(factsChanged.size(), 2);
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void catalogCompatibilityCandidatesUseResourceHashesAndReferenceOrder()
    {
        using Quality = ApiClient::PlaybackQuality;
        using Effect = ApiClient::SoundEffect;
        // Domain-only inputs test selection; upstream decoding is covered independently.
        const QJsonObject privileges{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", "sd"}},
                                    QJsonObject{{"quality", "320"}, {"hash", "hq"}},
                                    QJsonObject{{"quality", "flac"}, {"hash", "sq"}},
                                    QJsonObject{{"quality", "high"}, {"hash", "hr"}},
                                    QJsonObject{{"quality", "viper_clear"}, {"hash", "clear"}},
                                    QJsonObject{{"quality", "viper_tape"}, {"hash", "tape"}},
                                    QJsonObject{{"quality", "viper_atmos"}, {"hash", "atmos"}},
                                    QJsonObject{{"quality", "acappella"}, {"hash", "vocal"}}}}};
        const auto plan =
            PlaybackSourcePlan::catalog("original", privileges, Quality::ViperTape, Effect::Vocal,
                                        true, true, {true, true, true});
        QCOMPARE(plan.size(), 10); // Two effects, six qualities, two original-hash fallbacks.
        QCOMPARE(plan[0].hash, QString("vocal"));
        QCOMPARE(plan[1].hash, QString("original"));
        QCOMPARE(plan[0].effect, Effect::Vocal);
        const QStringList hashes{"tape", "clear", "hr", "sq", "hq", "sd"};
        for (int i = 0; i < hashes.size(); ++i) {
            QCOMPARE(plan[i + 2].hash, hashes[i]);
            QCOMPARE(plan[i + 2].effect, Effect::None);
        }
        QCOMPARE(plan[8].quality, Quality::Automatic);
        QVERIFY(plan[8].originPage.isEmpty());
        QCOMPARE(plan[9].originPage, QString("356753938"));
        QVERIFY(plan[9].resolvedQuality.isEmpty());
        const auto strict = PlaybackSourcePlan::catalog("original", privileges, Quality::Flac,
                                                        Effect::None, false, true);
        QCOMPARE(strict.size(), 2);
        QCOMPARE(strict[0].hash, QString("sq"));
        QCOMPARE(strict[1].quality, Quality::Automatic);
        QCOMPARE(strict[1].originPage, QString("356753938"));
        const auto noViper = PlaybackSourcePlan::catalog(
            "original", privileges, Quality::ViperAtmos, Effect::None, true, false);
        QCOMPARE(noViper.size(), 6);
        QCOMPARE(noViper[0].quality, Quality::HiRes);
        auto incomplete = privileges;
        incomplete["variants"] = QJsonArray{QJsonObject{{"quality", "flac"}, {"hash", "sq"}}};
        const auto missing = PlaybackSourcePlan::catalog("original", incomplete, Quality::HiRes,
                                                         Effect::None, true, true);
        QCOMPARE(missing.size(), 3);
        QCOMPARE(missing[0].quality, Quality::Flac);
        QVERIFY(missing[1].resolvedQuality.isEmpty());
        const auto unknown =
            PlaybackSourcePlan::catalog("original", {}, Quality::HiRes, Effect::None, false, true);
        QCOMPARE(unknown.size(), 1);
        QVERIFY(unknown[0].resolvedQuality.isEmpty());
        const auto denied =
            PlaybackSourcePlan::catalog("original", privileges, Quality::ViperTape, Effect::None,
                                        true, true, {true, true, false});
        QCOMPARE(denied.size(), 6);
        QCOMPARE(denied[0].quality, Quality::HiRes);
        QVERIFY(PlaybackSourcePlan::catalog("original", privileges, Quality::ViperTape,
                                            Effect::None, false, true, {true, true, false})
                    .isEmpty());
        QCOMPARE(PlaybackSourcePlan::qualityAccessReason(Quality::ViperTape, {}, true),
                 QString("会员权益尚未确认"));
        QCOMPARE(
            PlaybackSourcePlan::qualityAccessReason(Quality::ViperTape, {true, true, false}, true),
            QString("需超级 VIP"));
        QVERIFY(
            PlaybackSourcePlan::catalog({}, privileges, Quality::HiRes, Effect::None, true, true)
                .isEmpty());
    }
    void playbackAndSettingsShareQualityPreference()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("preferences.ini"));
        settings.setValue("playback/compatibilityMode", false);
        ApiClient api;
        PlaybackService playback(api, settings);
        auto *preferences = playback.preferences();
        QCOMPARE(preferences->defaultQuality(), QString("hi_res"));
        QCOMPARE(playback.quality(), QString("hi_res"));
        QVERIFY(!preferences->volumeFade());
        preferences->setVolumeFade(true);
        QVERIFY(preferences->compatibilityMode());
        QVERIFY(!settings.contains("playback/compatibilityMode"));
        QVERIFY(!preferences->setProperty("compatibilityMode", false));
        QVERIFY(preferences->compatibilityMode());
        // Restoring an older backup cannot change the live fixed policy.
        settings.setValue("playback/compatibilityMode", false);
        QVERIFY(preferences->compatibilityMode());
        preferences->setQueueMode("single");
        preferences->setDefaultQuality("flac");
        playback.playFromSelection({track(0), track(1), track(2)}, 1, "Selection", "selection",
                                   true);
        QCOMPARE(playback.queue()->rowCount(), 1);
        QCOMPARE(playback.currentTrack().key(), track(1).key());
        QCOMPARE(playback.quality(), QString("flac"));
        QSignalSpy savedQuality(preferences, &PlaybackPreferences::defaultQualityChanged);
        playback.setQuality("standard");
        QCOMPARE(savedQuality.count(), 1);
        QCOMPARE(preferences->defaultQuality(), QString("standard"));
        playback.playFromSelection({track(0), track(1), track(2)}, 0, "All", "all", false);
        QCOMPARE(playback.queue()->rowCount(), 3);
        QCOMPARE(playback.quality(), QString("standard"));
        preferences->setDefaultQuality("hi_res");
        QCOMPARE(playback.quality(), QString("hi_res"));
        QCOMPARE(savedQuality.count(), 2);
        playback.setQuality("bogus");
        playback.setQuality("viper_tape");
        QCOMPARE(savedQuality.count(), 2);
        preferences->setViperQualityEnabled(true);
        preferences->setDefaultQuality("viper_tape");
        QCOMPARE(preferences->defaultQuality(), QString("viper_tape"));
        QCOMPARE(playback.quality(), QString("viper_tape"));
        preferences->setViperQualityEnabled(false);
        QCOMPARE(preferences->defaultQuality(), QString("hi_res"));
        preferences->setDefaultQuality("viper_atmos");
        QCOMPARE(preferences->defaultQuality(), QString("hi_res"));
        QCOMPARE(preferences->volumeFadeMs(), 400);
        for (const int duration : {0, 50, 100, 250, 400, 1000, 3000}) {
            preferences->setVolumeFadeMs(duration);
            QCOMPARE(preferences->volumeFadeMs(), duration);
            PlaybackPreferences saved(settings);
            QCOMPARE(saved.volumeFadeMs(), duration);
        }
        preferences->setVolumeFadeMs(-1);
        QCOMPARE(preferences->volumeFadeMs(), 0);
        preferences->setVolumeFadeMs(3001);
        QCOMPARE(preferences->volumeFadeMs(), 3000);
        preferences->setVolumeFadeMs(100);
        playback.setQuality("standard");
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
        settings.sync();
        EchoMusic::SettingsStore restored(directory.filePath("preferences.ini"));
        PlaybackPreferences reopened(restored);
        QVERIFY(reopened.volumeFade());
        QCOMPARE(reopened.volumeFadeMs(), 100);
        QCOMPARE(reopened.queueMode(), QString("single"));
        QCOMPARE(reopened.defaultQuality(), QString("standard"));
        QVERIFY(!reopened.viperQualityEnabled());
        QVERIFY(reopened.compatibilityMode());
        QVERIFY(!settings.contains("playback/compatibilityMode"));
    }
    void audibleTransitionNoticeUsesActualModeAndRoundedTimes()
    {
        const auto format = [](const QString &mode, double overlap, double start) {
            return TrackTransitionControllerTestAccess::formatNotice(
                {{"transition", QJsonObject{{"mode", mode}, {"overlap_secs", overlap}}},
                 {"time", start}});
        };
        QCOMPARE(format("automix-pro", 4.26, 12.04), QString("节奏融合 · 4.3 秒 · 跳过 12 秒"));
        QCOMPARE(format("automix-basic", 6, 0), QString("自然衔接 · 6 秒"));
        QCOMPARE(format("fade", 0.01, 0.01), QString("淡入淡出"));
        QCOMPARE(format("gapless", 7, 2.26), QString("直接衔接 · 跳过 2.3 秒"));
        QCOMPARE(format("fade", -1, -3), QString("淡入淡出"));
        QVERIFY(format("none", 4, 5).isEmpty());
        QVERIFY(format("unknown", 4, 5).isEmpty());
        QVERIFY(TrackTransitionControllerTestAccess::formatNotice({}).isEmpty());
    }
    void playbackFadesIntegrateWithManualTransitions_data()
    {
        QTest::addColumn<bool>("enabled");
        QTest::addColumn<QString>("mode");
        QTest::addColumn<int>("durationMs");
        QTest::newRow("default-off") << false << QString("none") << 500;
        for (const int duration : {0, 100, 250, 400})
            QTest::newRow(qPrintable(QString("none-%1ms").arg(duration)))
                << true << QString("none") << duration;
        for (const auto &mode : {"none", "gapless", "fade", "automix-basic", "automix-pro"})
            QTest::newRow(mode) << true << QString(mode) << 500;
    }
    void playbackFadesIntegrateWithManualTransitions()
    {
        QFETCH(bool, enabled);
        QFETCH(QString, mode);
        QFETCH(int, durationMs);
        const bool fades = enabled && durationMs > 0 && mode == "none";
        QTemporaryDir directory;
        PlaybackTracks tracks;
        for (int index = 0; index < 3; ++index) {
            const auto path = directory.filePath(QString("silence%1.wav").arg(index));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QDataStream stream(&file);
            stream.setByteOrder(QDataStream::LittleEndian);
            constexpr quint32 bytes = 48000 * 30 * 4;
            stream.writeRawData("RIFF", 4);
            stream << quint32(36 + bytes);
            stream.writeRawData("WAVEfmt ", 8);
            stream << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
                   << quint16(4) << quint16(16);
            stream.writeRawData("data", 4);
            stream << bytes;
            file.write(QByteArray(bytes, '\0'));
            file.close();
            auto song = track(index);
            song.localPath = path;
            song.durationMs = 30000;
            tracks.append(song);
        }
        EchoMusic::SettingsStore settings(directory.filePath("preferences.ini"));
        ApiClient api;
        PlaybackService playback(api, settings, nullptr, directory.filePath("playback.sqlite"));
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        QSignalSpy native(&PlaybackServiceTestAccess::engine(playback),
                          &AudioEngine::eventReceived);
        QVERIFY(!playback.preferences()->volumeFade());
        playback.preferences()->setVolumeFade(enabled);
        playback.preferences()->setVolumeFadeMs(durationMs);
        playback.transition()->setMode(mode);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(playback), 15000);
        playback.playTracks(tracks, 0, "Fades", "fade-test");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        QTest::qWait(600);
        native.clear();
        playback.next();
        if (fades) {
            QCOMPARE(playback.queue()->currentIndex(), 0);
            QVERIFY(!playback.playing());
            QTest::qWait(durationMs / 4);
            QCOMPARE(playback.queue()->currentIndex(), 0);
        } else {
            // Cold payload hydration may be asynchronous. These paths must
            // bypass fade admission, but need not complete SQL in this call.
            QVERIFY(!PlaybackServiceTestAccess::pauseFadePending(playback));
        }
        QTRY_COMPARE_WITH_TIMEOUT(playback.queue()->currentIndex(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        int fadePauses = 0;
        for (const auto &entry : native) {
            const auto event = entry[0].toJsonObject();
            if (event.value("event") == "state-change" &&
                event.value("fade_request_id").toInteger() > 0)
                ++fadePauses;
        }
        QCOMPARE(fadePauses, fades ? 1 : 0);
        if (fades && durationMs == 500) {
            QTest::qWait(600);
            // Replacing the source during fade-out must still finish the pause.
            playback.pause();
            QTest::qWait(100);
            QVERIFY(PlaybackServiceTestAccess::pauseFadePending(playback));
            playback.setQuality("higher");
            QTRY_VERIFY_WITH_TIMEOUT(!playback.loading() &&
                                         !PlaybackServiceTestAccess::nativePlaying(playback) &&
                                         !PlaybackServiceTestAccess::pauseFadePending(playback),
                                     5000);
            QTest::qWait(200);
            const auto pausedAt = playback.positionMs();
            QTest::qWait(550);
            QCOMPARE(playback.positionMs(), pausedAt);
            playback.play();
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 5000);
            QTest::qWait(600);
            // A source choice supersedes a skip without leaving the output muted.
            playback.next();
            QTest::qWait(100);
            QVERIFY(PlaybackServiceTestAccess::pauseFadePending(playback));
            playback.setQuality("flac");
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 5000);
            QTest::qWait(650);
            QCOMPARE(playback.queue()->currentIndex(), 1);
            QVERIFY(playback.playing());
            // Reversing a pause must retire its delayed completion.
            playback.pause();
            QVERIFY(!playback.playing());
            QTest::qWait(100);
            playback.toggle();
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 5000);
            QTest::qWait(650);
            QVERIFY(playback.playing());
            QCOMPARE(playback.queue()->currentIndex(), 1);
            // Editing volume cancels the ramp without losing the pause intent.
            playback.pause();
            QTest::qWait(100);
            playback.setVolume(72);
            QTRY_VERIFY_WITH_TIMEOUT(!PlaybackServiceTestAccess::nativePlaying(playback), 5000);
            QCOMPARE(playback.volume(), 72.);
            playback.play();
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 5000);
            QTest::qWait(600);
            // A newer direction replaces the pending skip and executes once.
            playback.next();
            QTest::qWait(100);
            playback.previous();
            QTRY_COMPARE_WITH_TIMEOUT(playback.queue()->currentIndex(), 0, 5000);
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
            QTest::qWait(600);
            playback.next();
            playback.stop();
            QTest::qWait(650);
            QCOMPARE(playback.queue()->currentIndex(), 0);
            QVERIFY(!playback.playing());
            // Selecting another source retires the old skip completion.
            playback.playIndex(1);
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
            QTest::qWait(600);
            playback.next();
            playback.playIndex(0);
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
            QTest::qWait(650);
            QCOMPARE(playback.queue()->currentIndex(), 0);
            // EOF inside a longer pause fade must not trigger automatic next.
            playback.preferences()->setVolumeFadeMs(3000);
            playback.seek(29000);
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() >= 28900, 5000);
            playback.pause();
            QTRY_VERIFY_WITH_TIMEOUT(!PlaybackServiceTestAccess::nativePlaying(playback), 5000);
            QTest::qWait(1500);
            QCOMPARE(playback.queue()->currentIndex(), 0);
            QVERIFY(!playback.playing());
        }
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void outputModeFormatChangeInvalidatesPreparationWithoutChangingTrackOrMediaIntent()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        QTRY_VERIFY_WITH_TIMEOUT(PlaybackServiceTestAccess::ready(playback), 15000);
        PlaybackServiceTestAccess::holdNativeEvents(playback);
        PlaybackServiceTestAccess::prepareHistoryStart(playback, track(0), "local", true);
        PlaybackServiceTestAccess::loaded(playback);
        PlaybackServiceTestAccess::acknowledge(playback, true);
        auto &transition = *playback.transition();
        const auto sequence = PlaybackServiceTestAccess::audioSequence(playback);
        const auto current = playback.currentTrack().key();
        const auto mode = transition.mode();
        const auto index = playback.queue()->currentIndex();
        TrackTransitionControllerTestAccess::seedResolved(transition);
        PlaybackServiceTestAccess::outputFormatChanged(playback, sequence + 1);
        QVERIFY(TrackTransitionControllerTestAccess::prepared(transition));
        PlaybackServiceTestAccess::outputFormatChanged(playback, sequence);
        QVERIFY(!TrackTransitionControllerTestAccess::prepared(transition));
        QCOMPARE(playback.currentTrack().key(), current);
        QCOMPARE(playback.queue()->currentIndex(), index);
        QCOMPARE(PlaybackServiceTestAccess::audioSequence(playback), sequence);
        QCOMPARE(transition.mode(), mode);
        QVERIFY(PlaybackServiceTestAccess::loaded(static_cast<const PlaybackService &>(playback)));
        QVERIFY(playback.playing());
        QTRY_COMPARE(PlaybackServiceTestAccess::publishedMediaPlaying(playback), 1);
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void resumeKeepsOutputVolume_data()
    {
        QTest::addColumn<bool>("fade");
        QTest::newRow("playback-fade") << true;
        QTest::newRow("15s-transition-only") << false;
    }
    void resumeKeepsOutputVolume()
    {
        QFETCH(bool, fade);
        QTemporaryDir dir;
        PlaybackTracks tracks;
        for (int i = 0; i < (fade ? 1 : 2); ++i) {
            auto song = track(i);
            song.localPath = dir.filePath(QString("tone%1.wav").arg(i));
            song.durationMs = 45000;
            // Very low levels. The louder second tone makes the overlap observable.
            writeTone(song.localPath, 45, i ? 660 : 440, i ? 16 : 4);
            tracks.append(song);
        }
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
            return std::function<void()>([] {});
        });
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"));
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        QVERIFY(!playback.preferences()->volumeFade());
        if (fade)
            playback.preferences()->setVolumeFade(true);
        else {
            playback.transition()->setMode("fade");
            playback.transition()->setFadeSeconds(15);
        }
        playback.setVolume(10);
        QSignalSpy notices(playback.transition(), &TrackTransitionController::notice);
        double rms = -1, maxRms = 0;
        QObject listener;
        connect(playback.spectrum(), &PlayerSpectrum::frameReady, &listener,
                [&](quint64, const SpectrumFrameData &frame) {
                    if (frame.state == "playing" && frame.sampleRate > 0) {
                        rms = frame.rms;
                        maxRms = qMax(maxRms, rms);
                    }
                });
        QVERIFY(playback.spectrum()->subscribe(&listener, {}));
        playback.playTracks(tracks, 0, "Resume", "resume-volume");
        QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 650 && rms > 0, 15000);
        if (!fade) {
            playback.seek(26000);
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() >= 26500, 5000);
        }
        const double initial = rms;
        const auto resume = [&] {
            playback.toggle();
            QTRY_VERIFY_WITH_TIMEOUT(!PlaybackServiceTestAccess::nativePlaying(playback), 5000);
            const auto paused = playback.positionMs();
            maxRms = 0;
            rms = -1;
            playback.toggle();
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > paused + 650 && rms >= 0, 5000);
        };
        resume();
        qInfo() << "initial, resumed and maximum RMS" << initial << rms << maxRms;
        QVERIFY(maxRms < initial * 1.1);
        QVERIFY(std::abs(rms / initial - 1) < .1);
        if (fade) {
            playback.setVolume(0);
            QTRY_COMPARE(rms, 0.);
            resume();
            QCOMPARE(maxRms, 0.);
        } else {
            // The incoming track owns the clock from the first mixed frame.
            QTRY_COMPARE_WITH_TIMEOUT(notices.size(), 1, 8000);
            QCOMPARE(notices.first().first().toString(), QString("淡入淡出 · 15 秒"));
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() >= 7000 && rms > initial * 1.5, 10000);
            const auto mixed = rms;
            resume();
            qInfo() << "mixed, resumed and maximum RMS" << mixed << rms << maxRms;
            QCOMPARE(playback.queue()->currentIndex(), 1);
            QVERIFY(playback.positionMs() < 15000);
            // The louder incoming signal keeps rising during the measurement.
            QVERIFY(maxRms < mixed * 1.25);
            QVERIFY(rms > mixed * .9);
        }
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void nativePreparedBoundaryRetainsQueueUntilCommit_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("ordinary-gapless-full-track") << QString("none");
        QTest::newRow("silence-trim-transition") << QString("gapless");
        QTest::newRow("fade-with-resume") << QString("fade");
    }
    void nativePreparedBoundaryRetainsQueueUntilCommit()
    {
        QFETCH(QString, mode);
        const bool overlap = mode == "fade";
        // Real local readers/output, with no simulated protocol response. The
        // generated tone is muted; this covers handoff identity, not listening.
        QTemporaryDir dir;
        PlaybackTracks tracks;
        for (int j = 0; j < 2; ++j) {
            const auto path = dir.filePath(QString("tone%1.wav").arg(j));
            const int seconds = overlap ? 45 : 10;
            writeTone(path, seconds, 220 + j * 110, 1000);
            auto t = track(j);
            t.localPath = path;
            // Like a cloud URL, the second source has no declared length.
            // Its duration must come from the incoming reader at handoff.
            t.durationMs = j == 0 ? seconds * 1000 : 0;
            const auto cover = dir.filePath(QString("cover%1.png").arg(j));
            QImage image(32, 32, QImage::Format_RGB32);
            image.fill(j == 0 ? QColor("#d03050") : QColor("#20b060"));
            QVERIFY(image.save(cover));
            t.cover = QUrl::fromLocalFile(cover).toString();
            tracks.append(t);
        }
        EchoMusic::SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api;
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"));
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.preferences()->setVolumeFade(true);
        playback.setVolume(0);
        QSignalSpy notices(playback.transition(), &TrackTransitionController::notice);
        QJsonArray history;
        QList<QColor> accents;
        QList<PlaybackService::ProgressBusyReason> progress;
        bool observedPreparation = false;
        QObject observations;
        connect(&playback, &PlaybackService::historyChanged, &observations,
                [&] { playback.requestHistory(); });
        connect(&playback, &PlaybackService::historyLoaded, &observations,
                [&](const QJsonArray &entries) { history = entries; });
        connect(&PlaybackServiceTestAccess::engine(playback), &AudioEngine::eventReceived,
                &observations, [&](const QJsonObject &event) {
                    if (observedPreparation || event.value("event") != "next-source-prepared" ||
                        !event.value("prepared").toBool())
                        return;
                    observedPreparation = true;
                    QCOMPARE(playback.queue()->currentIndex(), 0);
                    QCOMPARE(playback.currentTrack().key(), tracks[0].key());
                    QCOMPARE(history.size(), 1);
                });
        if (overlap) {
            playback.preferences()->setRememberProgress(true);
            playback.transition()->setFadeSeconds(5);
        }
        playback.transition()->setMode(mode);
        QCOMPARE(notices.size(), 0); // Settings and preparation are not audible boundaries.
        playback.playTracks(tracks, 0, "Transition", "transition-test");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
        QTRY_COMPARE(history.size(), 1);
        QCOMPARE(history[0].toObject()["track"].toObject()["id"].toString(), tracks[0].id);
        QCOMPARE(history[0].toObject()["play_count"].toInteger(), 1);
        QTRY_COMPARE(playback.coverColor(), QColor("#d03050"));
        if (overlap) {
            // Seed an actual checkpoint, then let the mixer finish this song.
            playback.seek(34000);
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() >= 34000, 5000);
        }
        connect(&playback, &PlaybackService::changed, &observations,
                [&] { accents.append(playback.coverColor()); });
        // Inspect the event boundary itself: a queued native adoption can follow
        // preparation before the next polling turn observes the intermediate state.
        QTRY_VERIFY_WITH_TIMEOUT(observedPreparation, 15000);
        QVERIFY(playback.positionMs() > 0);
        if (overlap) {
            // Start inside the five-second fade after native preparation.
            // Neither the queue nor history may advance during repeated passes.
            QSignalSpy seeks(&playback, &PlaybackService::seekCompleted);
            QVERIFY(playback.abLoop()->configure(40500, 41800, true));
            QTRY_VERIFY_WITH_TIMEOUT(seeks.size() >= 3, 8000);
            QCOMPARE(playback.queue()->currentIndex(), 0);
            QCOMPARE(history.size(), 1);
            QCOMPARE(notices.size(), 0);
            QCOMPARE(playback.transition()->mode(), mode);
            QVERIFY(playback.abLoop()->configure(40500, 41800, false));
            observedPreparation = false;
            playback.seek(34000);
            QTRY_VERIFY_WITH_TIMEOUT(observedPreparation, 10000);
        }
        // Only the natural boundary waits for native adoption. Manual selection
        // can first hydrate a cold queue payload from the repository.
        QTRY_COMPARE_WITH_TIMEOUT(playback.currentTrack().key(), tracks[1].key(), 15000);
        QTRY_COMPARE(history.size(), 2);
        QCOMPARE(history[0].toObject()["track"].toObject()["id"].toString(), tracks[1].id);
        QCOMPARE(history[0].toObject()["play_count"].toInteger(), 1);
        QCOMPARE(history[1].toObject()["play_count"].toInteger(), 1);
        QCOMPARE(playback.queue()->currentIndex(), 1);
        QCOMPARE(playback.durationMs(), overlap ? 45000 : 10000);
        QTRY_COMPARE(playback.coverColor(), QColor("#20b060"));
        for (const auto &accent : accents)
            QVERIFY(accent == QColor("#d03050") || accent == QColor("#20b060"));
        const int expectedNotices = mode == "none" ? 0 : 1;
        QTRY_COMPARE(notices.size(), expectedNotices);
        if (overlap)
            QVERIFY(notices.first().first().toString().startsWith("淡入淡出 · "));
        else if (expectedNotices)
            QCOMPARE(notices.first().first().toString(), QString("直接衔接"));
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 5000);
        playback.next();
        QTRY_COMPARE(playback.currentTrack().key(), tracks[0].key());
        QCOMPARE(playback.queue()->currentIndex(), 0);
        QCOMPARE(notices.size(), expectedNotices);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 10000);
        QTRY_COMPARE(history[0].toObject()["track"].toObject()["id"].toString(), tracks[0].id);
        QCOMPARE(history[0].toObject()["play_count"].toInteger(), 2);
        if (overlap) {
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 100, 5000);
            QVERIFY(playback.positionMs() < 2000);
        }
        connect(&playback, &PlaybackService::progressBusyReasonChanged, &observations,
                [&] { progress.append(playback.progressBusyReason()); });
        playback.seek(2000);
        QTRY_VERIFY_WITH_TIMEOUT(progress.contains(PlaybackService::ProgressSeeking), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(playback.progressBusyReason(), PlaybackService::ProgressReady,
                                  5000);
        QVERIFY(progress.contains(PlaybackService::ProgressReady));
        const auto retired = TrackTransitionControllerTestAccess::revision(*playback.transition());
        const bool preparedBefore =
            TrackTransitionControllerTestAccess::prepared(*playback.transition());
        playback.transition()->handleEvent({{"event", "next-source-prepared"},
                                            {"preparation_revision", qint64(retired - 1)},
                                            {"prepared", true}});
        QCOMPARE(TrackTransitionControllerTestAccess::prepared(*playback.transition()),
                 preparedBefore);
        QCOMPARE(notices.size(), expectedNotices);
        // Close while the real decoder is seeking: QML must receive Ready
        // immediately, even though shutdown no longer emits general changed().
        connect(&playback, &PlaybackService::progressBusyReasonChanged, &observations, [&] {
            if (playback.progressBusyReason() == PlaybackService::ProgressSeeking)
                playback.shutdown();
        });
        playback.seek(3000);
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QCOMPARE(playback.progressBusyReason(), PlaybackService::ProgressReady);
        QCOMPARE(progress.last(), PlaybackService::ProgressReady);
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void localEffectBatchImportsCopyRenameAndPreserveDisabledState()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("audio.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        auto *controls = playback.audioControls();
        QList<QUrl> urls;
        for (int index = 0; index < 2; ++index) {
            const auto path = directory.filePath(QString("本地 %1.wav").arg(index));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QDataStream stream(&file);
            stream.setByteOrder(QDataStream::LittleEndian);
            stream.writeRawData("RIFF", 4);
            stream << quint32(36 + 128);
            stream.writeRawData("WAVEfmt ", 8);
            stream << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000)
                   << quint16(2) << quint16(16);
            stream.writeRawData("data", 4);
            stream << quint32(128);
            for (int sample = 0; sample < 64; ++sample)
                stream << qint16(sample == index ? 12000 : 0);
            file.close();
            urls.append(QUrl::fromLocalFile(path));
        }
        const auto invalid = directory.filePath("invalid.wav");
        QFile bad(invalid);
        QVERIFY(bad.open(QIODevice::WriteOnly));
        QVERIFY(bad.write("invalid audio") > 0);
        bad.close();
        urls.append(QUrl::fromLocalFile(invalid));
        QSignalSpy imported(controls, &PlaybackAudioControls::impulseFilesImported);
        QSignalSpy notices(controls, &PlaybackAudioControls::fileNotice);
        controls->importImpulseResponseFiles(urls);
        QVERIFY(controls->importingImpulseResponses());
        controls->importImpulseResponseFiles(urls); // Concurrent clicks do not duplicate the batch.
        QTRY_COMPARE_WITH_TIMEOUT(imported.size(), 1, 15000);
        QVERIFY(!controls->importingImpulseResponses());
        QCOMPARE(controls->impulseResponses().size(), 2);
        QVERIFY(!controls->impulseEnabled());
        QCOMPARE(controls->impulseResponse(),
                 controls->impulseResponses().first().toMap().value("path").toString());
        QVERIFY(notices.last().at(1).toBool());
        for (int index = 0; index < 2; ++index) {
            const auto entry = controls->impulseResponses().at(index).toMap();
            const auto path = entry.value("path").toString();
            QVERIFY(path != urls.at(index).toLocalFile());
            QVERIFY(path.startsWith(controls->effectFilesRoot() + "/local/"));
            QFile source(urls.at(index).toLocalFile()), copy(path);
            QVERIFY(source.open(QIODevice::ReadOnly) && copy.open(QIODevice::ReadOnly));
            QCOMPARE(source.readAll(), copy.readAll());
            QCOMPARE(entry.value("source").toString(), QString("local"));
            QCOMPARE(entry.value("name").toString(), QString("本地 %1").arg(index));
        }
        const auto path = controls->impulseResponses().first().toMap().value("path").toString();
        controls->renameImpulseResponse(path, QStringLiteral(" 新音效.wav "));
        QCOMPARE(controls->impulseResponses().first().toMap().value("name").toString(),
                 QStringLiteral("新音效"));
        controls->renameImpulseResponse(path, "  ");
        QCOMPARE(controls->impulseResponses().first().toMap().value("name").toString(),
                 QStringLiteral("新音效"));
        const auto second = controls->impulseResponses().last().toMap().value("path").toString();
        controls->renameImpulseResponse(second, QStringLiteral("新音效.wav"));
        QCOMPARE(controls->impulseResponses().last().toMap().value("name").toString(),
                 QStringLiteral("新音效 2"));
        controls->renameImpulseResponse(path, QStringLiteral("新音效"));
        QCOMPARE(controls->impulseResponses().first().toMap().value("name").toString(),
                 QStringLiteral("新音效"));
        controls->removeImpulseResponse(path);
        QCOMPARE(controls->impulseResponses().size(), 1);
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(controls->impulseResponse().isEmpty());
        QVERIFY(!controls->impulseEnabled());
        QVERIFY(QFileInfo::exists(urls.first().toLocalFile()));
        controls->importImpulseResponseFiles({QUrl::fromLocalFile(invalid)});
        QTRY_VERIFY_WITH_TIMEOUT(!controls->importingImpulseResponses(), 15000);
        QCOMPARE(controls->impulseResponses().size(), 1);
        QVERIFY(!notices.last().at(1).toBool());
        // Drain an in-flight probe/copy without publishing further catalog state.
        controls->importImpulseResponseFiles(urls);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void outputChoicesExcludeNativeSelectorsAndKeepDefaultHardware()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("audio.ini"));
        settings.setValue("audio/outputDevice", "auto");
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        auto *controls = playback.audioControls();
        QCOMPARE(controls->outputDevice(), QString());
        const QJsonArray devices{
            QJsonObject{{"name", "auto"}, {"description", "Autoselect device"}},
            QJsonObject{{"name", "default"}, {"description", "Default"}},
            QJsonObject{{"name", "null"}, {"description", "Null output"}},
            QJsonObject{{"name", ""}, {"description", "Empty selector"}},
            QJsonObject{{"name", "speaker"}, {"description", "扬声器"}, {"is_default", true}},
            QJsonObject{{"name", "speaker-alias"}, {"description", "扬声器"}},
            QJsonObject{{"name", "USB DAC"}, {"description", ""}}};
        controls->handleEvent({{"event", "audio-device-list-changed"}, {"devices", devices}});
        QCOMPARE(controls->devices().size(), 2);
        QCOMPARE(controls->devices().at(0).toMap().value("name").toString(), QString("speaker"));
        QVERIFY(controls->devices().at(0).toMap().value("is_default").toBool());
        QCOMPARE(controls->devices().at(1).toMap().value("name").toString(), QString("USB DAC"));
        controls->setOutputDevice("USB DAC");
        controls->setOutputDevice("default");
        QCOMPARE(controls->outputDevice(), QString());
        controls->setOutputDevice("speaker");
        QSignalSpy disconnected(controls, &PlaybackAudioControls::selectedOutputDisconnected);
        controls->handleEvent({{"event", "audio-device-list-changed"},
                               {"devices", QJsonArray{devices.at(0)}},
                               {"disconnected_devices", QJsonArray{devices.at(4)}}});
        QVERIFY(controls->devices().isEmpty());
        QCOMPARE(controls->outputDevice(), QString("speaker"));
        QCOMPARE(disconnected.size(), 1);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void outputGainPersistsIndependentlyOfVolumeAndNormalization()
    {
        QTemporaryDir directory;
        const auto file = directory.filePath("gain.ini");
        ApiClient api(DeviceIdentity::temporary());
        for (bool reopen : {false, true}) {
            SettingsStore settings(file);
            PlaybackService playback(api, settings);
            auto *controls = playback.audioControls();
            QCOMPARE(controls->outputGainDb(), reopen ? 3.7 : 0.);
            QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
            QSignalSpy changes(controls, &PlaybackAudioControls::outputGainDbChanged);
            controls->setOutputGainDb(3.71);
            controls->setOutputGainDb(qQNaN());
            QCOMPARE(controls->outputGainDb(), 3.7);
            QCOMPARE(changes.size(), reopen ? 0 : 1);
            controls->setVolumeNormalization(true);
            controls->setTrackLoudness({{"loudness", -10.}, {"peak", -2.}, {"gain", 0.}});
            QCOMPARE(controls->normalizationGainDb(), -4.);
            playback.toggleMute();
            QCOMPARE(playback.volume(), 0.);
            controls->setOutputGainDb(7.);
            QCOMPARE(controls->outputGainDb(), 6.);
            QCOMPARE(playback.volume(), 0.);
            controls->setOutputGainDb(-1.);
            QCOMPARE(controls->outputGainDb(), 0.);
            QCOMPARE(controls->normalizationGainDb(), -4.);
            playback.toggleMute();
            QCOMPARE(playback.volume(), 50.);
            controls->setVolumeNormalization(false);
            controls->setOutputGainDb(3.7);
            QCOMPARE(controls->normalizationGainDb(), 0.);
            QCOMPARE(settings.value("audio/outputGainDb").toDouble(), 3.7);
            settings.sync();
            QSignalSpy closed(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        }
    }
    void loudnessCeilingAndOutputAcknowledgementsPreserveAppliedState()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("audio.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        auto *controls = playback.audioControls();
        QVERIFY(!controls->volumeNormalization());
        controls->setVolumeNormalization(true);
        QVERIFY(controls->volumeNormalization());
        QCOMPARE(controls->referenceLufs(), -14.);
        controls->setTrackLoudness({{"loudness", -30.}, {"peak", -1.}, {"gain", 12.}});
        QCOMPARE(controls->normalizationGainDb(),
                 .5); // Peak, not upstream gain, limits amplification.
        QCOMPARE(playback.volume(), 50.);
        controls->setVolumeNormalization(false);
        QCOMPARE(controls->normalizationGainDb(), 0.);
        controls->setVolumeNormalization(true);
        controls->setTrackLoudness({{"loudness", -10.}, {"peak", -2.}, {"gain", 0.}});
        QCOMPARE(controls->normalizationGainDb(), -4.);
        controls->setTrackLoudness({{"loudness", 0.}, {"peak", 0.}, {"gain", 0.}});
        QCOMPARE(controls->normalizationGainDb(), 0.);
        controls->setOutputDevice("output-a");
        PlaybackAudioControlsTestAccess::pendingOutput(*controls, 11);
        controls->handleEvent({{"event", "output-applied"},
                               {"output_revision", 11},
                               {"output_device", "output-a"},
                               {"exclusive_output", false}});
        QCOMPARE(controls->appliedOutputDevice(), QString("output-a"));
        controls->setOutputDevice("output-b");
        PlaybackAudioControlsTestAccess::pendingOutput(*controls, 12);
        controls->handleEvent(
            {{"event", "control-error"}, {"output_revision", 11}, {"message", "stale"}});
        QCOMPARE(controls->outputDevice(), QString("output-b"));
        controls->handleEvent(
            {{"event", "control-error"}, {"output_revision", 12}, {"message", "unavailable"}});
        QCOMPARE(controls->outputDevice(), QString("output-a"));
        QCOMPARE(settings.value("audio/outputDevice").toString(), QString("output-a"));
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void downloadedAndEmbeddedLyricsUseCppParserAndCancel()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("lyrics.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        auto current = track(1);
        LyricSourceControllerTestAccess::search(sources, api, current);
        LyricSourceControllerTestAccess::seedCandidates(sources);
        LyricSourceControllerTestAccess::seedPreview(sources, 999999, "a");
        const auto document =
            QJsonDocument(
                QJsonObject{{"format", "lrc"},
                            {"encoding", "base64"},
                            {"content",
                             QString::fromLatin1(
                                 QByteArray("[00:01][00:03]Repeated\n[00:02]Verse").toBase64())}})
                .toJson();
        LyricSourceControllerTestAccess::succeed(sources, 999999, document);
        QVERIFY(sources.previewLoading());
        QTRY_VERIFY(!sources.previewLoading());
        QCOMPARE(sources.preview()->rowCount(), 3);
        LyricSourceControllerTestAccess::seedPreview(sources, 999998, "a");
        LyricSourceControllerTestAccess::succeed(sources, 999998, document);
        sources.closeSelection();
        QTest::qWait(30);
        QCOMPARE(sources.preview()->rowCount(), 0);
        sources.updateEmbeddedDocument(current.stableKey(), "Embedded", "Artist",
                                       "[00:01]Hello\n[00:01]你好\n[00:03]Goodbye\n[00:03]再见");
        QTRY_VERIFY(sources.rowCount() > 2);
        sources.updateEmbeddedDocument(current.stableKey(), "Embedded", "Artist", "[00:01]Stale");
        sources.clear();
        QTest::qWait(30);
        QCOMPARE(sources.rowCount(), 0);
        QCOMPARE(sources.preview()->rowCount(), 0);
    }
    void automaticLyricOffersOverlapAndRespectOrder()
    {
        LyricExtensions extensions(nullptr);
        QStringList calls;
        LyricExtensions::Reply release;
        QPointer<QObject> pending;
        auto add = [&](QString name, int order, bool legacy = false) {
            LyricExtensions::Resolver entry;
            entry.key = (legacy ? "plugin/" : "plugin-list/") + QString("test/") + name;
            entry.order = order;
            if (!legacy)
                entry.source = name;
            entry.valid = [] { return true; };
            entry.report = [](const QString &error) { QFAIL(qPrintable(error)); };
            entry.invoke = [&, name](const QString &method, const QVariantMap &, QObject *owner,
                                     LyricExtensions::Reply reply) {
                calls << name + "/" + method;
                if (method == "list")
                    reply(true, QVariantList{QVariantMap{{"id", "one"}, {"title", name}}});
                else if (name == "first")
                    release = reply;
                else if (name == "unused")
                    pending = owner;
                else if (method == "resolve")
                    reply(false, {});
                else
                    reply(true, QVariantMap{{"format", "lrc"}, {"content", "[00:01]Second"}});
            };
            QVERIFY(extensions.add(entry));
        };
        add("first", 1);
        add("legacy", 2, true);
        add("second", 3);
        add("unused", 4);
        for (bool success : {true, false}) {
            calls.clear();
            QString picked;
            extensions.resolve(track(1), false, false, {}, this,
                               [&](auto result) { picked = result.key; });
            QTRY_VERIFY(pending && release);
            QVERIFY(calls.contains("second/load"));
            QVERIFY(!calls.contains("legacy/resolve"));
            QVERIFY(picked.isEmpty());
            release(success, QVariantMap{{"format", "lrc"}, {"content", "[00:01]First"}});
            QTRY_COMPARE(picked,
                         success ? "plugin-list/test/first/one" : "plugin-list/test/second/one");
            QCOMPARE(calls.contains("legacy/resolve"), !success);
            QCOMPARE(calls.count("second/load"), 1);
            QTRY_VERIFY(!pending);
        }
    }
    void automaticLyricOfferSharesDeadline()
    {
        LyricExtensions extensions(nullptr);
        LyricExtensions::Resolver entry;
        entry.key = "plugin-list/test/delayed";
        entry.source = "Delayed";
        entry.valid = [] { return true; };
        int timeouts = 0;
        entry.report = [&](const QString &error) {
            if (error.contains("timed out"))
                ++timeouts;
        };
        QPointer<QObject> loading;
        entry.invoke = [&](const QString &method, const QVariantMap &, QObject *owner,
                           LyricExtensions::Reply reply) {
            if (method == "list")
                QTimer::singleShot(1300, owner, [reply] {
                    reply(true, QVariantList{QVariantMap{{"id", "one"}, {"title", "Late"}}});
                });
            else
                loading = owner;
        };
        QVERIFY(extensions.add(entry));
        QElapsedTimer clock;
        clock.start();
        bool finished = false;
        extensions.resolve(track(1), false, false, {}, this,
                           [&](auto result) { finished = result.key.isEmpty(); });
        QTRY_VERIFY(loading);
        QTRY_VERIFY(finished);
        QVERIFY(clock.elapsed() >= 2450 && clock.elapsed() < 3400);
        QCOMPARE(timeouts, 1);
        QTRY_VERIFY(!loading);
    }
    void rememberedLyricOfferWaitsForListing()
    {
        using Access = LyricSourceControllerTestAccess;
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("offers.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester model(&sources,
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        LyricExtensions::Resolver entry;
        entry.key = "plugin-list/test/local";
        entry.source = "Local";
        entry.automatic = false;
        entry.valid = [] { return true; };
        entry.report = [](const QString &error) { QFAIL(qPrintable(error)); };
        LyricExtensions::Reply list;
        int reads = 0;
        entry.invoke = [&](const QString &method, const QVariantMap &, QObject *,
                           LyricExtensions::Reply reply) {
            if (method == "list")
                list = reply;
            else {
                ++reads;
                reply(true, QVariantMap{{"format", "lrc"}, {"content", "[00:01]Preview"}});
            }
        };
        QVERIFY(sources.extensions()->add(entry));
        auto item = track(1);
        item.hash = QString(32, 'A');
        const auto initial = Access::search(sources, api, item);
        api.cancel(initial);
        Access::seedCandidates(sources);
        Access::rememberOffer(sources, entry.key + "/local");
        const auto offer = [](QString title, bool timed) {
            return QVariantList{QVariantMap{
                {"id", "local"}, {"title", title}, {"wordTimed", timed}, {"scrollable", !timed}}};
        };
        sources.openSelection();
        QTRY_VERIFY(list);
        QCOMPARE(sources.selectedIndex(), -1);
        QCOMPARE(Access::downloadRequest(sources), quint64(0));
        list(true, offer("First", false));
        QTRY_COMPARE(sources.selectedTitle(), "First");
        QTRY_COMPARE(reads, 1);
        QTRY_VERIFY(!sources.previewLoading());
        QCOMPARE(sources.preview()->lineAt(0).value("lineText").toString(), "Preview");
        list = {};
        auto unrelated = entry;
        unrelated.key = "plugin-list/test/other";
        unrelated.invoke = [](const QString &, const QVariantMap &, QObject *,
                              LyricExtensions::Reply reply) { reply(true, QVariantList{}); };
        QVERIFY(sources.extensions()->add(unrelated));
        QTRY_VERIFY(list);
        list(true, offer("Updated", true));
        QTRY_COMPARE(sources.selectedTitle(), "Updated");
        auto row = sources.index(sources.selectedIndex());
        QVERIFY(row.data(Qt::UserRole + 7).toBool());
        QVERIFY(!row.data(Qt::UserRole + 9).toBool());
        QCOMPARE(reads, 1);

        // A provider refresh can remove the version while the dialog stays open.
        list = {};
        sources.extensions()->remove(unrelated.key, unrelated.revision);
        QTRY_VERIFY(list);
        list(true, QVariantList{});
        QCOMPARE(sources.rowCount(), 2);
        QCOMPARE(sources.selectedIndex(), 0);
        QVERIFY(Access::downloadRequest(sources));
        QVERIFY(sources.manual() && sources.currentId().isEmpty());
        sources.closeSelection();
        list = {};
        sources.openSelection();
        QTRY_VERIFY(list);
        QCOMPARE(sources.selectedIndex(), -1);
        list(true, QVariantList{});
        QCOMPARE(sources.selectedIndex(), 0);
        QVERIFY(Access::downloadRequest(sources));
        QVERIFY(sources.manual() && sources.currentId().isEmpty());
        sources.closeSelection();

        // A fast provider can be previewed while the online list is pending.
        list = {};
        sources.openSelection();
        sources.refresh();
        const auto search = Access::searchRequest(sources);
        QVERIFY(search);
        // Deliver the catalog manually after the plugin response. Keep the
        // transport cancellation from settling the lookup on the next turn.
        const QSignalBlocker blockTransport(api);
        api.cancel(search);
        QTRY_VERIFY(list);
        list(true, offer("Plugin first", true));
        QTRY_COMPARE(sources.selectedTitle(), "Plugin first");
        QTRY_COMPARE(reads, 2);
        QTRY_VERIFY(!sources.previewLoading());
        const QByteArray online =
            R"([{"source_id":"host","access_key":"domain-only-key","title":"Online"}])";
        Access::succeed(sources, search, online);
        const auto best = Access::defaultRequest(sources);
        QVERIFY(best);
        api.cancel(best);
        Access::succeed(sources, best, online);
        QCOMPARE(sources.selectedTitle(), "Plugin first");
        QCOMPARE(reads, 2);
        QCOMPARE(Access::downloadRequest(sources), quint64(0));
        QVERIFY(sources.manual() && sources.currentId().isEmpty());
        sources.closeSelection();

        // An explicit online preview survives a late remembered candidate.
        list = {};
        sources.openSelection();
        QTRY_VERIFY(list);
        sources.select(0);
        const auto preview = Access::downloadRequest(sources);
        QVERIFY(preview);
        list(true, offer("Late", true));
        QCOMPARE(sources.selectedTitle(), "Online");
        QCOMPARE(Access::downloadRequest(sources), preview);
        QCOMPARE(reads, 2);
        sources.closeSelection();
        sources.clear();
        api.shutdown();
    }
    void lyricCatalogOrderPreviewCloseAndFreshAutoSelection()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("sources.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester modelTester(
            &sources, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy activated(&sources, &LyricSourceController::activated);
        QSignalSpy notices(&sources, &LyricSourceController::notice);
        // Domain presentation rows, not fabricated upstream protocol samples.
        const auto candidate = [](const QString &id) {
            return QJsonObject{{"source_id", id},
                               {"access_key", "domain-only-key"},
                               {"title", id},
                               {"artist", "Artist"},
                               {"nickname", "Uploader"},
                               {"source_label", "ugc"},
                               {"duration_ms", 4000},
                               {"score", 80},
                               {"word_timed", true},
                               {"scrollable", true}};
        };
        const auto bytes = [](const QJsonArray &rows) { return QJsonDocument(rows).toJson(); };
        const QByteArray lyric =
            R"({"offset_ms":0,"scrollable":true,"lines":[{"text":"Preview","start_ms":0,"duration_ms":1000,"words":[]}]})";
        const auto complete = [&](quint64 id, const QByteArray &payload) {
            QVERIFY(id);
            api.cancel(id);
            LyricSourceControllerTestAccess::succeed(sources, id, payload);
        };
        auto lyricTrack = track(1);
        lyricTrack.hash = QString(32, QLatin1Char('1'));
        sources.load(lyricTrack);
        complete(LyricSourceControllerTestAccess::searchRequest(sources), bytes({candidate("a")}));
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(sources.currentId(), QString("a"));
        sources.openSelection();
        complete(LyricSourceControllerTestAccess::searchRequest(sources),
                 bytes({candidate("a"), candidate("b")}));
        QVERIFY(sources.loading());
        QCOMPARE(LyricSourceControllerTestAccess::downloadRequest(sources), quint64(0));
        complete(LyricSourceControllerTestAccess::defaultRequest(sources), bytes({candidate("b")}));
        QCOMPARE(sources.index(0).data(Qt::UserRole + 1).toString(), QString("b"));
        QCOMPARE(sources.selectedIndex(), 1);
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(activated.size(), 1);
        sources.select(0);
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(activated.size(), 1);
        sources.applySelected();
        QCOMPARE(sources.currentId(), QString("b"));
        QVERIFY(sources.manual());
        QCOMPARE(notices.size(), 1);
        sources.closeSelection();
        QCOMPARE(sources.preview()->rowCount(), 0);
        sources.openSelection();
        QCOMPARE(sources.selectedIndex(), 0);
        QCOMPARE(sources.preview()->rowCount(), 1);
        sources.refresh();
        complete(LyricSourceControllerTestAccess::searchRequest(sources),
                 bytes({candidate("a"), candidate("b")}));
        complete(LyricSourceControllerTestAccess::defaultRequest(sources), bytes({candidate("b")}));
        const auto abandoned = LyricSourceControllerTestAccess::downloadRequest(sources);
        QVERIFY(abandoned);
        sources.closeSelection();
        complete(abandoned, lyric);
        QCOMPARE(sources.preview()->rowCount(), 0);
        QCOMPARE(activated.size(), 2);
        sources.openSelection();
        sources.refresh();
        complete(LyricSourceControllerTestAccess::searchRequest(sources),
                 bytes({candidate("a"), candidate("b")}));
        const auto defaultRequest = LyricSourceControllerTestAccess::defaultRequest(sources);
        api.cancel(defaultRequest);
        LyricSourceControllerTestAccess::fail(sources, defaultRequest);
        QVERIFY(!sources.loading());
        QCOMPARE(sources.currentId(), QString("b"));
        QVERIFY(!sources.errorMessage().isEmpty());
        sources.restoreAuto();
        complete(LyricSourceControllerTestAccess::searchRequest(sources), bytes({candidate("a")}));
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(sources.currentId(), QString("a"));
        QVERIFY(!sources.manual());
        sources.load(track(2));
        complete(abandoned, lyric);
        QCOMPARE(sources.preview()->rowCount(), 0);
        sources.clear();
    }
    void lyricKeywordSearchKeepsActivationIdentityAndRestoresFreshKeys()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("keywords.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester modelTester(
            &sources, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy activated(&sources, &LyricSourceController::activated);
        const auto candidate = [](const QString &id) {
            return QJsonObject{{"source_id", id},       {"access_key", "ephemeral-domain-key"},
                               {"title", id},           {"artist", "Artist"},
                               {"source_label", "ugc"}, {"duration_ms", 4000},
                               {"score", 80},           {"word_timed", true},
                               {"scrollable", true}};
        };
        const QByteArray lyric =
            R"({"offset_ms":0,"scrollable":true,"lines":[{"text":"Preview","start_ms":0,"duration_ms":1000,"words":[]}]})";
        const auto complete = [&](quint64 id, const QByteArray &payload) {
            QVERIFY(id);
            api.cancel(id);
            LyricSourceControllerTestAccess::succeed(sources, id, payload);
        };
        const auto rows = [&](quint64 id, const QStringList &ids) {
            QJsonArray values;
            for (const auto &value : ids)
                values.append(candidate(value));
            complete(id, QJsonDocument(values).toJson());
        };
        auto original = track(1);
        original.hash = QString(32, '1');
        original.artist = "Original Artist";
        sources.load(original);
        QCOMPARE(sources.searchTitle(), original.title);
        QCOMPARE(sources.searchArtist(), original.artist);
        rows(LyricSourceControllerTestAccess::searchRequest(sources), {"auto"});
        completeLyricPreview(sources, api, lyric);
        sources.openSelection();
        rows(LyricSourceControllerTestAccess::searchRequest(sources), {"auto"});
        rows(LyricSourceControllerTestAccess::defaultRequest(sources), {"auto"});
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(activated.size(), 1);
        sources.setSearchTitle("  晴天  ");
        sources.setSearchArtist(" 周杰伦 ");
        sources.search();
        auto request = LyricSourceControllerTestAccess::searchRequest(sources);
        QCOMPARE(ApiClientTestAccess::query(api, request),
                 (QJsonObject{{"keywords", "周杰伦 - 晴天"},
                              {"duration_ms", 4000},
                              {"all_candidates", true}}));
        QCOMPARE(sources.rowCount(), 0);
        QCOMPARE(sources.preview()->rowCount(), 0);
        rows(request, {"custom"});
        QCOMPARE(LyricSourceControllerTestAccess::defaultRequest(sources), quint64(0));
        QVERIFY(!sources.index(0).data(Qt::UserRole + 11).toBool());
        auto stalePreview = LyricSourceControllerTestAccess::downloadRequest(sources);
        sources.search();
        const auto staleSearch = LyricSourceControllerTestAccess::searchRequest(sources);
        sources.search();
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        complete(stalePreview, lyric);
        rows(staleSearch, {"stale"});
        QCOMPARE(sources.rowCount(), 0);
        rows(request, {"custom"});
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(sources.currentId(), QString("auto"));
        QCOMPARE(activated.size(), 1);
        QVERIFY(!sources.manual());
        sources.applySelected();
        QCOMPARE(sources.currentId(), QString("custom"));
        QCOMPARE(activated.size(), 2);
        QCOMPARE(activated.last().at(1).toString(), original.key());
        QVERIFY(sources.manual());
        for (const auto &key : settings.allKeys())
            QVERIFY(!settings.value(key).toString().contains("ephemeral-domain-key"));
        sources.closeSelection();
        sources.openSelection();
        QCOMPARE(sources.searchTitle(), original.title);
        QCOMPARE(sources.searchArtist(), original.artist);
        QCOMPARE(LyricSourceControllerTestAccess::searchRequest(sources), quint64(0));
        QCOMPARE(LyricSourceControllerTestAccess::defaultRequest(sources), quint64(0));
        QCOMPARE(sources.rowCount(), 2);
        QCOMPARE(sources.index(sources.selectedIndex()).data(Qt::UserRole + 1).toString(),
                 QString("custom"));
        if (LyricSourceControllerTestAccess::downloadRequest(sources))
            completeLyricPreview(sources, api, lyric);
        sources.applySelected(); // Re-applying the remembered row keeps its query.
        sources.closeSelection();
        sources.load(original);
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        QCOMPARE(ApiClientTestAccess::query(api, request).value("keywords").toString(),
                 QString("周杰伦 - 晴天"));
        rows(request, {"custom"});
        completeLyricPreview(sources, api, lyric);
        QCOMPARE(sources.currentId(), QString("custom"));
        sources.openSelection();
        sources.restoreAuto();
        rows(LyricSourceControllerTestAccess::searchRequest(sources), {"auto"});
        completeLyricPreview(sources, api, lyric);
        QVERIFY(!sources.manual());
        QVERIFY(settings.allKeys().isEmpty());
        sources.closeSelection();
        sources.load(original);
        const auto automatic = LyricSourceControllerTestAccess::searchRequest(sources);
        sources.openSelection();
        sources.setSearchTitle(" 晴天 ");
        sources.setSearchArtist("  ");
        sources.search();
        QCOMPARE(LyricSourceControllerTestAccess::searchRequest(sources), automatic);
        rows(automatic, {"auto"});
        if (const auto download = LyricSourceControllerTestAccess::downloadRequest(sources))
            complete(download, lyric);
        QCOMPARE(sources.currentId(), QString("auto"));
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        QCOMPARE(ApiClientTestAccess::query(api, request).value("keywords").toString(),
                 QString("晴天"));
        rows(request, {});
        QCOMPARE(sources.rowCount(), 0);
        sources.setSearchTitle(" ");
        sources.setSearchArtist("周杰伦");
        sources.search();
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        QCOMPARE(ApiClientTestAccess::query(api, request).value("keywords").toString(),
                 QString("周杰伦"));
        api.cancel(request);
        LyricSourceControllerTestAccess::fail(sources, request);
        QCOMPARE(sources.errorMessage(), QString("搜索失败，请重试"));
        sources.setSearchArtist("  ");
        QVERIFY(!sources.canSearch());
        sources.search();
        QCOMPARE(LyricSourceControllerTestAccess::searchRequest(sources), quint64(0));
        sources.setSearchTitle("Stale");
        sources.search();
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        auto next = original;
        next.id = "next";
        next.hash = QString(32, '2');
        next.title = "Next Song";
        sources.load(next);
        QCOMPARE(sources.searchTitle(), next.title);
        rows(request, {"stale"});
        QCOMPARE(sources.rowCount(), 0);
        api.advanceSession();
        QVERIFY(sources.searchTitle().isEmpty());
        QVERIFY(sources.searchArtist().isEmpty());
        QVERIFY(!sources.loading());
    }
    void lyricAutomaticFallbackPreservesQueryModeIdentityAndManualPriority()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("fallback.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester modelTester(
            &sources, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy activated(&sources, &LyricSourceController::activated);
        // Canonical-domain application inputs, never claimed as upstream samples.
        const auto candidate = [](const QString &id) {
            return QJsonObject{{"source_id", id},       {"access_key", "ephemeral-domain-key"},
                               {"title", id},           {"artist", "Artist"},
                               {"source_label", "ugc"}, {"duration_ms", 4000},
                               {"score", 80},           {"word_timed", true},
                               {"scrollable", true}};
        };
        const QByteArray lyric =
            R"({"offset_ms":0,"scrollable":true,"lines":[{"text":"Fallback","start_ms":0,"duration_ms":1000,"words":[]}]})";
        const auto complete = [&](quint64 id, const QByteArray &payload) {
            QVERIFY(id);
            api.cancel(id);
            LyricSourceControllerTestAccess::succeed(sources, id, payload);
        };
        const auto rows = [&](quint64 id, const QStringList &ids) {
            QJsonArray values;
            for (const auto &value : ids)
                values.append(candidate(value));
            complete(id, QJsonDocument(values).toJson());
        };
        const auto searchId = [&] {
            return LyricSourceControllerTestAccess::searchRequest(sources);
        };
        const auto defaultId = [&] {
            return LyricSourceControllerTestAccess::defaultRequest(sources);
        };
        const auto finishPreview = [&] { completeLyricPreview(sources, api, lyric); };
        auto original = track(1);
        original.hash = QString(32, '1');
        original.title = " Song ";
        original.artist = " Artist ";
        sources.load(original);
        QCOMPARE(ApiClientTestAccess::query(api, searchId()).value("hash").toString(),
                 original.hash);
        sources.setSearchTitle("Dialog draft");
        sources.setSearchArtist("Unrelated");
        rows(searchId(), {});
        QCOMPARE(ApiClientTestAccess::query(api, searchId()),
                 (QJsonObject{{"keywords", "Artist - Song"},
                              {"duration_ms", 4000},
                              {"all_candidates", false}}));
        rows(searchId(), {"best"});
        QCOMPARE(defaultId(), quint64(0));
        finishPreview();
        QCOMPARE(sources.currentId(), QString("best"));
        QCOMPARE(activated.last().at(1).toString(), original.key());
        QVERIFY(!sources.manual());
        QVERIFY(settings.allKeys().isEmpty());
        sources.openSelection();
        rows(searchId(), {});
        QCOMPARE(ApiClientTestAccess::query(api, searchId()).value("all_candidates").toBool(),
                 true);
        rows(searchId(), {"other", "best"});
        QCOMPARE(ApiClientTestAccess::query(api, defaultId()),
                 (QJsonObject{{"keywords", "Artist - Song"},
                              {"duration_ms", 4000},
                              {"all_candidates", false}}));
        rows(defaultId(), {"best"});
        QCOMPARE(sources.index(0).data(Qt::UserRole + 1).toString(), QString("best"));
        QVERIFY(sources.index(0).data(Qt::UserRole + 11).toBool());
        finishPreview();
        QCOMPARE(activated.size(), 1);
        sources.select(1);
        finishPreview();
        sources.applySelected();
        QCOMPARE(sources.currentId(), QString("other"));
        QVERIFY(sources.manual());
        sources.closeSelection();
        sources.openSelection();
        QCOMPARE(searchId(), quint64(0)); // Reuse the automatic fallback catalog.
        QCOMPARE(sources.index(sources.selectedIndex()).data(Qt::UserRole + 1).toString(),
                 QString("other"));
        sources.refresh();
        rows(searchId(), {});
        rows(searchId(), {"best"});
        rows(defaultId(), {"best"});
        QCOMPARE(sources.rowCount(), 2); // Remembered selection survives a new auto list.
        QCOMPARE(sources.index(sources.selectedIndex()).data(Qt::UserRole + 1).toString(),
                 QString("other"));
        finishPreview();
        sources.applySelected();
        sources.closeSelection();
        sources.load(original);
        QCOMPARE(ApiClientTestAccess::query(api, searchId()).value("keywords").toString(),
                 QString("Artist - Song"));
        rows(searchId(), {"other"});
        QCOMPARE(defaultId(), quint64(0));
        finishPreview();
        QCOMPARE(sources.currentId(), QString("other"));
        const auto activatedBeforeMissing = activated.size();
        sources.load(original);
        rows(searchId(), {"best"});
        QCOMPARE(activated.size(), activatedBeforeMissing);
        QVERIFY(sources.manual());
        QVERIFY(sources.currentId().isEmpty());
        QCOMPARE(sources.selectedIndex(), -1);
        QVERIFY(!sources.errorMessage().isEmpty());
        QVERIFY(!settings.allKeys().isEmpty());
        sources.restoreAuto();
        QVERIFY(ApiClientTestAccess::query(api, searchId()).contains("hash"));
        rows(searchId(), {});
        rows(searchId(), {"best"});
        finishPreview();
        QCOMPARE(sources.currentId(), QString("best"));
        QVERIFY(!sources.manual());
        QVERIFY(settings.allKeys().isEmpty());
        sources.openSelection();
        rows(searchId(), {});
        const auto closedRequest = searchId();
        sources.closeSelection();
        rows(closedRequest, {"obsolete"});
        QCOMPARE(sources.rowCount(), 0);
        QCOMPARE(sources.currentId(), QString("best"));
        sources.load(original);
        rows(searchId(), {});
        const auto staleRequest = searchId();
        auto next = original;
        next.id = "next";
        next.hash = QString(32, '2');
        sources.load(next);
        rows(staleRequest, {"obsolete"});
        QCOMPARE(sources.rowCount(), 0);
        auto request = searchId();
        api.cancel(request);
        LyricSourceControllerTestAccess::fail(sources, request);
        QCOMPARE(searchId(), quint64(0));
        QCOMPARE(defaultId(), quint64(0));
        QVERIFY(!sources.errorMessage().isEmpty()); // Error is not an empty-match fallback.
        next.title = "  ";
        sources.load(next);
        rows(searchId(), {});
        QCOMPARE(searchId(), quint64(0));
        QCOMPARE(sources.rowCount(), 0); // Artist-only is unsafe for auto.
        next.title = "Song";
        next.artist.clear();
        sources.load(next);
        const auto beforeEmptyAuto = activated.size();
        sources.openSelection();
        rows(searchId(), {});
        rows(searchId(), {});
        QVERIFY(ApiClientTestAccess::query(api, searchId()).contains("hash"));
        QVERIFY(ApiClientTestAccess::query(api, searchId()).value("all_candidates").toBool());
        rows(searchId(), {});
        rows(searchId(), {"preview-only"});
        rows(defaultId(), {});
        finishPreview();
        QCOMPARE(activated.size(), beforeEmptyAuto);
        QVERIFY(sources.currentId().isEmpty());
        QCOMPARE(sources.rowCount(), 1);
        sources.closeSelection();
        sources.load(next);
        complete(searchId(), QJsonDocument(QJsonArray{QJsonObject{{"source_id", "unusable"},
                                                                  {"access_key", ""}}})
                                 .toJson());
        QCOMPARE(ApiClientTestAccess::query(api, searchId()).value("keywords").toString(),
                 QString("Song"));
        rows(searchId(), {});
        QCOMPARE(searchId(), quint64(0));
        QCOMPARE(defaultId(), quint64(0));
        QVERIFY(!sources.loading());
        QCOMPARE(sources.state(), QString("empty"));
        sources.load(original);
        rows(searchId(), {});
        request = searchId();
        api.advanceSession();
        rows(request, {"obsolete"});
        QCOMPARE(sources.rowCount(), 0);
        QVERIFY(!sources.loading());
    }
    void lyricContentsSurviveAccountSwitchWithoutSharingCandidateKeys()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("lyrics.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(101, "offline-fixture"));
        LyricSourceController sources(api, settings);
        const auto song = track(1);
        sources.load(song);
        LyricSourceControllerTestAccess::seedCandidates(sources);
        const auto request = api.capabilities();
        LyricSourceControllerTestAccess::seedPreview(sources, request, "a");
        api.cancel(request);
        LyricSourceControllerTestAccess::succeed(
            sources, request,
            R"({"lines":[{"text":"Cached text","start_ms":1000,"duration_ms":2000,"words":[]}]})");
        QCOMPARE(sources.preview()->rowCount(), 1);
        QVERIFY(api.setAccount(202, "offline-fixture"));
        QCOMPARE(sources.rowCount(), 0);
        QCOMPARE(sources.preview()->rowCount(), 0);
        sources.load(song);
        LyricSourceControllerTestAccess::seedCandidates(sources);
        sources.select(0);
        QCOMPARE(LyricSourceControllerTestAccess::downloadRequest(sources), quint64(0));
        QCOMPARE(sources.preview()->rowCount(), 1);
        sources.load(track(2));
        LyricSourceControllerTestAccess::seedCandidates(sources);
        sources.select(0);
        QCOMPARE(sources.preview()->rowCount(), 0);
    }
    void manualLyricSourceIsSharedAcrossAccounts()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("lyrics.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(101, "offline-fixture"));
        LyricSourceController sources(api, settings);
        PlaybackTrack track;
        track.localPath = "/domain-only/local.flac";
        const QJsonObject lyrics{{"scrollable", true},
                                 {"lines", QJsonArray{QJsonObject{{"text", "shared lyrics"},
                                                                  {"start_ms", 1000},
                                                                  {"duration_ms", 2000},
                                                                  {"words", QJsonArray{}}}}}};
        const auto load = [&] {
            sources.load(track);
            sources.updateEmbedded(track.key(), "Local", "Artist", lyrics);
        };
        load();
        sources.openSelection();
        sources.select(0);
        sources.applySelected();
        QVERIFY(sources.manual());
        for (const auto account : {202ULL, 0ULL, 101ULL}) {
            QVERIFY(api.setAccount(account, account ? "offline-fixture" : ""));
            load();
            QVERIFY(sources.manual());
            QCOMPARE(sources.currentId(), QString("embedded"));
        }
        QSignalSpy applied(&sources, &LyricSourceController::applied);
        QSignalSpy activated(&sources, &LyricSourceController::activated);
        const auto preferenceKeys = settings.allKeys().filter("lyrics/sources/");
        QCOMPARE(preferenceKeys.size(), 1);
        const auto preference = preferenceKeys.first();
        QCOMPARE(settings.value(preference).toString(), QString("embedded"));

        // Restore commits only after automatic matching has produced usable
        // lyrics. A failed request must leave the shared manual choice intact.
        sources.restoreAuto();
        auto request = LyricSourceControllerTestAccess::searchRequest(sources);
        QVERIFY(request);
        QVERIFY(sources.applying());
        QVERIFY(sources.manual());
        api.cancel(request);
        LyricSourceControllerTestAccess::fail(sources, request);
        QVERIFY(!sources.applying());
        QVERIFY(sources.manual());
        QCOMPARE(sources.currentId(), QString("embedded"));
        QCOMPARE(settings.value(preference).toString(), QString("embedded"));
        QCOMPARE(applied.size(), 0);
        QCOMPARE(activated.size(), 0);

        sources.restoreAuto();
        const auto abandoned = LyricSourceControllerTestAccess::searchRequest(sources);
        QVERIFY(abandoned);
        QVERIFY(api.setAccount(202, "offline-fixture"));
        load();
        const auto activatedBeforeStale = activated.size();
        LyricSourceControllerTestAccess::succeed(sources, abandoned, "[]");
        QVERIFY(sources.manual());
        QVERIFY(!sources.applying());
        QCOMPARE(sources.currentId(), QString("embedded"));
        QCOMPARE(settings.value(preference).toString(), QString("embedded"));
        QCOMPARE(activated.size(), activatedBeforeStale);
        QCOMPARE(applied.size(), 0);

        // This fixture has one automatic keyword query and embedded lyrics.
        // Complete that domain response before checking preference removal or
        // changing accounts; changing first would cancel the restore itself.
        sources.restoreAuto();
        request = LyricSourceControllerTestAccess::searchRequest(sources);
        QVERIFY(request);
        QCOMPARE(ApiClientTestAccess::query(api, request).value("keywords").toString(),
                 QString("Artist - Local"));
        QVERIFY(sources.manual());
        QCOMPARE(settings.value(preference).toString(), QString("embedded"));
        api.cancel(request);
        LyricSourceControllerTestAccess::succeed(sources, request, "[]");
        QVERIFY(!sources.applying());
        QVERIFY(!sources.loading());
        QVERIFY(!sources.previewLoading());
        QVERIFY(!sources.manual());
        QCOMPARE(sources.currentId(), QString("embedded"));
        QCOMPARE(applied.size(), 1);
        QCOMPARE(activated.size(), activatedBeforeStale + 1);
        QVERIFY(settings.allKeys().filter("lyrics/sources/").isEmpty());
        QVERIFY(api.setAccount(101, "offline-fixture"));
        load();
        QVERIFY(!sources.manual());
        QVERIFY(settings.allKeys().filter("lyrics/sources/").isEmpty());
    }
    void embeddedLyricsKeepManualPriorityAndOrderedMetadataFallback()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("lyrics.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester tester(&sources,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy active(&sources, &LyricSourceController::activated);
        PlaybackTrack track;
        track.id = "embedded-domain";
        track.hash = QString(32, 'A');
        track.title = "Catalog";
        track.artist = "Artist";
        track.durationMs = 5000;
        const QJsonObject lyric{{"scrollable", true},
                                {"offset_ms", 0},
                                {"lines", QJsonArray{QJsonObject{{"text", "内嵌歌词"},
                                                                 {"start_ms", 1000},
                                                                 {"duration_ms", 2000},
                                                                 {"words", QJsonArray{}}}}}};
        const auto finish = [&](quint64 request, const QByteArray &payload) {
            QVERIFY(request);
            api.cancel(request);
            LyricSourceControllerTestAccess::succeed(sources, request, payload);
        };
        const auto search = [&] { return LyricSourceControllerTestAccess::searchRequest(sources); };
        sources.load(track);
        sources.updateEmbedded("old-track", "Wrong", "Wrong", lyric);
        QCOMPARE(sources.rowCount(), 0);
        sources.updateEmbedded(track.stableKey(), "Embedded title", "Embedded artist", lyric);
        QCOMPARE(sources.rowCount(), 1);
        QVERIFY(sources.loading());
        finish(search(), "[]");
        QCOMPARE(ApiClientTestAccess::query(api, search()).value("keywords").toString(),
                 QString("Artist - Catalog"));
        finish(search(), "[]");
        QCOMPARE(ApiClientTestAccess::query(api, search()).value("keywords").toString(),
                 QString("Embedded artist - Embedded title"));
        finish(search(), "[]");
        QCOMPARE(active.size(), 1);
        QCOMPARE(sources.currentId(), QString("embedded"));
        QVERIFY(!sources.manual());
        sources.openSelection();
        if (search()) {
            finish(search(), "[]");
            finish(search(), "[]");
            finish(search(), "[]");
        }
        sources.select(0);
        sources.applySelected();
        QVERIFY(sources.manual());
        QCOMPARE(sources.preview()->lineAt(0).value("lineText").toString(), QString("内嵌歌词"));
        sources.closeSelection();
        sources.load(track);
        QCOMPARE(search(), 0ULL);
        QVERIFY(sources.manual());
        sources.updateEmbedded(track.stableKey(), "Embedded title", "Embedded artist", lyric);
        QCOMPARE(sources.currentId(), QString("embedded"));
        QVERIFY(!sources.loading());
        sources
            .openSelection(); // The embedded choice remains usable while the online catalog loads.
        sources.select(0);
        sources.applySelected();
        QCOMPARE(search(), 0ULL);
        QCOMPARE(sources.currentId(), QString("embedded"));
        sources.restoreAuto();
        finish(search(), "[]");
        finish(search(), "[]");
        finish(search(), "[]");
        QVERIFY(!sources.manual());
        QCOMPARE(sources.currentId(), QString("embedded"));
        sources.clear();
        QCOMPARE(sources.rowCount(), 0);
        sources.updateEmbedded(track.stableKey(), "Stale", "Stale", lyric);
        QCOMPARE(sources.rowCount(), 0);
        PlaybackTrack masked = track;
        masked.title = "***";
        masked.artist = "*****";
        sources.load(masked);
        sources.updateEmbedded(masked.stableKey(), "Actual title", "Actual artist", lyric);
        QCOMPARE(sources.searchTitle(), QString("Actual title"));
        QCOMPARE(sources.searchArtist(), QString("Actual artist"));
        finish(search(), "[]");
        QCOMPARE(ApiClientTestAccess::query(api, search()).value("keywords").toString(),
                 QString("Actual artist - Actual title"));
        finish(search(), "[]");
        QVERIFY(!sources.loading());
        QCOMPARE(sources.currentId(), QString("embedded"));
        // Plain embedded text never enters the playback timeline.
        sources.clear();
        PlaybackTrack local;
        local.localPath = "/presentation/local.flac";
        sources.load(local);
        auto plain = lyric;
        QJsonArray plainRows;
        for (int row = 0; row < 23; ++row)
            plainRows.append(QJsonObject{{"text", QString::number(row)},
                                         {"start_ms", 0},
                                         {"duration_ms", 0},
                                         {"words", QJsonArray{}}});
        plain["lines"] = plainRows;
        plain["scrollable"] = false;
        sources.updateEmbedded(local.stableKey(), {}, {}, plain);
        QCOMPARE(sources.currentId(), QString("embedded"));
        QCOMPARE(sources.preview()->rowCount(), 23);
        QCOMPARE(sources.previewRows()->rowCount(), 18);
        sources.preview()->setPosition(100000);
        QCOMPARE(sources.preview()->currentIndex(), -1);
    }
    void staticLyricsNeverAcquireATimelineIndex()
    {
        LyricModel lyrics(nullptr);
        const QJsonArray lines{QJsonObject{{"text", "Static one"},
                                           {"start_ms", 0},
                                           {"duration_ms", 0},
                                           {"words", QJsonArray{}}},
                               QJsonObject{{"text", "Static two"},
                                           {"start_ms", 0},
                                           {"duration_ms", 0},
                                           {"words", QJsonArray{}}}};
        QVERIFY(lyrics.replace({{"scrollable", false}, {"offset_ms", 0}, {"lines", lines}}));
        QCOMPARE(lyrics.rowCount(), 2);
        QVERIFY(!lyrics.scrollable());
        lyrics.setPosition(120000);
        QCOMPARE(lyrics.currentIndex(), -1);
        QCOMPARE(lyrics.indexAt(120000), -1);
    }
    void lyricPreviewDoesNotApplyUntilRequestedAndDropsPreviousTrackResults()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("sources.ini"));
        ApiClient api(DeviceIdentity::temporary());
        LyricSourceController sources(api, settings);
        QAbstractItemModelTester modelTester(
            &sources, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy activated(&sources, &LyricSourceController::activated);
        auto lyricTrack = track(1);
        lyricTrack.hash = QString(32, QLatin1Char('1'));
        const auto search = LyricSourceControllerTestAccess::search(sources, api, lyricTrack);
        LyricSourceControllerTestAccess::seedCandidates(sources);
        const auto preview = api.capabilities();
        LyricSourceControllerTestAccess::seedPreview(sources, preview, "a");
        const QByteArray lyrics =
            R"({"offset_ms":0,"lines":[{"text":"A","start_ms":0,"duration_ms":1000,"words":[],"translation":"译文","romanization":"a"}]})";
        LyricSourceControllerTestAccess::succeed(sources, preview, lyrics);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(sources.currentId(), QString("a"));
        QVERIFY(sources.preview()->hasTranslation());
        QVERIFY(sources.preview()->hasRomanization());
        sources.select(1);
        QCOMPARE(activated.size(), 1);
        const auto next = api.capabilities();
        LyricSourceControllerTestAccess::seedPreview(sources, next, "b");
        LyricSourceControllerTestAccess::succeed(sources, next, lyrics);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(sources.currentId(), QString("a"));
        sources.applySelected();
        QCOMPARE(activated.size(), 2);
        QVERIFY(sources.manual());
        QCOMPARE(sources.currentId(), QString("b"));
        sources.restoreAuto();
        LyricSourceControllerTestAccess::seedCandidates(sources);
        const auto restored = api.capabilities();
        LyricSourceControllerTestAccess::seedPreview(sources, restored, "a");
        LyricSourceControllerTestAccess::succeed(sources, restored, lyrics);
        QCOMPARE(activated.size(), 3);
        QCOMPARE(sources.currentId(), QString("a"));
        QVERIFY(!sources.manual());
        LyricSourceControllerTestAccess::search(sources, api, track(2));
        LyricSourceControllerTestAccess::succeed(sources, preview, lyrics);
        QCOMPARE(activated.size(), 3);
        QCOMPARE(sources.preview()->rowCount(), 0);
        api.cancel(search);
        sources.clear();
    }
    void addingToRetainedQueuePreservesActiveIdentityAndAccountScope()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackService playback(api, settings);
        playback.attachLibrary(library, mutations);
        auto *catalog = playback.queueCatalog();
        PlaybackTracks a{track(1), track(2)}, b{track(3), track(4)};
        auto *retained = catalog->activate("source/a", "Source A", a, 1);
        auto *active = catalog->activate("source/b", "Source B", b, 0);
        catalog->setViewIndex(1);
        auto *actions = playback.libraryActions();
        QAbstractItemModelTester tester(actions,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy prepared(actions, &PlaybackLibraryActions::dialogRequested);
        actions->prepareViewedQueue();
        QTRY_COMPARE(prepared.size(), 1);
        actions->setMultiple(true);
        actions->selectAll(true);
        QCOMPARE(actions->selectedCount(), 3);
        QSignalSpy completed(actions, &PlaybackLibraryActions::completed);
        actions->submitSelection();
        QTRY_COMPARE(completed.size(), 1);
        QCOMPARE(catalog->activeModel(), active);
        QCOMPARE(catalog->viewModel(), retained);
        QCOMPARE(active->currentIndex(), 0);
        QCOMPARE(active->rowCount(), 4);
        QCOMPARE(catalog->snapshot().first().tracks.size(), 2);
        QVERIFY(!actions->busy());
        actions->prepareViewedQueue();
        QTRY_COMPARE(prepared.size(), 2);
        actions->setMultiple(true);
        actions->selectAll(true);
        QVERIFY(api.setAccount(1, QStringLiteral("test-only-token")));
        QCOMPARE(actions->selectedCount(), 0);
        QVERIFY(!actions->favorite());
        QVERIFY(api.setAccount(0, QString()));
        QSignalSpy login(actions, &PlaybackLibraryActions::loginRequested);
        actions->toggleFavorite();
        QCOMPARE(login.size(), 1);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void deadlineSurvivesSuspensionAndFinishesOnlyRequestedTrack()
    {
        qint64 now = 100000;
        SleepTimer timer(nullptr, [&] { return now; });
        QSignalSpy actions(&timer, &SleepTimer::actionRequested);
        QVERIFY(!timer.start(0, "pause"));
        QVERIFY(!timer.start(30, "unknown"));
        QVERIFY(timer.start(1, "pause"));
        now += 60500; // No ticks during simulated system sleep.
        QVERIFY(timer.tick("track-a", true));
        QCOMPARE(actions.size(), 1);
        QVERIFY(!timer.active());
        QVERIFY(!timer.tick("track-a", true));
        timer.executionFinished();
        timer.setFinishTrack(true);
        QVERIFY(timer.start(1, "quit"));
        now += 61000;
        QVERIFY(!timer.tick("track-a", true));
        QVERIFY(timer.waiting());
        QVERIFY(timer.trackEnded());
        QCOMPARE(actions.size(), 2);
        QCOMPARE(actions.last()[0].toString(), QString("quit"));
        timer.executionFinished("platform failure");
        QCOMPARE(timer.errorMessage(), QString("platform failure"));
        QVERIFY(timer.start(1, "pause"));
        now += 61000;
        QVERIFY(!timer.tick("track-a", true));
        QVERIFY(timer.tick("track-b", true));
        timer.executionFinished();
        QVERIFY(timer.start(1, "pause"));
        timer.cancel();
        now += 61000;
        QVERIFY(!timer.trackEnded());
        QCOMPARE(actions.size(), 3);
    }
    void contextualNativeConversionKeepsWordTimingAndRejectsStaleTrack()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("lyrics.ini"));
        NativeBridge native;
        LyricModel lyrics(nullptr);
        LyricTextController text(lyrics, native, settings);
        text.setWantTranslation(true);
        text.setWantRomanization(true);
        const auto make = [](const QString &value) {
            QJsonArray words;
            int start = 1000;
            for (auto scalar : value.toUcs4()) {
                const char32_t character = char32_t(scalar);
                words.append(QJsonObject{{"text", QString::fromUcs4(&character, 1)},
                                         {"start_ms", start},
                                         {"duration_ms", 100}});
                start += 100;
            }
            return QJsonObject{{"offset_ms", 0},
                               {"lines", QJsonArray{QJsonObject{{"text", value},
                                                                {"start_ms", 1000},
                                                                {"duration_ms", start - 1000},
                                                                {"words", words}}}}};
        };
        QVERIFY(text.replace(make(QStringLiteral("頭髮😀")), "a"));
        text.setConversion("simplified");
        QTRY_COMPARE_WITH_TIMEOUT(lyrics.data(lyrics.index(0), Qt::UserRole + 1).toString(),
                                  QStringLiteral("头发😀"), 10000);
        const auto words = lyrics.data(lyrics.index(0), Qt::UserRole + 4).toList();
        QCOMPARE(words[2].toMap().value("text").toString(), QStringLiteral("😀"));
        QCOMPARE(words[2].toMap().value("start_ms").toInt(), 1200);
        text.setGlobalOffsetMs(200);
        text.adjustTrackOffset(1);
        text.setPosition(700);
        QCOMPARE(lyrics.currentIndex(), 0);
        QCOMPARE(lyrics.offsetMs(), qint64(-300));
        text.setConversion("traditional");
        text.clear();
        QVERIFY(text.wantTranslation());
        QVERIFY(text.wantRomanization());
        QVERIFY(!lyrics.hasTranslation());
        QVERIFY(!lyrics.hasRomanization());
        QVERIFY(text.replace(make(QStringLiteral("后台")), "b"));
        text.setConversion("none");
        QTest::qWait(150);
        QCOMPARE(lyrics.data(lyrics.index(0), Qt::UserRole + 1).toString(), QStringLiteral("后台"));
        QCOMPARE(lyrics.offsetMs(), qint64(-200));
        QSignalSpy closed(&native, &NativeBridge::closed);
        native.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 10000);
    }
    void traditionalVariantsUseNativeWorkerAndRestorePreference()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("lyrics.ini");
        EchoMusic::SettingsStore settings(path);
        NativeBridge native;
        LyricModel lyrics(nullptr);
        LyricTextController text(lyrics, native, settings);
        const QString input = QStringLiteral(
            "因为这里的群众，峰回路转。才华 著作 梁先生 桥梁 人参 参加 口吃 吃饭𠮷🙂");
        const QString expected = QStringLiteral(
            "因爲這裏的羣衆，峯迴路轉。才華 著作 梁先生 橋樑 人蔘 參加 口吃 喫飯𠮷🙂");
        QJsonArray originalWords;
        for (const auto scalar : input.toUcs4()) {
            const char32_t character = char32_t(scalar);
            originalWords.append(QJsonObject{{"text", QString::fromUcs4(&character, 1)},
                                             {"start_ms", 1000 + originalWords.size() * 100},
                                             {"duration_ms", 100}});
        }
        const QJsonObject original{
            {"offset_ms", 50},
            {"lines", QJsonArray{QJsonObject{{"text", input},
                                             {"translation", "因为群众"},
                                             {"romanization", "yin wei"},
                                             {"start_ms", 1000},
                                             {"duration_ms", originalWords.size() * 100},
                                             {"words", originalWords}}}}};
        QVERIFY(text.replace(original, "variant-track"));
        text.setPosition(1500);
        text.setConversion("traditional");
        QTRY_COMPARE_WITH_TIMEOUT(
            lyrics.lineAt(0).value("lineText").toString(),
            QStringLiteral(
                "因為這裡的群眾，峰迴路轉。才華 著作 梁先生 橋樑 人參 參加 口吃 吃飯𠮷🙂"),
            10000);
        text.setConversion("traditional-variants");
        QTRY_COMPARE_WITH_TIMEOUT(lyrics.lineAt(0).value("lineText").toString(), expected, 10000);
        QCOMPARE(lyrics.data(lyrics.index(0), Qt::UserRole + 5).toString(),
                 QStringLiteral("因爲羣衆"));
        QCOMPARE(lyrics.data(lyrics.index(0), Qt::UserRole + 6).toString(),
                 QStringLiteral("yin wei"));
        const auto words = lyrics.data(lyrics.index(0), Qt::UserRole + 4).toList();
        QCOMPARE(words.size(), originalWords.size());
        QString joined;
        for (int i = 0; i < words.size(); ++i) {
            const auto word = words[i].toMap();
            joined += word.value("text").toString();
            QCOMPARE(word.value("start_ms").toInt(), 1000 + i * 100);
            QCOMPARE(word.value("duration_ms").toInt(), 100);
        }
        QCOMPARE(joined, expected);
        QCOMPARE(lyrics.offsetMs(), 50);
        QCOMPARE(lyrics.currentIndex(), 0);
        QVERIFY(text.errorMessage().isEmpty());
        settings.sync();
        EchoMusic::SettingsStore reopened(path);
        LyricModel restored(nullptr);
        LyricTextController again(restored, native, reopened);
        QCOMPARE(again.conversion(), QStringLiteral("traditional-variants"));
        QVERIFY(again.replace(original, "variant-track"));
        QTRY_COMPARE_WITH_TIMEOUT(restored.lineAt(0).value("lineText").toString(), expected, 10000);
        text.setConversion("none");
        QCOMPARE(lyrics.lineAt(0).value("lineText").toString(), input);
        // A discarded in-flight variant result must not overwrite the next track.
        text.setConversion("traditional-variants");
        text.clear();
        text.setConversion("none");
        QVERIFY(text.replace(original, "next-track"));
        QTest::qWait(150);
        QCOMPARE(lyrics.lineAt(0).value("lineText").toString(), input);
        QSignalSpy closed(&native, &NativeBridge::closed);
        native.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 10000);
    }
    void singleAndBatchPlayNextFollowSourceOrdering()
    {
        PlaybackQueueModel queue(nullptr);
        queue.replace({track(1), track(2), track(3), track(4)}, 0);
        queue.append({track(2), track(3)}, true);
        queue.append({track(4)}, true);
        QCOMPARE(queue.at(queue.takeNextPriority())->id, QString("4"));
        QCOMPARE(queue.at(queue.takeNextPriority())->id, QString("2"));
        queue.append({track(3)}, true);
        QCOMPARE(queue.at(queue.takeNextPriority())->id, QString("3"));
        QCOMPARE(queue.takeNextPriority(), -1);
    }
    void largeQueueKeepsIdentityThroughMovesAndPriority()
    {
        PlaybackQueueModel model(nullptr);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        PlaybackTracks tracks;
        for (int i = 0; i < 50000; ++i)
            tracks.append(track(i));
        tracks.append(track(3));
        model.replace(tracks, 30000);
        QCOMPARE(model.rowCount(), 50000);
        model.append({track(40000), track(12), track(40000)}, true);
        int target = -1;
        for (int i = 0; i < model.rowCount(); ++i)
            if (model.at(i)->id == "40000")
                target = i;
        model.move(target, 2);
        QCOMPARE(model.at(model.currentIndex())->id, QString("30000"));
        QCOMPARE(model.takeNextPriority(), 2);
        QCOMPARE(model.at(model.takeNextPriority())->id, QString("12"));
        QCOMPARE(model.takeNextPriority(), -1);
        model.remove(0);
        QCOMPARE(model.at(model.currentIndex())->id, QString("30000"));
        QSignalSpy removed(&model, &PlaybackQueueModel::currentRemoved);
        model.remove(model.currentIndex());
        QCOMPARE(removed.size(), 1);
        QCOMPARE(model.currentIndex(), -1);
    }
    void catalogBrowsingAndSourceRetention()
    {
        PlaybackQueueCatalog catalog(nullptr);
        QAbstractItemModelTester tester(&catalog,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        for (int i = 0; i < 6; ++i)
            catalog.activate(QString::number(i), QString::number(i), {track(i)}, 0);
        QCOMPARE(catalog.snapshot().size(), 4);
        QCOMPARE(catalog.snapshot().first().key, QString("2"));
        QCOMPARE(catalog.activeModel()->at(0)->id, QString("5"));
        catalog.setViewIndex(1);
        QVERIFY(catalog.activeModel() != catalog.viewModel());
        QCOMPARE(catalog.activeModel()->at(0)->id, QString("5"));
        auto states = catalog.snapshot();
        const auto key = catalog.activeKey();
        catalog.restore(states, key);
        QCOMPARE(catalog.snapshot().size(), 4);
        QCOMPARE(catalog.activeModel()->at(0)->id, QString("5"));
        catalog.setViewIndex(1);
        catalog.activateViewed();
        QCOMPARE(catalog.activeIndex(), catalog.viewIndex());
    }
    void historyReadsRejectPreviousAccountAndRestoreOwnEntries()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        {
            PlaybackRepository repository(path);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.record(101, track(1));
            repository.record(202, track(2));
            repository.shutdown();
            QTRY_COMPARE(closed.size(), 1);
        }
        SettingsStore settings(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        QVERIFY(api.setAccount(101, "offline-fixture"));
        PlaybackService playback(api, settings, nullptr, path);
        QSignalSpy history(&playback, &PlaybackService::historyLoaded);
        QSignalSpy failed(&playback, &PlaybackService::historyFailed);
        auto *repository = PlaybackServiceTestAccess::repository(playback);
        QSignalSpy stored(repository, &PlaybackRepository::historyLoaded);
        playback.requestHistory();
        // Dispatch the read but switch before the GUI can receive its result.
        QCoreApplication::sendPostedEvents(&playback, QEvent::MetaCall);
        QVERIFY(api.setAccount(202, "offline-fixture"));
        playback.requestHistory();
        QTRY_VERIFY(!history.isEmpty() && !history.last()[0].toJsonArray().isEmpty());
        for (const auto &event : history)
            for (const auto &value : event[0].toJsonArray())
                QCOMPARE(value.toObject()["track"].toObject()["id"].toString(), QString("2"));
        history.clear();
        QVERIFY(api.setAccount(101, "offline-fixture"));
        playback.requestHistory();
        QTRY_VERIFY(!history.isEmpty() && !history.last()[0].toJsonArray().isEmpty());
        QCOMPARE(
            history.last()[0].toJsonArray().first().toObject()["track"].toObject()["id"].toString(),
            QString("1"));
        QCOMPARE(stored.size(), 3);
        // Back on account 101, an error from its previous session is stale.
        repository->historyFailed("stale", 101, stored.first()[1].toULongLong());
        QVERIFY(failed.isEmpty());
        history.clear();
        QVERIFY(api.setAccount(0, {}));
        playback.requestHistory();
        QTest::qWait(100);
        for (const auto &event : history)
            QVERIFY(event[0].toJsonArray().isEmpty());
        QVERIFY(failed.isEmpty());
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void queueAccountUsageSurvivesRestoreWithoutAdoptingSharedHistory()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("playback.sqlite");
        PlaybackQueueCatalog catalog(nullptr);
        catalog.setAccount(101);
        catalog.activate("queue:playlist:1", "One", {track(1)}, 0);
        catalog.activate("queue:playlist:2", "Two", {track(2)}, 0);
        const auto before = catalog.snapshot();
        catalog.setAccount(202);
        catalog.appendTo("queue:playlist:1", {track(3)});
        QCOMPARE(catalog.snapshot().first().usageByAccount, before.first().usageByAccount);
        catalog.restore(before, "queue:playlist:2");
        QCOMPARE(catalog.snapshot().last().usageByAccount, before.last().usageByAccount);
        catalog.markActiveUsed();
        catalog.activate("queue:playlist:1", "One", {track(1)}, 0);
        const auto states = catalog.snapshot();
        QVERIFY(states[0].usageByAccount[101] < states[1].usageByAccount[101]);
        QVERIFY(states[0].usageByAccount[202] > states[1].usageByAccount[202]);
        {
            PlaybackRepository repository(path);
            QSignalSpy failed(&repository, &PlaybackRepository::failed);
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.save(PlaybackRepository::SharedQueueScope, states, catalog.activeKey());
            repository.shutdown();
            QTRY_COMPARE(closed.size(), 1);
            QCOMPARE(failed.size(), 0);
        }
        PlaybackRepository repository(path);
        QSignalSpy loaded(&repository, &PlaybackRepository::loaded);
        QSignalSpy failed(&repository, &PlaybackRepository::failed);
        QSignalSpy closed(&repository, &PlaybackRepository::closed);
        repository.load(PlaybackRepository::SharedQueueScope, 1);
        QTRY_COMPARE(loaded.size(), 1);
        const auto restored = qvariant_cast<PlaybackQueueStates>(loaded[0][2]);
        QCOMPARE(restored.size(), 2);
        for (int i = 0; i < 2; ++i)
            QCOMPARE(restored[i].usageByAccount, states[i].usageByAccount);
        // Replacing the snapshot also retires usage rows through the queue FK.
        repository.save(PlaybackRepository::SharedQueueScope,
                        {{"queue:playlist:1", "Legacy", {track(1)}, 0, {}, 99}},
                        "queue:playlist:1");
        repository.load(PlaybackRepository::SharedQueueScope, 2);
        QTRY_COMPARE(loaded.size(), 2);
        QVERIFY(qvariant_cast<PlaybackQueueStates>(loaded[1][2]).first().usageByAccount.isEmpty());
        QCOMPARE(failed.size(), 0);
        repository.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }
    void sqlRoundtripAccountIsolationAndDrain()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("playback.sqlite");
        PlaybackRepository repository(path);
        QSignalSpy failed(&repository, &PlaybackRepository::failed),
            loaded(&repository, &PlaybackRepository::loaded),
            closed(&repository, &PlaybackRepository::closed);
        PlaybackQueueStates states{
            {"default", "我的队列", {track(1), track(2)}, 1, {track(1).key()}}};
        repository.save(101, states, "default");
        repository.record(101, track(1), 1250);
        repository.load(202, 9);
        repository.load(101, 10);
        QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 2, 5000);
        QCOMPARE(failed.size(), 0);
        QVERIFY(qvariant_cast<PlaybackQueueStates>(loaded[0][2]).isEmpty());
        const auto restored = qvariant_cast<PlaybackQueueStates>(loaded[1][2]);
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored[0].tracks.size(), 2);
        QCOMPARE(restored[0].current, 1);
        QCOMPARE(restored[0].next, states[0].next);
        QCOMPARE(restored[0].tracks[0].localPath, track(1).localPath);
        repository.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 5000);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "playback-test-reader");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(
                "SELECT listened_ms,play_count FROM playback_history WHERE account_id='101'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 1250);
            QCOMPARE(q.value(1).toInt(), 1);
            db.close();
        }
        QSqlDatabase::removeDatabase("playback-test-reader");
    }
    void domainCatalogCountsAndLyricSizesDoNotRejectValidData()
    {
        LyricModel lyrics(nullptr);
        QJsonArray words;
        for (int i = 0; i < 2049; ++i)
            words.append(QJsonObject{{"text", "字"}, {"start_ms", i}, {"duration_ms", 1}});
        QJsonArray lines;
        lines.append(QJsonObject{{"text", QString(65537, QChar('A'))},
                                 {"start_ms", 0},
                                 {"duration_ms", 3000},
                                 {"words", words}});
        for (int i = 1; i < 10001; ++i)
            lines.append(QJsonObject{{"text", QString::number(i)},
                                     {"start_ms", i * 3000},
                                     {"duration_ms", 3000},
                                     {"words", QJsonArray{}}});
        QVERIFY(lyrics.replace({{"lines", lines}}));
        QCOMPARE(lyrics.rowCount(), 10001);
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("catalog.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        QJsonArray items;
        for (int i = 0; i < 35; ++i)
            items.append(QJsonObject{{"id", i},
                                     {"title", QString::number(i)},
                                     {"source", "artist"},
                                     {"retained_field", i + 100}});
        auto *catalog = playback.effectCatalog();
        QTRY_VERIFY(AudioEffectCatalogTestAccess::ready(*catalog));
        AudioEffectCatalogTestAccess::finish(*catalog, api, {{"items", items}, {"total", 1}});
        QTRY_COMPARE(catalog->rowCount(), 35);
        QVERIFY(catalog->errorMessage().isEmpty());
        QTRY_COMPARE(
            catalog->data(catalog->index(34), Qt::UserRole + 1).toMap()["retained_field"].toInt(),
            134);
        LyricSourceController sources(api, settings);
        auto id = LyricSourceControllerTestAccess::search(sources, api, track(1));
        QJsonArray candidates;
        for (int i = 0; i < 600; ++i)
            candidates.append(QJsonObject{{"source_id", QString::number(i)},
                                          {"access_key", "domain-key"},
                                          {"title", QString::number(i)}});
        LyricSourceControllerTestAccess::succeed(sources, id, QJsonDocument(candidates).toJson());
        QCOMPARE(sources.rowCount(), 600);
        sources.clear();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void lyricOffsetSeekAndValidation()
    {
        LyricModel model(nullptr);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QJsonObject line{{"text", "中文 ABC"},
                               {"start_ms", 1000},
                               {"duration_ms", 500},
                               {"words", QJsonArray{}}};
        QVERIFY(model.replace({{"offset_ms", -250}, {"lines", QJsonArray{line}}}));
        model.setPosition(749);
        QCOMPARE(model.currentIndex(), -1);
        model.setPosition(750);
        QCOMPARE(model.currentIndex(), 0);
        QCOMPARE(model.data(model.index(0), Qt::UserRole + 2).toLongLong(), 750);
        QVERIFY(!model.replace({{"lines", QJsonArray{QJsonObject{}}}}));
        QCOMPARE(model.rowCount(), 1);
        auto malformed = line;
        malformed.insert("start_ms", 1.e300);
        QVERIFY(!model.replace({{"lines", QJsonArray{malformed}}}));
        malformed.insert("start_ms", -1);
        QVERIFY(!model.replace({{"lines", QJsonArray{malformed}}}));
        malformed.insert("start_ms", 1.5);
        QVERIFY(!model.replace({{"lines", QJsonArray{malformed}}}));
        QCOMPARE(model.rowCount(), 1);
    }
    void liveListeningReportThroughActualPlayback()
    {
        if (qEnvironmentVariable("ECHO_LIVE_LISTENING") != "1")
            QSKIP("Opt-in current account with real audio; secrets arrive on stdin only");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        DeviceIdentity device{identity.value("mid").toString(),
                              identity.value("dfid").toString(),
                              identity.value("guid").toString(),
                              identity.value("mac").toString(),
                              "EchoMusicNext",
                              "-",
                              "-"};
        ApiClient api(device);
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("live.ini"));
        settings.setValue("playback/volume", 0);
        settings.setValue("playback/defaultQuality", "standard");
        NetworkPreferences network(settings, api);
        QVERIFY(network.transportAvailable());
        const auto previousProxy = QNetworkProxy::applicationProxy();
        const auto restoreProxy =
            qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previousProxy); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString(),
                               identity.value("t1").toString()));
        QSignalSpy results(&api, &ApiClient::succeeded), failures(&api, &ApiClient::failed);
        const auto request = api.albumSongs(960399, 1, 1);
        const auto findResult = [&](quint64 id) -> QJsonObject {
            for (const auto &row : results)
                if (row[0].toULongLong() == id)
                    return QJsonDocument::fromJson(row[1].toByteArray()).object();
            return {};
        };
        QTRY_VERIFY_WITH_TIMEOUT(!findResult(request).isEmpty(), 30000);
        const auto songs = findResult(request).value("page").toObject().value("items").toArray();
        QVERIFY(!songs.isEmpty());
        auto song = PlaybackTrack::fromDomain(songs.first().toObject().value("song").toObject());
        QVERIFY(song.playable());
        PlaybackService playback(api, settings, nullptr, directory.filePath("live.sqlite"),
                                 &network);
        QSignalSpy drained(&playback, &PlaybackService::listeningReportsDrained),
            closed(&playback, &PlaybackService::closed);
        playback.playTracks({song}, 0, "Live report", "live-listening");
        QTRY_VERIFY_WITH_TIMEOUT(
            playback.playing() && !playback.loading() && playback.positionMs() > 1000, 45000);
        // This is an actual engine clock, not an injected position or fake duration.
        for (int i = 0; i < 125; ++i) {
            QTest::qWait(1000);
            QVERIFY2(playback.errorMessage().isEmpty(), "Actual audio playback failed");
            QVERIFY(playback.playing());
        }
        auto &reporter = PlaybackServiceTestAccess::listening(playback);
        qInfo() << "Actual audio wall time ms:" << ListeningReporterTestAccess::duration(reporter)
                << "unreported ms:" << ListeningReporterTestAccess::pending(reporter);
        QVERIFY(ListeningReporterTestAccess::duration(reporter) > 60000);
        playback.stop();
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        int accepted = 0, grades = 0;
        for (const auto &row : results) {
            const auto value = QJsonDocument::fromJson(row[1].toByteArray()).object();
            accepted += value.value("accepted").toBool();
            grades += value.contains("listening_seconds");
        }
        qInfo() << "Real listening acknowledgements:" << accepted << "grade responses:" << grades;
        QCOMPARE(accepted, 2);
        QVERIFY(grades >= 2);
        QVERIFY2(failures.isEmpty(),
                 "A native network/report stage failed; credentials suppressed");
        api.shutdown();
    }
    void livePlaybackThroughQtService()
    {
        if (qEnvironmentVariable("ECHO_LIVE_PLAYBACK") != "1")
            QSKIP("Opt-in real account/audio chain; credentials only in process memory");
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        DeviceIdentity device{identity.value("mid").toString(),
                              identity.value("dfid").toString(),
                              identity.value("guid").toString(),
                              identity.value("mac").toString(),
                              identity.value("device_name").toString(),
                              "-",
                              "-"};
        ApiClient api(device);
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/volume", 0);
        NetworkPreferences network(settings, api);
        QVERIFY(network.transportAvailable());
        const auto previousProxy = QNetworkProxy::applicationProxy();
        const auto restoreProxy =
            qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previousProxy); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString(),
                               identity.value("t1").toString()));
        QSignalSpy results(&api, &ApiClient::succeeded), failures(&api, &ApiClient::failed);
        const auto request = api.albumSongs(960399, 1, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!results.isEmpty(), 30000);
        QCOMPARE(results.first()[0].toULongLong(), request);
        const auto songs = QJsonDocument::fromJson(results.first()[1].toByteArray())
                               .object()
                               .value("page")
                               .toObject()
                               .value("items")
                               .toArray();
        QVERIFY(!songs.isEmpty());
        auto song = PlaybackTrack::fromDomain(songs.first().toObject().value("song").toObject());
        QVERIFY(song.playable());
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"), &network);
        QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
        playback.playTracks({song}, 0, "采样专辑", "live-album");
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(),
                 "Native playback source or engine failed (details suppressed)");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 200, 10000);
        QCOMPARE(playback.resolvedQuality(), QString("hi_res"));
        QCOMPARE(playback.effectiveQuality(), QString("hi_res"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.lyricState() != "loading", 30000);
        QCOMPARE(playback.lyricState(), QString("ready"));
        QVERIFY(playback.lyrics()->rowCount() > 0);
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        playback.seek(15000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 14000, 10000);
        playback.setQuality("higher");
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 14000, 10000);
        QVERIFY(!playback.playing());
        playback.play();
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 10000);
        playback.setQuality("flac");
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QVERIFY(playback.playing());
        QVERIFY(playback.positionMs() > 14000);
        // The current account has concept membership but no Super VIP. Shared
        // membership gating must skip Viper before tracker requests and resolve
        // a real Hi-Res source, keeping the explicit preference unchanged.
        const auto failuresBeforeFallback = failures.size();
        playback.preferences()->setViperQualityEnabled(true);
        playback.setQuality("viper_tape");
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY2(playback.errorMessage().isEmpty(), "Catalog compatibility fallback failed");
        QCOMPARE(playback.quality(), QString("viper_tape"));
        QCOMPARE(playback.resolvedQuality(), QString("hi_res"));
        QCOMPARE(playback.preferences()->defaultQuality(), QString("viper_tape"));
        QCOMPARE(failures.size(), failuresBeforeFallback);
        QVERIFY(playback.playing());
        QVERIFY(playback.positionMs() > 14000);
        playback.setQuality("flac");
        QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
        QVERIFY(playback.errorMessage().isEmpty());
        for (const auto &effect : {"piano", "vocal", "accompaniment", "none"}) {
            playback.setSongEffect(effect);
            QTRY_VERIFY_WITH_TIMEOUT(!playback.loading(), 45000);
            QVERIFY2(playback.errorMessage().isEmpty(), "Effect source/decoder failed");
            QCOMPARE(playback.appliedSongEffect(), QString(effect));
            QVERIFY2(playback.songEffectError().isEmpty(), "Effect silently fell back");
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 10000);
            QVERIFY(playback.positionMs() > 14000);
        }
        auto *catalog = playback.effectCatalog();
        for (const auto &category : {"artist", "market", "headphone"}) {
            catalog->selectCategory(category);
            QTRY_VERIFY_WITH_TIMEOUT(!catalog->loading(), 30000);
            const auto failure =
                failures.isEmpty()
                    ? QJsonObject{}
                    : QJsonDocument::fromJson(failures.last()[2].toByteArray()).object();
            QVERIFY2(catalog->errorMessage().isEmpty(),
                     qPrintable(QString("Effect category=%1 kind=%2 code=%3")
                                    .arg(category, failure.value("kind").toString())
                                    .arg(failure.value("code").toInt())));
            QVERIFY(catalog->rowCount() > 0);
        }
        catalog->selectBrand(0);
        QTRY_VERIFY_WITH_TIMEOUT(!catalog->loading(), 30000);
        QVERIFY2(catalog->errorMessage().isEmpty(), qPrintable(catalog->errorMessage()));
        QVERIFY(catalog->rowCount() > 0);
        api.setAccount(0, QString());
        QTRY_VERIFY(!playback.hasTrack());
        QCOMPARE(playback.queue()->rowCount(), 0);
        playback.shutdown();
        api.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
    }
    void actualDecoderTransportAndShutdown()
    {
        // Real FFmpeg/CPAL path with a silent four-second WAV. This checks engine
        // clock/transport and drain, not audible fidelity or other platforms.
        QTemporaryDir dir;
        const auto path = dir.filePath("silence.wav");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QDataStream s(&f);
        s.setByteOrder(QDataStream::LittleEndian);
        const quint32 n = 48000 * 4 * 2 * 2;
        s.writeRawData("RIFF", 4);
        s << quint32(36 + n);
        s.writeRawData("WAVEfmt ", 8);
        s << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
          << quint16(4) << quint16(16);
        s.writeRawData("data", 4);
        s << n;
        s.writeRawData(QByteArray(n, 0).constData(), int(n));
        f.close();
        AudioEngine engine;
        QSignalSpy events(&engine, &AudioEngine::eventReceived),
            closed(&engine, &AudioEngine::closed);
        QTRY_VERIFY_WITH_TIMEOUT(has(events, "ready"), 15000);
        engine.load(path, 11);
        QTRY_VERIFY_WITH_TIMEOUT(has(events, "file-loaded", 11), 15000);
        engine.command(AudioEngine::Play);
        QTRY_VERIFY_WITH_TIMEOUT(position(events) > .15, 5000);
        const auto beforeCancellation = position(events);
        engine.cancelSourceReplacement();
        QTRY_VERIFY_WITH_TIMEOUT(position(events) > beforeCancellation + .1, 5000);
        engine.command(AudioEngine::Pause);
        QTest::qWait(200);
        const double paused = position(events);
        QTest::qWait(250);
        QVERIFY(std::abs(position(events) - paused) < .07);
        engine.command(AudioEngine::Seek, 1.5);
        QTRY_VERIFY_WITH_TIMEOUT(has(events, "seeked"), 5000);
        engine.load(path, 12);
        engine.load(path, 13);
        QTRY_VERIFY_WITH_TIMEOUT(has(events, "file-loaded", 13), 15000);
        engine.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        const int count = events.size();
        QTest::qWait(50);
        QCOMPARE(events.size(), count);
    }
    void songShareAndMenuCommandsUseSourceFormatsWithoutUpstreamFixtures()
    {
        // 分享文本使用标题，32位 hash 决定可分享性；链接保留专辑身份。
        // 菜单反馈由共享命令服务发出一次。
        PlaybackTrack track;
        track.id = "32042818";
        track.hash = "105A2705BEEE36A8BED029A8E1A6311D";
        track.title = QStringLiteral("晴天");
        track.artist = QStringLiteral("周杰伦");
        track.albumId = 960399;
        QVERIFY(isSongShareHash(track.hash.toLower()));
        QVERIFY(!isSongShareHash(QString(31, QLatin1Char('A'))));
        QVERIFY(!isSongShareHash(QStringLiteral("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz")));
        const auto url = songShareUrl(track);
        QVERIFY(url.startsWith(QStringLiteral("https://hoowhoami.github.io/EchoMusicNext/share/")));
        const auto target = parseShareTarget(url);
        QVERIFY(target);
        QCOMPARE(target->type, ShareResource::Song);
        QCOMPARE(target->id, QStringLiteral("105a2705beee36a8bed029a8e1a6311d"));
        QCOMPARE(target->query.value("albumId"), QStringLiteral("960399"));
        QCOMPARE(target->query.value("albumAudioId"), QStringLiteral("32042818"));
        QCOMPARE(songShareText(track, QStringLiteral("测试昵称")),
                 QStringLiteral("测试昵称 给你分享了歌曲「晴天」，快去看看吧\n") + url);
        QVERIFY(songShareText(track, QString()).startsWith(QStringLiteral("EchoMusic ")));
        auto unavailable = track;
        unavailable.hash.clear();
        QVERIFY(songShareUrl(unavailable).isEmpty());
        QVERIFY(songShareText(unavailable, QStringLiteral("测试昵称")).isEmpty());
        QVERIFY(QGuiApplication::clipboard());
        SongCommands commands;
        QSignalSpy notices(&commands, &SongCommands::notice);
        QVERIFY(commands.share(track));
        QCOMPARE(QGuiApplication::clipboard()->text(),
                 songShareText(track, QStringLiteral("EchoMusic")));
        QCOMPARE(notices.last().at(0).toString(), QStringLiteral("分享链接已复制"));
        QCOMPARE(notices.last().at(1).toInt(), 1);
        QVERIFY(commands.copyInfo(track));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("晴天 - 周杰伦"));
        auto artistOnly = track;
        artistOnly.title.clear();
        QVERIFY(commands.copyInfo(artistOnly));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("周杰伦"));
        auto emptyInfo = track;
        emptyInfo.title.clear();
        emptyInfo.artist.clear();
        const auto beforeEmpty = notices.size();
        QVERIFY(!commands.copyInfo(emptyInfo));
        QCOMPARE(notices.size(), beforeEmpty);
        const auto beforeUnavailable = notices.size();
        QVERIFY(!commands.share(unavailable));
        QCOMPARE(notices.size(), beforeUnavailable); // 源 ctxShareSong 不可分享时静默返回
        // 未接入黑名单/账号服务时保持不可用，不伪造入口。
        QVERIFY(!commands.blacklistAvailable(track));
        QVERIFY(!commands.addToBlacklist(track));
        QVERIFY(!commands.busy());
    }
};
QTEST_MAIN(PlaybackTest)
#include "PlaybackTest.moc"
