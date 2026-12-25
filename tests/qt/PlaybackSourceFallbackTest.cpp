#include "PlaybackSourceRequest.h"
#include "PlaybackNetwork.h"
#include "PlaybackSourcePlan.h"
#include "MvAudioSourcePlan.h"
#include "PlaybackService.h"
#include "TrackTransitionController.h"
#include "PlaybackFailureController.h"
#include <QTcpSocket>
#include "NetworkPreferences.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QScopeGuard>
#include <QNetworkProxy>
#include <QGuiApplication>
#include <QDataStream>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <iostream>
#include <iterator>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class ApiClientTestAccess
{
public:
    static quint64 pending(ApiClient &a, const QString &op)
    {
        for (const auto &p : a.m_pending)
            if (p.request.value("operation").toString() == op)
                return p.logicalId;
        return 0;
    }
    static QJsonObject query(ApiClient &a, quint64 id)
    {
        for (const auto &p : a.m_pending)
            if (p.logicalId == id)
                return p.request.value("query").toObject();
        return {};
    }
    static void finish(ApiClient &a, quint64 id, const QJsonValue &v)
    {
        a.cancel(id);
        const auto b = v.isArray() ? QJsonDocument(v.toArray()).toJson()
                                   : QJsonDocument(v.toObject()).toJson();
        emit a.succeeded(id, b);
    }
    static void fail(ApiClient &a, quint64 id)
    {
        a.cancel(id);
        emit a.failed(id, 1, R"({"message":"source unavailable"})");
    }
    static void expire(ApiClient &api, quint64 id, int code)
    {
        api.deliver(id, api.sessionRevision(), 5,
                    QJsonDocument(QJsonObject{{"kind", "authentication"},
                                              {"code", code},
                                              {"message", "账号认证无效，请重新登录"}})
                        .toJson());
    }
};
class TrackTransitionControllerTestAccess
{
public:
    static PlaybackSourceRequest &source(TrackTransitionController &transition)
    {
        return transition.m_source;
    }
};
class MembershipServiceTestAccess
{
public:
    static void ready(MembershipService &m)
    {
        m.m_facts = {true, true, true};
        m.m_age.start();
    }
    static void nonVip(MembershipService &m)
    {
        m.m_facts = {true, false, false};
        m.m_age.start();
    }
};
class PlaybackSourceRequestTestAccess
{
public:
    static void publishCatalog(PlaybackSourceRequest &s, const DomainAffinity::Probe &network,
                               const QJsonObject &source)
    {
        s.m_revision = s.m_api.sessionRevision();
        s.m_network = network;
        s.publish(source, "catalog", "standard");
    }
    static QString catalogHash(const PlaybackSourceRequest &s)
    {
        return s.m_catalogHash;
    }
    static void exhausted(PlaybackSourceRequest &s, ApiClient &api, const PlaybackTrack &track)
    {
        s.cancel();
        s.m_track = track;
        s.m_context = true;
        s.m_revision = api.sessionRevision();
        s.m_exhausted = true;
        s.m_cloudTried = true;
        s.m_catalogStarted = true;
        s.m_kind = "catalog";
    }
};
class PlaybackServiceTestAccess
{
public:
    static void prepareAuthenticationStop(PlaybackService &p, const PlaybackTracks &tracks,
                                          const QString &stage, const QJsonObject &rights)
    {
        p.m_engine.blockSignals(true); // Controlled domain state, no media URL is opened.
        p.queue()->replace(tracks, 0);
        p.m_track = tracks.first();
        p.m_autoplay = true;
        p.m_loading = stage == "current";
        p.m_loaded = p.m_playing = stage == "preload";
        MembershipServiceTestAccess::ready(p.m_membership);
        if (stage == "pending-skip") {
            p.m_error = QStringLiteral("音源加载失败");
            p.m_failure->failed();
        } else {
            auto &request = stage == "preload"
                                ? TrackTransitionControllerTestAccess::source(*p.m_transition)
                                : p.m_source;
            request.resolve(stage == "preload" ? tracks.last() : tracks.first(),
                            ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None, rights,
                            true);
        }
    }
    static bool autoplay(const PlaybackService &p)
    {
        return p.m_autoplay;
    }
    static bool hasSourceContext(PlaybackService &p)
    {
        return p.m_source.hasContext(p.m_track) ||
               TrackTransitionControllerTestAccess::source(*p.m_transition)
                   .hasContext(*p.queue()->at(p.queue()->rowCount() - 1));
    }
    static void seedCatalogSelection(PlaybackService &p, const PlaybackTrack &track,
                                     const QJsonObject &rights)
    {
        p.m_track = track;
        p.m_privileges = rights;
        MembershipServiceTestAccess::ready(p.m_membership);
    }
    static void downshiftedSelection(PlaybackService &p)
    {
        // Domain presentation state of an HQ preference currently playing SD.
        p.m_resolvedQuality = "standard";
        p.m_sourceKind = p.m_sourcePreference = "catalog";
    }
    static DomainAffinity::Attempt &attempt(PlaybackService &p)
    {
        return p.m_affinityAttempt;
    }
    static void runningSource(PlaybackService &p, const QString &kind)
    {
        p.m_engine.blockSignals(true); // Isolate the controlled native acknowledgements.
        p.m_loaded = p.m_playing = p.m_ready = true;
        p.m_audioSequence = p.m_audioSerial = 17;
        p.m_sourceRevision = 1;
        p.m_resolvedQuality = "standard";
        p.m_sourceKind = p.m_sourcePreference = kind;
    }
    static qint64 resumePosition(const PlaybackService &p)
    {
        return p.m_resumePosition;
    }
    static void stalledUrls(PlaybackService &p, qint64 position = 0)
    {
        p.m_position = position;
        p.m_resolvedQuality = "flac";
        p.m_engine.blockSignals(true);
        p.m_ready = true;
        p.m_loaded = p.m_playing = p.m_seamless = false;
        p.m_loading = p.m_autoplay = true;
        p.m_track.id = "network-startup-fixture";
        p.m_track.hash = QString(32, 'a');
        p.m_audioSequence = p.m_audioSerial = 17;
        p.m_sourceKind = "catalog";
        p.m_urls = {"http://127.0.0.1:1/stalled", "http://127.0.0.1:1/backup"};
        p.m_urlIndex = 1;
        if (position > 0) {
            p.m_loaded = true;
            p.m_loading = false;
            p.m_startupTimer.invalidate();
        } else {
            p.beginStartupTiming();
        }
    }
    static int urlIndex(const PlaybackService &p)
    {
        return p.m_urlIndex;
    }
    static bool startupTimingActive(const PlaybackService &p)
    {
        return p.m_startupTimer.isValid();
    }
    static void nativeNotifications(PlaybackService &p)
    {
        p.m_engine.blockSignals(false);
    }
    static quint64 sourceRevision(PlaybackService &p)
    {
        return p.m_sourceRevision;
    }
    static bool sourcePrepared(const PlaybackService &p)
    {
        return p.m_pendingSourceIdentity.has_value();
    }
    static bool engineReady(const PlaybackService &p)
    {
        return p.m_ready;
    }
    static QString catalogResource(const PlaybackService &p)
    {
        return PlaybackSourceRequestTestAccess::catalogHash(p.m_source);
    }
    static void event(PlaybackService &p, const QJsonObject &event)
    {
        p.consumeOutputEvent(event);
    }
    static void observeEngine(PlaybackService &p, QList<QJsonObject> *acceptedSources = nullptr)
    {
        QObject::connect(
            &p.m_engine, &AudioEngine::eventReceived, &p,
            [&p, acceptedSources](const QJsonObject &e) {
                const auto kind = e.value("event").toString();
                if (acceptedSources &&
                    e.value("track_seq").toInteger() == qint64(p.m_audioSequence) &&
                    (kind == "file-loaded" ||
                     (kind == "source-switched" &&
                      e.value("source_revision").toInteger() == qint64(p.m_sourceRevision))))
                    acceptedSources->append(e);
                if (kind == "file-loaded" || kind == "error" || kind == "source-switched")
                    qInfo() << "Source probe engine" << kind << "seq" << e.value("seq").toInteger()
                            << "track" << e.value("track_seq").toInteger() << "revision"
                            << e.value("source_revision").toInteger() << "expected"
                            << p.m_audioSequence << p.m_sourceRevision << "source" << p.sourceKind()
                            << "loading" << p.loading() << "error" << p.errorMessage();
            });
    }
    static void failAudio(PlaybackService &p)
    {
        p.consumeOutputEvent({{"event", "error"},
                              {"error_code", "decode"},
                              {"message", "invalid data"},
                              {"track_seq", qint64(p.m_audioSequence)}});
    }
    static void loadRejectedNormalMedia(PlaybackService &p, const QString &url)
    {
        PlaybackSourceRequestTestAccess::exhausted(p.m_source, p.m_api, p.m_track);
        p.m_transition->clear();
        p.m_engine.command(AudioEngine::Stop);
        p.m_urls = {url};
        p.m_urlIndex = 0;
        p.m_loading = true;
        p.m_loaded = false;
        p.m_seamless = false;
        p.m_sourceKind = "catalog";
        p.m_sourceFailure.clear();
        p.m_mvFailure.clear();
        p.m_audioTrack = 0;
        p.m_resumePosition = -1;
        p.loadNextUrl();
    }
};
} // namespace EchoMusic
namespace
{
QMutex timingLogMutex;
QStringList timingLogRecords;
QtMessageHandler previousTimingHandler = nullptr;
void captureTiming(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (QString::fromLatin1(context.category) == "echo.playback.source" ||
        QString::fromLatin1(context.category) == "echo.playback.startup") {
        QMutexLocker lock(&timingLogMutex);
        timingLogRecords.append(message);
    } else if (previousTimingHandler)
        previousTimingHandler(type, context, message);
}
const QString hashA(32, 'a'), hashB(32, 'b'), hashC(32, 'c');
QJsonObject file(quint64 song, const QString &hash, quint64 id, const QString &standard = {})
{
    return {{"song", QJsonObject{{"id", QString::number(song)}, {"hash", hash}}},
            {"file_id", qint64(id)},
            {"audio_id", qint64(song + 1000)},
            {"hash_std", standard},
            {"source_file_name", "Test.flac"}};
}
QJsonObject page(const QJsonArray &items, int total)
{
    return {{"page", QJsonObject{{"items", items}, {"total", total}}}};
}
QJsonObject source(const QString &url)
{
    return {{"urls", QJsonArray{url}}, {"backup_urls", QJsonArray{}}};
}
struct Fixture
{
    QTcpServer sink;
    ApiClient api{DeviceIdentity::temporary()};
    MembershipService membership{api};
    CloudAudioIndex cloud{api};
    PlaybackSourceRequest request{api, membership, nullptr, &cloud};
    Fixture()
    {
        sink.listen(QHostAddress::LocalHost);
        api.setNetworkTransport(sink.serverPort());
        api.setAccount(900001, "isolated-token");
        MembershipServiceTestAccess::ready(membership);
    }
    ~Fixture()
    {
        request.cancel();
        api.shutdown();
    }
};
} // namespace
class PlaybackSourceFallbackTest : public QObject
{
    Q_OBJECT
private slots:
    void domainNativeOutputOnly_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("catalog") << QString("catalog");
        QTest::newRow("cloud") << QString("cloud");
    }
    void domainNativeOutputOnly()
    {
        QFETCH(QString, kind);
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackService playback(f.api, settings);
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        PlaybackServiceTestAccess::runningSource(playback, kind);
        auto &attempt = PlaybackServiceTestAccess::attempt(playback);
        attempt = {std::make_shared<DomainAffinity::Network>(DomainAffinity::Network{true, {}}),
                   "cdn.example"};
        const auto event = [&](const QString &name, int seq, double position) {
            PlaybackServiceTestAccess::event(
                playback, {{"event", name}, {"track_seq", seq}, {"time", position}});
        };
        event("time-update", 16, 1.);
        event("seeked", 17, 2.);
        event("time-update", 17, 2.);
        QVERIFY(!attempt.succeeded);
        event("time-update", 17, 2.25);
        QVERIFY(attempt.succeeded);
        const auto digest = PlaybackNetwork::wifiKey("02:00:00:00:00:01", "Home");
        QCOMPARE(digest.size(), 64);
        QVERIFY(digest != PlaybackNetwork::wifiKey("02:00:00:00:00:01", "home"));
        QVERIFY(digest != PlaybackNetwork::wifiKey("02:00:00:00:00:02", "Home"));
        QVERIFY(PlaybackNetwork::wifiKey("02:00:00:00:00:01", "<redacted>").isEmpty());
        QVERIFY(PlaybackNetwork::wifiKey("00:00:00:00:00:00", "Home").isEmpty());
    }
    void domainRankingPreservesSignedUrlsAndTracks()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        const QString first = "https://a.example/file%2f?q=1&k=a";
        const QString second = "https://b.example/file%2f?q=1&k=a";
        const QString third = "https://c.example/file%2f?q=1&k=a";
        settings.setValue("playback/domainAffinityEnabled", true);
        settings.setValue(
            "playback/domainScores",
            QVariantMap{{"low", QVariantMap{{"b.example", QVariantMap{{"score", 20}}}}},
                        {"high", QVariantMap{{"b.example", QVariantMap{{"score", 20}}},
                                             {"other.example", QVariantMap{{"score", 1}}}}}});
        DomainAffinity affinity(settings, nullptr);
        DomainAffinity::Candidates candidates{std::make_shared<DomainAffinity::Network>(),
                                              {first, second, third}};
        QVERIFY(affinity.shouldWait(candidates));
        const QJsonObject payload{
            {"urls", QJsonArray{first, second}},
            {"backup_urls", QJsonArray{third}},
            {"sources", QJsonArray{QJsonObject{{"url", first}, {"audioTrackId", 1}},
                                   QJsonObject{{"url", second}, {"audioTrackId", 2}},
                                   QJsonObject{{"url", second}, {"audioTrackId", 3}}}}};
        auto result = payload;
        *candidates.network = {true, "low"};
        affinity.rank(candidates, result);
        QCOMPARE(result, payload);
        *candidates.network = {true, "high"};
        affinity.rank(candidates, result);
        QCOMPARE(PlaybackSourceRequest::usableUrls(result), QStringList({second, first, third}));
        const auto tracks = result["sources"].toArray();
        QCOMPARE(tracks.size(), 4);
        QCOMPARE(tracks[0].toObject()["audioTrackId"].toInt(), 2);
        QCOMPARE(tracks[1].toObject()["audioTrackId"].toInt(), 3);
        QCOMPARE(tracks[2].toObject()["audioTrackId"].toInt(), 1);
        QVERIFY(!DomainAffinity::begin(candidates, "https://plugin.example/other").network);
        for (const auto *other :
             {"https://a.example/file%2F?q=1&k=a", "https://a.example/file%2f?k=a&q=1",
              "http://127.0.0.1/file%2f?q=1&k=a", "https://user@a.example/file%2f?q=1&k=a",
              "file:///tmp/track"}) {
            candidates.urls = {other, second};
            auto original = source(other);
            original["backup_urls"] = QJsonArray{second};
            result = original;
            affinity.rank(candidates, result);
            QCOMPARE(result, original);
        }
        QVERIFY(affinity.setEnabled(false));
        candidates.urls = {first, second, third};
        result = payload;
        affinity.rank(candidates, result);
        QCOMPARE(result, payload);
        QVERIFY(!settings.portableValues().contains("playback/domainScores"));
    }

    void cloudAffinityPreservesPerDomainSignatures()
    {
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/domainAffinityEnabled", true);
        settings.setValue(
            "playback/domainScores",
            QVariantMap{{"wifi", QVariantMap{{"b.example", QVariantMap{{"score", 21}}}}}});
        DomainAffinity affinity(settings, nullptr,
                                [] { return PlaybackNetwork::Identity{"wifi", "Home"}; });
        PlaybackSourceRequest request(f.api, f.membership, nullptr, &f.cloud, nullptr, nullptr,
                                      &affinity);
        QSignalSpy ready(&request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "cloud-file:71";
        track.hash = hashA;
        track.catalogMetadata = {
            {"source_kind", "cloud"},
            {"cloud_source", CloudAudioIndex::fromRow(file(12, hashA, 71, hashC))}};
        const QString first = "http://a.example/202612231000/" + hashB + "/" + hashA;
        const QString second = "http://b.example/202612231000/" + hashC + "/" + hashA;
        const QJsonObject payload{
            {"urls", QJsonArray{first}}, {"backup_urls", QJsonArray{second}}, {"hash", hashA}};
        request.resolve(track, ApiClient::PlaybackQuality::Automatic, ApiClient::SoundEffect::None);
        const auto id = ApiClientTestAccess::pending(f.api, "user_cloud_url");
        QVERIFY(id);
        ApiClientTestAccess::finish(f.api, id, payload);
        QTRY_COMPARE(ready.size(), 1);
        const auto result = ready.first()[2].toJsonObject();
        QCOMPARE(result["source_kind"].toString(), QString("cloud"));
        QCOMPARE(PlaybackSourceRequest::usableUrls(result), QStringList({second, first}));
        auto candidates = request.affinityCandidates();
        QCOMPARE(candidates.urls, QStringList({first, second}));
        QCOMPARE(DomainAffinity::begin(candidates, second).domain, QString("b.example"));
        QVERIFY(!DomainAffinity::begin(candidates, second + "?plugin").network);

        const auto staysInOrder = [&](const QString &kind, const QString &backup,
                                      const QString &hash) {
            auto input = payload;
            input["backup_urls"] = QJsonArray{backup};
            input["source_kind"] = kind;
            input["hash"] = hash;
            auto ranked = input;
            affinity.rank({candidates.network, {first, backup}}, ranked);
            QCOMPARE(ranked, input);
        };
        staysInOrder("catalog", second, hashA);
        staysInOrder("cloud", second, hashB);
        staysInOrder("cloud", second.chopped(32) + hashB, hashA);
        staysInOrder("cloud", QString(second).replace("1000/", "1001/"), hashA);
        staysInOrder("cloud", second + "?extra=1", hashA);
        staysInOrder("cloud", QString(second).replace(hashC, "other"), hashA);

        // Choosing the catalog for a cloud track must use the catalog's own candidates.
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "flac"}, {"hash", hashB}}}}};
        request.resolve(track, ApiClient::PlaybackQuality::Flac, ApiClient::SoundEffect::None,
                        rights, false, true, {}, "catalog");
        const auto catalog = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(catalog);
        const QString a = "https://a.example/catalog", b = "https://b.example/catalog";
        ApiClientTestAccess::finish(
            f.api, catalog, QJsonObject{{"urls", QJsonArray{a}}, {"backup_urls", QJsonArray{b}}});
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(PlaybackSourceRequest::usableUrls(ready.last()[2].toJsonObject()),
                 QStringList({b, a}));
        QVERIFY(!DomainAffinity::begin(request.affinityCandidates(), first).network);

        QVERIFY(affinity.setEnabled(false));
        request.resolve(track, ApiClient::PlaybackQuality::Automatic, ApiClient::SoundEffect::None);
        const auto retry = ApiClientTestAccess::pending(f.api, "user_cloud_url");
        QVERIFY(retry);
        ApiClientTestAccess::finish(f.api, retry, payload);
        QCOMPARE(ready.size(), 3);
        QCOMPARE(PlaybackSourceRequest::usableUrls(ready.last()[2].toJsonObject()),
                 QStringList({first, second}));
        QSignalSpy updated(&affinity, &DomainAffinity::scoresChanged);
        auto attempt = DomainAffinity::begin(request.affinityCandidates(), first);
        affinity.progress(attempt);
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(settings.value("playback/domainScores")
                     .toMap()["wifi"]
                     .toMap()["a.example"]
                     .toMap()["score"]
                     .toInt(),
                 1);
    }
    void domainResultsVerifyNetworkAndDeduplicate()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        const QString url = "https://cdn.example/path?token=private";
        const QString network(64, 'a');
        auto key = std::make_shared<QString>(network);
        DomainAffinity affinity(settings, nullptr,
                                [key] { return PlaybackNetwork::Identity{*key, "Home"}; });
        QVERIFY(affinity.setEnabled(false));
        QSignalSpy updated(&affinity, &DomainAffinity::scoresChanged);
        QSignalSpy probed(&affinity, &DomainAffinity::networkReady);
        DomainAffinity::Candidates input{affinity.prefetch(), {url}};
        QVERIFY(!affinity.shouldWait(input));
        auto attempt = DomainAffinity::begin(input, url);
        affinity.progress(attempt);
        affinity.progress(attempt);
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(probed.size(), 2);
        const auto entry = [&] {
            return affinity.networks().value(0).toMap().value("rows").toList().value(0).toMap();
        };
        QCOMPARE(entry()["score"].toInt(), 1);
        for (const auto *reason : {"device lost", "seek failed", "cancelled", "stale", "output",
                                   "DSP", "active decoder stopped"})
            affinity.failure(attempt, {{"error_code", "decode"}, {"message", reason}});
        const QJsonObject failure{{"error_code", "network"}, {"message", "HTTP 500"}};
        affinity.failure(attempt, failure);
        affinity.failure(attempt, failure);
        QTRY_COMPARE(updated.size(), 2);
        QCOMPARE(entry()["failures"].toInt(), 1);
        QCOMPARE(entry()["score"].toInt(), 1);
        for (int i = 2; i <= 3; ++i) {
            attempt = DomainAffinity::begin(input, url);
            affinity.failure(attempt, failure);
            QTRY_COMPARE(updated.size(), i + 1);
            QCOMPARE(entry()["failures"].toInt(), i);
            QCOMPARE(entry()["score"].toInt(), 0);
        }
        attempt = DomainAffinity::begin(input, url);
        affinity.progress(attempt);
        QTRY_COMPARE(updated.size(), 5);
        QCOMPARE(entry()["failures"].toInt(), 0);
        QCOMPARE(entry()["score"].toInt(), 1);
        settings.sync();
        SettingsStore reopened(settings.fileName());
        DomainAffinity restored(reopened, nullptr);
        QCOMPARE(restored.networks(), affinity.networks());
        QCOMPARE(restored.networks().first().toMap()["label"].toString(), QString("Home"));
        QVERIFY(restored.currentNetwork()["key"].toString().isEmpty());
        QVERIFY(!settings.portableValues().contains("playback/domainNetworkNames"));
        QVERIFY(!restored.enabled());
        QVERIFY(!QJsonDocument::fromVariant(settings.value("playback/domainScores"))
                     .toJson()
                     .contains("private"));
        *key = QString(64, 'b');
        attempt = DomainAffinity::begin(input, url);
        const auto before = probed.size();
        affinity.progress(attempt);
        QTRY_VERIFY(probed.size() > before);
        QCOMPARE(updated.size(), 5);
        *key = network;
        attempt = DomainAffinity::begin(input, url);
        affinity.progress(attempt);
        QVERIFY(affinity.resetScores());
        QTRY_VERIFY(probed.size() > before + 1);
        QVERIFY(affinity.networks().isEmpty());
        QVERIFY(!settings.contains("playback/domainScores"));
        QVERIFY(!settings.contains("playback/domainNetworkNames"));
    }

    void domainConnectionFollowsNetworkWithoutCreatingScores()
    {
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        const auto first = PlaybackNetwork::wifi("02:00:00:00:00:01", "客厅 Wi-Fi");
        const auto second = PlaybackNetwork::wifi("02:00:00:00:00:02", "客厅 Wi-Fi");
        QVERIFY(first.key != second.key);
        QVERIFY(PlaybackNetwork::wifi("02:00:00:00:00:01", "<redacted>").name.isEmpty());
        auto current = std::make_shared<PlaybackNetwork::Identity>(first);
        DomainAffinity affinity(settings, nullptr, [current] { return *current; });
        QSignalSpy ready(&affinity, &DomainAffinity::networkReady);
        QSignalSpy changed(&affinity, &DomainAffinity::currentNetworkChanged);
        affinity.refreshNetwork();
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(affinity.currentNetwork()["key"].toString(), first.key);
        QCOMPARE(affinity.currentNetwork()["label"].toString(), first.name);
        affinity.refreshNetwork();
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(changed.size(), 1);
        *current = second;
        affinity.refreshNetwork();
        QTRY_COMPARE(ready.size(), 3);
        QCOMPARE(affinity.currentNetwork()["key"].toString(), second.key);
        *current = {};
        affinity.refreshNetwork();
        QTRY_COMPARE(ready.size(), 4);
        QCOMPARE(changed.size(), 3);
        QVERIFY(affinity.currentNetwork()["key"].toString().isEmpty());
        QVERIFY(affinity.currentNetwork()["label"].toString().isEmpty());
        QVERIFY(!settings.contains("playback/domainNetworkNames"));
        QVERIFY(affinity.networks().isEmpty());
    }

    void domainRankingDeadlineAndCancellation()
    {
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/domainAffinityEnabled", true);
        settings.setValue(
            "playback/domainScores",
            QVariantMap{{"key", QVariantMap{{"b.example", QVariantMap{{"score", 21}}}}}});
        const auto gate = std::make_shared<QSemaphore>();
        DomainAffinity affinity(settings, nullptr, [gate] {
            gate->tryAcquire(1, 3000);
            return PlaybackNetwork::Identity{"key", "Home"};
        });
        PlaybackSourceRequest request(f.api, f.membership, nullptr, nullptr, nullptr, nullptr,
                                      &affinity);
        QSignalSpy ready(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy probed(&affinity, &DomainAffinity::networkReady);
        const QJsonObject payload{{"urls", QJsonArray{"https://a.example/x"}},
                                  {"backup_urls", QJsonArray{"https://b.example/x"}}};
        auto network = affinity.prefetch();
        PlaybackSourceRequestTestAccess::publishCatalog(request, network, payload);
        QVERIFY(ready.isEmpty());
        request.cancel();
        PlaybackSourceRequestTestAccess::publishCatalog(request, network, payload);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 500);
        QVERIFY(probed.isEmpty());
        gate->release();
        QCOMPARE(ready.first()[2].toJsonObject()["urls"].toArray().first().toString(),
                 "https://a.example/x");
        QTRY_COMPARE(probed.size(), 1);
        QCOMPARE(ready.size(), 1);
        PlaybackSourceRequestTestAccess::publishCatalog(request, network, payload);
        QCOMPARE(ready.size(), 2);
        QCOMPARE(ready.last()[2].toJsonObject()["urls"].toArray().first().toString(),
                 "https://b.example/x");
    }
    void anonymousAuthorizationFailureKeepsItsActionAndCode()
    {
        Fixture f;
        QVERIFY(f.api.setAccount(0, {}));
        MembershipServiceTestAccess::nonVip(f.membership);
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        QSignalSpy expired(&f.api, &ApiClient::authenticationExpired);
        PlaybackTrack track;
        track.id = "anonymous-song";
        track.hash = hashA;
        track.songId = 123;
        track.albumId = 456;
        request.resolve(
            track, ApiClient::PlaybackQuality::Standard, ApiClient::SoundEffect::None,
            {{"hash", hashA},
             {"variants",
              QJsonArray{QJsonObject{
                  {"quality", "128"}, {"hash", hashA}, {"privilege", 8}, {"service_status", 1}}}}});
        int attempts = 0;
        while (const auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")) {
            QVERIFY(++attempts <= 4);
            f.api.cancel(id);
            // Native error projection of the sampled anonymous user_verify failure.
            emit f.api.failed(
                id, 1, R"({"kind":"business","message":"获取歌曲播放授权失败","code":35002})");
        }
        QVERIFY(attempts > 0); // Anonymous playback still reaches authorization.
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().first().toString(),
                 QStringLiteral("获取歌曲播放授权失败（错误码 35002）"));
        QVERIFY(expired.isEmpty());
    }
    void authenticationExpiredStopsCurrentPreloadAndScheduledSkip_data()
    {
        QTest::addColumn<QString>("stage");
        QTest::addColumn<int>("code");
        for (const auto &stage : {"current", "preload", "pending-skip"})
            for (const int code : {35005, 20018})
                QTest::newRow(qPrintable(QString("%1-%2").arg(stage).arg(code)))
                    << QString(stage) << code;
    }
    void authenticationExpiredStopsCurrentPreloadAndScheduledSkip()
    {
        QFETCH(QString, stage);
        QFETCH(int, code);
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackService playback(f.api, settings, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        playback.preferences()->setAutoNext(true);
        playback.preferences()->setAutoNextDelaySeconds(1);
        playback.preferences()->setAutoNextMaxAttempts(10);
        PlaybackTracks tracks;
        for (int index = 0; index < 3; ++index) {
            PlaybackTrack track;
            track.id = QString::number(index + 1);
            track.songId = index + 1;
            track.hash = hashA;
            track.title = QString("Authentication stop %1").arg(index);
            tracks.append(track);
        }
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "flac"}, {"hash", hashC}}}}};
        QSignalSpy notices(&playback, &PlaybackService::failureNotice);
        QSignalSpy expired(&f.api, &ApiClient::authenticationExpired);
        PlaybackServiceTestAccess::prepareAuthenticationStop(playback, tracks, stage, rights);
        if (stage == "pending-skip") {
            QTRY_COMPARE(notices.size(), 1);
            QVERIFY(
                notices.first().first().toString().contains(QStringLiteral("1 秒后尝试下一首")));
        } else
            // Production source extensions dispatch their continuation asynchronously.
            QTRY_VERIFY(ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        const auto previousNotices = notices.size();
        // Anonymous and candidate-account failures cannot stop this session.
        const auto anonymous = f.api.search(ApiClient::SearchKind::Song, QString(), 1, 30,
                                            {AuthenticationMode::DeviceOnly});
        ApiClientTestAccess::expire(f.api, anonymous, code);
        const auto candidate = f.api.validateAccount(900002, "candidate-token", {});
        ApiClientTestAccess::expire(f.api, candidate, code);
        QCOMPARE(expired.size(), 0);
        QVERIFY(PlaybackServiceTestAccess::autoplay(playback));
        auto request = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        if (stage == "pending-skip")
            request = f.api.userDetail();
        QVERIFY(request);
        ApiClientTestAccess::expire(f.api, request, code);
        QCOMPARE(expired.size(), 1); // Drives the shared account-expired dialog.
        QVERIFY(!playback.loading());
        QVERIFY(!playback.playing());
        QVERIFY(!PlaybackServiceTestAccess::autoplay(playback));
        QVERIFY(!PlaybackServiceTestAccess::hasSourceContext(playback));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "kmr_audio_mv"));
        QVERIFY(playback.preferences()->autoNext()); // Keep the user's policy.
        QCOMPARE(playback.queue()->currentIndex(), 0);
        const auto late = QJsonDocument(source("https://example.invalid/late")).toJson();
        emit f.api.succeeded(request, late);
        QTest::qWait(1200); // Cross the previously configured auto-skip deadline.
        QCOMPARE(playback.queue()->currentIndex(), 0);
        QCOMPARE(notices.size(), previousNotices);
        QVERIFY(!playback.loading());
        QVERIFY(!playback.playing());
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QSignalSpy closed(&playback, &PlaybackService::closed);
        PlaybackServiceTestAccess::nativeNotifications(playback);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void legacyFreeQualityUsesSameQualityOrigin_data()
    {
        QTest::addColumn<QString>("quality");
        QTest::addColumn<bool>("compatibility");
        QTest::newRow("hq-compatible") << QString("higher") << true;
        QTest::newRow("sq-compatible") << QString("flac") << true;
        QTest::newRow("hq-strict") << QString("higher") << false;
        QTest::newRow("sq-strict") << QString("flac") << false;
    }
    void legacyFreeQualityUsesSameQualityOrigin()
    {
        QFETCH(QString, quality);
        QFETCH(bool, compatibility);
        using Q = ApiClient::PlaybackQuality;
        Fixture f;
        MembershipServiceTestAccess::nonVip(f.membership);
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "410300671";
        track.songId = 410300671;
        track.albumId = 57386687;
        track.hash = hashA;
        const auto file = [](const QString &quality, const QString &hash) {
            return QJsonObject{{"quality", quality},  {"hash", hash},      {"privilege", 5},
                               {"service_status", 0}, {"payment_type", 0}, {"price_units", 0}};
        };
        const auto ogg = QString(32, 'd');
        const QJsonObject rights{
            {"variants", QJsonArray{file("128", hashA), file("320", hashB), file("flac", hashC)}},
            {"ogg_high", QJsonObject{{"hash", ogg}}}};
        const auto target = quality == "higher" ? Q::Higher : Q::Flac;
        const auto hash = quality == "higher" ? hashB : hashC;
        QVERIFY(PlaybackSourcePlan::qualityAccessReason(target, {true, false, false}, true, rights)
                    .isEmpty());
        request.resolve(track, target, ApiClient::SoundEffect::None, rights, compatibility);
        const auto first = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(first);
        QCOMPARE(ApiClientTestAccess::query(f.api, first).value("hash").toString(), hash);
        QCOMPARE(ApiClientTestAccess::query(f.api, first).value("quality").toString(), quality);
        QVERIFY(!ApiClientTestAccess::query(f.api, first).contains("origin_page"));
        ApiClientTestAccess::fail(f.api, first);
        const auto alternate = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(alternate);
        QCOMPARE(ApiClientTestAccess::query(f.api, alternate).value("hash").toString(), hash);
        QCOMPARE(ApiClientTestAccess::query(f.api, alternate).value("quality").toString(), quality);
        QCOMPARE(ApiClientTestAccess::query(f.api, alternate).value("origin_page").toString(),
                 QString("356753938"));
        QVERIFY(resolved.isEmpty());
        auto audio = source("https://example.invalid/authorized-legacy-quality");
        audio["hash"] = quality == "higher" ? ogg : hash;
        ApiClientTestAccess::finish(f.api, alternate, audio);
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][4].toString(), quality);
    }
    void legacyFreeRequiresExplicitPaymentFacts()
    {
        using Q = ApiClient::PlaybackQuality;
        const QJsonObject file{{"quality", "flac"},   {"hash", hashC},     {"privilege", 5},
                               {"service_status", 0}, {"payment_type", 0}, {"price_units", 0}};
        const auto rights = [](const QJsonObject &file) {
            return QJsonObject{{"variants", QJsonArray{file}}};
        };
        auto fact = file;
        fact.remove("payment_type");
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::Flac, {true, false, false}, true,
                                                         rights(fact))
                     .isEmpty());
        fact = file;
        fact.remove("price_units");
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::Flac, {true, false, false}, true,
                                                         rights(fact))
                     .isEmpty());
        fact = file;
        fact["payment_type"] = 3;
        fact["price_units"] = 200;
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::Flac, {true, false, false}, true,
                                                         rights(fact))
                     .isEmpty());
        QVERIFY(PlaybackSourcePlan::catalog(hashA, rights(fact), Q::Flac,
                                            ApiClient::SoundEffect::None, true, true,
                                            {true, false, false})
                    .isEmpty());
        fact = file;
        fact["quality"] = "viper_tape";
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::ViperTape, {true, false, false}, true,
                                                         rights(fact))
                     .isEmpty());
        const auto plan =
            PlaybackSourcePlan::catalog(hashA, rights(file), Q::Flac, ApiClient::SoundEffect::None,
                                        true, true, {true, false, false});
        QCOMPARE(plan[0].quality, Q::Flac);
        QCOMPARE(plan[1].quality, Q::Flac);
        QCOMPARE(plan[1].originPage, QString("356753938"));
        QCOMPARE(plan[2].quality, Q::Automatic);
    }
    void replacedCatalogResource_data()
    {
        QTest::addColumn<bool>("known");
        QTest::addColumn<bool>("preloading");
        QTest::addColumn<bool>("compatibility");
        QTest::newRow("current-known-compatible") << true << false << true;
        QTest::newRow("current-fetched-strict") << false << false << false;
        QTest::newRow("preloaded-known-compatible") << true << true << true;
        QTest::newRow("preloaded-fetched-strict") << false << true << false;
    }
    void replacedCatalogResource()
    {
        QFETCH(bool, known);
        QFETCH(bool, preloading);
        QFETCH(bool, compatibility);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "795678654";
        track.songId = 795678654;
        track.albumId = 162333400;
        track.hash = hashA;
        const QJsonObject missing{
            {"hash", hashA}, {"resource_error", 6}, {"variants", QJsonArray{}}};
        request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                        known ? missing : QJsonObject{}, compatibility, true, {}, {}, false, false,
                        preloading);
        if (!known) {
            const auto id = ApiClientTestAccess::pending(f.api, "privilege_lite");
            QVERIFY(id);
            ApiClientTestAccess::finish(f.api, id, QJsonArray{missing});
        }
        const auto locator = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(locator);
        // Fresh membership can settle synchronously inside startCatalog().
        // Its reentrant continuation must not issue another old-hash query.
        QVERIFY(!ApiClientTestAccess::pending(f.api, "privilege_lite"));
        const auto query = ApiClientTestAccess::query(f.api, locator);
        QCOMPARE(query.value("hash").toString(), hashA);
        QCOMPARE(query.value("quality").toString(), QString("automatic"));
        QCOMPARE(query.value("song_id").toInteger(), qint64(track.songId));
        QCOMPARE(query.value("album_id").toInteger(), qint64(track.albumId));
        auto locatorSource = source("https://example.invalid/locator-only");
        locatorSource["hash"] = hashB;
        ApiClientTestAccess::finish(f.api, locator, locatorSource);
        QVERIFY(resolved.isEmpty()); // The locator's SD URL must never be adopted.
        const auto rights = ApiClientTestAccess::pending(f.api, "privilege_lite");
        QVERIFY(rights);
        QCOMPARE(ApiClientTestAccess::query(f.api, rights)
                     .value("resources")
                     .toArray()
                     .first()
                     .toObject()
                     .value("hash")
                     .toString(),
                 hashB);
        const QJsonObject current{
            {"hash", hashB},
            {"resource_error", 0},
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "high"}, {"hash", hashC}}}}};
        ApiClientTestAccess::finish(f.api, rights, QJsonArray{current});
        const auto actual = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(actual);
        QCOMPARE(ApiClientTestAccess::query(f.api, actual).value("hash").toString(), hashC);
        QCOMPARE(ApiClientTestAccess::query(f.api, actual).value("quality").toString(),
                 QString("hi_res"));
        auto audio = source("https://example.invalid/actual-hires");
        audio["hash"] = hashC;
        ApiClientTestAccess::finish(f.api, actual, audio);
        QCOMPARE(resolved.size(), 1);
        QVERIFY(failed.isEmpty());
        QCOMPARE(qvariant_cast<PlaybackTrack>(resolved[0][0]).stableKey(), track.stableKey());
        QCOMPARE(resolved[0][1].toJsonObject().value("hash").toString(), hashB);
        QCOMPARE(resolved[0][2].toJsonObject().value("urls").toArray().first().toString(),
                 QString("https://example.invalid/actual-hires"));
        QCOMPARE(resolved[0][4].toString(), QString("hi_res"));
    }
    void removedCatalogWithVariantsDoesNotRefresh_data()
    {
        QTest::addColumn<bool>("known");
        QTest::addColumn<bool>("preloading");
        QTest::newRow("current-known") << true << false;
        QTest::newRow("current-fetched") << false << false;
        QTest::newRow("preloaded-known") << true << true;
        QTest::newRow("preloaded-fetched") << false << true;
    }
    void removedCatalogWithVariantsDoesNotRefresh()
    {
        QFETCH(bool, known);
        QFETCH(bool, preloading);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "removed-with-variants";
        track.hash = hashA;
        const QJsonObject rights{
            {"hash", hashA},
            {"resource_error", 6},
            {"variants", QJsonArray{QJsonObject{{"quality", "high"}, {"hash", hashB}}}}};
        request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                        known ? rights : QJsonObject{}, true, true, {}, {}, false, false,
                        preloading);
        if (!known) {
            const auto id = ApiClientTestAccess::pending(f.api, "privilege_lite");
            QVERIFY(id);
            ApiClientTestAccess::finish(f.api, id, QJsonArray{rights});
        }
        const auto actual = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(actual);
        const auto query = ApiClientTestAccess::query(f.api, actual);
        QCOMPARE(query.value("hash").toString(), hashB);
        QCOMPARE(query.value("quality").toString(), QString("hi_res"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "privilege_lite"));
        ApiClientTestAccess::finish(f.api, actual,
                                    source("https://example.invalid/existing-hires"));
        QCOMPARE(resolved.size(), 1);
        QVERIFY(failed.isEmpty());
        QCOMPARE(qvariant_cast<PlaybackTrack>(resolved[0][0]).stableKey(), track.stableKey());
        QCOMPARE(resolved[0][4].toString(), QString("hi_res"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
    }
    void effectHashCaseDoesNotRepeatRequest_data()
    {
        QTest::addColumn<QString>("effectHash");
        QTest::newRow("same-case") << hashA;
        QTest::newRow("upper-case") << hashA.toUpper();
    }
    void effectHashCaseDoesNotRepeatRequest()
    {
        QFETCH(QString, effectHash);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "effect-same-resource";
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "piano"}, {"hash", effectHash}},
                                    QJsonObject{{"quality", "128"}, {"hash", hashB}}}}};
        request.resolve(track, ApiClient::PlaybackQuality::Standard, ApiClient::SoundEffect::Piano,
                        rights, false);
        const auto effect = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(effect);
        QCOMPARE(ApiClientTestAccess::query(f.api, effect).value("hash").toString(), hashA);
        ApiClientTestAccess::fail(f.api, effect);
        // One failed effect request must advance directly to the ordinary
        // quality candidate, even when the same effect hash differs in case.
        const auto ordinary = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(ordinary);
        QCOMPARE(ApiClientTestAccess::query(f.api, ordinary).value("hash").toString(), hashB);
        QCOMPARE(ApiClientTestAccess::query(f.api, ordinary).value("quality").toString(),
                 QString("standard"));
        ApiClientTestAccess::finish(f.api, ordinary, source("https://example.invalid/no-effect"));
        QCOMPARE(resolved.size(), 1);
        QVERIFY(resolved[0][3].toBool());
        QVERIFY(failed.isEmpty());
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "privilege_lite"));
    }
    void catalogRefreshIsBounded_data()
    {
        QTest::addColumn<QString>("failure");
        for (const auto *name :
             {"request-failed", "invalid-hash", "no-url", "replacement-also-missing"})
            QTest::newRow(name) << QString(name);
    }
    void removedCatalogRecoversAuthorizedStandardSource_data()
    {
        QTest::addColumn<QString>("responseHash");
        QTest::addColumn<bool>("preloading");
        QTest::addColumn<bool>("effect");
        for (const auto &hash : {hashA, hashA.toUpper(), QString()})
            for (bool preload : {false, true})
                for (bool effect : {false, true})
                    QTest::newRow(qPrintable(QString("%1-%2-%3")
                                                 .arg(hash.isEmpty() ? "absent" : hash)
                                                 .arg(preload)
                                                 .arg(effect)))
                        << hash << preload << effect;
    }
    void removedCatalogRecoversAuthorizedStandardSource()
    {
        QFETCH(QString, responseHash);
        QFETCH(bool, preloading);
        QFETCH(bool, effect);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        auto track = PlaybackTrack::fromDomain(
            {{"id", "27602112"}, {"hash", hashA}, {"album_id", "528463"}});
        QCOMPARE(track.songId, 27602112ULL); // Search MixSongID survives into the tracker request.
        request.resolve(track, ApiClient::PlaybackQuality::HiRes,
                        effect ? ApiClient::SoundEffect::Piano : ApiClient::SoundEffect::None, {},
                        false, true, {}, {}, false, false, preloading);
        const auto rights = ApiClientTestAccess::pending(f.api, "privilege_lite");
        QVERIFY(rights);
        const QJsonObject missing{{"hash", hashA},
                                  {"song_id", 0},
                                  {"album_id", "0"},
                                  {"resource_error", 6},
                                  {"variants", QJsonArray{}}};
        ApiClientTestAccess::finish(f.api, rights, QJsonArray{missing});
        const auto locator = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(locator);
        QCOMPARE(ApiClientTestAccess::query(f.api, locator).value("song_id").toInteger(), 27602112);
        QCOMPARE(ApiClientTestAccess::query(f.api, locator).value("album_id").toInteger(), 528463);
        auto candidate = source("https://example.invalid/recovered");
        candidate["hash"] = responseHash;
        candidate["backup_urls"] = QJsonArray{"https://example.invalid/backup"};
        candidate["loudness"] = -10.5;
        candidate["peak"] = 0.9;
        candidate["gain"] = 1.2;
        ApiClientTestAccess::finish(f.api, locator, candidate);
        if (effect) {
            QVERIFY(resolved.isEmpty());
            const auto pending = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
            QVERIFY(pending);
            QCOMPARE(ApiClientTestAccess::query(f.api, pending).value("effect").toString(),
                     QString("piano"));
            ApiClientTestAccess::fail(f.api, pending);
        }
        QCOMPARE(resolved.size(), 1);
        QVERIFY(failed.isEmpty());
        const auto actual = resolved[0][2].toJsonObject();
        QCOMPARE(actual.value("urls"), candidate.value("urls"));
        QCOMPARE(actual.value("backup_urls"), candidate.value("backup_urls"));
        QCOMPARE(actual.value("loudness").toDouble(), -10.5);
        QCOMPARE(actual.value("peak").toDouble(), 0.9);
        QCOMPARE(actual.value("gain").toDouble(), 1.2);
        QCOMPARE(actual.value("effect").toString(), QString("none"));
        QCOMPARE(resolved[0][4].toString(), QString("standard"));
        QCOMPARE(qvariant_cast<PlaybackTrack>(resolved[0][0]).stableKey(), track.stableKey());
        QCOMPARE(resolved[0][1].toJsonObject(), missing); // No fabricated quality rights.
        QVERIFY(!ApiClientTestAccess::pending(f.api, "privilege_lite"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QVERIFY(request.continueAfterFailure());
        QCOMPARE(failed.size(), 1);
        QCOMPARE(resolved.size(), 1);
        QVERIFY(!ApiClientTestAccess::pending(
            f.api, "song_url_auth_merge")); // A used locator is never retried.
    }
    void catalogRefreshIsBounded()
    {
        QFETCH(QString, failure);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "old-song";
        track.songId = 123;
        track.albumId = 456;
        track.hash = hashA;
        request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                        {{"hash", hashA}, {"resource_error", 6}, {"variants", QJsonArray{}}});
        const auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        if (failure == "request-failed") {
            ApiClientTestAccess::fail(f.api, id);
        } else {
            auto candidate = source("https://example.invalid/locator");
            candidate["hash"] = failure == "invalid-hash" ? QString("not-a-hash") : hashB;
            if (failure == "no-url")
                candidate["urls"] = QJsonArray{};
            ApiClientTestAccess::finish(f.api, id, candidate);
            if (failure == "replacement-also-missing") {
                const auto rights = ApiClientTestAccess::pending(f.api, "privilege_lite");
                QVERIFY(rights);
                ApiClientTestAccess::finish(f.api, rights,
                                            QJsonArray{QJsonObject{{"hash", hashB},
                                                                   {"resource_error", 6},
                                                                   {"variants", QJsonArray{}}}});
            }
        }
        QCOMPARE(failed.size(), 1);
        QVERIFY(resolved.isEmpty());
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QVERIFY2(!ApiClientTestAccess::pending(f.api, "privilege_lite"),
                 qPrintable(
                     QJsonDocument(ApiClientTestAccess::query(f.api, ApiClientTestAccess::pending(
                                                                         f.api, "privilege_lite")))
                         .toJson()));
    }
    void recoveredSourceUsesEffectAndTransformLifecycle_data()
    {
        QTest::addColumn<QString>("mode");
        for (const auto *mode :
             {"effect-success", "transform-reject", "cancel-transform", "account-transform"})
            QTest::newRow(mode) << QString(mode);
    }
    void recoveredSourceUsesEffectAndTransformLifecycle()
    {
        QFETCH(QString, mode);
        Fixture f;
        PlaybackSourceExtensions extensions(nullptr);
        PlaybackSourceRequest request(f.api, f.membership, nullptr, nullptr, &extensions);
        PlaybackSourceExtensions::Reply reply;
        QVariantMap transformed;
        PlaybackSourceExtensions::Resolver resolver;
        resolver.key = "test.recovery";
        resolver.revision = "1";
        resolver.transform = true;
        resolver.stages = {"catalog"};
        resolver.valid = [] { return true; };
        resolver.invoke = [&](const QString &method, const QVariantMap &args, QObject *,
                              PlaybackSourceExtensions::Reply done) {
            QCOMPARE(method, QString("transform"));
            transformed = args.value("source").toMap();
            reply = std::move(done);
        };
        resolver.report = [](const QString &) {};
        QVERIFY(extensions.add(resolver));
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "123";
        track.songId = 123;
        track.hash = hashA;
        const bool effect = mode == "effect-success";
        request.resolve(track, ApiClient::PlaybackQuality::Standard,
                        effect ? ApiClient::SoundEffect::Piano : ApiClient::SoundEffect::None,
                        {{"hash", hashA}, {"resource_error", 6}, {"variants", QJsonArray{}}});
        QTRY_VERIFY(ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        auto candidate = source("https://example.invalid/standard");
        candidate["hash"] = hashA;
        ApiClientTestAccess::finish(
            f.api, ApiClientTestAccess::pending(f.api, "song_url_auth_merge"), candidate);
        if (effect) {
            const auto pending = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
            QVERIFY(pending);
            ApiClientTestAccess::finish(f.api, pending, source("https://example.invalid/piano"));
        }
        QTRY_VERIFY(bool(reply));
        QCOMPARE(transformed.value("quality").toString(), QString("standard"));
        QCOMPARE(transformed.value("effect").toString(),
                 effect ? QString("piano") : QString("none"));
        if (mode == "cancel-transform")
            request.cancel();
        if (mode == "account-transform")
            QVERIFY(f.api.setAccount(900002, "another-fixture"));
        reply(true, mode == "transform-reject" ? QVariant(false) : QVariant());
        if (effect) {
            QTRY_COMPARE(resolved.size(), 1);
            QCOMPARE(resolved[0][2].toJsonObject().value("urls").toArray().first().toString(),
                     QString("https://example.invalid/piano"));
            QVERIFY(failed.isEmpty());
        } else if (mode == "transform-reject") {
            QTRY_COMPARE(failed.size(), 1);
            QVERIFY(resolved.isEmpty());
        } else {
            QTest::qWait(10);
            QVERIFY(resolved.isEmpty());
            QVERIFY(failed.isEmpty());
        }
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
    }
    void catalogRefreshCancellation_data()
    {
        QTest::addColumn<bool>("rightsStage");
        QTest::addColumn<bool>("accountChange");
        QTest::newRow("cancel-locator") << false << false;
        QTest::newRow("cancel-rights") << true << false;
        QTest::newRow("account-locator") << false << true;
        QTest::newRow("account-rights") << true << true;
    }
    void catalogRefreshCancellation()
    {
        QFETCH(bool, rightsStage);
        QFETCH(bool, accountChange);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy privileges(&request, &PlaybackSourceRequest::privilegesReady);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "cancelled-song";
        track.songId = 123;
        track.albumId = 456;
        track.hash = hashA;
        request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                        {{"hash", hashA}, {"resource_error", 6}, {"variants", QJsonArray{}}});
        auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        auto candidate = source("https://example.invalid/late");
        candidate["hash"] = hashB;
        if (rightsStage) {
            ApiClientTestAccess::finish(f.api, id, candidate);
            id = ApiClientTestAccess::pending(f.api, "privilege_lite");
            QVERIFY(id);
        }
        if (accountChange)
            QVERIFY(f.api.setAccount(900002, "other-isolated-token"));
        else
            request.cancel();
        ApiClientTestAccess::finish(
            f.api, id,
            rightsStage
                ? QJsonValue(QJsonArray{QJsonObject{
                      {"hash", hashB},
                      {"variants", QJsonArray{QJsonObject{{"quality", "high"}, {"hash", hashC}}}}}})
                : QJsonValue(candidate));
        QVERIFY(resolved.isEmpty());
        QVERIFY(privileges.isEmpty());
        QVERIFY(failed.isEmpty());
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "privilege_lite"));
    }
    void otherRightsFailuresDoNotRefresh_data()
    {
        QTest::addColumn<int>("resourceError");
        QTest::newRow("ordinary-unsupported") << 0;
        QTest::newRow("other-rejection") << 2;
    }
    void otherRightsFailuresDoNotRefresh()
    {
        QFETCH(int, resourceError);
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "unavailable-song";
        track.songId = 123;
        track.albumId = 456;
        track.hash = hashA;
        request.resolve(
            track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
            {{"hash", hashA}, {"resource_error", resourceError}, {"variants", QJsonArray{}}});
        QCOMPARE(failed.size(), 1);
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
    }
    void startupNetworkFailureAdvancesBackupWithoutReportingFinalFailure_data()
    {
        QTest::addColumn<qint64>("position");
        QTest::addColumn<qint64>("resume");
        QTest::newRow("fresh-input-no-seek") << qint64(0) << qint64(-1);
        QTest::newRow("preserve-progress") << qint64(13579) << qint64(13579);
    }
    void startupNetworkFailureAdvancesBackupWithoutReportingFinalFailure()
    {
        QFETCH(qint64, position);
        QFETCH(qint64, resume);
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackService playback(f.api, settings, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        {
            QMutexLocker lock(&timingLogMutex);
            timingLogRecords.clear();
        }
        previousTimingHandler = qInstallMessageHandler(captureTiming);
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previousTimingHandler); });
        PlaybackServiceTestAccess::stalledUrls(playback, position);
        QSignalSpy failures(&playback, &PlaybackService::failureNotice);
        PlaybackServiceTestAccess::event(
            playback, {{"event", "error"},
                       {"track_seq", 17},
                       {"error_code", "network"},
                       {"message", "HTTP startup input failed before first PCM; try next source"}});
        QCOMPARE(PlaybackServiceTestAccess::urlIndex(playback), 2);
        QCOMPARE(PlaybackServiceTestAccess::resumePosition(playback), resume);
        QVERIFY(playback.loading());
        QVERIFY(PlaybackServiceTestAccess::startupTimingActive(playback));
        QVERIFY(failures.isEmpty());
        QMutexLocker lock(&timingLogMutex);
        bool decoderStarted = false;
        bool playbackFailed = false;
        for (const auto &line : std::as_const(timingLogRecords)) {
            QVERIFY(!line.contains("127.0.0.1"));
            const auto facts = QJsonDocument::fromJson(line.toUtf8()).object();
            if (facts.value("stage") == "playback_failed")
                playbackFailed = true;
            if (facts.value("stage") != "decoder_started")
                continue;
            decoderStarted = true;
            QCOMPARE(facts.value("sequence").toInt(), 18);
            QCOMPARE(facts.value("url_index").toInt(), 2);
            QCOMPARE(facts.value("source_kind").toString(), QStringLiteral("catalog"));
            QCOMPARE(facts.value("quality").toString(), QStringLiteral("flac"));
            QCOMPARE(facts.value("resume_ms").toInteger(), resume);
        }
        QVERIFY(decoderStarted);
        QCOMPARE(playbackFailed, position > 0);
    }
    void outputFailureEndsStartupTimingWithoutSwitchingUrl()
    {
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackService playback(f.api, settings, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        PlaybackServiceTestAccess::stalledUrls(playback);
        PlaybackServiceTestAccess::event(playback, {{"event", "error"},
                                                    {"track_seq", 17},
                                                    {"error_code", "output-start"},
                                                    {"message", "output fixture failed"}});
        QCOMPARE(PlaybackServiceTestAccess::urlIndex(playback), 1);
        QVERIFY(!playback.loading());
        QVERIFY(!PlaybackServiceTestAccess::startupTimingActive(playback));
    }
    void sourceTimingCorrelatesStagesWithoutLeakingIdentityOrUrl()
    {
        Fixture f;
        {
            QMutexLocker lock(&timingLogMutex);
            timingLogRecords.clear();
        }
        previousTimingHandler = qInstallMessageHandler(captureTiming);
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previousTimingHandler); });
        PlaybackTrack track;
        track.id = "sensitive-track-id";
        track.hash = hashA;
        track.albumId = 456;
        track.songId = 123;
        QSignalSpy ready(&f.request, &PlaybackSourceRequest::resolved);
        f.request.resolve(track, ApiClient::PlaybackQuality::Standard,
                          ApiClient::SoundEffect::None);
        auto rights = ApiClientTestAccess::pending(f.api, "privilege_lite");
        QVERIFY(rights);
        ApiClientTestAccess::finish(
            f.api, rights,
            QJsonArray{QJsonObject{
                {"hash", hashA},
                {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}}}}}});
        quint64 request = 0;
        QTRY_VERIFY((request = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
        ApiClientTestAccess::finish(f.api, request,
                                    source("https://example.invalid/private?token=do-not-log"));
        QTRY_COMPARE(ready.size(), 1);
        QStringList stages;
        QMutexLocker lock(&timingLogMutex);
        for (const auto &line : std::as_const(timingLogRecords)) {
            QVERIFY(!line.contains(hashA));
            QVERIFY(!line.contains("do-not-log"));
            QVERIFY(!line.contains("sensitive-track-id"));
            const auto value = QJsonDocument::fromJson(line.toUtf8()).object();
            QVERIFY(value.value("elapsed_ms").isDouble());
            QVERIFY(value.value("generation").isDouble());
            stages.append(value.value("stage").toString());
        }
        for (const auto &stage : {"resolve_started", "membership_ready", "privileges_ready",
                                  "candidate_started", "candidate_ready", "source_ready"})
            QVERIFY2(stages.contains(stage), stage);
    }
    void qualityIdentityWaitsForNativeAdoption_data()
    {
        QTest::addColumn<bool>("accepted");
        QTest::newRow("adopt") << true;
        QTest::newRow("retain-old-on-rejection") << false;
    }
    void qualityIdentityWaitsForNativeAdoption()
    {
        QFETCH(bool, accepted);
        Fixture f;
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackService playback(f.api, settings, nullptr, dir.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        PlaybackTrack track;
        track.id = "source-adoption";
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}}}}};
        PlaybackServiceTestAccess::seedCatalogSelection(playback, track, rights);
        PlaybackServiceTestAccess::runningSource(playback, "catalog");
        const auto restore =
            qScopeGuard([&] { PlaybackServiceTestAccess::nativeNotifications(playback); });
        QSignalSpy failure(&playback, &PlaybackService::sourceOperationFailed);
        const auto before = PlaybackServiceTestAccess::sourceRevision(playback);
        playback.setQuality("higher");
        QCOMPARE(PlaybackServiceTestAccess::sourceRevision(playback), before + 1);
        quint64 request = 0;
        QTRY_VERIFY((request = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
        auto candidate = source("https://example.invalid/prepared-hq");
        candidate["hash"] = hashB;
        ApiClientTestAccess::finish(f.api, request, candidate);
        QTRY_VERIFY(PlaybackServiceTestAccess::sourcePrepared(playback));
        QCOMPARE(playback.quality(), QString("higher"));
        QCOMPARE(playback.resolvedQuality(), QString("standard"));
        QCOMPARE(playback.effectiveQuality(), QString("standard"));
        const auto revision = PlaybackServiceTestAccess::sourceRevision(playback);
        PlaybackServiceTestAccess::event(playback, {{"event", "source-switched"},
                                                    {"track_seq", 17},
                                                    {"source_revision", qint64(revision - 1)},
                                                    {"time", 1.},
                                                    {"duration", 60.}});
        QCOMPARE(playback.effectiveQuality(), QString("standard"));
        if (accepted) {
            PlaybackServiceTestAccess::event(playback, {{"event", "source-switched"},
                                                        {"track_seq", 17},
                                                        {"source_revision", qint64(revision)},
                                                        {"time", 1.},
                                                        {"duration", 60.}});
            QCOMPARE(playback.resolvedQuality(), QString("higher"));
            QVERIFY(!PlaybackServiceTestAccess::startupTimingActive(playback));
            QVERIFY(failure.isEmpty());
        } else {
            PlaybackServiceTestAccess::event(
                playback,
                {{"event", "error"},
                 {"track_seq", 17},
                 {"source_revision", qint64(revision)},
                 {"message",
                  "source switch cancelled: insufficient prepared audio; old source kept"}});
            QCOMPARE(failure.size(), 1);
            QCOMPARE(playback.resolvedQuality(), QString("standard"));
            QCOMPARE(playback.effectiveQuality(), QString("standard"));
            QVERIFY(playback.playing());
        }
        QCOMPARE(playback.preferences()->defaultQuality(), QString("higher"));
        QCOMPARE(settings.value("playback/defaultQuality").toString(), QString("higher"));
    }
    void selectingQualityDifferentFromActualSourceDoesNotShortCircuit()
    {
        Fixture f;
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        settings.setValue("playback/defaultQuality", "higher");
        PlaybackService playback(f.api, settings);
        PlaybackTrack track;
        track.id = "downshifted-selection";
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}}}}};
        PlaybackServiceTestAccess::seedCatalogSelection(playback, track, rights);
        PlaybackServiceTestAccess::downshiftedSelection(playback);
        QCOMPARE(playback.effectiveQuality(), QString("standard"));
        QCOMPARE(playback.quality(), QString("higher"));
        QSignalSpy preferenceChanges(playback.preferences(),
                                     &PlaybackPreferences::defaultQualityChanged);
        playback.setQuality("higher");
        quint64 id = 0;
        QTRY_VERIFY((id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("quality").toString(),
                 QString("higher"));
        QVERIFY(preferenceChanges.isEmpty());
        // Explicitly choosing the currently audible fallback should save it.
        playback.setQuality("standard");
        QCOMPARE(preferenceChanges.count(), 1);
        QCOMPARE(settings.value("playback/defaultQuality").toString(), QString("standard"));
        playback.shutdown();
    }
    void automaticFallbackUsesReturnedFileQuality_data()
    {
        QTest::addColumn<QString>("returnedHash");
        QTest::addColumn<QString>("expected");
        QTest::newRow("actual-standard") << hashA << QString("standard");
        QTest::newRow("actual-ogg-high") << QString(32, 'd') << QString("higher");
        QTest::newRow("unidentified-file") << QString(32, 'e') << QString("unknown");
    }
    void automaticFallbackUsesReturnedFileQuality()
    {
        QFETCH(QString, returnedHash);
        QFETCH(QString, expected);
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "automatic-quality";
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "flac"}, {"hash", hashC}}}},
            {"ogg_high", QJsonObject{{"hash", QString(32, 'd')}}}};
        f.request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                          rights, true);
        for (const auto &quality : {"flac", "higher", "standard"}) {
            const auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
            QVERIFY(id);
            QCOMPARE(ApiClientTestAccess::query(f.api, id).value("quality").toString(), quality);
            ApiClientTestAccess::fail(f.api, id);
        }
        const auto automatic = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QCOMPARE(ApiClientTestAccess::query(f.api, automatic).value("quality").toString(),
                 QString("automatic"));
        auto returned = source("https://example.invalid/automatic");
        returned.insert("hash", returnedHash);
        ApiClientTestAccess::finish(f.api, automatic, returned);
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][4].toString(), expected);
    }
    void liveCatalogQualitySelection_data()
    {
        QTest::addColumn<QString>("hash");
        QTest::addColumn<quint64>("songId");
        QTest::addColumn<quint64>("albumId");
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("initialQuality");
        QTest::addColumn<QString>("targetQuality");
        QTest::addColumn<QString>("actualQuality");
        QTest::addColumn<bool>("compatibility");
        QTest::addColumn<bool>("manual");
        QTest::newRow("default-hires-descends-to-sq")
            << QString("25a6f521a0335d52a94627e6da1291cd") << quint64(28006146) << quint64(8513112)
            << QStringLiteral("星星和雨的夜") << QString("standard") << QString("hi_res")
            << QString("flac") << true << false;
        QTest::newRow("yumeng-default-hq-legacy-disabled")
            << QString("afb1eed627ae609837004f3ef9cd4e73") << quint64(106489261)
            << quint64(15462792) << QStringLiteral("遇梦记 (洛天依ver.)") << QString("higher")
            << QString("higher") << QString("higher") << false << false;
        QTest::newRow("yumeng-manual-hq-legacy-disabled")
            << QString("afb1eed627ae609837004f3ef9cd4e73") << quint64(106489261)
            << quint64(15462792) << QStringLiteral("遇梦记 (洛天依ver.)") << QString("standard")
            << QString("higher") << QString("higher") << false << true;
        QTest::newRow("yumeng-default-hq-compatible")
            << QString("afb1eed627ae609837004f3ef9cd4e73") << quint64(106489261)
            << quint64(15462792) << QStringLiteral("遇梦记 (洛天依ver.)") << QString("higher")
            << QString("higher") << QString("higher") << true << false;
        QTest::newRow("yumeng-manual-hq-compatible")
            << QString("afb1eed627ae609837004f3ef9cd4e73") << quint64(106489261)
            << quint64(15462792) << QStringLiteral("遇梦记 (洛天依ver.)") << QString("standard")
            << QString("higher") << QString("higher") << true << true;
        QTest::newRow("yumeng-start-hires-compatible")
            << QString("afb1eed627ae609837004f3ef9cd4e73") << quint64(106489261)
            << quint64(15462792) << QStringLiteral("遇梦记 (洛天依ver.)") << QString("hi_res")
            << QString("hi_res") << QString("higher") << true << false;
        QTest::newRow("replaced-hires-compatible")
            << QString("de3d63f0a6f9f867d56ff38a0159fe35") << quint64(795678654)
            << quint64(162333400) << QStringLiteral("笨鸥") << QString("hi_res")
            << QString("hi_res") << QString("hi_res") << true << false;
        QTest::newRow("replaced-manual-hq-compatible")
            << QString("de3d63f0a6f9f867d56ff38a0159fe35") << quint64(795678654)
            << quint64(162333400) << QStringLiteral("笨鸥") << QString("standard")
            << QString("higher") << QString("higher") << true << true;
        QTest::newRow("legacy-free-hq-compatible")
            << QString("8C4E910D5DD7250DE34228945E8091CC") << quint64(410300671)
            << quint64(57386687) << QStringLiteral("万能诊听器") << QString("higher")
            << QString("higher") << QString("higher") << true << false;
        QTest::newRow("legacy-free-sq-compatible")
            << QString("8C4E910D5DD7250DE34228945E8091CC") << quint64(410300671)
            << quint64(57386687) << QStringLiteral("万能诊听器") << QString("flac")
            << QString("flac") << QString("flac") << true << false;
        QTest::newRow("legacy-free-manual-sq-compatible")
            << QString("8C4E910D5DD7250DE34228945E8091CC") << quint64(410300671)
            << quint64(57386687) << QStringLiteral("万能诊听器") << QString("standard")
            << QString("flac") << QString("flac") << true << true;
    }
    void liveCatalogQualitySelection()
    {
        if (qEnvironmentVariable("ECHO_LIVE_CATALOG_QUALITY") != "1")
            QSKIP("Opt-in selected account; stdin credentials only");
        QFETCH(QString, hash);
        QFETCH(quint64, songId);
        QFETCH(quint64, albumId);
        QFETCH(QString, title);
        QFETCH(QString, initialQuality);
        QFETCH(QString, targetQuality);
        QFETCH(QString, actualQuality);
        QFETCH(bool, compatibility);
        QFETCH(bool, manual);
        const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                std::istreambuf_iterator<char>());
        const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
        DeviceIdentity device{identity.value("mid").toString(),
                              identity.value("dfid").toString(),
                              identity.value("guid").toString(),
                              identity.value("mac").toString(),
                              "EchoMusicNext",
                              identity.value("uuid").toString(),
                              "-"};
        ApiClient api(device);
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/volume", 0);
        settings.setValue("playback/defaultQuality", initialQuality);
        settings.setValue("playback/compatibilityMode", compatibility);
        settings.setValue("playerEngine/audioSamplerate", "48000");
        settings.setValue("playback/transitionMode", "none");
        settings.setValue("playback/mvAudioFallbackEnabled", false);
        NetworkPreferences network(settings, api);
        QVERIFY(network.transportAvailable());
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString(),
                               identity.value("t1").toString()));
        QList<QJsonObject> acceptedSources;
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"), &network);
        PlaybackServiceTestAccess::observeEngine(playback, &acceptedSources);
        QSignalSpy sourceFailures(&playback, &PlaybackService::sourceOperationFailed);
        QSignalSpy playbackClosed(&playback, &PlaybackService::closed);
        QSignalSpy apiClosed(&api, &ApiClient::closed);
        const auto cleanup = qScopeGuard([&] {
            playback.shutdown();
            api.shutdown();
            QVERIFY2(QTest::qWaitFor(
                         [&] { return !playbackClosed.isEmpty() && !apiClosed.isEmpty(); }, 15000),
                     "Live quality probe did not drain playback and API before teardown");
        });
        PlaybackTrack track;
        track.id = QString::number(songId);
        track.hash = hash;
        track.songId = songId;
        track.albumId = albumId;
        track.title = title;
        playback.playTracks({track}, 0, "Catalog quality verification",
                            "catalog-quality-verification");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() || !playback.errorMessage().isEmpty(), 30000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(!acceptedSources.isEmpty(), 30000);
        QCOMPARE(playback.resolvedQuality(),
                 initialQuality == targetQuality ? actualQuality : initialQuality);
        if (hash == "de3d63f0a6f9f867d56ff38a0159fe35") {
            const auto current = PlaybackServiceTestAccess::catalogResource(playback);
            QVERIFY(current.compare(hash, Qt::CaseInsensitive) != 0);
            qInfo() << "Live catalog resource refreshed" << current;
        }
        QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > 100, 10000);
        if (initialQuality != targetQuality) {
            if (manual)
                QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > 5000, 15000);
            acceptedSources.clear();
            if (manual)
                playback.setQuality(targetQuality);
            else
                playback.preferences()->setDefaultQuality(targetQuality);
            QTRY_COMPARE(playback.quality(), targetQuality);
            QTRY_COMPARE_WITH_TIMEOUT(playback.resolvedQuality(), actualQuality, 30000);
            QTRY_VERIFY_WITH_TIMEOUT(!acceptedSources.isEmpty(), 30000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 30000);
        const auto adoptedPosition = playback.clockPosition();
        QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > adoptedPosition + 100, 10000);
        if (manual) {
            // Exercise later Vorbis block boundaries and repeated same-song
            // switches, rather than only a freshly opened stream at time zero.
            for (const auto &choice :
                 {QString("standard"), targetQuality, QString("standard"), targetQuality}) {
                const auto previous = playback.effectiveQuality();
                acceptedSources.clear();
                playback.setQuality(choice);
                QCOMPARE(playback.effectiveQuality(), previous);
                QTRY_COMPARE_WITH_TIMEOUT(playback.resolvedQuality(), choice, 30000);
                QTRY_VERIFY_WITH_TIMEOUT(!acceptedSources.isEmpty(), 30000);
                QVERIFY(sourceFailures.isEmpty());
                const auto position = playback.clockPosition();
                QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > position + 1000, 10000);
            }
        }
        QVERIFY(sourceFailures.isEmpty());
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        qInfo() << "Live catalog quality" << title << "compatibility" << compatibility << "manual"
                << manual << playback.quality() << playback.resolvedQuality()
                << playback.effectiveQuality() << playback.sourceKind() << "position advanced"
                << playback.clockPosition();
        QCOMPARE(playback.quality(), targetQuality);
        QCOMPARE(playback.resolvedQuality(), actualQuality);
        QCOMPARE(playback.effectiveQuality(), actualQuality);
        QCOMPARE(playback.sourceKind(), QString("catalog"));
        QCOMPARE(playback.preferences()->defaultQuality(), targetQuality);
    }

    void changingDefaultSupersedesEarlierQualityAndUsesLadder_data()
    {
        QTest::addColumn<bool>("manual");
        QTest::newRow("follow-new-default") << false;
        QTest::newRow("supersede-previous-choice") << true;
    }
    void changingDefaultSupersedesEarlierQualityAndUsesLadder()
    {
        QFETCH(bool, manual);
        Fixture f;
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        settings.setValue("playback/defaultQuality", "standard");
        settings.setValue("playback/compatibilityMode", false);
        PlaybackService playback(f.api, settings);
        QVERIFY(playback.preferences()->compatibilityMode());
        QVERIFY(!settings.contains("playback/compatibilityMode"));
        PlaybackTrack track;
        track.id = "current-quality-selection";
        track.hash = hashA;
        const QJsonObject rights{
            {"hash", hashA},
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "flac"}, {"hash", hashC}}}}};
        PlaybackServiceTestAccess::seedCatalogSelection(playback, track, rights);
        quint64 previous = 0;
        if (manual) {
            playback.setQuality("higher");
            QTRY_VERIFY((previous = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
        }
        playback.preferences()->setDefaultQuality("hi_res");
        QCOMPARE(playback.preferences()->defaultQuality(), QString("hi_res"));
        QCOMPARE(playback.quality(), QString("hi_res"));
        for (const auto &quality : {QString("flac"), QString("higher"), QString("standard")}) {
            quint64 id = 0;
            QTRY_VERIFY((id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
            QVERIFY(id != previous);
            QCOMPARE(ApiClientTestAccess::query(f.api, id).value("quality").toString(), quality);
            ApiClientTestAccess::fail(f.api, id);
        }
        QCOMPARE(playback.preferences()->defaultQuality(), QString("hi_res"));
        QVERIFY(!playback.playing());
        playback.shutdown();
    }
    void castFormatsChooseBackupBeforeDroppingQuality_data()
    {
        QTest::addColumn<int>("drops");
        QTest::newRow("lossless-backup") << 0;
        QTest::newRow("fallback-higher") << 1;
        QTest::newRow("fallback-standard") << 2;
    }
    void castFormatsChooseBackupBeforeDroppingQuality()
    {
        QFETCH(int, drops);
        Fixture f;
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        settings.setValue("playback/defaultQuality", "standard");
        QVariantMap connectCommand;
        QList<QVariantMap> loads;
        PlaybackService playback(f.api, settings, nullptr, directory.filePath("playback.sqlite"));
        QTRY_VERIFY(PlaybackServiceTestAccess::engineReady(playback));
        auto *cast = playback.cast();
        cast->setEnabled(true);
        QVariantMap device{{"id", "one"},
                           {"title", "Receiver"},
                           {"direct", true},
                           {"maxQuality", 2},
                           {"audioFormats", QStringList{"mp3", "flac"}}};
        QVERIFY(cast->publishDevices("output", {device}, [&](const QVariantMap &cmd) {
            if (cmd.value("action") == "connect")
                connectCommand = cmd;
            if (cmd.value("action") == "load")
                loads.append(cmd);
        }));
        cast->connectTarget("plugin:output:one");
        connectCommand["event"] = "connected";
        QVERIFY(cast->reportOutput("output", connectCommand));
        PlaybackTrack track;
        track.id = "remote-format";
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}},
                                    QJsonObject{{"quality", "320"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "flac"}, {"hash", hashC}}}}};
        PlaybackServiceTestAccess::seedCatalogSelection(playback, track, rights);
        playback.preferences()->setDefaultQuality("hi_res");
        const QStringList grades{"flac", "higher", "standard"};
        const QString backup = drops ? "http://fs.kugou.com/audio.Mp3?sign=a%2fb&name=.ogg"
                                     : "https://fs.kugou.com/audio.FLAC?sign=a%2Fb";
        for (int i = 0; i <= drops; ++i) {
            quint64 id = 0;
            QTRY_VERIFY((id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge")));
            const auto query = ApiClientTestAccess::query(f.api, id);
            QCOMPARE(query.value("quality").toString(), grades[i]);
            QVERIFY(query.value("omit_ogg").toBool());
            QVERIFY(loads.isEmpty());
            auto result = source("https://fs.kugou.com/a.ogg?name=.mp3");
            result["backup_urls"] =
                QJsonArray{"https://fs.kugou.com/b.mkv",
                           i == drops ? backup : QString("https://fs.kugou.com/unknown")};
            ApiClientTestAccess::finish(f.api, id, result);
        }
        QTRY_COMPARE(loads.size(), 1);
        QCOMPARE(loads.first().value("url").toString(), backup);
        auto ready = loads.first();
        ready["event"] = "ready";
        QVERIFY(cast->reportOutput("output", ready));
        QTRY_COMPARE(playback.resolvedQuality(), grades[drops]);
        QCOMPARE(playback.quality(), QString("hi_res"));
        QCOMPARE(settings.value("playback/defaultQuality").toString(), QString("hi_res"));
        playback.shutdown();
    }
    void catalogOutputFormatsApplyToSelectorsAndClearOnReturn()
    {
        QStringList formats{"ogg"};
        Fixture f;
        f.request.setOutputFormatsProvider([&] { return formats; });
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        const QString first = "https://example.invalid/a.mkv";
        const QString second = "https://example.invalid/b.OGG?ref=.mp3";
        const QJsonObject selected{{"url", second}, {"audioTrackId", 2}};
        const QJsonObject result{{"sources", QJsonArray{QJsonObject{{"url", first}}, selected}},
                                 {"urls", QJsonArray{first, second}}};
        PlaybackSourceRequestTestAccess::publishCatalog(f.request, {}, result);
        QCOMPARE(resolved.size(), 1);
        const auto filtered = resolved.first()[2].toJsonObject();
        QCOMPARE(filtered.value("sources").toArray(), QJsonArray{selected});
        QCOMPARE(PlaybackSourceRequest::usableUrls(filtered), QStringList{second});
        formats.clear();
        PlaybackSourceRequestTestAccess::publishCatalog(f.request, {}, result);
        QCOMPARE(resolved.size(), 2);
        QCOMPARE(PlaybackSourceRequest::usableUrls(resolved.last()[2].toJsonObject()),
                 QStringList({first, second}));
    }
    void incompatibleAutomaticCandidatesStopWithoutDeliveringAnUnsupportedUrl()
    {
        Fixture f;
        PlaybackSourceRequest request(f.api, f.membership);
        request.setOutputFormatsProvider([] { return QStringList{"ogg"}; });
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "format-exhaustion";
        track.hash = hashA;
        request.resolve(
            track, ApiClient::PlaybackQuality::Standard, ApiClient::SoundEffect::None,
            {{"variants", QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}}}}});
        for (const auto &grade : {"standard", "automatic", "automatic"}) {
            const auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
            QVERIFY(id);
            const auto query = ApiClientTestAccess::query(f.api, id);
            QCOMPARE(query.value("quality").toString(), QString(grade));
            QVERIFY(!query.contains("omit_ogg"));
            auto result = source("https://example.invalid/file.mp3?sign=.ogg");
            result["backup_urls"] = QJsonArray{"https://example.invalid/file#x.ogg", "invalid.ogg"};
            ApiClientTestAccess::finish(f.api, id, result);
        }
        QCOMPARE(resolved.size(), 0);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().first().toString(), QString("没有适合当前投放设备的音频格式"));
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
    }
    void missingPreferredQualityDescendsBeforeAutomaticFallback_data()
    {
        QTest::addColumn<int>("failures");
        QTest::newRow("hires-missing-use-flac") << 0;
        QTest::newRow("flac-unavailable-use-hq") << 1;
        QTest::newRow("hq-unavailable-use-standard") << 2;
    }
    void missingPreferredQualityDescendsBeforeAutomaticFallback()
    {
        QFETCH(int, failures);
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "quality-ladder";
        track.hash = hashA;
        track.albumId = 1;
        track.songId = 2;
        const QJsonObject rights{{"variants", QJsonArray{QJsonObject{{"quality", "128"},
                                                                     {"level", 2},
                                                                     {"hash", hashA},
                                                                     {"privilege", 8},
                                                                     {"service_status", 1}},
                                                         QJsonObject{{"quality", "320"},
                                                                     {"level", 4},
                                                                     {"hash", hashB},
                                                                     {"privilege", 10},
                                                                     {"service_status", 0}},
                                                         QJsonObject{{"quality", "flac"},
                                                                     {"level", 5},
                                                                     {"hash", hashC},
                                                                     {"privilege", 10},
                                                                     {"service_status", 0}}}}};
        f.request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                          rights, true);
        const QStringList qualities{"flac", "higher", "standard"};
        const QStringList hashes{hashC, hashB, hashA};
        for (int index = 0; index <= failures; ++index) {
            const auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
            QVERIFY(id);
            const auto query = ApiClientTestAccess::query(f.api, id);
            QCOMPARE(query.value("quality").toString(), qualities[index]);
            QCOMPARE(query.value("hash").toString(), hashes[index]);
            QVERIFY(!query.contains("omit_ogg"));
            QVERIFY(!query.contains("origin_page"));
            if (index < failures)
                ApiClientTestAccess::fail(f.api, id);
            else
                ApiClientTestAccess::finish(f.api, id, source("https://example.invalid/quality"));
        }
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][4].toString(), qualities[failures]);
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
    }
    void qualityRightsRespectFreeResourcesAndUnknownFacts()
    {
        using Q = ApiClient::PlaybackQuality;
        auto rights = [](const QString &q, int privilege, int status) {
            return QJsonObject{{"variants", QJsonArray{QJsonObject{{"quality", q},
                                                                   {"privilege", privilege},
                                                                   {"service_status", status},
                                                                   {"hash", hashA}}}}};
        };
        QVERIFY(PlaybackSourcePlan::qualityAccessReason(Q::ViperTape, {true, false, false}, true,
                                                        rights("viper_tape", 0, 1))
                    .isEmpty());
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::ViperTape, {true, true, false}, true,
                                                         rights("viper_tape", 10, 0))
                     .isEmpty());
        QVERIFY(PlaybackSourcePlan::qualityAccessReason(Q::Standard, {}, true, rights("128", 10, 0))
                    .isEmpty());
        QVERIFY(PlaybackSourcePlan::qualityAccessReason(Q::Flac, {true, true, false}, true,
                                                        rights("flac", 10, 0))
                    .isEmpty());
        QVERIFY(!PlaybackSourcePlan::qualityAccessReason(Q::HiRes, {true, true, true}, true,
                                                         rights("flac", 0, 1))
                     .isEmpty());
        const QJsonObject unknown{
            {"variants", QJsonArray{QJsonObject{{"quality", "flac"}, {"hash", hashA}}}}};
        QVERIFY(PlaybackSourcePlan::qualityAccessReason(Q::Flac, {}, true, unknown).isEmpty());
        const QJsonObject duplicate{
            {"variants",
             QJsonArray{QJsonObject{{"quality", "128"}, {"hash", hashA}, {"level", 2}},
                        QJsonObject{{"quality", "128"}, {"hash", hashB}, {"level", 1}}}}};
        QCOMPARE(
            PlaybackSourcePlan::qualityVariant(Q::Standard, duplicate).value("hash").toString(),
            hashB);
        const auto plan = PlaybackSourcePlan::catalog(hashC, duplicate, Q::Standard,
                                                      ApiClient::SoundEffect::None, false, true);
        QCOMPARE(plan.first().hash, hashA);
    }
    void cloudIndexKeepsFirstMatchAndCancelsOldAccount()
    {
        Fixture f;
        f.cloud.ensure();
        auto id = ApiClientTestAccess::pending(f.api, "user_cloud");
        QVERIFY(id);
        ApiClientTestAccess::finish(f.api, id,
                                    page({file(12, hashA, 1, hashC), file(12, hashB, 2)}, 3));
        id = ApiClientTestAccess::pending(f.api, "user_cloud");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("page").toInt(), 2);
        ApiClientTestAccess::finish(f.api, id, page({file(13, hashB, 3)}, 3));
        PlaybackTrack track;
        track.id = "12";
        track.songId = 12;
        track.hash = hashC;
        QCOMPARE(f.cloud.source(track).value("file_id").toInt(), 1);
        track.songId = 0;
        track.hash = hashB;
        QCOMPARE(f.cloud.source(track).value("file_id").toInt(), 2);
        const auto byAudio =
            PlaybackTrack::fromDomain({{"id", "0"}, {"hash", hashC}, {"audio_id", 1012}});
        QCOMPARE(f.cloud.source(byAudio).value("file_id").toInt(), 1);
        const auto byStd = PlaybackTrack::fromDomain(
            {{"id", "0"}, {"hash", QString(32, 'd')}, {"hash_std", hashC}});
        QCOMPARE(f.cloud.source(byStd).value("file_id").toInt(), 1);
        QCOMPARE(byAudio.catalogMetadata.value("audio_id").toInt(), 1012);
        f.cloud.invalidate();
        f.cloud.ensure();
        id = ApiClientTestAccess::pending(f.api, "user_cloud");
        QVERIFY(id);
        f.api.setAccount(900002, "other-isolated-token");
        emit f.api.succeeded(id, QJsonDocument(page({file(12, hashA, 1)}, 1)).toJson());
        QVERIFY(f.cloud.source(track).isEmpty());
    }
    void catalogThenCloudAndCloudPriorityUseDistinctIdentities()
    {
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "12";
        track.songId = 12;
        track.hash = hashC;
        f.cloud.ensure();
        auto id = ApiClientTestAccess::pending(f.api, "user_cloud");
        ApiClientTestAccess::finish(f.api, id, page({file(12, hashA, 71, hashC)}, 1));
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "flac"}, {"hash", hashB}}}}};
        f.request.resolve(track, ApiClient::PlaybackQuality::Flac, ApiClient::SoundEffect::None,
                          rights, false);
        id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("hash").toString(), hashB);
        ApiClientTestAccess::fail(f.api, id);
        id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        ApiClientTestAccess::fail(f.api, id);
        id = ApiClientTestAccess::pending(f.api, "user_cloud_url");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("hash").toString(), hashA);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("album_audio_id").toInt(), 12);
        ApiClientTestAccess::finish(f.api, id, source("https://example.invalid/cloud"));
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][2].toJsonObject().value("source_kind").toString(), QString("cloud"));
        track.id = "cloud-file:71";
        track.catalogMetadata = {
            {"source_kind", "cloud"},
            {"cloud_source", CloudAudioIndex::fromRow(file(12, hashA, 71, hashC))}};
        f.request.resolve(track, ApiClient::PlaybackQuality::Flac, ApiClient::SoundEffect::None,
                          rights, false);
        QVERIFY(!ApiClientTestAccess::pending(f.api, "song_url_auth_merge"));
        id = ApiClientTestAccess::pending(f.api, "user_cloud_url");
        QVERIFY(id);
        ApiClientTestAccess::finish(f.api, id, source("https://example.invalid/cloud"));
        QVERIFY(f.request.continueAfterFailure());
        id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("hash").toString(), hashB);
        QCOMPARE(resolved.last()[0].value<PlaybackTrack>().id, QString("cloud-file:71"));
    }
    void decoderFailureContinuesCandidateAndStaleReplyCannotResolve()
    {
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "12";
        track.songId = 12;
        track.hash = hashA;
        const QJsonObject rights{
            {"variants", QJsonArray{QJsonObject{{"quality", "high"}, {"hash", hashB}},
                                    QJsonObject{{"quality", "flac"}, {"hash", hashC}}}}};
        f.request.resolve(track, ApiClient::PlaybackQuality::HiRes, ApiClient::SoundEffect::None,
                          rights, true);
        auto id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        ApiClientTestAccess::finish(f.api, id, source("https://example.invalid/first"));
        QCOMPARE(resolved.size(), 1);
        QVERIFY(f.request.continueAfterFailure());
        id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("hash").toString(), hashC);
        f.request.cancel();
        emit f.api.succeeded(id, QJsonDocument(source("https://example.invalid/stale")).toJson());
        QCOMPARE(resolved.size(), 1);
        QVERIFY(!PlaybackSourceRequest::mediaError(
            {{"error_code", "output-stream"}, {"message", "decode failed"}}));
        QVERIFY(PlaybackSourceRequest::mediaError({{"error_code", "decode"}}));
    }
    void mvSelectionIsBoundedAndPendingQueriesCancel()
    {
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        PlaybackTrack track;
        track.id = "12";
        track.songId = 12;
        track.hash = hashA;
        QVERIFY(f.request.tryMv(track));
        auto id = ApiClientTestAccess::pending(f.api, "kmr_audio_mv");
        QVERIFY(id);
        QJsonArray formats{QJsonObject{{"hash", hashA}, {"codec", "MKV"}, {"size_bytes", 100}},
                           QJsonObject{{"hash", hashB}, {"codec", "MKV"}, {"size_bytes", 10}},
                           QJsonObject{{"hash", hashC}, {"codec", "H.264"}, {"size_bytes", 20}}};
        QJsonArray videos{QJsonObject{{"audio_fallback_eligible", false},
                                      {"duration_ms", 1000},
                                      {"recommendation_code", 9},
                                      {"sources", formats}},
                          QJsonObject{{"audio_fallback_eligible", true},
                                      {"duration_ms", 1000},
                                      {"sources", formats}}};
        QCOMPARE(PlaybackSourceRequest::mvHashes(videos), QStringList({hashC, hashB, hashA}));
        ApiClientTestAccess::finish(f.api, id, videos);
        int count = 0;
        while ((id = ApiClientTestAccess::pending(f.api, "video_url"))) {
            ApiClientTestAccess::finish(
                f.api, id,
                QJsonObject{{"url", QString("https://example.invalid/mv%1").arg(++count)},
                            {"backup_urls", QJsonArray{}}});
        }
        QCOMPARE(count, 3);
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][2].toJsonObject().value("source_kind").toString(), QString("mv"));
        QVERIFY(!f.request.tryMv(track));
        f.request.cancel();
        QVERIFY(f.request.tryMv(track));
        id = ApiClientTestAccess::pending(f.api, "kmr_audio_mv");
        f.request.disableMv();
        emit f.api.succeeded(id, QJsonDocument(videos).toJson());
        QCOMPARE(resolved.size(), 1);
    }
    void mvAudioFactsChooseBitrateBeforeSizeAndPreserveUnknowns()
    {
        const auto candidate = [](const QString &hash, const QString &videoCodec, qint64 size,
                                  qint64 rate, const QString &audioCodec = "aac") {
            QJsonObject audio{{"codec", audioCodec},
                              {"profile", 1},
                              {"sample_rate", 48000},
                              {"channels", 2},
                              {"bit_rate", rate > 0 ? QJsonValue(rate) : QJsonValue()}};
            return QJsonObject{{"hash", hash},
                               {"codec", videoCodec},
                               {"size_bytes", size},
                               {"audio", audio},
                               {"urls", QJsonArray{"https://example.invalid/" + hash}}};
        };
        // Parameters from the live Dragon Rider sample: its small H.264
        // resource really has a lower AAC bitrate than the 432P resource.
        auto best = rankedMvAudioSources({candidate("432", "H.264", 21549465, 125374),
                                          candidate("270", "H.264", 17317904, 93375)});
        QCOMPARE(best.size(), 1);
        QCOMPARE(best.first().toObject().value("hash").toString(), QString("432"));
        // Identical known audio parameters can prefer a smaller video transfer.
        best = rankedMvAudioSources({candidate("1080", "H.264", 121659611, 131606),
                                     candidate("270", "H.264", 16015950, 131606)});
        QCOMPARE(best.first().toObject().value("hash").toString(), QString("270"));
        // AAC/Vorbis bitrate figures do not establish cross-codec quality.
        best = rankedMvAudioSources({candidate("aac", "H.264", 21000000, 125374),
                                     candidate("vorbis", "MKV", 13000000, 256000, "vorbis")});
        QCOMPARE(best.first().toObject().value("hash").toString(), QString("aac"));
        // Unknown rates remain unknown; a small file does not prove equivalent audio.
        best = rankedMvAudioSources({candidate("unknown-high", "MKV", 30000000, 0, "vorbis"),
                                     candidate("unknown-small", "MKV", 10000000, 0, "vorbis")});
        QCOMPARE(best.first().toObject().value("hash").toString(), QString("unknown-high"));
        QVERIFY(best.first().toObject().value("audio").toObject().value("bit_rate").isNull());
        QJsonArray many;
        for (int index = 0; index < 100; ++index)
            many.append(QJsonObject{{"hash", QString::number(index)},
                                    {"codec", "H.264"},
                                    {"width", 1920},
                                    {"height", 270 + index}});
        const auto inspected = mvAudioCandidates({QJsonObject{
            {"audio_fallback_eligible", true}, {"duration_ms", 240000}, {"sources", many}}});
        QCOMPARE(inspected.size(), 12);
        QCOMPARE(inspected.first().toObject().value("hash").toString(), QString("99"));
        QCOMPARE(inspected.at(1).toObject().value("hash").toString(), QString("0"));
    }
    void mvAudioProbeCancelsAndCarriesRealHeaderFacts()
    {
        Fixture f;
        NativeBridge native;
        PlaybackSourceRequest request(f.api, f.membership, nullptr, &f.cloud, nullptr, &native);
        QSignalSpy resolved(&request, &PlaybackSourceRequest::resolved);
        QTcpServer media;
        QVERIFY(media.listen(QHostAddress::LocalHost));
        QList<QPointer<QTcpSocket>> held;
        connect(&media, &QTcpServer::newConnection, &media, [&] {
            while (auto *socket = media.nextPendingConnection()) {
                held.append(socket);
                connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->readAll(); });
            }
        });
        PlaybackTrack track;
        track.id = "12";
        track.songId = 12;
        track.hash = hashA;
        const auto start = [&](const QString &url, int count = 1) {
            if (!request.tryMv(track))
                return false;
            auto id = ApiClientTestAccess::pending(f.api, "kmr_audio_mv");
            if (!id)
                return false;
            QJsonArray formats;
            for (int index = 0; index < count; ++index)
                formats.append(QJsonObject{{"hash", QString::number(index)},
                                           {"codec", "H.264"},
                                           {"quality", "sd"},
                                           {"size_bytes", 1000 + index}});
            ApiClientTestAccess::finish(f.api, id,
                                        QJsonArray{QJsonObject{{"audio_fallback_eligible", true},
                                                               {"duration_ms", 60000},
                                                               {"sources", formats}}});
            int ordinal = 0;
            while ((id = ApiClientTestAccess::pending(f.api, "video_url")))
                ApiClientTestAccess::finish(
                    f.api, id,
                    QJsonObject{
                        {"url", url + (count > 1 ? QString::number(ordinal++) : QString())}});
            return true;
        };
        const auto blocked = QString("http://127.0.0.1:%1/held/").arg(media.serverPort());
        QVERIFY(start(blocked));
        QTRY_VERIFY(!held.isEmpty());
        request.cancel();
        QTRY_VERIFY(held.first()->state() == QAbstractSocket::UnconnectedState);
        QCOMPARE(resolved.size(), 0);

        QTemporaryDir directory;
        const auto path = directory.filePath("header.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream wave(&file);
        wave.setByteOrder(QDataStream::LittleEndian);
        wave.writeRawData("RIFF", 4);
        wave << quint32(16036);
        wave.writeRawData("WAVEfmt ", 8);
        wave << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(16000)
             << quint16(2) << quint16(16);
        wave.writeRawData("data", 4);
        wave << quint32(16000);
        wave.writeRawData(QByteArray(16000, 0).constData(), 16000);
        QCOMPARE(wave.status(), QDataStream::Ok);
        file.close();
        QVERIFY(start(QUrl::fromLocalFile(path).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(resolved.size(), 1, 5000);
        const auto source =
            resolved.first().at(2).toJsonObject().value("sources").toArray().first().toObject();
        QCOMPARE(source.value("audioTrackId").toInt(), 1);
        QCOMPARE(source.value("audio").toObject().value("codec").toString(), QString("pcm_s16le"));
        QCOMPARE(source.value("audio").toObject().value("sample_rate").toInt(), 8000);

        request.cancel();
        QElapsedTimer budget;
        budget.start();
        QVERIFY(start(blocked, 12));
        QTRY_COMPARE_WITH_TIMEOUT(resolved.size(), 2, 6500);
        QVERIFY(budget.elapsed() < 6500);
        QVERIFY(!native.hasPendingWork());
        request.cancel();
        QSignalSpy closed(&native, &NativeBridge::closed);
        native.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 5000);
    }
    void cloudLoudnessFailureKeepsCloudAndCancelDiscardsParallelMv()
    {
        Fixture f;
        QSignalSpy resolved(&f.request, &PlaybackSourceRequest::resolved);
        QSignalSpy failed(&f.request, &PlaybackSourceRequest::failed);
        PlaybackTrack track;
        track.id = "cloud-file:1";
        track.songId = 12;
        track.hash = hashA;
        track.catalogMetadata = {
            {"source_kind", "cloud"},
            {"cloud_source", CloudAudioIndex::fromRow(file(12, hashA, 1, hashB))}};
        f.request.resolve(track, ApiClient::PlaybackQuality::Standard, ApiClient::SoundEffect::None,
                          {}, true, true, {}, {}, true);
        auto id = ApiClientTestAccess::pending(f.api, "user_cloud_url");
        QVERIFY(id);
        ApiClientTestAccess::finish(f.api, id, source("https://example.invalid/cloud"));
        QCOMPARE(resolved.size(), 0);
        id = ApiClientTestAccess::pending(f.api, "song_url_auth_merge");
        QVERIFY(id);
        QCOMPARE(ApiClientTestAccess::query(f.api, id).value("hash").toString(), hashB);
        ApiClientTestAccess::fail(f.api, id);
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(resolved[0][2].toJsonObject().value("source_kind").toString(), QString("cloud"));
        QCOMPARE(failed.size(), 0);
        f.request.cancel();
        QVERIFY(f.request.tryMv(track));
        id = ApiClientTestAccess::pending(f.api, "kmr_audio_mv");
        QJsonArray videos{
            QJsonObject{{"audio_fallback_eligible", true},
                        {"duration_ms", 1000},
                        {"sources", QJsonArray{QJsonObject{{"hash", hashA}, {"codec", "MKV"}},
                                               QJsonObject{{"hash", hashB}, {"codec", "H.264"}}}}}};
        ApiClientTestAccess::finish(f.api, id, videos);
        const auto first = ApiClientTestAccess::pending(f.api, "video_url");
        QVERIFY(first);
        f.request.cancel();
        emit f.api.succeeded(
            first, QJsonDocument(QJsonObject{{"url", "https://example.invalid/stale"}}).toJson());
        QCOMPARE(resolved.size(), 1);
        QCOMPARE(ApiClientTestAccess::pending(f.api, "video_url"), 0);
        QVERIFY(f.request.tryMv(track));
        id = ApiClientTestAccess::pending(f.api, "kmr_audio_mv");
        ApiClientTestAccess::finish(
            f.api, id,
            QJsonArray{QJsonObject{{"audio_fallback_eligible", false},
                                   {"audio_fallback_facts", QJsonObject{{"short_code", 4}}}}});
        QCOMPARE(failed.size(), 1);
        QVERIFY(failed[0][0].toString().contains("短视频"));
    }
    void mvPreferenceIsOptInAndPersists()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore settings(dir.filePath("settings.ini"));
        PlaybackPreferences first(settings);
        QVERIFY(!first.mvAudioFallbackEnabled());
        first.setMvAudioFallbackEnabled(true);
        PlaybackPreferences second(settings);
        QVERIFY(second.mvAudioFallbackEnabled());
        second.setMvAudioFallbackEnabled(false);
    }
    void liveCloudAndMvUseActualAudioEngine();
};

