#include "PersonalFmController.h"
#include "PersonalFmProfile.h"
#include "UserPlaylistModel.h"
#include "PlaylistMutationService.h"
#include "PlaybackService.h"
#include "PlaybackPreferences.h"
#include "DiscoveryService.h"
#include "DiscoveryRouteCoordinator.h"
#include "AccountService.h"
#include "ContentBlacklistService.h"
#include "NetworkPreferences.h"
#include "RouteController.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include "NativeWindow.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QMetaProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QWheelEvent>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QProcess>
#include <QFile>
#include <QDataStream>
#include <QSqlQuery>
#include <QUuid>
#include <QtTest>
#include <algorithm>
#include <memory>
#include <iostream>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static void hold(PlaybackService &p)
    {
        p.m_ready = false;
    }
    static AudioEngine *engine(PlaybackService &p)
    {
        return &p.m_engine;
    }
    static void loaded(PlaybackService &p)
    {
        p.m_loading = false;
        p.m_loaded = true;
        p.m_error.clear();
        emit p.changed();
    }
    static void playing(PlaybackService &p)
    {
        p.m_loaded = true;
        p.m_loading = p.m_startPending = false;
        p.m_playing = true;
        emit p.changed();
    }
    static bool fadePending(const PlaybackService &p)
    {
        return p.m_pauseFadePending;
    }
    static void finishFade(PlaybackService &p)
    {
        p.m_playing = false;
        p.completePauseFade(p.m_pauseFadeSerial);
    }
    static void failure(PlaybackService &p)
    {
        p.m_loading = false;
        p.m_error = "candidate unavailable";
        emit p.changed();
    }
};
class TrackTransitionControllerTestAccess
{
public:
    static bool prepared(const TrackTransitionController &transition)
    {
        return transition.m_prepared;
    }
    static quint64 sequence(const TrackTransitionController &transition)
    {
        return transition.m_sequence;
    }
};
class PersonalFmControllerTestAccess
{
public:
    // Change only the controller's presentation input, without starting audio/network writes.
    static void present(PersonalFmController &fm, const QJsonArray &entries)
    {
        fm.m_buffer.clear();
        for (const auto &entry : entries)
            fm.m_buffer.append(PlaybackTrack::fromDomain(entry.toObject()));
        emit fm.changed();
    }
    static PersonalFmProfile *profile(PersonalFmController &fm)
    {
        return fm.m_profile.get();
    }
    static bool pageActive(const PersonalFmController &fm)
    {
        return fm.m_pageActive;
    }
    static void useLocalAudio(PersonalFmController &fm, const QString &path)
    {
        for (auto &track : fm.m_buffer)
            track.localPath = path;
    }
    static quint64 resetRequest(PersonalFmController &fm)
    {
        return fm.m_resetRequest;
    }
    static quint64 refillRequest(PersonalFmController &fm)
    {
        return fm.m_refillRequest;
    }
    static int bufferCount(PersonalFmController &fm)
    {
        return fm.m_buffer.size();
    }
    static int requestCount(PersonalFmController &fm)
    {
        return fm.m_requests.size();
    }
    static QList<quint64> requests(PersonalFmController &fm)
    {
        return fm.m_requests.keys();
    }
    static void complete(PersonalFmController &fm, quint64 id, const QJsonArray &songs,
                         QJsonObject sync = {})
    {
        sync.insert("songs", songs);
        fm.succeeded(id, QJsonDocument(sync).toJson());
    }
    static void failed(PersonalFmController &fm, quint64 id)
    {
        fm.failed(id, "request failed");
    }
    static ApiClient::FmRequest parameters(PersonalFmController &fm, const PlaybackTrack &track,
                                           ApiClient::FmAction action = ApiClient::FmAction::Play)
    {
        return fm.parameters(action, &track);
    }
    static void refill(PersonalFmController &fm)
    {
        fm.refill();
    }
};
} // namespace EchoMusic
namespace
{
QJsonArray songs()
{
    QJsonArray result;
    for (int i = 0; i < 5; ++i)
        result.append(QJsonObject{
            {"id", QString::number(32112294 + i)},
            {"hash", QString(32, QChar('a' + i))},
            {"title", QString("私人 FM 曲目 %1").arg(i + 1)},
            {"artists", QJsonArray{QJsonObject{{"name", "领域测试歌手"}, {"id", 7}}}},
            {"album_id", "968123"},
            {"album_title", "领域测试专辑"},
            {"duration_ms", 256000},
            {"cover_url",
             "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='180' "
             "height='180'><rect width='180' height='180' fill='%233f6987'/></svg>"},
            {"metadata", QJsonObject{{"audio_id", 1308303 + i},
                                     {"language", "国语"},
                                     {"recommendation", QJsonObject{{"headline", "推荐理由"}}}}},
            {"personal_fm", QJsonObject{{"mark", "track-mark"}, {"similarity", "80%"}}}});
    return result;
}
QQuickItem *visual(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = visual(child, name))
            return found;
    return nullptr;
}
// Compare real disc bounds across the poster overlap, side Row and zoom.
void verifyFmDiscSpacing(QQuickItem *hero)
{
    QVERIFY(hero);
    auto *current = visual(hero, "personalFmCurrentDisc");
    QVERIFY(current);
    auto previous = current->mapRectToItem(hero, current->boundingRect());
    int count = 0;
    for (int i = 0; i < 3; ++i) {
        auto *disc = visual(hero, QString("personalFmSideDisc-%1").arg(i));
        if (!disc)
            continue;
        const auto bounds = disc->mapRectToItem(hero, disc->boundingRect());
        QVERIFY(qAbs(bounds.left() - previous.right() - 28.) < .01);
        QVERIFY(qAbs(bounds.width() - previous.width()) < .01);
        QVERIFY(bounds.right() <= hero->width() + .01);
        previous = bounds;
        ++count;
    }
    QVERIFY(count <= 3);
}
struct Fixture
{
    QTemporaryDir dir;
    EchoMusic::SettingsStore prefs{dir.filePath("prefs.ini")};
    ApiClient api{DeviceIdentity::temporary()};
    std::unique_ptr<PlaybackService> playback;
    Fixture()
    {
        prefs.setValue("playback/volume", 0);
        prefs.setValue("playback/transitionMode", "none");
        api.setNetworkTransport(1); // Loopback refusal; test never contacts a provider.
        api.setAccount(900001, "offline-domain-fixture");
        playback = std::make_unique<PlaybackService>(api, prefs);
        PlaybackServiceTestAccess::hold(*playback);
    }
    PersonalFmController &fm()
    {
        return *playback->personalFm();
    }
    void preview()
    {
        fm().setPageActive(true, true);
        PersonalFmControllerTestAccess::complete(
            fm(), PersonalFmControllerTestAccess::resetRequest(fm()), songs());
    }
};
} // namespace
class PersonalFmTest : public QObject
{
    Q_OBJECT
private slots:
    void readyProfileIsSentOnlyForSessionStartAndFallsBackOnce()
    {
        Fixture f;
        bool stored = false;
        QList<QJsonObject> requests;
        QObject callbacks;
        UserPlaylistModel library(f.api);
        PlaylistMutationService mutations(f.api);
        PlaybackRepository repository(f.dir.filePath("profile.sqlite"));
        repository.saveFmProfile(
            900001,
            {QJsonObject{
                {"key", "1"},
                {"liked", true},
                {"tracks", QJsonArray{QJsonObject{{"hash", QString(32, 'a')},
                                                  {"mixsong_id", 123},
                                                  {"collected_at_ms", 1700000000000LL}}}}}},
            QDateTime::currentMSecsSinceEpoch(), &callbacks, [&](QString error) {
                QVERIFY(error.isEmpty());
                stored = true;
            });
        QTRY_VERIFY(stored);
        f.fm().attachProfile(library, mutations, repository);
        const auto retire = qScopeGuard([&] { f.fm().shutdown(); });
        QTRY_VERIFY(!PersonalFmControllerTestAccess::profile(f.fm())->items().isEmpty());
        enum Failure
        {
            Empty,
            Business,
            Transport
        } failure = Empty;
        QObject replies;
        const auto interceptor = f.api.addInterceptor(1, [&](const QJsonObject &request,
                                                             ApiInterceptNext,
                                                             ApiInterceptDone done) {
            requests.append(request);
            const auto query = request.value("query").toObject();
            const bool profile = query.contains("client_playlist");
            QTimer::singleShot(0, &replies, [&, profile, done = std::move(done)] {
                if (profile && failure == Business)
                    done({1, R"({"kind":"business","message":"profile rejected"})"});
                else if (profile && failure == Transport)
                    done({1, R"({"kind":"transport","message":"offline"})"});
                else
                    done({0, QJsonDocument(QJsonObject{{"songs", profile ? QJsonArray{} : songs()}})
                                 .toJson()});
            });
            return std::function<void()>{};
        });
        const auto stop = qScopeGuard([&] {
            f.api.removeInterceptor(interceptor);
            f.fm().shutdown();
        });
        f.fm().setPageActive(true, true);
        QTRY_COMPARE(requests.size(), 2);
        QTRY_VERIFY(!f.fm().current().isEmpty());
        QVERIFY(requests[0].value("query").toObject().contains("client_playlist"));
        QVERIFY(!requests[1].value("query").toObject().contains("client_playlist"));
        failure = Business;
        requests.clear();
        f.fm().setSongPool(1);
        QTRY_COMPARE(requests.size(), 2);
        QTRY_COMPARE(PersonalFmControllerTestAccess::resetRequest(f.fm()), quint64(0));
        QVERIFY(requests[0].value("query").toObject().contains("client_playlist"));
        QVERIFY(!requests[1].value("query").toObject().contains("client_playlist"));
        failure = Transport;
        requests.clear();
        f.fm().setSongPool(2);
        QTRY_COMPARE(PersonalFmControllerTestAccess::resetRequest(f.fm()), quint64(0));
        QCOMPARE(requests.size(), 1);
        QVERIFY(!f.fm().errorMessage().isEmpty());
        requests.clear();
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        QTRY_VERIFY(!requests.isEmpty());
        const auto dislikedHash = f.playback->currentTrack().hash;
        f.fm().dislike();
        bool garbageSeen = false;
        QObject garbageReplies;
        repository.requestFmProfile(900001, std::nullopt, &garbageReplies,
                                    [&, dislikedHash](QJsonArray items, qint64, QString error) {
                                        QVERIFY(error.isEmpty());
                                        for (const auto &value : items) {
                                            const auto row = value.toObject();
                                            if (row.value("A").toInt() == 5 &&
                                                row.value("h").toString() == dislikedHash)
                                                garbageSeen = true;
                                        }
                                    });
        QTRY_VERIFY(garbageSeen);
        for (const auto &request : requests)
            QVERIFY(!request.value("query").toObject().contains("client_playlist"));
        // The controller's sessionChanged connection runs before the profile's reset.
        // A visible page may start the next account's login in that same signal delivery.
        requests.clear();
        QVERIFY(f.api.setAccount(900002, "offline-second-profile"));
        QTRY_VERIFY(std::any_of(requests.cbegin(), requests.cend(), [](const auto &request) {
            return request.value("operation") == "personal_fm";
        }));
        for (const auto &request : requests)
            if (request.value("operation") == "personal_fm")
                QVERIFY(!request.value("query").toObject().contains("client_playlist"));
    }
    void typedBridgeCarriesFmSyncFields()
    {
        // Declare captured values before the API so callbacks retire first.
        QList<QJsonObject> requests;
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(900001, "offline-bridge-fixture"));
        api.addInterceptor(
            1, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                requests.append(request);
                QTimer::singleShot(0, &api, [done = std::move(done)] { done({0, "{}"}); });
                return std::function<void()>{};
            });
        ApiClient::FmRequest request;
        request.action = ApiClient::FmAction::Login;
        request.markList = "round-trip-mark";
        request.likedHashes = "abc-def";
        request.syncPoint = 84;
        request.audioId = 123;
        QSignalSpy completed(&api, &ApiClient::succeeded);
        QVERIFY(api.personalFm(request));
        QTRY_COMPARE(completed.size(), 1);
        QCOMPARE(requests.size(), 1);
        QCOMPARE(requests.first().value("operation").toString(), QString("personal_fm"));
        const auto query = requests.first().value("query").toObject();
        QCOMPARE(query.value("mark_list").toString(), request.markList);
        QCOMPARE(query.value("hash_like_list").toString(), request.likedHashes);
        QCOMPARE(query.value("new_sync_point").toInteger(), qint64(84));
        QCOMPARE(query.value("songid").toInteger(), qint64(123));
        api.shutdown();
    }
    void syncStateTracksResponseOrderAndAckedFmFavorites()
    {
        Fixture f;
        f.fm().setPageActive(true, true);
        PersonalFmControllerTestAccess::complete(
            f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()), songs(),
            {{"mark_list", "initial"}, {"sync_point", 42}});
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto track = f.playback->currentTrack();
        const auto parameters = [&](ApiClient::FmAction action = ApiClient::FmAction::Play) {
            return PersonalFmControllerTestAccess::parameters(f.fm(), track, action);
        };
        QCOMPARE(parameters().markList, QString("initial"));
        QVERIFY(!parameters().syncPoint);
        QCOMPARE(parameters(ApiClient::FmAction::Login).syncPoint.value(), quint64(42));
        const auto refill = PersonalFmControllerTestAccess::refillRequest(f.fm());
        QVERIFY(refill);
        f.fm().favoriteFeedback(track, true);
        auto requests = PersonalFmControllerTestAccess::requests(f.fm());
        requests.removeAll(refill);
        QCOMPARE(requests.size(), 1);
        const auto feedback = requests.first();
        PersonalFmControllerTestAccess::complete(f.fm(), feedback, {},
                                                 {{"mark_list", "newer"}, {"sync_point", 84}});
        PersonalFmControllerTestAccess::complete(f.fm(), refill, {},
                                                 {{"mark_list", "older"}, {"sync_point", 21}});
        QCOMPARE(parameters().markList, QString("newer"));
        QCOMPARE(parameters(ApiClient::FmAction::Login).syncPoint.value(), quint64(84));
        QCOMPARE(parameters().likedHashes, track.hash.toLower());
        auto alias = track;
        alias.hash = "  " + track.hash.toUpper() + "  ";
        f.fm().favoriteFeedback(alias, true);
        QCOMPARE(parameters().likedHashes, track.hash.toLower());
        f.fm().favoriteFeedback(PlaybackTrack::fromDomain(songs().last().toObject()), true);
        QCOMPARE(parameters().likedHashes, track.hash.toLower());
        f.fm().favoriteFeedback(alias, false);
        QVERIFY(parameters().likedHashes.isEmpty());
        // Same-mode explicit retry can return a cursor; a new mode starts clean.
        f.fm().retry();
        QCOMPARE(parameters(ApiClient::FmAction::Login).syncPoint.value(), quint64(84));
        PersonalFmControllerTestAccess::failed(
            f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()));
        QCOMPARE(parameters().markList, QString("newer"));
        QCOMPARE(parameters(ApiClient::FmAction::Login).syncPoint.value(), quint64(84));
        f.fm().retry();
        PersonalFmControllerTestAccess::complete(
            f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()), songs(),
            {{"mark_list", ""}, {"sync_point", 0}});
        QVERIFY(parameters().markList.isEmpty());
        QCOMPARE(parameters(ApiClient::FmAction::Login).syncPoint.value(), quint64(0));
    }
    void syncStateIsRetiredOnModePoolAccountAndQueueChanges()
    {
        Fixture f;
        const auto track = PlaybackTrack::fromDomain(songs().first().toObject());
        const auto seed = [&] {
            PersonalFmControllerTestAccess::complete(
                f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()), songs(),
                {{"mark_list", "private-mark"}, {"sync_point", 123}});
        };
        const auto verifyCleared = [&] {
            const auto query = PersonalFmControllerTestAccess::parameters(
                f.fm(), track, ApiClient::FmAction::Login);
            QVERIFY(query.markList.isEmpty());
            QVERIFY(query.likedHashes.isEmpty());
            QVERIFY(!query.syncPoint);
        };
        f.fm().setPageActive(true, true);
        seed();
        f.fm().setMode(1);
        verifyCleared();
        seed();
        f.fm().setSongPool(2);
        verifyCleared();
        const auto stale = PersonalFmControllerTestAccess::resetRequest(f.fm());
        QVERIFY(f.api.setAccount(900002, "another-offline-session"));
        PersonalFmControllerTestAccess::complete(f.fm(), stale, songs(),
                                                 {{"mark_list", "stale"}, {"sync_point", 999}});
        verifyCleared();
        seed();
        f.fm().abandonQueue();
        verifyCleared();
    }
    void homepagePreviewConsumersShareTheIndependentFmState()
    {
        Fixture f;
        AccountService account(f.api);
        DiscoveryService service(f.api, *f.playback, account);
        service.setPage("home", "homepage-fm", true);
        QVERIFY(!PersonalFmControllerTestAccess::pageActive(f.fm()));
        auto first = std::make_unique<QObject>();
        auto second = std::make_unique<QObject>();
        service.setFmPreviewActive(first.get(), true);
        QVERIFY(PersonalFmControllerTestAccess::pageActive(f.fm()));
        const auto request = PersonalFmControllerTestAccess::resetRequest(f.fm());
        QVERIFY(request);
        service.setFmPreviewActive(second.get(), true);
        QCOMPARE(PersonalFmControllerTestAccess::resetRequest(f.fm()), request);
        PersonalFmControllerTestAccess::complete(f.fm(), request, songs());
        const auto current = f.fm().current();
        const auto buffered = PersonalFmControllerTestAccess::bufferCount(f.fm());
        service.setFmPreviewActive(first.get(), false);
        QVERIFY(PersonalFmControllerTestAccess::pageActive(f.fm()));
        second.reset();
        QVERIFY(!PersonalFmControllerTestAccess::pageActive(f.fm()));
        QCOMPARE(f.fm().current(), current);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), buffered);
        service.setPage("personal-fm", "independent-fm", true);
        QVERIFY(PersonalFmControllerTestAccess::pageActive(f.fm()));
        QCOMPARE(f.fm().current(), current);
        service.setFmPreviewActive(first.get(), false);
        QVERIFY(PersonalFmControllerTestAccess::pageActive(f.fm()));
        QCOMPARE(PersonalFmControllerTestAccess::resetRequest(f.fm()), quint64(0));
        service.setPage("home", "homepage-fm", true);
        QVERIFY(!PersonalFmControllerTestAccess::pageActive(f.fm()));
        service.setFmPreviewActive(first.get(), true);
        QCOMPARE(f.fm().current(), current);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), buffered);
        first.reset();
        QVERIFY(!PersonalFmControllerTestAccess::pageActive(f.fm()));
        service.shutdown();
        QSignalSpy drained(f.playback.get(), &PlaybackService::closed);
        f.playback->shutdown();
        QTRY_COMPARE(drained.size(), 1);
        f.api.shutdown();
    }
    void homepageFmPresentationReusesTheController_data()
    {
        QTest::addColumn<int>("testWidth");
        QTest::newRow("wide") << 1250;
        QTest::newRow("narrow") << 420;
    }
    void homepageFmPresentationReusesTheController()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Nonintrusive FM composition regression");
        QFETCH(int, testWidth);
        Fixture f;
        AccountService account(f.api);
        QVERIFY(account.adoptLoginAuthorization(
            R"({"user_id":900001,"token":"offline-domain-fixture"})"));
        ContentBlacklistService blacklist(f.api, account);
        f.playback->songCommands()->attach(blacklist, account);
        f.preview();
        DiscoveryService service(f.api, *f.playback, account);
        RouteController router;
        DiscoveryRouteCoordinator routes(service, router, false);
        ShellSettings settings(f.prefs);
        settings.acceptUserAgreement();
        ThemeStore theme(f.prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Discovery
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: host; visible: true; width: testWidth; height: 900
 color: Theme.main
 required property int testWidth
 required property RouteController router
 required property ShellSettings settings
 // Mirror Main.qml's fallback for unhandled right clicks behind the shell.
 MouseArea {
     anchors.fill: parent
     acceptedButtons: Qt.RightButton
     onPressed: mouse => mouse.accepted = true
 }
 RouteHost { anchors.fill: parent; router: host.router; settings: host.settings }
})",
                          QUrl("qrc:/fm-home-composition.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)},
                                                   {"testWidth", testWidth}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(router.navigate("home"));
        QTRY_VERIFY(visual(window->contentItem(), "recommendationPanel-fm"));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmHero"));
        auto *pool = visual(window->contentItem(), "recommendationFmPoolSwitch");
        auto *hero = visual(window->contentItem(), "personalFmHero");
        QVERIFY(pool && hero);
        QVERIFY(pool->width() > 200);
        QVERIFY(pool->mapToScene(QPointF(pool->width(), 0)).x() <= window->width());
        auto *disc = visual(hero, "personalFmCurrentDisc");
        QVERIFY(disc && disc->x() + disc->width() <= hero->width());
        if (testWidth > 1000)
            QTRY_VERIFY(visual(hero, "personalFmSideDisc-2"));
        verifyFmDiscSpacing(hero);
        QCOMPARE(pool->property("currentIndex").toInt(), f.fm().songPool());
        QVERIFY(QMetaObject::invokeMethod(pool, "picked", Q_ARG(int, 2)));
        QVERIFY(PersonalFmControllerTestAccess::resetRequest(f.fm()));
        PersonalFmControllerTestAccess::complete(
            f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()), songs());
        QCOMPARE(f.fm().songPool(), 2);
        const auto current = f.fm().current();
        const auto buffered = PersonalFmControllerTestAccess::bufferCount(f.fm());
        auto *more = visual(window->contentItem(), "recommendationFmMore");
        QVERIFY(more);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto verifyTrackHint = [&](const QString &discName, const QString &expected,
                                         bool adopt = false) {
            auto *target = visual(window->contentItem(), discName);
            QVERIFY(target);
            auto *hint = target->findChild<QObject *>("personalFmTrackToolTip");
            QVERIFY(hint);
            QCOMPARE(hint->property("text").toString(), expected);
            QVERIFY(!hint->property("popup").value<QObject *>());
            // The poster overlaps the current disc's left half.
            QTest::mouseMove(
                window,
                target->mapToScene(QPointF(target->width() - 24, target->height() / 2)).toPoint());
            QTRY_VERIFY(hint->property("requestedVisible").toBool());
            QPointer<QObject> popup;
            QTRY_VERIFY((popup = hint->property("popup").value<QObject *>()));
            QTRY_VERIFY(popup->property("visible").toBool());
            QCOMPARE(popup->property("text").toString(), expected);
            if (adopt) {
                // Publish playback-owned history without opening an audio source.
                f.playback->queueCatalog()->activate(
                    PersonalFmController::queueKey(), f.fm().title(),
                    {PlaybackTrack::fromDomain(songs().first().toObject())}, 0);
                emit f.fm().changed();
                QTRY_VERIFY(f.fm().current().value("played").toBool());
                QTRY_VERIFY(popup.isNull());
                QVERIFY(!hint->property("requestedVisible").toBool());
                QVERIFY(!target->property("tooltipEnabled").toBool());
            }
            const auto output = qEnvironmentVariable("ECHO_FM_BLOCK_ARTIFACTS");
            if (!output.isEmpty()) {
                QVERIFY(QDir().mkpath(output));
                QVERIFY(
                    window->grabWindow().save(output + QString("/hint-%1-%2-%3.png")
                                                           .arg(router.current()->name(), discName)
                                                           .arg(testWidth)));
            }
            QTest::mouseMove(window, QPoint(window->width() - 2, window->height() - 2));
            QTRY_VERIFY(popup.isNull());
        };
        const auto verifyMenu = [&](const QString &targetName, bool isDisc, const QString &action) {
            auto *target = visual(window->contentItem(), targetName);
            auto *owner = visual(window->contentItem(), "personalFmHero")
                              ->findChild<QObject *>("personalFmMenuLoader");
            QVERIFY(target && owner);
            QVERIFY(!owner->property("item").value<QObject *>());
            const auto at = target
                                ->mapToScene(QPointF(target->width() * (isDisc ? .8 : .5),
                                                     target->height() / 2))
                                .toPoint();
            QTest::mouseMove(window, at);
            QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, at);
            QPointer<QObject> popup;
            QTRY_VERIFY_WITH_TIMEOUT((popup = owner->property("item").value<QObject *>()), 1000);
            QTRY_VERIFY(popup->property("opened").toBool());
            // With motion disabled opened() can precede the ListView's first polish.
            // Render the actual rows before choosing the click coordinates.
            const auto frame = window->grabWindow();
            QVERIFY(!frame.isNull());
            auto *scene = window->contentItem();
            QVERIFY(visual(scene, "personalFmMarkDisliked"));
            auto *blacklistAction = visual(scene, "personalFmBlacklist");
            QVERIFY(blacklistAction && blacklistAction->isEnabled());
            QCOMPARE(blacklistAction->property("text").toString(), QStringLiteral("不感兴趣"));
            for (const auto &name : {"personalFmDetails", "personalFmComments"}) {
                auto *row = visual(scene, name);
                QCOMPARE(row && row->isVisible(), isDisc);
            }
            if (isDisc)
                QCOMPARE(visual(scene, "personalFmDetails")->property("text").toString(),
                         QStringLiteral("歌曲详情"));
            const auto output = qEnvironmentVariable("ECHO_FM_BLOCK_ARTIFACTS");
            if (!output.isEmpty()) {
                QVERIFY(QDir().mkpath(output));
                QVERIFY(frame.save(output + QString("/menu-%1-%2-%3.png")
                                                .arg(router.current()->name(), targetName)
                                                .arg(testWidth)));
            }
            if (action.isEmpty()) {
                QTest::keyClick(window, Qt::Key_Escape);
            } else {
                auto *row = visual(scene, action);
                QVERIFY(row && row->isEnabled());
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                                  row->mapToScene(row->boundingRect().center()).toPoint());
            }
            QTRY_VERIFY(popup.isNull());
            // A press dismisses the tooltip for the rest of this hover.
            QTest::mouseMove(window, QPoint(window->width() - 2, window->height() - 2));
        };
        verifyMenu("personalFmDislike", false, {});
        QSignalSpy details(f.playback->songCommands(), &SongCommands::detailsRequested);
        verifyMenu("personalFmCurrentDisc", true, "personalFmDetails");
        QCOMPARE(details.count(), 1);
        QCOMPARE(details.first().first().value<PlaybackTrack>().id, current.value("id").toString());
        if (testWidth > 1000) {
            QSignalSpy comments(f.playback->songCommands(), &SongCommands::commentsRequested);
            verifyMenu("personalFmSideDisc-0", true, "personalFmComments");
            QCOMPARE(comments.count(), 1);
            QCOMPARE(comments.first().first().value<PlaybackTrack>().id, QString("32112295"));
        }
        verifyTrackHint("personalFmCurrentDisc", "私人 FM 曲目 1 - 领域测试歌手");
        if (testWidth > 1000)
            verifyTrackHint("personalFmSideDisc-0", "私人 FM 曲目 2 - 领域测试歌手");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QTest::mouseMove(window, QPoint(window->width() - 2, window->height() - 2));
            QTRY_VERIFY(!more->property("hovered").toBool());
            auto *content = more->property("contentItem").value<QQuickItem *>();
            QVERIFY(content);
            const auto normal = content->property("color").value<QColor>();
            QTest::mouseMove(window, more->mapToScene(more->boundingRect().center()).toPoint());
            QTRY_VERIFY(more->property("hovered").toBool());
            QVERIFY(content->property("color").value<QColor>() != normal);
            auto *background = more->property("background").value<QQuickItem *>();
            QVERIFY(background && !background->isVisible());
            QCOMPARE(more->scale(), 1.);
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          more->mapToScene(more->boundingRect().center()).toPoint());
        QTRY_COMPARE(router.current()->name(), QString("personal-fm"));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmPage"));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmCurrentDisc"));
        verifyMenu("personalFmDislike", false, {});
        verifyMenu("personalFmCurrentDisc", true, {});
        if (testWidth > 1000)
            verifyMenu("personalFmSideDisc-0", true, {});
        verifyTrackHint("personalFmCurrentDisc", "私人 FM 曲目 1 - 领域测试歌手");
        auto *independentPool = visual(window->contentItem(), "personalFmPoolSwitch");
        QVERIFY(independentPool);
        QCOMPARE(independentPool->property("currentIndex").toInt(), 2);
        QCOMPARE(f.fm().current(), current);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), buffered);
        QVERIFY(QMetaObject::invokeMethod(independentPool, "picked", Q_ARG(int, 1)));
        PersonalFmControllerTestAccess::complete(
            f.fm(), PersonalFmControllerTestAccess::resetRequest(f.fm()), songs());
        router.back();
        QTRY_VERIFY(visual(window->contentItem(), "recommendationPanel-fm"));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmHero"));
        QCOMPARE(visual(window->contentItem(), "recommendationFmPoolSwitch")
                     ->property("currentIndex")
                     .toInt(),
                 1);
        QCOMPARE(f.fm().current(), current);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), buffered);
        verifyTrackHint("personalFmCurrentDisc", "私人 FM 曲目 1 - 领域测试歌手", true);
        QCOMPARE(warnings.size(), 0);
        const auto output = qEnvironmentVariable("ECHO_FM_BLOCK_ARTIFACTS");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(visual(window->contentItem(), "personalFmPosterPaint"));
            QVERIFY(window->grabWindow().save(output + QString("/fm-home-%1.png").arg(testWidth)));
        }
        QPointer<QQuickItem> oldPool = visual(window->contentItem(), "recommendationFmPoolSwitch");
        QVERIFY(oldPool);
        QVERIFY(f.api.setAccount(0, {}));
        QTRY_VERIFY(!oldPool);
        QVERIFY(!visual(window->contentItem(), "recommendationFmPoolSwitch"));
        QVERIFY(f.api.setAccount(900001, "offline-domain-fixture"));
        QTRY_VERIFY(visual(window->contentItem(), "recommendationFmPoolSwitch"));
        QCOMPARE(visual(window->contentItem(), "recommendationFmPoolSwitch")
                     ->property("currentIndex")
                     .toInt(),
                 f.fm().songPool());
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drained(f.playback.get(), &PlaybackService::closed);
        f.playback->shutdown();
        QTRY_COMPARE(drained.size(), 1);
        f.api.shutdown();
    }
    void discMotionRetainsArtwork_data()
    {
        QTest::addColumn<bool>("homepage");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("zoom");
        for (const bool homepage : {false, true})
            for (const bool dark : {false, true})
                for (const qreal zoom : {1., 1.25})
                    QTest::newRow(qPrintable(QString("%1-%2-%3")
                                                 .arg(homepage ? "home" : "page")
                                                 .arg(dark ? "dark" : "light")
                                                 .arg(zoom)))
                        << homepage << dark << zoom;
    }
    void discMotionRetainsArtwork()
    {
        QFETCH(bool, homepage);
        QFETCH(bool, dark);
        QFETCH(qreal, zoom);
        Fixture f;
        f.preview();
        auto entries = songs();
        const QStringList colors{"a55338", "3f6987", "509655", "9061a6", "b69537"};
        for (int i = 0; i < entries.size(); ++i) {
            auto entry = entries[i].toObject();
            entry["cover_url"] =
                QString(
                    "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='180' "
                    "height='180'><rect width='180' height='180' fill='%23%1'/></svg>")
                    .arg(colors[i]);
            entries[i] = entry;
        }
        PersonalFmControllerTestAccess::present(f.fm(), entries);
        ThemeStore theme(f.prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(true);
        theme.useCoverAccent();
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Discovery
import EchoMusic.Playback
import EchoMusic.Theme
Window {
    id: host
    required property PersonalFmController fm
    required property bool homepage
    required property real zoom
    flags: Qt.Window | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    width: 1100 * zoom; height: 300 * zoom; visible: true
    color: Theme.main
    PersonalFmHero {
        fm: host.fm; boundedPreview: host.homepage
        width: host.width / host.zoom
        scale: host.zoom; transformOrigin: Item.TopLeft
    }
})",
                          QUrl("qrc:/fm-disc-motion-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"fm", QVariant::fromValue(&f.fm())}, {"homepage", homepage}, {"zoom", zoom}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *hero = visual(window->contentItem(), "personalFmHero");
        QVERIFY(hero);
        QTRY_VERIFY(visual(hero, "personalFmSideDisc-2"));
        QPointer<QQuickItem> next = visual(hero, "personalFmSideDisc-0");
        QPointer<QQuickItem> image = visual(next, "coverImage");
        QVERIFY(image);
        QTRY_COMPARE(image->property("status").toInt(), 1);
        auto *cover = next->property("contentItem").value<QQuickItem *>();
        QVERIFY(cover);
        QTRY_COMPARE(cover->property("revealOpacity").toReal(), 1.);
        const auto source = image->property("source");
        const auto status =
            image->metaObject()->property(image->metaObject()->indexOfProperty("status"));
        QSignalSpy reloads(image, status.notifySignal());
        struct Artwork
        {
            QPointer<QQuickItem> disc, image, cover;
            QUrl source;
            QColor color;
            std::shared_ptr<QSignalSpy> changes;
        };
        QList<Artwork> retained;
        for (int i = 0; i < 3; ++i) {
            auto *disc = visual(hero, QString("personalFmSideDisc-%1").arg(i));
            auto *art = visual(disc, "coverImage");
            auto *surface = disc->property("contentItem").value<QQuickItem *>();
            QVERIFY(art && surface);
            QTRY_COMPARE(art->property("status").toInt(), 1);
            QTRY_COMPARE(surface->property("revealOpacity").toReal(), 1.);
            const auto property =
                art->metaObject()->property(art->metaObject()->indexOfProperty("status"));
            auto changes = std::make_shared<QSignalSpy>(art, property.notifySignal());
            retained.append({disc, art, surface, art->property("source").toUrl(),
                             QColor("#" + colors[i + 1]), changes});
        }
        QPointer<QQuickItem> poster = visual(hero, "personalFmPoster");
        QVERIFY(poster);
        QPointer<QQuickItem> posterDrawing = visual(poster, "personalFmPosterPaint");
        QVERIFY(posterDrawing);
        QVERIFY(!visual(poster, "coverImage"));
        // Feed the same spin-key handoff used after reel settlement, without
        // depending on an audio device or moving the user's pointer.
        const auto nextId = next->property("trackId");
        const auto otherId = retained.last().disc->property("trackId");
        QVERIFY(hero->setProperty("spinKey", nextId));
        QTRY_VERIFY(cover->rotation() > 5.);
        const auto angle = cover->rotation();
        QVERIFY(hero->setProperty("spinKey", otherId));
        QVERIFY(qAbs(cover->rotation() - angle) < .01);
        QTRY_VERIFY_WITH_TIMEOUT(cover->rotation() < angle && cover->rotation() > 0., 250);
        QVERIFY(!window->grabWindow().isNull());
        QCOMPARE(visual(next, "coverImage"), image.data());
        QCOMPARE(reloads.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(cover->rotation(), 0., 700);
        QVERIFY(hero->setProperty("spinKey", nextId));
        QTRY_VERIFY(cover->rotation() > 5.);
        QVERIFY(hero->setProperty("spinKey", QString()));
        QCOMPARE(cover->rotation(), 0.);
        const auto initialX = next->mapToItem(hero, QPointF()).x();
        const auto finalX = initialX - 204.;
        auto advanced = entries;
        QPointer<QQuickItem> outgoing = visual(hero, "personalFmCurrentDisc");
        advanced.removeAt(0);
        PersonalFmControllerTestAccess::present(f.fm(), advanced);
        QTRY_COMPARE(visual(hero, "personalFmCurrentDisc"), next.data());
        QCOMPARE(visual(next, "coverImage"), image.data());
        QVERIFY(outgoing);
        QVERIFY(!outgoing->isEnabled());
        QCOMPARE(outgoing->objectName(), "personalFmLeavingDisc");
        QCOMPARE(outgoing->property("exitX").toReal(), -128.);
        // The incoming tail has no earlier full-size decode. Its entrance
        // must not resize the Image request or restart the artwork reveal.
        QPointer<QQuickItem> tail = visual(hero, "personalFmSideDisc-2");
        QVERIFY(tail && tail->scale() < 1.);
        auto *tailCover = tail->property("contentItem").value<QQuickItem *>();
        auto *tailImage = visual(tail, "coverImage");
        QVERIFY(tailCover && tailImage);
        QSignalSpy incomingStatus(tailImage, status.notifySignal());
        QList<QSize> requests;
        qreal lastOpacity = -1;
        int peakChroma = 0;
        bool intermediate = false;
        int rendered = 0;
        int palette = 0;
        const QColor paletteColors[] = {QColor("#cd496b"), QColor("#569b46"), QColor("#9c64be")};
        const auto output = qEnvironmentVariable("ECHO_FM_MOTION_ARTIFACTS");
        if (!output.isEmpty())
            QVERIFY(QDir().mkpath(output));
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 560) {
            Test::FrameSpy frames(window);
            window->update();
            QVERIFY(frames.wait());
            const auto frame = window->grabWindow();
            QVERIFY(!frame.isNull());
            QVERIFY(tail && tail == visual(hero, "personalFmSideDisc-2"));
            const auto decode = tailImage->property("sourceSize").toSize();
            if (!decode.isEmpty() && (requests.isEmpty() || requests.last() != decode))
                requests.append(decode);
            if (lastOpacity < 0 && tailCover->property("hasArtwork").toBool()) {
                incomingStatus.clear();
                lastOpacity = 0;
            }
            if (lastOpacity >= 0) {
                const auto opacity =
                    tail->opacity() * tailCover->property("revealOpacity").toReal();
                QVERIFY2(opacity >= lastOpacity, "Incoming FM artwork restarted its fade");
                lastOpacity = opacity;
                if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
                    // The gold fifth cover enters on the right, clear of the
                    // sliding fourth disc. A flash loses its red-blue contrast.
                    const auto point = tailCover->mapToScene(
                        QPointF(tailCover->width() * .9, tailCover->height() / 2));
                    const auto density = frame.width() / qreal(window->width());
                    const auto ink =
                        frame.pixelColor(qRound(point.x() * density), qRound(point.y() * density));
                    const int chroma = ink.red() - ink.blue();
                    QVERIFY2(chroma >= peakChroma - 12, "Incoming FM artwork flashed");
                    peakChroma = qMax(peakChroma, chroma);
                }
            }
            const auto x = next->mapToItem(hero, QPointF()).x();
            if (x > finalX + 1 && x < initialX - 1) {
                intermediate = true;
                if (!output.isEmpty() && rendered == 0)
                    QVERIFY(frame.save(output + "/" + QString::fromLatin1(QTest::currentDataTag()) +
                                       "-moving.png"));
                ++rendered;
            }
            if (palette < 3 && elapsed.elapsed() > palette * 90) {
                theme.setCoverColor(paletteColors[palette++]);
            }
            QCOMPARE(visual(hero, "personalFmPoster"), poster.data());
            QVERIFY(posterDrawing);
            QCOMPARE(visual(poster, "personalFmPosterPaint"), posterDrawing.data());
            QVERIFY(!visual(poster, "coverImage"));
            QCOMPARE(poster->opacity(), 1.);
            QCOMPARE(image->property("status").toInt(), 1);
            QCOMPARE(image->property("source"), source);
            QCOMPARE(cover->property("revealOpacity").toReal(), 1.);
            // Every retained cover must stay intact, including the tail disc
            // that could otherwise be covered by newly created incoming media.
            for (const auto &art : retained) {
                QVERIFY(art.disc && art.image && art.cover);
                QCOMPARE(visual(art.disc, "coverImage"), art.image.data());
                QCOMPARE(art.image->property("status").toInt(), 1);
                QCOMPARE(art.image->property("source").toUrl(), art.source);
                QCOMPARE(art.cover->property("revealOpacity").toReal(), 1.);
                QCOMPARE(art.changes->size(), 0);
                if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
                    const auto point = art.cover->mapToScene(
                        QPointF(art.cover->width() * .75, art.cover->height() / 2));
                    const auto density = frame.width() / qreal(window->width());
                    const auto ink =
                        frame.pixelColor(qRound(point.x() * density), qRound(point.y() * density));
                    QVERIFY2(qAbs(ink.red() - art.color.red()) < 16 &&
                                 qAbs(ink.green() - art.color.green()) < 16 &&
                                 qAbs(ink.blue() - art.color.blue()) < 16,
                             qPrintable("Moving FM artwork flashed for " +
                                        art.disc->property("trackId").toString() + ": " +
                                        ink.name()));
                }
            }
        }
        qInfo() << "Incoming FM artwork" << requests << "status changes after ready"
                << incomingStatus.size() << "peak chroma" << peakChroma;
        QCOMPARE(requests.size(), 1);
        QCOMPARE(incomingStatus.size(), 0);
        QCOMPARE(tail->scale(), 1.);
        QCOMPARE(lastOpacity, 1.);
        if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
            QVERIFY(peakChroma > 100);
        QVERIFY2(intermediate, "FM track adoption must render intermediate horizontal positions");
        QVERIFY(qAbs(next->mapToItem(hero, QPointF()).x() - finalX) < .01);
        QCOMPARE(reloads.size(), 0);
        QTRY_VERIFY(!outgoing);
        verifyFmDiscSpacing(hero);
        // Reverse and interrupt a move; the retained disc starts at its presented position.
        PersonalFmControllerTestAccess::present(f.fm(), entries);
        window->update();
        QTRY_VERIFY_WITH_TIMEOUT(next->mapToItem(hero, QPointF()).x() > finalX + 1 &&
                                     next->mapToItem(hero, QPointF()).x() < initialX - 1,
                                 200);
        const auto interruptedX = next->mapToItem(hero, QPointF()).x();
        PersonalFmControllerTestAccess::present(f.fm(), advanced);
        QTest::qWait(1);
        QVERIFY(qAbs(next->mapToItem(hero, QPointF()).x() - interruptedX) < 20);
        theme.setMotionEnabled(false);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(next->mapToItem(hero, QPointF()).x() - finalX) < .01, 50);
        PersonalFmControllerTestAccess::present(f.fm(), entries);
        QTRY_VERIFY(qAbs(next->mapToItem(hero, QPointF()).x() - initialX) < .01);
        theme.setMotionEnabled(true);
        PersonalFmControllerTestAccess::present(f.fm(), advanced);
        QTest::qWait(32);
        QCOMPARE(reloads.size(), 0);
        window->hide();
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(next->mapToItem(hero, QPointF()).x() - finalX) < .01, 50);
        QTRY_VERIFY(image->property("source").toUrl().isEmpty());
        auto *mask = visual(next, "coverMaskOwner");
        QVERIFY(mask);
        QTRY_VERIFY(!mask->property("item").value<QObject *>());
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(32);
        QVERIFY(qAbs(next->mapToItem(hero, QPointF()).x() - finalX) < .01);
        PersonalFmControllerTestAccess::present(f.fm(), entries);
        QTest::qWait(32);
        hero->setProperty("resourceActive", false);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(next->mapToItem(hero, QPointF()).x() - initialX) < .01, 50);
        hero->setProperty("resourceActive", true);
        PersonalFmControllerTestAccess::present(f.fm(), advanced);
        QTest::qWait(32);
        window->setVisibility(QWindow::Minimized);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(next->mapToItem(hero, QPointF()).x() - finalX) < .01, 50);
        window->showNormal();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        // Width-only removal fades toward the right. Restoring the width
        // mid-flight reclaims the very same disc and its loaded artwork.
        QPointer<QQuickItem> last = visual(hero, "personalFmSideDisc-2");
        QVERIFY(last);
        const auto lastX = last->x();
        window->setWidth(qRound(830 * zoom));
        QTRY_COMPARE(last->objectName(), "personalFmLeavingDisc");
        QVERIFY(last->property("fadeOut").toBool());
        QVERIFY(last->property("exitX").toReal() > lastX);
        QTRY_VERIFY(last->opacity() < 1.);
        window->setWidth(qRound(1100 * zoom));
        QTRY_COMPARE(visual(hero, "personalFmSideDisc-2"), last.data());
        QTRY_COMPARE(last->opacity(), 1.);
        QList<QPointer<QQuickItem>> retired{next, last, visual(hero, "personalFmSideDisc-0"),
                                            visual(hero, "personalFmSideDisc-1")};
        PersonalFmControllerTestAccess::present(f.fm(), QJsonArray{entries.first()});
        for (const auto &disc : retired) {
            QVERIFY(disc);
            QVERIFY(!disc->isEnabled());
            QCOMPARE(disc->property("exitX").toReal(), -128.);
        }
        QTRY_VERIFY(!last && !next);
        theme.setMotionEnabled(false);
        PersonalFmControllerTestAccess::present(f.fm(), advanced);
        theme.setMotionEnabled(true);
        // Exercise the real play command with audio adoption deliberately withheld.
        // The earlier frame matrix changes only presentation inputs. Native
        // initialization has now finished; hold source resolution at this boundary.
        PlaybackServiceTestAccess::hold(*f.playback);
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        QPointer<QQuickItem> selected = visual(hero, "personalFmSideDisc-0");
        QVERIFY(selected);
        const auto selectedId = selected->property("trackId").toString();
        const auto selectedStart = selected->mapToItem(hero, QPointF()).x();
        f.fm().play(selectedId);
        QCOMPARE(f.fm().current().value("id").toString(), selectedId);
        QCOMPARE(visual(hero, "personalFmCurrentDisc"), selected.data());
        QVERIFY(f.playback->loading());
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(selected->mapToItem(hero, QPointF()).x() < selectedStart - 1, 100);
        QTRY_COMPARE_WITH_TIMEOUT(selected->mapToItem(hero, QPointF()).x(), finalX, 800);
        QVERIFY(f.playback->loading());
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        const auto adoptedX = selected->mapToItem(hero, QPointF()).x();
        QCOMPARE(adoptedX, finalX);
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        QCOMPARE(visual(hero, "personalFmCurrentDisc"), selected.data());
        QCOMPARE(selected->mapToItem(hero, QPointF()).x(), adoptedX);
        QTest::qWait(32);
        QCOMPARE(selected->mapToItem(hero, QPointF()).x(), adoptedX);
        QCOMPARE(warnings.size(), 0);
        qInfo() << "FM intent moves before adoption; dynamic poster retains drawing; intermediate "
                   "frames"
                << rendered;
        root.reset();
        QVERIFY(next.isNull() && image.isNull());
    }
    void switchIntentPrecedesFadeAndAdoption()
    {
        Fixture f;
        f.preview();
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto first = f.playback->trackId();
        const auto second = f.fm().sideTracks().first().toMap().value("id").toString();
        f.playback->preferences()->setVolumeFade(true);
        f.playback->preferences()->setVolumeFadeMs(400);
        PlaybackServiceTestAccess::playing(*f.playback);
        f.playback->next();
        QVERIFY(PlaybackServiceTestAccess::fadePending(*f.playback));
        QCOMPARE(f.playback->trackId(), first);
        QCOMPARE(f.fm().current().value("id").toString(), second);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), 4);
        // Explicit resume cancels the delayed skip and its presentation intent.
        f.playback->play();
        QCOMPARE(f.fm().current().value("id").toString(), first);
        PlaybackServiceTestAccess::playing(*f.playback);
        f.playback->next();
        QCOMPARE(f.fm().current().value("id").toString(), second);
        PlaybackServiceTestAccess::finishFade(*f.playback);
        QCOMPARE(f.playback->trackId(), second);
        QVERIFY(f.playback->loading());
        QCOMPARE(f.fm().current().value("id").toString(), second);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(f.fm().current().value("id").toString(), second);
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        // Failed selection retires the intent and never consumes a candidate.
        const auto third = f.fm().sideTracks().first().toMap().value("id").toString();
        f.fm().play(third);
        QCOMPARE(f.fm().current().value("id").toString(), third);
        PlaybackServiceTestAccess::failure(*f.playback);
        QCOMPARE(f.fm().current().value("id").toString(), second);
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        QVERIFY(f.api.setAccount(0, {}));
        QVERIFY(f.fm().current().isEmpty());
    }
    void preferencesSurviveProcessRestartAndFailureRollback()
    {
        QTemporaryDir dir;
        for (const auto &stage : {"read-0-0", "write-3-2", "read-3-2", "write-1-1", "read-1-1",
                                  "rollback-1-1", "read-1-1"}) {
            QProcess child;
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("ECHO_FM_PREFS_PROBE", dir.filePath("prefs.ini"));
            environment.insert("ECHO_FM_PREFS_STAGE", stage);
            environment.insert("QT_QPA_PLATFORM", "offscreen");
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(), {"preferencesRestartWorker"});
            QVERIFY(child.waitForFinished(20000));
            const auto output = child.readAll();
            QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                     output.constData());
        }
    }
    void preferencesRestartWorker()
    {
        const auto path = qEnvironmentVariable("ECHO_FM_PREFS_PROBE");
        if (path.isEmpty())
            QSKIP("Invoked only by the isolated process-restart test");
        const auto stage = qEnvironmentVariable("ECHO_FM_PREFS_STAGE").split('-');
        QCOMPARE(stage.size(), 3);
        const int mode = stage[1].toInt(), pool = stage[2].toInt();
        EchoMusic::SettingsStore prefs(path);
        ApiClient api(DeviceIdentity::temporary());
        api.setNetworkTransport(1);
        QVERIFY(api.setAccount(900001, "offline-domain-fixture"));
        QTemporaryDir dir;
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        PlaybackServiceTestAccess::hold(playback);
        auto &fm = *playback.personalFm();
        if (stage[0] != "read") {
            fm.setPageActive(true, true);
            PersonalFmControllerTestAccess::complete(
                fm, PersonalFmControllerTestAccess::resetRequest(fm), songs());
            fm.setMode(stage[0] == "rollback" ? 2 : mode);
            auto request = PersonalFmControllerTestAccess::resetRequest(fm);
            if (request) {
                if (stage[0] == "rollback")
                    PersonalFmControllerTestAccess::failed(fm, request);
                else
                    PersonalFmControllerTestAccess::complete(fm, request, songs());
            }
            fm.setSongPool(stage[0] == "rollback" ? 2 : pool);
            request = PersonalFmControllerTestAccess::resetRequest(fm);
            if (request) {
                if (stage[0] == "rollback")
                    PersonalFmControllerTestAccess::failed(fm, request);
                else
                    PersonalFmControllerTestAccess::complete(fm, request, songs());
            }
        }
        QCOMPARE(fm.mode(), mode);
        QCOMPARE(fm.songPool(), pool);
        QVERIFY(!fm.active()); // Preference restore never starts an FM session.
        QVERIFY(!playback.hasTrack());
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void previewAndCandidateCommitHaveSeparateOwnership()
    {
        Fixture f;
        const auto ordinary = PlaybackTrack::fromDomain(songs().last().toObject());
        f.playback->playTracks({ordinary}, 0, "其它来源", "other");
        f.preview();
        QCOMPARE(f.playback->sourceKey(), QString("other"));
        QVERIFY(!f.playback->queueCatalog()->modelForKey(PersonalFmController::queueKey()));
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), 5);
        f.fm().play();
        auto *history = f.playback->queue();
        QCOMPARE(history->rowCount(), 0); // URL preparation is not an audible commit.
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), 5);
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(history->rowCount(), 1);
        QCOMPARE(PersonalFmControllerTestAccess::bufferCount(f.fm()), 4);
        const auto refill = PersonalFmControllerTestAccess::refillRequest(f.fm());
        QVERIFY(refill);
        PersonalFmControllerTestAccess::refill(f.fm());
        QCOMPARE(PersonalFmControllerTestAccess::refillRequest(f.fm()), refill);
        PersonalFmControllerTestAccess::complete(f.fm(), refill, {});
        PersonalFmControllerTestAccess::refill(f.fm());
        QCOMPARE(PersonalFmControllerTestAccess::refillRequest(f.fm()), quint64(0));
        const auto query =
            PersonalFmControllerTestAccess::parameters(f.fm(), f.playback->currentTrack());
        QCOMPARE(query.audioId.value(), quint64(1308303));
        QCOMPARE(query.mark, QString("track-mark"));
        auto missingAudio = f.playback->currentTrack();
        missingAudio.catalogMetadata.remove("audio_id");
        QCOMPARE(PersonalFmControllerTestAccess::parameters(f.fm(), missingAudio).audioId.value(),
                 missingAudio.songId);
        QVERIFY(!missingAudio.catalogMetadata.contains("audio_id"));
        f.playback->next(true); // FM ignores the ordinary list loop/shuffle mode.
        QCOMPARE(history->rowCount(), 1);
        const auto failed = f.playback->trackId();
        PlaybackServiceTestAccess::failure(*f.playback);
        QCOMPARE(history->rowCount(), 1);
        QVERIFY(f.fm().nextTrack());
        QVERIFY(f.fm().nextTrack()->id != failed);
        f.playback->next();
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(history->rowCount(), 2);
    }
    void resetCancellationAndAccountEpochRejectStaleWork()
    {
        Fixture f;
        f.fm().setPageActive(true, true);
        const auto retired = PersonalFmControllerTestAccess::resetRequest(f.fm());
        f.fm().setPageActive(false, true);
        PersonalFmControllerTestAccess::complete(f.fm(), retired, songs());
        QVERIFY(f.fm().current().isEmpty());
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), 0);
        f.preview();
        f.fm().setMode(2);
        const auto modeRequest = PersonalFmControllerTestAccess::resetRequest(f.fm());
        QCOMPARE(f.fm().mode(), 2);
        PersonalFmControllerTestAccess::failed(f.fm(), modeRequest);
        QCOMPARE(f.fm().mode(), 0);
        QCOMPARE(f.prefs.value("personalFm/mode").toInt(), 0);
        f.fm().setSongPool(2);
        const auto accountRequest = PersonalFmControllerTestAccess::resetRequest(f.fm());
        QVERIFY(f.api.setAccount(0, {}));
        PersonalFmControllerTestAccess::complete(f.fm(), accountRequest, songs());
        QVERIFY(f.fm().current().isEmpty());
        QVERIFY(!f.fm().signedIn());
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), 0);
    }
    void discCommandsKeepFeedbackSeparateFromPlaybackAndBlacklist()
    {
        Fixture f;
        AccountService account(f.api);
        QVERIFY(account.adoptLoginAuthorization(
            R"({"user_id":900001,"token":"offline-domain-fixture"})"));
        ContentBlacklistService blacklist(f.api, account);
        auto *commands = f.playback->songCommands();
        commands->attach(blacklist, account);
        f.preview();
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto first = f.playback->trackId();
        const auto side = f.fm().nextTrack()->id;
        const auto requests = PersonalFmControllerTestAccess::requestCount(f.fm());
        QVERIFY(f.fm().discActions(side).value("canBlacklist").toBool());
        f.fm().blacklistDisc(side);
        QVERIFY(blacklist.menuBusy());
        QCOMPARE(f.fm().nextTrack()->id, side);
        QCOMPARE(f.playback->trackId(), first);
        f.fm().dislikeDisc(side, false);
        QVERIFY(f.fm().nextTrack()->id != side);
        QCOMPARE(f.playback->trackId(), first);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), requests);
        QSignalSpy details(commands, &SongCommands::detailsRequested);
        f.fm().openDiscDetails(side, false);
        QVERIFY(details.isEmpty());
        f.fm().dislikeDisc(first, false);
        QCOMPARE(f.playback->trackId(), first);
        f.fm().play(f.fm().nextTrack()->id);
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto next = f.playback->trackId();
        QVERIFY(first != next);
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        f.fm().dislikeDisc(first, true);
        QCOMPARE(f.playback->queue()->rowCount(), 2);
        f.fm().dislikeDisc(first, false);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        QCOMPARE(f.playback->trackId(), next);
        QCOMPARE(f.playback->queue()->currentIndex(), 0);
        f.fm().dislikeDisc(next, true);
        QVERIFY(f.playback->trackId() != next);
    }
    void queuedNextAndDislikeUseTheSharedPlayer()
    {
        Fixture f;
        f.preview();
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto oldId = f.playback->trackId();
        const auto before = PersonalFmControllerTestAccess::requestCount(f.fm());
        f.fm().favoriteFeedback(f.playback->currentTrack(), true);
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), before + 1);
        auto unrelated = PlaybackTrack::fromDomain(songs().last().toObject());
        f.fm().favoriteFeedback(unrelated, true);
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), before + 1);
        f.fm().dislike();
        QVERIFY(!f.playback->playing());
        QVERIFY(f.playback->trackId() != oldId);
        QCOMPARE(f.playback->queue()->rowCount(), 0);
        PlaybackServiceTestAccess::loaded(*f.playback);
        QCOMPARE(f.playback->queue()->rowCount(), 1);
        auto track = PlaybackTrack::fromDomain(songs().last().toObject());
        auto *manual = f.playback->queueCatalog()->modelForKey("default");
        const auto extra = PlaybackTrack::fromDomain(songs()[3].toObject());
        f.playback->appendTracks({track, extra}, true);
        QCOMPARE(f.playback->queue()->rowCount(), 1); // Manual insertion is not FM history.
        QCOMPARE(f.fm().nextTrack()->id, track.id);
        f.playback->next();
        QCOMPARE(f.playback->sourceKey(), QString("default"));
        QCOMPARE(f.playback->trackId(), track.id);
        QCOMPARE(manual->nextKeys().size(), 1);
        f.playback->next();
        QCOMPARE(f.playback->trackId(), extra.id);
        QVERIFY(manual->nextKeys().isEmpty());
        QVERIFY(!f.playback->queueCatalog()->modelForKey(PersonalFmController::queueKey()));
        const auto feedbackCount = PersonalFmControllerTestAccess::requestCount(f.fm());
        f.fm().favoriteFeedback(track, false);
        QCOMPARE(PersonalFmControllerTestAccess::requestCount(f.fm()), feedbackCount);
    }
    void transitionConsumesForeignNextOnlyOnAdoption()
    {
        Fixture f;
        f.preview();
        f.fm().play();
        PlaybackServiceTestAccess::loaded(*f.playback);
        const auto first = PlaybackTrack::fromDomain(songs()[3].toObject());
        const auto second = PlaybackTrack::fromDomain(songs()[4].toObject());
        f.playback->appendTracks({first, second}, true);
        auto *manual = f.playback->queueCatalog()->modelForKey("default");
        QCOMPARE(f.fm().nextTrack()->id, first.id);
        QCOMPARE(manual->nextKeys().size(), 2); // Preparation only reads.
        f.fm().adoptTransition(first);
        QCOMPARE(f.playback->sourceKey(), QString("default"));
        QCOMPARE(f.playback->queue()->at(f.playback->queue()->currentIndex())->id, first.id);
        QCOMPARE(manual->nextKeys(), QStringList{second.key()});
        QVERIFY(!f.playback->queueCatalog()->modelForKey(PersonalFmController::queueKey()));
    }
    void priorSourcePrioritySurvivesStorageAndOwnV2Upgrade()
    {
        Fixture f;
        auto *catalog = f.playback->queueCatalog();
        const auto first = PlaybackTrack::fromDomain(songs()[0].toObject());
        const auto second = PlaybackTrack::fromDomain(songs()[1].toObject());
        catalog->modelForKey("default")->append({second}, true);
        catalog->activate("older", "Older", {first}, 0);
        catalog->activate("newer", "Newer", {second}, 0);
        catalog->activate("older", "Older", {first}, 0);
        catalog->activate(PersonalFmController::queueKey(), "FM", {}, -1);
        catalog->modelForKey("older")->restoreNext({first.key()});
        catalog->modelForKey("newer")->restoreNext({second.key()});
        QCOMPARE(catalog->priorityKey(PersonalFmController::queueKey()), QString("older"));
        const auto states = catalog->snapshot();
        const auto taken = catalog->takePriority(PersonalFmController::queueKey(), first.id);
        QCOMPARE(taken.first, QString("newer"));
        QCOMPARE(taken.second, 0);
        QVERIFY(catalog->modelForKey("older")->nextKeys().isEmpty());
        QVERIFY(!catalog->modelForKey("default")->nextKeys().isEmpty());
        QVERIFY(catalog->modelForKey("newer")->nextKeys().isEmpty());
        const auto path = f.dir.filePath("queue-priority.sqlite");
        {
            PlaybackRepository repository(path);
            QSignalSpy loaded(&repository, &PlaybackRepository::loaded),
                failed(&repository, &PlaybackRepository::failed);
            repository.save(9, states, PersonalFmController::queueKey(), "older");
            repository.load(9, 101);
            QTRY_COMPARE(loaded.count(), 1);
            QCOMPARE(failed.count(), 0);
            QCOMPARE(loaded.first()[4].toString(), QString("older"));
            PlaybackQueueCatalog restored(nullptr);
            restored.restore(loaded.first()[2].value<PlaybackQueueStates>(),
                             loaded.first()[3].toString(), loaded.first()[4].toString());
            QCOMPARE(restored.priorityKey(PersonalFmController::queueKey()), QString("older"));
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.shutdown();
            QTRY_COMPARE(closed.count(), 1);
        }
        // Reproduce v2, including its inline metadata. Later payload/position
        // columns must not survive with an old version tag: that is not a real
        // upgrade source and would mask data loss or cause duplicate columns.
        const auto connection = "fm-migration-" + QUuid::createUuid().toString();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QVERIFY(db.transaction());
            QSqlQuery query(db);
            for (const auto *sql :
                 {"UPDATE playback_tracks SET catalog_metadata=(SELECT metadata FROM "
                  "playback_song_payloads p WHERE p.payload_key=playback_tracks.payload_key)",
                  "UPDATE playback_history SET track_snapshot=(SELECT snapshot FROM "
                  "playback_history_payloads p WHERE p.payload_key=playback_history.payload_key)",
                  "DROP TABLE playback_queue_usage", "DROP INDEX playback_queue_payload_ref",
                  "DROP INDEX playback_history_payload_ref",
                  "ALTER TABLE playback_tracks DROP COLUMN payload_key",
                  "ALTER TABLE playback_history DROP COLUMN payload_key",
                  "DROP TABLE playback_song_payloads", "DROP TABLE playback_history_payloads",
                  "ALTER TABLE playback_accounts DROP COLUMN last_local_queue",
                  "ALTER TABLE playback_accounts DROP COLUMN position_ms",
                  "ALTER TABLE playback_history DROP COLUMN source",
                  "DROP TABLE playback_fm_profile", "DROP TABLE playback_fm_garbage",
                  "ALTER TABLE playback_queues DROP COLUMN last_used", "PRAGMA user_version=2"})
                QVERIFY2(query.exec(sql), sql);
            QVERIFY(db.commit());
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);
        {
            PlaybackRepository repository(path);
            QSignalSpy loaded(&repository, &PlaybackRepository::loaded),
                failed(&repository, &PlaybackRepository::failed);
            repository.load(9, 102);
            QTRY_COMPARE(loaded.count(), 1);
            QCOMPARE(failed.count(), 0);
            QCOMPARE(loaded.first()[2].value<PlaybackQueueStates>().size(), states.size());
            QCOMPARE(loaded.first()[3].toString(), PersonalFmController::queueKey());
            QCOMPARE(loaded.first()[4].toString(), QString("default"));
            const auto upgraded = loaded.first()[2].value<PlaybackQueueStates>();
            const auto older = std::find_if(upgraded.cbegin(), upgraded.cend(),
                                            [](const auto &queue) { return queue.key == "older"; });
            QVERIFY(older != upgraded.cend());
            QCOMPARE(older->tracks.size(), 1);
            QCOMPARE(older->tracks.first().hash, first.hash);
            QCOMPARE(older->tracks.first().catalogMetadata.value("audio_id"),
                     first.catalogMetadata.value("audio_id"));
            QSignalSpy closed(&repository, &PlaybackRepository::closed);
            repository.shutdown();
            QTRY_COMPARE(closed.count(), 1);
        }
    }
    void nativePage()
    {
        const bool live = qEnvironmentVariableIsSet("ECHO_LIVE_PERSONAL_FM");
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        prefs.setValue("playback/transitionMode", "none");
        DeviceIdentity device = DeviceIdentity::temporary();
        QJsonObject identity;
        if (live) {
            const std::string input((std::istreambuf_iterator<char>(std::cin)),
                                    std::istreambuf_iterator<char>());
            identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
            device = {identity["mid"].toString(),
                      identity["dfid"].toString(),
                      identity["guid"].toString(),
                      identity["mac"].toString(),
                      identity["device_name"].toString(),
                      "-",
                      "-"};
        }
        ApiClient api(device);
        NetworkPreferences network(prefs, api);
        QVERIFY(network.transportAvailable());
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        if (live)
            QVERIFY(api.setAccount(quint64(identity["userid"].toInteger()),
                                   identity["token"].toString(), identity["t1"].toString()));
        else {
            QVERIFY(api.setAccount(900001, "offline-domain-fixture"));
            QVERIFY(api.setNetworkTransport(1));
        }
        AccountService account(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        ThemeStore theme(prefs);
        ShellSettings settings(prefs);
        RouteController router;
        DiscoveryService service(api, playback, account);
        DiscoveryRouteCoordinator routes(service, router, live);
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
            import EchoMusic.Shell
            import EchoMusic.Theme
            Window {
                id: host
                required property RouteController router
                required property ShellSettings settings
                width:1150; height:800; visible:true
                Rectangle { anchors.fill:parent; color:Theme.main }
                Item {
                    width:parent.width/host.settings.uiScale; height:parent.height/host.settings.uiScale
                    scale:host.settings.uiScale; transformOrigin:Item.TopLeft
                    RouteHost { anchors.fill:parent; router:host.router; settings:host.settings }
                }
            })",
                          QUrl("qrc:/personal-fm-production-route-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        window->resize(1150, 620);
        QVERIFY(router.navigate("personal-fm"));
        auto *fm = playback.personalFm();
        if (!live) {
            fm->setPageActive(true, true);
            auto previewSongs = songs();
            auto firstSong = previewSongs.first().toObject();
            firstSong["title"] = "Across the wind";
            firstSong["artists"] = QJsonArray{QJsonObject{{"name", "塞壬唱片-MSR"}, {"id", 7}}};
            previewSongs[0] = firstSong;
            PersonalFmControllerTestAccess::complete(
                *fm, PersonalFmControllerTestAccess::resetRequest(*fm), previewSongs);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!fm->previewLoading(), 15000);
        QVERIFY2(!fm->current().isEmpty(), qPrintable(fm->errorMessage()));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmPage"));
        QTRY_VERIFY(visual(window->contentItem(), "personalFmModeSwitch"));
        auto *scroll = visual(window->contentItem(), "personalFmScrollView");
        QVERIFY(scroll);
        Test::FrameSpy initialFrames(window);
        window->update();
        QTRY_VERIFY(!initialFrames.isEmpty());
        const auto firstY = [&] {
            return scroll->property("originY").toDouble() -
                   scroll->property("topMargin").toDouble();
        };
        qInfo() << "FM initial scroll bounds" << scroll->property("contentY") << firstY()
                << scroll->property("contentHeight") << scroll->height();
        QVERIFY(qAbs(scroll->property("contentY").toDouble() - firstY()) < 0.5);
        const auto artifacts = qEnvironmentVariable("ECHO_FM_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(window->grabWindow().save(artifacts + "/fm-initial-short.png"));
        }
        window->resize(1150, 480);
        for (int i = 0; i < 5; ++i)
            settings.zoomIn();
        initialFrames.clear();
        window->update();
        QTRY_VERIFY(!initialFrames.isEmpty());
        QTRY_VERIFY(qAbs(scroll->property("contentY").toDouble() - firstY()) < 0.5);
        // The initial value must not pin the view or reset a cached route.
        QVERIFY(Test::prepareNativeInput(window));
        const auto wheelPoint =
            scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() * .8));
        QWheelEvent wheel(wheelPoint, window->mapToGlobal(wheelPoint.toPoint()), {}, {0, -120},
                          Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
        QCoreApplication::sendEvent(window, &wheel);
        QTRY_VERIFY(scroll->property("contentY").toDouble() > firstY() + 1);
        QTRY_VERIFY(!scroll->property("moving").toBool());
        const auto savedY = scroll->property("contentY").toDouble();
        auto *fmRoute = router.current();
        QPointer<QQuickItem> oldPage = visual(window->contentItem(), "personalFmPage");
        QPointer<QQuickItem> oldScroll = scroll;
        QVERIFY(router.navigate("ranking"));
        QTRY_VERIFY(oldPage.isNull());
        QVERIFY(oldScroll.isNull());
        router.back();
        QCOMPARE(router.current(), fmRoute);
        QTRY_VERIFY((scroll = visual(window->contentItem(), "personalFmScrollView")));
        initialFrames.clear();
        window->update();
        QTRY_VERIFY(!initialFrames.isEmpty());
        QTRY_VERIFY(qAbs(scroll->property("contentY").toDouble() - savedY) < 0.5);
        scroll->setProperty("contentY", firstY()); // Test setup for the remaining visual matrix.
        settings.resetZoom();
        window->resize(1150, 800);
        auto *play = visual(window->contentItem(), "personalFmPlay");
        QVERIFY(play);
        QVERIFY(playback.sourceKey() !=
                PersonalFmController::queueKey()); // Entering only previews.
        QVERIFY(!playback.hasTrack());
        const auto imagesSettled = [&] {
            QList<QQuickItem *> pending{window->contentItem()};
            while (!pending.isEmpty()) {
                auto *item = pending.takeLast();
                if ((item->objectName() == "coverImage" ||
                     item->objectName() == "personalFmVinylTexture") &&
                    item->property("status").toInt() == 2)
                    return false;
                pending.append(item->childItems());
            }
            return true;
        };
        if (!live) {
            for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
                for (const int zoom : {0, 5}) {
                    theme.setMode(mode);
                    settings.resetZoom();
                    for (int i = 0; i < zoom; ++i)
                        settings.zoomIn();
                    const auto resize = [&](int width) {
                        window->resize(qRound(width * settings.uiScale()), 800);
                        QTest::qWait(16);
                    };
                    resize(1100);
                    QTRY_VERIFY(visual(window->contentItem(), "personalFmSideDisc-2"));
                    verifyFmDiscSpacing(visual(window->contentItem(), "personalFmHero"));
                    QPointer<QQuickItem> first =
                        visual(window->contentItem(), "personalFmSideDisc-0");
                    QPointer<QQuickItem> second =
                        visual(window->contentItem(), "personalFmSideDisc-1");
                    QPointer<QQuickItem> last =
                        visual(window->contentItem(), "personalFmSideDisc-2");
                    QPointer<QQuickItem> image = visual(first, "coverImage");
                    QVERIFY(image);
                    QTRY_COMPARE(image->property("status").toInt(), 1);
                    QPointer<QQuickItem> cover =
                        first->property("contentItem").value<QQuickItem *>();
                    QVERIFY(cover);
                    QTRY_COMPARE(cover->property("revealOpacity").toReal(), 1.);
                    Test::moveNativePointer(window, {8, window->height() - 8});
                    const auto source = image->property("source");
                    const auto status = image->metaObject()->property(
                        image->metaObject()->indexOfProperty("status"));
                    QSignalSpy reloads(image, status.notifySignal());
                    resize(850);
                    QTRY_VERIFY(!visual(window->contentItem(), "personalFmSideDisc-2"));
                    QVERIFY2(first && second && image,
                             "Resizing must not recreate the remaining FM covers");
                    QCOMPARE(visual(window->contentItem(), "personalFmSideDisc-0"), first.data());
                    QVERIFY(last.isNull());
                    verifyFmDiscSpacing(visual(window->contentItem(), "personalFmHero"));
                    resize(700);
                    QTRY_VERIFY(!visual(window->contentItem(), "personalFmSideDisc-1"));
                    QVERIFY(second.isNull());
                    QVERIFY(first && image);
                    verifyFmDiscSpacing(visual(window->contentItem(), "personalFmHero"));
                    // Cross both responsive boundaries repeatedly, checking the
                    // still-visible image on every rendered resize step.
                    for (int direction : {-1, 1})
                        for (int i = 0; i <= 16; ++i) {
                            resize(direction < 0 ? 1100 - i * 25 : 700 + i * 25);
                            QCOMPARE(visual(window->contentItem(), "personalFmSideDisc-0"),
                                     first.data());
                            QCOMPARE(image->property("status").toInt(), 1);
                            QCOMPARE(image->property("source"), source);
                            const auto frame = window->grabWindow();
                            QVERIFY(!frame.isNull());
                            if (window->rendererInterface()->graphicsApi() !=
                                QSGRendererInterface::Software) {
                                const auto center =
                                    cover->mapToScene(cover->boundingRect().center());
                                const auto density = frame.width() / qreal(window->width());
                                const auto ink = frame.pixelColor(qRound(center.x() * density),
                                                                  qRound(center.y() * density));
                                QVERIFY2(qAbs(ink.red() - 63) < 16 &&
                                             qAbs(ink.green() - 105) < 16 &&
                                             qAbs(ink.blue() - 135) < 16,
                                         qPrintable("FM artwork disappeared during resize: " +
                                                    ink.name()));
                            }
                        }
                    QCOMPARE(reloads.size(), 0);
                    qInfo() << "FM resize: retained first cover across 3/2/1 discs, mode"
                            << int(mode) << "zoom" << settings.uiScale() << "reloads"
                            << reloads.size();
                    if (!artifacts.isEmpty())
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/fm-resize-%1-%2.png")
                                                                      .arg(int(mode))
                                                                      .arg(settings.uiScale())));
                }
            settings.resetZoom();
            window->resize(1150, 800);
        }
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (int zoom : {0, 5}) {
                settings.resetZoom();
                for (int i = 0; i < zoom; ++i)
                    settings.zoomIn();
                QTRY_VERIFY_WITH_TIMEOUT(imagesSettled(), 15000);
                Test::FrameSpy frames(window);
                window->update();
                QTRY_VERIFY(!frames.isEmpty());
                auto *metadataTrack = visual(window->contentItem(), "personalFmMetadataTrack");
                QVERIFY(metadataTrack);
                auto *metadataText = metadataTrack->property("textItem").value<QQuickItem *>();
                QVERIFY(metadataText);
                QTRY_COMPARE(metadataText->property("lineCount").toInt(), 1);
                if (!live)
                    QTRY_COMPARE(metadataText->property("text").toString(),
                                 QString("Across the wind · 塞壬唱片-MSR"));
                auto *poster = visual(window->contentItem(), "personalFmPoster");
                QVERIFY(poster);
                QCOMPARE(poster->width(), 248.);
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts + QString("/fm-%1-%2.png")
                                        .arg(mode == ThemeStore::Dark ? "dark" : "light",
                                             zoom ? "125" : "100")));
            }
        }
        QTRY_VERIFY_WITH_TIMEOUT(imagesSettled(), 15000);
        Test::FrameSpy settledFrame(window);
        window->update();
        QTRY_VERIFY(!settledFrame.isEmpty());
        const auto activeAnimations = [&] {
            QStringList names;
            QSet<QObject *> objects;
            QList<QQuickItem *> items{window->contentItem()};
            // Route ownership belongs to the coordinator, while its visual
            // parent is the window. Inspect both trees, not only root children.
            while (!items.isEmpty()) {
                auto *item = items.takeLast();
                items.append(item->childItems());
                objects.insert(item);
                for (auto *object : item->findChildren<QObject *>())
                    objects.insert(object);
            }
            for (auto *object : objects) {
                const auto type = QString::fromLatin1(object->metaObject()->className());
                if ((type.contains("Animation") || type.contains("Animator")) &&
                    object->property("running").toBool())
                    names.append(type);
            }
            return names;
        };
        qInfo() << "FM active animations before idle measurement:" << activeAnimations();
        QTRY_VERIFY_WITH_TIMEOUT(activeAnimations().isEmpty(), 4000);
        Test::FrameSpy idleFrames(window);
        // Recreated textures/materials may retire after their first frame.
        // Require consecutive quiet intervals within a bounded drain so an
        // ongoing animation clock still fails the native idle observation.
        int quietIntervals = 0, settlingFrames = 0;
        for (int interval = 0; interval < 8 && quietIntervals < 2; ++interval) {
            idleFrames.clear();
            QTest::qWait(350);
            settlingFrames += idleFrames.size();
            quietIntervals = idleFrames.size() <= 1 ? quietIntervals + 1 : 0;
        }
        qInfo() << "FM preview settling frames:" << settlingFrames
                << "consecutive quiet intervals:" << quietIntervals;
        if (QGuiApplication::platformName() == "cocoa")
            QCOMPARE(quietIntervals, 2);
        if (live) {
            settings.resetZoom();
            QVERIFY(QTest::qWaitForWindowExposed(window));
            auto *modes = visual(window->contentItem(), "personalFmModeSwitch");
            auto *pools = visual(window->contentItem(), "personalFmPoolSwitch");
            QVERIFY(modes && pools);
            const auto choose = [&](QQuickItem *group, int index) {
                auto *button = visual(group, QString("tab-%1").arg(index));
                QVERIFY(button);
                QSignalSpy clicked(button, SIGNAL(clicked()));
                QTest::mouseClick(
                    window, Qt::LeftButton, Qt::NoModifier,
                    button->mapToScene({button->width() / 2, button->height() / 2}).toPoint());
                QCOMPARE(clicked.count(), 1);
            };
            for (int index : {1, 2, 3, 0}) {
                choose(modes, index);
                QTRY_VERIFY_WITH_TIMEOUT(!fm->previewLoading(), 15000);
                QVERIFY2(fm->errorMessage().isEmpty(), qPrintable(fm->errorMessage()));
                QCOMPARE(fm->mode(), index);
                QVERIFY(!playback.hasTrack());
            }
            for (int index : {1, 2, 0}) {
                choose(pools, index);
                QTRY_VERIFY_WITH_TIMEOUT(!fm->previewLoading(), 15000);
                QVERIFY2(fm->errorMessage().isEmpty(), qPrintable(fm->errorMessage()));
                QCOMPARE(fm->songPool(), index);
                QVERIFY(!playback.hasTrack());
            }
            QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
            QSignalSpy clicked(play, SIGNAL(clicked()));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              play->mapToScene({26, 26}).toPoint());
            QTRY_COMPARE(clicked.count(), 1);
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 30000);
            QTRY_VERIFY_WITH_TIMEOUT(playback.positionMs() > 500, 5000);
            QCOMPARE(playback.sourceKey(), PersonalFmController::queueKey());
            QCOMPARE(playback.queue()->rowCount(), 1);
            // A real running source must keep advancing while its page has
            // no visual instance; returning only projects the live controller.
            const auto playingId = playback.trackId();
            const auto position = playback.positionMs();
            QPointer<QQuickItem> playingPage = visual(window->contentItem(), "personalFmPage");
            QVERIFY(router.navigate("ranking"));
            QTRY_VERIFY(playingPage.isNull());
            QVERIFY(playback.playing());
            QCOMPARE(playback.trackId(), playingId);
            QCOMPARE(playback.personalFm(), fm);
            QTRY_VERIFY(playback.positionMs() > position);
            router.back();
            QTRY_VERIFY(visual(window->contentItem(), "personalFmPage"));
            QVERIFY(playback.playing());
            QCOMPARE(playback.trackId(), playingId);
            if (!artifacts.isEmpty()) {
                QTRY_VERIFY_WITH_TIMEOUT(imagesSettled(), 15000);
                QVERIFY(window->grabWindow().save(artifacts + "/fm-playing.png"));
            }
            const auto first = playback.trackId();
            QSignalSpy nativeEvents(PlaybackServiceTestAccess::engine(playback),
                                    &AudioEngine::eventReceived);
            playback.transition()->setMode("gapless");
            QVERIFY(playback.durationMs() > 15000);
            playback.seek(playback.durationMs() - 15000);
            QTRY_VERIFY_WITH_TIMEOUT(
                TrackTransitionControllerTestAccess::prepared(*playback.transition()), 15000);
            QCOMPARE(playback.queue()->rowCount(),
                     1); // Native preparation still has no history row.
            const auto preparedSequence =
                TrackTransitionControllerTestAccess::sequence(*playback.transition());
            qInfo() << "FM prepared sequence:" << preparedSequence;
            QSignalSpy transitions(playback.transition(), &TrackTransitionController::notice);
            // The decode worker can already have queued the prepared deck at
            // EOF ahead of the audible clock. Wait for that real boundary;
            // manual skip may legitimately use the normal-load fallback.
            QTRY_VERIFY_WITH_TIMEOUT(
                playback.playing() && !playback.loading() && playback.trackId() != first, 30000);
            QCOMPARE(playback.queue()->rowCount(), 2);
            const auto adoptedPreparedSource = [&] {
                for (const auto &row : nativeEvents) {
                    const auto event = row.first().toJsonObject();
                    if (event.value("event") == "file-loaded" &&
                        quint64(event.value("seq").toInteger()) == preparedSequence)
                        return true;
                }
                return false;
            };
            for (const auto &row : nativeEvents) {
                const auto event = row.first().toJsonObject();
                const auto kind = event.value("event").toString();
                if (kind.startsWith("next-source-") || kind == "file-loaded")
                    qInfo() << "FM native boundary:" << kind
                            << "prepared=" << event.value("prepared").toBool()
                            << "committed=" << event.value("committed").toBool()
                            << "sequence=" << event.value("seq").toInteger()
                            << "message=" << event.value("message").toString() << "mode="
                            << event.value("transition").toObject().value("mode").toString();
            }
            QTRY_VERIFY_WITH_TIMEOUT(adoptedPreparedSource(), 5000);
            QTRY_COMPARE_WITH_TIMEOUT(transitions.count(), 1, 5000);
            QVERIFY(transitions.first().first().toString().contains(QStringLiteral("无缝")));
            playback.transition()->setMode("none");
            const auto second = playback.trackId();
            playback.setPlayMode(PlaybackService::SingleLoop);
            QVERIFY(playback.durationMs() > 2000);
            playback.seek(playback.durationMs() - 1200);
            QTRY_VERIFY_WITH_TIMEOUT(
                playback.playing() && !playback.loading() && playback.trackId() != second, 30000);
            QCOMPARE(playback.queue()->rowCount(), 3);
            const auto third = playback.trackId();
            auto *dislike = visual(window->contentItem(), "personalFmDislike");
            QVERIFY(dislike && dislike->isEnabled());
            const auto prior = PersonalFmControllerTestAccess::requests(*fm);
            QSignalSpy feedback(&api, &ApiClient::succeeded);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              dislike->mapToScene({17, 17}).toPoint());
            QList<quint64> reports;
            for (auto id : PersonalFmControllerTestAccess::requests(*fm))
                if (!prior.contains(id))
                    reports.append(id);
            QVERIFY(!reports.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(
                playback.playing() && !playback.loading() && playback.trackId() != third, 30000);
            QCOMPARE(playback.queue()->rowCount(), 3);
            const auto reportsFinished = [&] {
                for (const auto id : reports) {
                    bool found = false;
                    for (const auto &row : feedback)
                        found |= row[0].toULongLong() == id;
                    if (!found)
                        return false;
                }
                return true;
            };
            QTRY_VERIFY_WITH_TIMEOUT(reportsFinished(), 15000);
            playback.stop();
        }
        if (!live) {
            // Exercise real native decoding/output and its advancing clock at
            // zero volume. The recommendations remain controlled domain data;
            // this is not an online FM/provider acceptance test.
            const auto path = dir.filePath("fm-lifecycle.wav");
            QFile audio(path);
            QVERIFY(audio.open(QIODevice::WriteOnly));
            const quint32 dataSize = 22050 * 2 * 30;
            QDataStream wave(&audio);
            wave.setByteOrder(QDataStream::LittleEndian);
            wave.writeRawData("RIFF", 4);
            wave << quint32(36 + dataSize);
            wave.writeRawData("WAVEfmt ", 8);
            wave << quint32(16) << quint16(1) << quint16(1) << quint32(22050) << quint32(44100)
                 << quint16(2) << quint16(16);
            wave.writeRawData("data", 4);
            wave << dataSize;
            QCOMPARE(audio.write(QByteArray(dataSize, '\0')), qint64(dataSize));
            audio.close();
            PersonalFmControllerTestAccess::useLocalAudio(*fm, path);
            QTRY_VERIFY_WITH_TIMEOUT(playback.engineReady(), 15000);
            fm->play();
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
            QVERIFY(fm->active());
            QVERIFY(playback.playing());
            const auto playingId = playback.trackId();
            const auto playingPosition = playback.positionMs();
            auto *queue = playback.queue();
            QPointer<QQuickItem> playingPage = visual(window->contentItem(), "personalFmPage");
            QVERIFY(router.navigate("ranking"));
            QTRY_VERIFY(playingPage.isNull());
            QCOMPARE(playback.personalFm(), fm);
            QCOMPARE(playback.queue(), queue);
            QCOMPARE(playback.trackId(), playingId);
            QVERIFY(playback.playing());
            QTRY_VERIFY(playback.positionMs() > playingPosition);
            playback.next();
            QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading() &&
                                         playback.trackId() != playingId,
                                     15000);
            QVERIFY(playback.trackId() != playingId);
            const auto advancedId = playback.trackId();
            router.back();
            QTRY_VERIFY(visual(window->contentItem(), "personalFmPage"));
            QCOMPARE(playback.trackId(), advancedId);
            QCOMPARE(playback.queue(), queue);
            QVERIFY(playback.playing());
            playback.stop();
        }
        QPointer<QQuickItem> disc = visual(window->contentItem(), "personalFmCurrentDisc");
        QVERIFY(disc);
        QPointer<QQuickItem> coverImage = visual(disc, "coverImage");
        QVERIFY(coverImage);
        QVERIFY(router.navigate("home"));
        QTRY_VERIFY(disc.isNull());
        QVERIFY(coverImage.isNull());
        Test::FrameSpy retiredFrames(window);
        window->update();
        QTRY_VERIFY(!retiredFrames.isEmpty());
        window->hide();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        // Visual bindings borrow RouteContext; retire them before its owner.
        root.reset();
        router.shutdown();
        service.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN(PersonalFmTest)
#include "PersonalFmTest.moc"