void PlaybackSourceFallbackTest::liveCloudAndMvUseActualAudioEngine()
{
    if (qEnvironmentVariable("ECHO_LIVE_SOURCE_FALLBACK") != "1")
        QSKIP("Opt-in current account/audio; stdin credentials only");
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
    settings.setValue("playback/defaultQuality", "standard");
    settings.setValue("playback/transitionMode", "none");
    NetworkPreferences network(settings, api);
    QVERIFY(network.transportAvailable());
    const auto previous = QNetworkProxy::applicationProxy();
    const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
    network.installApplicationTransport();
    QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                           identity.value("token").toString(), identity.value("t1").toString()));
    QSignalSpy result(&api, &ApiClient::succeeded);
    const auto response = [&](quint64 id) {
        for (const auto &row : result)
            if (row[0].toULongLong() == id)
                return row[1].toByteArray();
        return QByteArray();
    };
    auto id = api.userCloud(1, 100);
    QTRY_VERIFY_WITH_TIMEOUT(!response(id).isEmpty(), 30000);
    const auto files = QJsonDocument::fromJson(response(id))
                           .object()
                           .value("page")
                           .toObject()
                           .value("items")
                           .toArray();
    QVERIFY(!files.isEmpty());
    QJsonObject selected;
    for (const auto &v : files) {
        const auto row = v.toObject();
        if (row.value("song").toObject().value("hash").toString().size() == 32 &&
            row.value("size_bytes").toInteger() > 1024 * 1024 &&
            row.value("hash_std").toString().size() == 32) {
            selected = row;
            break;
        }
    }
    QVERIFY(!selected.isEmpty());
    auto cloudSong = selected.value("song").toObject();
    cloudSong["metadata"] =
        QJsonObject{{"source_kind", "cloud"}, {"cloud_source", CloudAudioIndex::fromRow(selected)}};
    if (cloudSong.value("id").toString().isEmpty() || cloudSong.value("id").toString() == "0")
        cloudSong["id"] = "cloud-file:" + QString::number(selected.value("file_id").toInteger());
    auto cloudTrack = PlaybackTrack::fromDomain(cloudSong);
    QVERIFY(cloudTrack.playable());
    PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"), &network);
    playback.audioControls()->setVolumeNormalization(false);
    PlaybackServiceTestAccess::observeEngine(playback);
    QSignalSpy closed(&playback, &PlaybackService::closed), apiClosed(&api, &ApiClient::closed);
    const auto cleanup = qScopeGuard([&] {
        playback.shutdown();
        api.shutdown();
    });
    playback.playTracks({cloudTrack}, 0, "Source verification", "source-verification");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 1000, 45000);
    QCOMPARE(playback.sourceKind(), QString("cloud"));
    QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
    qInfo() << "Actual cloud URL/native playback accepted";
    id = api.albumSongs(966846, 1, 50);
    QTRY_VERIFY_WITH_TIMEOUT(!response(id).isEmpty(), 30000);
    const auto songs = QJsonDocument::fromJson(response(id))
                           .object()
                           .value("page")
                           .toObject()
                           .value("items")
                           .toArray();
    PlaybackTrack track;
    for (const auto &v : songs) {
        const auto song = v.toObject().value("song").toObject();
        if (song.value("id").toString() == "32100650") {
            track = PlaybackTrack::fromDomain(song);
            break;
        }
    }
    QVERIFY(track.playable());
    QTcpServer rejected;
    QVERIFY(rejected.listen(QHostAddress::LocalHost));
    bool notFound = false;
    connect(&rejected, &QTcpServer::newConnection, &rejected, [&] {
        while (auto *socket = rejected.nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                socket->readAll();
                const QByteArray bytes = "invalid-media";
                socket->write(
                    notFound
                        ? QByteArray("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: "
                                     "close\r\n\r\n")
                        : QByteArray(
                              "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nContent-Length: ") +
                              QByteArray::number(bytes.size()) + "\r\nConnection: close\r\n\r\n" +
                              bytes);
                socket->disconnectFromHost();
            });
        }
    });
    playback.preferences()->setMvAudioFallbackEnabled(true);
    for (const bool networkFailure : {false, true}) {
        notFound = networkFailure;
        playback.playTracks({track}, 0, "Source verification", "source-verification");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 45000);
        PlaybackServiceTestAccess::loadRejectedNormalMedia(
            playback, QString("http://127.0.0.1:%1/rejected.wav").arg(rejected.serverPort()));
        QTRY_VERIFY_WITH_TIMEOUT(playback.sourceKind() == "mv" && playback.playing() &&
                                     playback.positionMs() > 1000,
                                 60000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QVERIFY(playback.positionMs() < 15000);
        playback.seek(60000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 59000, 15000);
        qInfo() << "Actual MV query/URL/audio/seek accepted after controlled"
                << (networkFailure ? "HTTP 404" : "native decode failure");
    }
    playback.preferences()->setMvAudioFallbackEnabled(false);
    QCOMPARE(playback.sourceKind(), QString("mv"));
    QVERIFY(playback.playing());
    playback.setQuality("standard");
    QTimer::singleShot(10000, &playback, [&] {
        qInfo() << "Catalog restore state" << playback.sourceKind() << playback.loading()
                << playback.playing() << playback.errorMessage();
    });
    QTRY_VERIFY_WITH_TIMEOUT(playback.sourceKind() == "catalog" && !playback.loading(), 15000);
    QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 20000);
    api.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
}
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    PlaybackSourceFallbackTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "PlaybackSourceFallbackTest.moc"
