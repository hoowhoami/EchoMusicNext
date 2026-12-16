#include "ShareResolveService.h"
#include "AccountService.h"
#include "DetailsService.h"
#include "NetworkPreferences.h"
#include "PlaybackService.h"
#include "ShellController.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include "WindowController.h"
#include <QDir>
#include <QClipboard>
#include <QMimeData>
#include <QJsonArray>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <iostream>
#include <iterator>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static void hold(PlaybackService &service)
    {
        service.m_ready = false;
    }
};
class ShareResolveServiceTestAccess
{
public:
    static quint64 request(const ShareResolveService &service)
    {
        return service.m_pending.isEmpty() ? 0 : service.m_pending.keys().first();
    }
    static quint64 roomState(const ShareResolveService &service)
    {
        for (auto i = service.m_pending.cbegin(); i != service.m_pending.cend(); ++i)
            if (i->kind == ShareResolveService::Kind::RoomState)
                return i.key();
        return 0;
    }
    static quint64 roomDetail(const ShareResolveService &service)
    {
        for (auto i = service.m_pending.cbegin(); i != service.m_pending.cend(); ++i)
            if (i->kind == ShareResolveService::Kind::RoomDetail)
                return i.key();
        return 0;
    }
    static int pending(const ShareResolveService &service)
    {
        return service.m_pending.size();
    }
    static void accept(ShareResolveService &service, quint64 id, const QJsonObject &value)
    {
        service.accept(id, QJsonDocument(value).toJson());
    }
    static void acceptList(ShareResolveService &service, quint64 id, const QJsonArray &value)
    {
        service.accept(id, QJsonDocument(value).toJson());
    }
    static void absent(ShareResolveService &service, quint64 id)
    {
        service.accept(id, "null");
    }
    static void reject(ShareResolveService &service, quint64 id, const QJsonObject &error)
    {
        service.reject(id, QJsonDocument(error).toJson());
    }
};
} // namespace EchoMusic
namespace
{
QQuickItem *visualItem(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *item = visualItem(child, name))
            return item;
    return nullptr;
}
bool visibleIconsReady(QQuickItem *root)
{
    if (root->objectName() == "iconImage" && root->isVisible() &&
        root->property("status").toInt() != 1)
        return false;
    for (auto *child : root->childItems())
        if (!visibleIconsReady(child))
            return false;
    return true;
}
struct Fixture
{
    QTemporaryDir dir;
    EchoMusic::SettingsStore settings{dir.filePath("prefs.ini")};
    ApiClient api{DeviceIdentity::temporary()};
    AccountService account{api};
    PlaybackService playback{api, settings};
    SharingCommands commands{account};
    RouteController router;
    DetailsService details{api, playback, router, false};
    ShellController shell{settings, router};
    WindowController window{settings, false};
    ShareResolveService shares;
    explicit Fixture(bool sharingNetwork = true, bool liveAnonymous = false)
        : shares(api, commands, router, shell, window, sharingNetwork)
    {
        shares.registerRoutes(router);
        if (!liveAnonymous) {
            api.setNetworkTransport(
                1); // No network adapter: controlled native-domain callbacks only.
            api.setAccount(900001, "offline-test-fixture");
        }
        playback.songCommands()->attachSharing(commands);
        shell.attachPlayback(playback);
        details.attachShell(shell);
        details.registerRoutes(router);
        for (const auto &name :
             {"home", "playlist-detail", "artist-detail", "album-detail", "listen-together"})
            router.registerPage({name,
                                 QString(name) == "playlist-detail"
                                     ? QStringLiteral("/main/playlist/:id")
                                     : QStringLiteral("/test/") + name,
                                 QUrl("qrc:/native-domain-test.qml"),
                                 {},
                                 true,
                                 true,
                                 false,
                                 {}});
        router.navigate("home");
    }
    ~Fixture()
    {
        shares.shutdown();
        details.shutdown();
        router.shutdown();
        shell.shutdown();
        window.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    bool open(ShareResource type, const QString &id, const QMap<QString, QString> &query = {})
    {
        return shares.openUrl(shareWebUrl({type, id, query}));
    }
};
} // namespace
class ShareResolveTest final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle("Basic");
    }
    void externalProviderResolutionUsesProductionRouteAndCancelsOldInput()
    {
        Fixture f(false);
        SharingExtensions::Reply reply;
        QPointer<QObject> attempt;
        SharingExtensions::Provider provider;
        provider.key = "generic:shareResolver:input";
        provider.revision = "1";
        provider.resolver = true;
        provider.valid = [] { return true; };
        provider.invoke = [&](const QVariantMap &input, QObject *lifetime,
                              SharingExtensions::Reply done) {
            QCOMPARE(input.value("source").toString(), "external");
            attempt = lifetime;
            reply = std::move(done);
        };
        QVERIFY(f.commands.extensions()->add(provider));
        QVERIFY(f.shares.openText("third-party://share/first"));
        QTRY_VERIFY(attempt);
        QCOMPARE(f.router.current()->name(), "home");
        const auto oldReply = reply;
        const QPointer<QObject> oldAttempt(attempt);
        QVERIFY(f.shares.openText("third-party://share/second"));
        QVERIFY(!oldAttempt);
        oldReply({shareTargetValue({ShareResource::Album, "999", {}}), {}});
        QCOMPARE(f.router.current()->name(), "home");
        QTRY_VERIFY(attempt);
        reply({shareTargetValue({ShareResource::Album, "123", {}}), {}});
        QCOMPARE(f.router.current()->name(), "share-resolve");
        QCOMPARE(f.shares.targetId(), "123");
        QVERIFY(!attempt);
        // Explicit plugin open uses exactly the same native destination path.
        QVERIFY(f.commands.openTarget({ShareResource::Artist, "456", {}}));
        QCOMPARE(f.shares.targetId(), "456");
        QVERIFY(f.shares.openText("third-party://share/pending"));
        QTRY_VERIFY(attempt);
        const auto accountReply = reply;
        QVERIFY(f.api.setDeviceIdentity(DeviceIdentity::temporary()));
        QVERIFY(!attempt);
        accountReply({shareTargetValue({ShareResource::Album, "late", {}}), {}});
        QVERIFY(f.shares.targetId() != "late");
    }
    void clipboardProviderOffersConfirmationAndIgnoresStaleCompletion()
    {
        Fixture f(false);
        QQuickWindow window;
        f.window.attach(&window);
        window.resize(400, 300);
        window.show();
        window.requestActivate();
        QTRY_VERIFY(f.window.mainWindowActive());
        auto *clipboard = QGuiApplication::clipboard();
        auto previous = std::make_unique<QMimeData>();
        if (const auto *mime = clipboard->mimeData())
            for (const auto &format : mime->formats())
                previous->setData(format, mime->data(format));
        const auto restore = qScopeGuard([&] { clipboard->setMimeData(previous.release()); });
        SharingExtensions::Reply reply;
        QPointer<QObject> attempt;
        SharingExtensions::Provider provider;
        provider.key = "generic:shareResolver:clipboard";
        provider.revision = "1";
        provider.resolver = true;
        provider.valid = [] { return true; };
        provider.invoke = [&](const QVariantMap &input, QObject *lifetime,
                              SharingExtensions::Reply done) {
            QCOMPARE(input.value("source").toString(), "clipboard");
            attempt = lifetime;
            reply = std::move(done);
        };
        QVERIFY(f.commands.extensions()->add(provider));
        clipboard->setText("a generic external share");
        f.shares.startClipboardMonitoring();
        QTRY_VERIFY(attempt);
        const auto oldReply = reply;
        const QPointer<QObject> oldAttempt(attempt);
        clipboard->setText("another external share");
        QVERIFY(!oldAttempt);
        oldReply({shareTargetValue({ShareResource::Album, "stale", {}}), {}});
        QVERIFY(!f.shell.toasts()->visible());
        QTRY_VERIFY(attempt);
        reply({shareTargetValue({ShareResource::Album, "123", {}}), {}});
        QCOMPARE(f.router.current()->name(), "home");
        QCOMPARE(f.shell.toasts()->actionLabel(), QString::fromUtf8("打开"));
        f.shell.toasts()->triggerAction(f.shell.toasts()->noticeId());
        QCOMPARE(f.router.current()->name(), "share-resolve");
        QCOMPARE(f.shares.targetId(), "123");
        while (f.shell.toasts()->visible())
            f.shell.toasts()->dismiss(f.shell.toasts()->noticeId());
        QVERIFY(f.commands.copyTarget({ShareResource::Album, "456", {}}));
        f.commands.extensions()->remove(provider.key, provider.revision);
        QTest::qWait(20);
        QVERIFY(!f.shell.toasts()->visible());
    }
    void liveLegacySharePlayback_data()
    {
        QTest::addColumn<QString>("quality");
        QTest::addColumn<QString>("expected");
        QTest::newRow("hq") << "higher" << "higher";
        QTest::newRow("sq") << "flac" << "flac";
        QTest::newRow("hires-descends-to-sq") << "hi_res" << "flac";
    }
    void liveLegacySharePlayback()
    {
        if (qEnvironmentVariable("ECHO_LIVE_SHARE_PLAYBACK") != "1")
            QSKIP("Opt-in selected account; stdin credentials only");
        QFETCH(QString, quality);
        QFETCH(QString, expected);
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
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/defaultQuality", quality);
        settings.setValue("playback/compatibilityMode", true);
        settings.setValue("playback/volume", 0);
        settings.setValue("playerEngine/audioSamplerate", "48000");
        settings.setValue("playback/transitionMode", "none");
        settings.setValue("playback/mvAudioFallbackEnabled", false);
        ApiClient api(device);
        NetworkPreferences network(settings, api);
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString(),
                               identity.value("t1").toString()));
        AccountService account(api);
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"), &network);
        SharingCommands commands(account);
        RouteController router;
        ShellController shell(settings, router);
        WindowController window(settings, false);
        DetailsService details(api, playback, router, true);
        ShareResolveService shares(api, commands, router, shell, window);
        shell.attachPlayback(playback);
        details.attachShell(shell);
        details.registerRoutes(router);
        shares.registerRoutes(router);
        QSignalSpy sourceFailures(&playback, &PlaybackService::sourceOperationFailed);
        QSignalSpy playbackClosed(&playback, &PlaybackService::closed);
        QSignalSpy apiClosed(&api, &ApiClient::closed);
        const auto cleanup = qScopeGuard([&] {
            shares.shutdown();
            details.shutdown();
            router.shutdown();
            shell.shutdown();
            window.shutdown();
            playback.shutdown();
            api.shutdown();
            QVERIFY2(QTest::qWaitFor(
                         [&] { return !playbackClosed.isEmpty() && !apiClosed.isEmpty(); }, 15000),
                     "Live share probe did not drain playback and API before teardown");
        });
        QVERIFY(shares.openUrl(
            shareWebUrl({ShareResource::Song,
                         "8c4e910d5dd7250de34228945e8091cc",
                         {{"albumAudioId", "410300671"}, {"albumId", "57386687"}}})));
        QTRY_VERIFY_WITH_TIMEOUT(router.current() && router.current()->name() == "song-detail",
                                 30000);
        auto *detail = details.songFor(router.current());
        QVERIFY(detail);
        QTRY_VERIFY_WITH_TIMEOUT(!detail->loading(), 30000);
        QCOMPARE(detail->songs()->count(), 1);
        const auto track = detail->songs()->trackProjection("410300671");
        QVERIFY(track);
        QCOMPARE(detail->qualities().count("SD"), 1);
        QCOMPARE(track->catalogPrivilege, 5U);
        QVERIFY(!track->catalogMetadata.contains("old_copyright_code"));
        QVERIFY(detail->songs()->catalogPlayable("410300671"));
        detail->actions()->play();
        QCOMPARE(playback.trackId(), QString("410300671"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() || !playback.errorMessage().isEmpty(), 30000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > 2000, 10000);
        QCOMPARE(playback.resolvedQuality(), expected);
        QCOMPARE(sourceFailures.size(), 0);
        qInfo() << "Live share/detail command native playback" << quality << "->"
                << playback.resolvedQuality() << "position" << playback.clockPosition();
    }
    void liveRemovedSharePlayback()
    {
        if (qEnvironmentVariable("ECHO_LIVE_SHARE_PLAYBACK") != "1")
            QSKIP("Opt-in selected account; stdin credentials only");
        const QString quality = "hi_res";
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
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        settings.setValue("playback/defaultQuality", quality);
        settings.setValue("playback/compatibilityMode", true);
        settings.setValue("playback/volume", 0);
        settings.setValue("playerEngine/audioSamplerate", "48000");
        settings.setValue("playback/transitionMode", "none");
        settings.setValue("playback/mvAudioFallbackEnabled", false);
        ApiClient api(device);
        NetworkPreferences network(settings, api);
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        QVERIFY(api.setAccount(quint64(identity.value("userid").toInteger()),
                               identity.value("token").toString(),
                               identity.value("t1").toString()));
        AccountService account(api);
        PlaybackService playback(api, settings, nullptr, dir.filePath("playback.sqlite"), &network);
        SharingCommands commands(account);
        RouteController router;
        ShellController shell(settings, router);
        WindowController window(settings, false);
        DetailsService details(api, playback, router, true);
        ShareResolveService shares(api, commands, router, shell, window);
        shell.attachPlayback(playback);
        details.attachShell(shell);
        details.registerRoutes(router);
        shares.registerRoutes(router);
        QSignalSpy sourceFailures(&playback, &PlaybackService::sourceOperationFailed);
        QSignalSpy playbackClosed(&playback, &PlaybackService::closed);
        QSignalSpy apiClosed(&api, &ApiClient::closed);
        const auto cleanup = qScopeGuard([&] {
            shares.shutdown();
            details.shutdown();
            router.shutdown();
            shell.shutdown();
            window.shutdown();
            playback.shutdown();
            api.shutdown();
            QVERIFY2(QTest::qWaitFor(
                         [&] { return !playbackClosed.isEmpty() && !apiClosed.isEmpty(); }, 15000),
                     "Live share probe did not drain playback and API before teardown");
        });
        QVERIFY(shares.openUrl(shareWebUrl(
            {ShareResource::Song, "7898F6BEEB0C7FF6EA33B9F96C0977D3", {{"albumId", "528463"}}})));
        QTRY_VERIFY_WITH_TIMEOUT(router.current() && router.current()->name() == "song-detail",
                                 30000);
        auto *detail = details.songFor(router.current());
        QVERIFY(detail);
        QTRY_VERIFY_WITH_TIMEOUT(!detail->loading(), 30000);
        QCOMPARE(detail->songs()->count(), 1);
        const auto track = detail->songs()->trackProjection("27602112");
        QVERIFY(track);
        QVERIFY(detail->songs()->catalogPlayable("27602112"));
        QCOMPARE(track->hash.toUpper(), QString("7898F6BEEB0C7FF6EA33B9F96C0977D3"));
        QCOMPARE(track->title, QStringLiteral("平淡日子里的刺"));
        detail->actions()->play();
        QCOMPARE(playback.trackId(), QString("27602112"));
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() || !playback.errorMessage().isEmpty(), 30000);
        QVERIFY2(playback.errorMessage().isEmpty(), qPrintable(playback.errorMessage()));
        QTRY_VERIFY_WITH_TIMEOUT(playback.clockPosition() > 2000, 10000);
        QCOMPARE(sourceFailures.size(), 0);
        qInfo() << "Live share/detail command native playback" << quality << "->"
                << playback.resolvedQuality() << "position" << playback.clockPosition();
    }
    void sharedCopyrightSongAttemptsNormalPlayback_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("facts");
        QTest::addColumn<bool>("playable");
        QTest::newRow("header-play") << "play" << "free" << true;
        QTest::newRow("row-play") << "row" << "free" << true;
        QTest::newRow("menu-play-now") << "now" << "free" << true;
        for (const auto &facts : {"missing-payment", "missing-price", "null-price", "paid",
                                  "priced", "another-resource", "no-source"})
            QTest::newRow(facts) << "play" << facts << (QString(facts) != "no-source");
    }
    void sharedCopyrightSongAttemptsNormalPlayback()
    {
        QFETCH(QString, action);
        QFETCH(QString, facts);
        QFETCH(bool, playable);
        Fixture f;
        PlaybackServiceTestAccess::hold(f.playback);
        PlaybackTrack existing;
        existing.id = "existing";
        existing.hash = QString(32, 'a');
        existing.title = "Existing queue song";
        f.playback.playTracks({existing}, 0, "Existing queue", "queue:existing");
        const auto queueKey = f.playback.queueCatalog()->activeKey();
        // Normalized legacy-copyright facts from privilege_lite supply no
        // old_copyright_code for this track.
        const QString hash = "8C4E910D5DD7250DE34228945E8091CC";
        QJsonObject primary{{"hash", hash},     {"quality", "128"},     {"level", 2},
                            {"privilege", 5},   {"service_status", 0},  {"payment_type", 0},
                            {"price_units", 0}, {"duration_ms", 383085}};
        if (facts == "missing-payment")
            primary.remove("payment_type");
        if (facts == "missing-price")
            primary.remove("price_units");
        if (facts == "null-price")
            primary["price_units"] = QJsonValue::Null;
        if (facts == "paid")
            primary["payment_type"] = 3;
        if (facts == "priced")
            primary["price_units"] = 200;
        if (facts == "no-source")
            primary["privilege"] = 40;
        QJsonObject catalog{{"hash", facts == "another-resource" ? QString(32, 'b') : hash},
                            {"song_id", 410300671},
                            {"album_id", "57386687"},
                            {"display_name", "万能诊听器"},
                            {"artist_text", "洛天依、Z新豪"},
                            {"primary", primary},
                            {"variants", QJsonArray{primary}}};
        QVERIFY(f.open(ShareResource::Song, hash.toLower(),
                       {{"albumId", "57386687"}, {"albumAudioId", "410300671"}}));
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares), {catalog});
        auto *detail = f.details.songFor(f.router.current());
        QVERIFY(detail);
        // Mismatching per-file facts keep the copyright tag. Catalog playback
        // still proceeds to the resolver for the current audio identity.
        if (facts == "another-resource") {
            auto row = detail->songs()->trackProjection("410300671")->toDomain();
            row["hash"] = hash;
            detail->songs()->replaceSongs({row});
        }
        QCOMPARE(detail->songs()->count(), 1);
        QCOMPARE(detail->songs()->catalogPlayable("410300671"), playable);
        const auto track = detail->songs()->trackProjection("410300671");
        QVERIFY(track);
        QVERIFY(!track->catalogMetadata.contains("old_copyright_code"));
        QCOMPARE(track->catalogPrivilege, facts == "no-source" ? 40U : 5U);
        QCOMPARE(
            detail->songs()->index(0, 0).data(SongCatalogModel::PrivilegeTags).toList().isEmpty(),
            facts == "free");
        if (action == "now")
            detail->actions()->playNow("410300671");
        else if (action == "row")
            detail->actions()->playOrToggle("410300671");
        else
            detail->actions()->play();
        QCOMPARE(f.playback.queueCatalog()->activeKey(), queueKey);
        QCOMPARE(f.playback.queue()->rowCount(), playable ? 2 : 1);
        QCOMPARE(f.playback.trackId(), playable ? QString("410300671") : existing.id);
    }
    void acceptedResourcesReplaceOnlyTheirTransientResolver()
    {
        for (auto type : {ShareResource::Album, ShareResource::Artist, ShareResource::Playlist}) {
            Fixture f;
            QVERIFY(f.open(type, "12345"));
            QCOMPARE(f.router.current()->name(), QString("share-resolve"));
            QVERIFY(f.shares.loading());
            const auto id = ShareResolveServiceTestAccess::request(f.shares);
            QVERIFY(id);
            if (type == ShareResource::Playlist)
                ShareResolveServiceTestAccess::acceptList(
                    f.shares, id, {QJsonObject{{"global_id", "12345"}, {"title", "测试歌单"}}});
            else
                ShareResolveServiceTestAccess::accept(f.shares, id, {{"id", 12345}});
            QCOMPARE(f.router.current()->name(), shareResourceName(type) + "-detail");
            QCOMPARE(f.router.current()->resourceId(), QString("12345"));
            QCOMPARE(f.playback.queue()->rowCount(), 0);
            f.router.back();
            QCOMPARE(f.router.current()->name(), QString("home"));
        }
    }
    void songResolutionHandsAllNativeCatalogFactsToTheExistingDetailEntry()
    {
        Fixture f;
        const QString hash(32, 'a');
        QSignalSpy handoff(&f.shell, &ShellController::songDetailOpening);
        QVERIFY(f.open(ShareResource::Song, hash, {{"albumId", "42"}}));
        const auto id = ShareResolveServiceTestAccess::request(f.shares);
        const QJsonObject primary{{"hash", hash},
                                  {"cover_url", "https://image.example.invalid/cover.jpg"},
                                  {"duration_ms", 234000},
                                  {"privilege", 8},
                                  {"payment_type", QJsonValue::Null}};
        const QJsonArray variants{
            QJsonObject{{"quality", "flac"}, {"hash", QString(32, 'b')}, {"size_bytes", 98765432}}};
        const QJsonObject catalog{
            {"hash", hash},
            {"song_id", 32042818},
            {"album_id", "960399"},
            {"display_name", "晴天"},
            {"artist_text", "周杰伦"},
            {"album_title", "叶惠美"},
            {"language", "国语"},
            {"primary", primary},
            {"variants", variants},
            {"hash_offset", QJsonObject{{"start_ms", 1000}, {"end_ms", 31000}}}};
        ShareResolveServiceTestAccess::acceptList(f.shares, id, {catalog});
        QCOMPARE(handoff.size(), 1);
        const auto track = qvariant_cast<PlaybackTrack>(handoff[0][0]);
        QCOMPARE(track.hash, hash);
        QCOMPARE(track.songId, 32042818ULL);
        QCOMPARE(track.albumId, 960399ULL);
        QCOMPARE(track.catalogMetadata.value("resource_privileges").toObject(), catalog);
        QCOMPARE(track.toCatalog().value("privilege").toInt(), 8);
        QCOMPARE(track.toCatalog().value("duration_ms").toInteger(), 234000);
        QCOMPARE(f.router.current()->name(), QString("song-detail"));
        QCOMPARE(f.router.current()->resourceId(), QString("32042818"));
        QCOMPARE(f.router.current()->query().value("hash").toString(), hash);
        QVERIFY(!f.router.current()->query().contains("mainTab"));
        QCOMPARE(f.playback.queue()->rowCount(), 0);
        f.router.back();
        QCOMPARE(f.router.current()->name(), QString("home"));
    }
    void incomingRoomIsValidatedThenOnlyOpensAnInvitation()
    {
        Fixture f;
        QVERIFY(f.open(ShareResource::ListenTogether, "1565598054776708260", {{"roomType", "0"}}));
        const auto state = ShareResolveServiceTestAccess::roomState(f.shares);
        const auto detail = ShareResolveServiceTestAccess::roomDetail(f.shares);
        QVERIFY(state && detail && state != detail);
        ShareResolveServiceTestAccess::accept(f.shares, detail,
                                              {{"id", "1565598054776708260"}, {"name", "晚风"}});
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        ShareResolveServiceTestAccess::accept(f.shares, state, {{"active_code", 1}});
        QCOMPARE(f.router.current()->name(), QString("listen-together"));
        QCOMPARE(f.router.current()->query().value("roomId").toString(),
                 QString("1565598054776708260"));
        QCOMPARE(f.router.current()->query().value("roomType").toString(), QString("0"));
        QVERIFY(!f.playback.listenTogether()->joined());
        QCOMPARE(f.playback.queue()->rowCount(), 0);
    }
    void specialPlaylistResolvesToTheReturnedCollection()
    {
        Fixture f;
        const QMap<QString, QString> query{{"userid", "589524259"}, {"specialid", "8266680"}};
        QVERIFY(f.open(ShareResource::Playlist, "gcid_3zb7tta9zqz087", query));
        const auto stale = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(stale);
        QVERIFY(f.open(ShareResource::Playlist, "3zb7tta9zqz087", query));
        const auto request = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(request && request != stale);
        ShareResolveServiceTestAccess::acceptList(f.shares, stale,
                                                  {QJsonObject{{"global_id", "wrong"}}});
        QCOMPARE(f.router.current()->name(), "share-resolve");
        ShareResolveServiceTestAccess::acceptList(
            f.shares, request, {QJsonObject{{"global_id", "collection_3_589524259_26_0"}}});
        QCOMPARE(f.router.current()->name(), "playlist-detail");
        QCOMPARE(f.router.current()->resourceId(), "collection_3_589524259_26_0");
        QVERIFY(f.open(ShareResource::Playlist, "8266680", query));
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {QJsonObject{{"global_id", ""}, {"creator_global_id", "collection_creator"}}});
        QCOMPARE(f.router.current()->resourceId(), "collection_creator");
        QVERIFY(f.open(ShareResource::Playlist, "gcid_short", query));
        ShareResolveServiceTestAccess::acceptList(f.shares,
                                                  ShareResolveServiceTestAccess::request(f.shares),
                                                  {QJsonObject{{"public_id", 8266680}}});
        QCOMPARE(f.router.current()->name(), "share-resolve");
        QVERIFY(!f.shares.loading());
        QVERIFY(
            f.open(ShareResource::Playlist, "gcid_other", {{"userid", "-1"}, {"specialid", "42"}}));
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), 0);
        QVERIFY(f.open(ShareResource::Playlist, "collection_existing", query));
        ShareResolveServiceTestAccess::acceptList(f.shares,
                                                  ShareResolveServiceTestAccess::request(f.shares),
                                                  {QJsonObject{{"global_id", "different"}}});
        QCOMPARE(f.router.current()->resourceId(), "collection_existing");
    }
    void liveSpecialPlaylistShare()
    {
        if (!qEnvironmentVariableIsSet("ECHO_LIVE_SPECIAL_PLAYLIST"))
            QSKIP("Opt-in public read with an anonymous device");
        Fixture f(true, true);
        NetworkPreferences network(f.settings, f.api);
        const auto previous = QNetworkProxy::applicationProxy();
        const auto restore = qScopeGuard([&] { QNetworkProxy::setApplicationProxy(previous); });
        network.installApplicationTransport();
        SharingExtensions::Provider provider;
        provider.key = "generic:shareResolver:playlist";
        provider.revision = "1";
        provider.resolver = true;
        provider.valid = [] { return true; };
        provider.invoke = [](const QVariantMap &, QObject *, SharingExtensions::Reply reply) {
            reply({shareTargetValue({ShareResource::Playlist,
                                     "3zb7tta9zqz087",
                                     {{"userid", "589524259"}, {"specialid", "8266680"}}}),
                   {}});
        };
        QVERIFY(f.commands.extensions()->add(provider));
        QSignalSpy succeeded(&f.api, &ApiClient::succeeded);
        QSignalSpy failed(&f.api, &ApiClient::failed);
        QVERIFY(f.shares.openText("https://m.kugou.com/songlist/gcid_3zb7tta9zqz087/"
                                  "?src_cid=3zb7tta9zqz087&uid=589524259&chl=message&iszlist=1"));
        QTRY_VERIFY_WITH_TIMEOUT(!succeeded.isEmpty() || !failed.isEmpty(), 25000);
        QVERIFY2(failed.isEmpty(), qPrintable(f.shares.explanation()));
        QCOMPARE(f.router.current()->name(), "playlist-detail");
        const auto global = f.router.current()->resourceId();
        QCOMPARE(global, "collection_3_589524259_26_0");
        succeeded.clear();
        QVERIFY(f.api.playlistDetails({{global}}));
        QTRY_VERIFY_WITH_TIMEOUT(!succeeded.isEmpty(), 25000);
        const auto detail = QJsonDocument::fromJson(succeeded.takeFirst().at(1).toByteArray())
                                .array()
                                .at(0)
                                .toObject();
        QCOMPARE(detail.value("public_id").toInteger(), 8266680);
        const auto total = detail.value("song_count").toInt();
        QVERIFY(total > 0);
        int received = 0;
        for (int page = 1; received < total && page <= 100; ++page) {
            QVERIFY(f.api.publicPlaylistTracks({global}, page, 200));
            QTRY_VERIFY_WITH_TIMEOUT(!succeeded.isEmpty(), 25000);
            const auto rows = QJsonDocument::fromJson(succeeded.takeFirst().at(1).toByteArray())
                                  .object()
                                  .value("items")
                                  .toArray();
            QVERIFY(!rows.isEmpty());
            received += rows.size();
        }
        QCOMPARE(received, total);
        qInfo() << "Resolved public playlist" << global << received;
    }
    void missingResourcesUseTheShareLandingPage_data()
    {
        QTest::addColumn<int>("type");
        QTest::newRow("song") << int(ShareResource::Song);
        QTest::newRow("playlist") << int(ShareResource::Playlist);
        QTest::newRow("album") << int(ShareResource::Album);
        QTest::newRow("artist") << int(ShareResource::Artist);
    }
    void missingResourcesUseTheShareLandingPage()
    {
        QFETCH(int, type);
        const auto resource = ShareResource(type);
        Fixture f;
        QSignalSpy handoff(&f.shell, &ShellController::songDetailOpening);
        if (resource == ShareResource::Song) {
            QVERIFY(f.shares.openText(
                "https://hoowhoami.github.io/EchoMusicNext/share/?target="
                "echomusic%3A%2F%2Fsong%2F7898F6BEEB0C7FF6EA33B9F96C0977D3%3FalbumId%3D528463"));
            // Normalized facts from the captured resource-level rejection.
            ShareResolveServiceTestAccess::acceptList(
                f.shares, ShareResolveServiceTestAccess::request(f.shares),
                {QJsonObject{{"hash", "7898F6BEEB0C7FF6EA33B9F96C0977D3"},
                             {"album_id", "528463"},
                             {"song_id", 0},
                             {"display_name", ""},
                             {"resource_error", 6},
                             {"resource_message", "Allow: the audio is not found."}}});
            ShareResolveServiceTestAccess::acceptList(
                f.shares, ShareResolveServiceTestAccess::request(f.shares), {});
            ShareResolveServiceTestAccess::accept(
                f.shares, ShareResolveServiceTestAccess::request(f.shares),
                {{"page", QJsonObject{{"items", QJsonArray{}}, {"total", 0}}}});
        } else {
            QVERIFY(f.open(resource, "999999999"));
            const auto request = ShareResolveServiceTestAccess::request(f.shares);
            if (resource == ShareResource::Playlist)
                ShareResolveServiceTestAccess::acceptList(f.shares, request, {});
            else
                ShareResolveServiceTestAccess::absent(f.shares, request);
        }
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        QCOMPARE(f.shares.explanation(),
                 QString("分享的%1可能已被删除、权限不可见，或当前数据源没有返回。")
                     .arg(f.shares.resourceLabel()));
        QVERIFY(!f.shares.loading());
        QCOMPARE(handoff.size(), 0);
        QCOMPARE(f.playback.queue()->rowCount(), 0);
        ThemeStore theme(f.settings);
        theme.setMotionEnabled(false);
        const auto captureTheme = qEnvironmentVariable("ECHO_SHARE_CAPTURE_THEME");
        if (!captureTheme.isEmpty())
            theme.setMode(captureTheme == "dark" ? ThemeStore::Dark : ThemeStore::Light);
        ShellSettings settings(f.settings);
        QQmlEngine engine;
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
 property real captureScale: 1
 visible: true; width: 1000; height: 760; color: Theme.main
 RouteHost {
  width: window.width / window.captureScale; height: window.height / window.captureScale
  scale: window.captureScale; transformOrigin: Item.TopLeft
  router: window.router; settings: window.settings
 }
})",
                          QUrl("qrc:/share-failure-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&f.router)},
             {"settings", QVariant::fromValue(&settings)},
             {"captureScale", qEnvironmentVariable("ECHO_SHARE_CAPTURE_SCALE", "1").toDouble()}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QObject *retry = nullptr;
        QTRY_VERIFY((retry = visualItem(window->contentItem(), "shareRetry")));
        QVERIFY(retry->property("visible").toBool());
        QVERIFY(visualItem(window->contentItem(), "shareHome")->isVisible());
        QVERIFY(visualItem(window->contentItem(), "shareBack")->isVisible());
        const auto captures = qEnvironmentVariable("ECHO_SHARE_FAILURE_CAPTURES");
        if (!captures.isEmpty()) {
            QTRY_VERIFY(visibleIconsReady(window->contentItem()));
            QVERIFY(QDir().mkpath(captures));
            QVERIFY(window->grabWindow().save(captures + "/" + shareResourceName(resource) +
                                              "-missing.png"));
        }
        QVERIFY(f.open(ShareResource::Album, "42"));
        ShareResolveServiceTestAccess::reject(f.shares,
                                              ShareResolveServiceTestAccess::request(f.shares),
                                              {{"message", "网络读取失败"}});
        QTRY_VERIFY((retry = visualItem(window->contentItem(), "shareRetry")) &&
                    retry->property("visible").toBool());
        QCOMPARE(warnings.size(), 0);
        root.reset();
    }
    void hashOnlySongDoesNotRequireOptionalCatalogFacts()
    {
        Fixture f;
        const QString hash(32, 'a');
        QVERIFY(f.open(ShareResource::Song, hash));
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {QJsonObject{{"hash", hash}, {"song_id", QJsonValue::Null}, {"display_name", ""}}});
        ShareResolveServiceTestAccess::reject(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {{"kind", "network"}, {"message", "optional lyric lookup failed"}});
        QCOMPARE(f.router.current()->name(), QString("song-detail"));
        QCOMPARE(f.router.current()->resourceId(), hash);
        auto *detail = f.details.songFor(f.router.current());
        QVERIFY(detail);
        QCOMPARE(detail->songs()->count(), 1);
        QVERIFY(detail->songs()->trackProjection(hash));
        QVERIFY(detail->errorMessage().isEmpty());
        QCOMPARE(f.playback.queue()->rowCount(), 0);
    }
    void removedShareRecoversIdentityAcrossAlbumPages_data()
    {
        QTest::addColumn<QString>("knownTitle");
        QTest::newRow("missing-title-and-id") << QString();
        QTest::newRow("known-title-missing-id") << QStringLiteral("平淡日子里的刺");
        QTest::newRow("singer-prefixed-title-missing-id")
            << QStringLiteral("宋冬野 - 平淡日子里的刺");
    }
    void removedShareRecoversIdentityAcrossAlbumPages()
    {
        QFETCH(QString, knownTitle);
        Fixture f;
        const QString hash(32, 'a');
        QSignalSpy handoff(&f.shell, &ShellController::songDetailOpening);
        QVERIFY(f.open(ShareResource::Song, hash, {{"albumId", "528463"}}));
        const QJsonObject missing{{"hash", hash},         {"song_id", 0},
                                  {"album_id", "528463"}, {"display_name", knownTitle},
                                  {"resource_error", 6},  {"variants", QJsonArray{}}};
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares), {missing});
        QVERIFY(handoff.isEmpty());
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {QJsonObject{{"title", "平淡日子里的刺"},
                         {"artist", "宋冬野"},
                         {"duration_ms", 226000},
                         {"access_key", "ephemeral"}},
             QJsonObject{
                 {"title", "平淡日子里的刺"}, {"artist", "宋冬野"}, {"duration_ms", 226768}}});
        QJsonArray first;
        for (int index = 0; index < 30; ++index)
            first.append(QJsonObject{
                {"song", QJsonObject{{"id", QString::number(index + 1)}, {"title", "其他曲目"}}}});
        ShareResolveServiceTestAccess::accept(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {{"page", QJsonObject{{"items", first}, {"total", 61}}}});
        QVERIFY(handoff.isEmpty());
        QJsonArray second;
        for (int index = 30; index < 60; ++index)
            second.append(QJsonObject{
                {"song", QJsonObject{{"id", QString::number(index + 1)}, {"title", "其他曲目"}}}});
        ShareResolveServiceTestAccess::accept(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {{"page", QJsonObject{{"items", second}, {"total", 61}}}});
        QVERIFY(handoff.isEmpty());
        const QJsonObject song{
            {"id", "27602112"},
            {"hash", QString(32, 'b')},
            {"album_id", "528463"},
            {"title", "平淡日子里的刺"},
            {"duration_ms", 228257},
            {"artists", QJsonArray{QJsonObject{{"id", 158783}, {"name", "宋冬野"}}}}};
        ShareResolveServiceTestAccess::accept(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {{"page",
              QJsonObject{{"items", QJsonArray{QJsonObject{{"song", song}}}}, {"total", 61}}}});
        QCOMPARE(handoff.size(), 1);
        const auto track = qvariant_cast<PlaybackTrack>(handoff[0][0]);
        QCOMPARE(track.hash, hash); // Original share/audio identity remains the locator input.
        QCOMPARE(track.songId, 27602112ULL);
        QCOMPARE(track.title, knownTitle.isEmpty() ? QStringLiteral("平淡日子里的刺") : knownTitle);
        QCOMPARE(track.artist, QStringLiteral("宋冬野"));
        QCOMPARE(track.durationMs, 228257ULL);
        QCOMPARE(track.toCatalog().value("duration_ms").toInteger(), 228257);
        QCOMPARE(track.catalogMetadata.value("resource_privileges").toObject(), missing);
        QVERIFY(!track.catalogMetadata.contains("access_key"));
        QCOMPARE(f.router.current()->name(), QString("song-detail"));
        QCOMPARE(f.playback.queue()->rowCount(), 0);
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), 0);
    }
    void recoveryRequiresUnambiguousIdentity_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<bool>("matched");
        for (const auto *scenario :
             {"missing-duration", "missing-artist", "wrong-artist", "wrong-version", "far-duration",
              "ambiguous", "ambiguous-exact", "partial-pages"})
            QTest::newRow(scenario) << QString(scenario) << false;
        for (const auto *scenario : {"matching", "exact-hash", "variant-hash", "duplicate-same-id"})
            QTest::newRow(scenario) << QString(scenario) << true;
    }
    void recoveryRequiresUnambiguousIdentity()
    {
        QFETCH(QString, scenario);
        QFETCH(bool, matched);
        ShareSongRecovery recovery;
        recovery.track.hash = QString(32, 'a');
        recovery.track.albumId = 42;
        recovery.readCandidates(
            {QJsonObject{{"title", "Song (Live)"}, {"artist", "Singer"}, {"duration_ms", 200000}}});
        QJsonObject song{{"id", "123"},
                         {"album_id", "42"},
                         {"hash", QString(32, 'b')},
                         {"title", "Song (Live)"},
                         {"duration_ms", 201000},
                         {"artists", QJsonArray{QJsonObject{{"name", "Singer"}}}}};
        if (scenario == "missing-duration")
            song.remove("duration_ms");
        if (scenario == "missing-artist")
            song.remove("artists");
        if (scenario == "wrong-artist")
            song["artists"] = QJsonArray{QJsonObject{{"name", "Other"}}};
        if (scenario == "wrong-version")
            song["title"] = "Song";
        if (scenario == "far-duration")
            song["duration_ms"] = 204000;
        QJsonObject row{{"song", song}};
        if (scenario.contains("exact")) {
            song["hash"] = recovery.track.hash.toUpper();
            song["title"] = "Different label";
            row["song"] = song;
        }
        if (scenario == "variant-hash")
            row["metadata"] =
                QJsonObject{{"resources", QJsonArray{QJsonObject{{"hash", recovery.track.hash}}}}};
        QJsonArray rows{row};
        if (scenario == "ambiguous" || scenario == "ambiguous-exact") {
            song["id"] = "124";
            rows.append(QJsonObject{{"song", song}});
        }
        if (scenario == "duplicate-same-id")
            rows.append(row);
        recovery.page = 1;
        const auto result = recovery.readPage(
            {{"page", QJsonObject{{"items", rows},
                                  {"total", scenario == "partial-pages" ? 100 : rows.size()}}}});
        if (scenario == "partial-pages") {
            QCOMPARE(result, ShareSongRecovery::PageResult::More);
            QCOMPARE(recovery.readPage({{"page", QJsonObject{{"items", rows}, {"total", 100}}}}),
                     ShareSongRecovery::PageResult::Incomplete);
        } else {
            QCOMPARE(result, ShareSongRecovery::PageResult::Complete);
            recovery.applyMatch();
        }
        QCOMPARE(recovery.track.songId, matched ? 123ULL : 0ULL);
        QCOMPARE(recovery.track.hash, QString(32, 'a'));
    }
    void recoveryCallbacksRetireWithTheirShare_data()
    {
        QTest::addColumn<bool>("albumStage");
        QTest::addColumn<QString>("action");
        for (bool album : {false, true})
            for (const auto &action :
                 {QString("leave"), QString("replace"), QString("account"), QString("shutdown")})
                QTest::newRow(qPrintable(action + (album ? "-album" : "-lyrics")))
                    << album << action;
    }
    void recoveryCallbacksRetireWithTheirShare()
    {
        QFETCH(bool, albumStage);
        QFETCH(QString, action);
        Fixture f;
        QSignalSpy handoff(&f.shell, &ShellController::songDetailOpening);
        QVERIFY(f.open(ShareResource::Song, QString(32, 'a'), {{"albumId", "42"}}));
        ShareResolveServiceTestAccess::acceptList(
            f.shares, ShareResolveServiceTestAccess::request(f.shares),
            {QJsonObject{{"hash", QString(32, 'a')}, {"resource_error", 6}}});
        if (albumStage)
            ShareResolveServiceTestAccess::acceptList(
                f.shares, ShareResolveServiceTestAccess::request(f.shares), {});
        const auto old = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(old);
        if (action == "leave")
            f.router.navigate("home");
        if (action == "replace")
            QVERIFY(f.open(ShareResource::Album, "960399"));
        if (action == "account")
            QVERIFY(f.api.setAccount(900002, "other-fixture"));
        if (action == "shutdown")
            f.shares.shutdown();
        ShareResolveServiceTestAccess::acceptList(f.shares, old, {QJsonObject{{"title", "stale"}}});
        QVERIFY(handoff.isEmpty());
        const auto expected = action == "account" || action == "replace" ? 1 : 0;
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), expected);
        QCOMPARE(f.playback.queue()->rowCount(), 0);
    }
    void closedRoomsCancelTheirOtherResponseAndDoNotOpenThePage()
    {
        Fixture f;
        QVERIFY(f.open(ShareResource::ListenTogether, "12345"));
        const auto state = ShareResolveServiceTestAccess::roomState(f.shares);
        const auto detail = ShareResolveServiceTestAccess::roomDetail(f.shares);
        ShareResolveServiceTestAccess::accept(f.shares, state, {{"active_code", 0}});
        QVERIFY(!f.shares.loading());
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), 0);
        ShareResolveServiceTestAccess::accept(f.shares, detail, {{"name", "旧响应"}});
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        QVERIFY(f.shares.explanation().contains(QStringLiteral("可能已被删除")));
        QVERIFY(f.open(ShareResource::ListenTogether, "12345", {{"roomType", "1"}}));
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), 0);
        QVERIFY(f.shares.explanation().contains(QStringLiteral("格式")));
    }
    void oldUrlAccountAndOffPageCallbacksCannotNavigate()
    {
        Fixture f;
        QVERIFY(f.open(ShareResource::Album, "111"));
        const auto old = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(f.open(ShareResource::Artist, "222"));
        const auto current = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(current != old);
        ShareResolveServiceTestAccess::accept(f.shares, old, {{"id", 111}});
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        ShareResolveServiceTestAccess::accept(f.shares, current, {{"id", 222}});
        QCOMPARE(f.router.current()->resourceId(), QString("222"));
        QVERIFY(f.open(ShareResource::Album, "333"));
        const auto beforeAccount = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(f.api.setAccount(900002, "another-offline-fixture"));
        const auto afterAccount = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(afterAccount && afterAccount != beforeAccount);
        ShareResolveServiceTestAccess::accept(f.shares, beforeAccount, {{"id", 333}});
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        f.router.navigate("home");
        ShareResolveServiceTestAccess::accept(f.shares, afterAccount, {{"id", 333}});
        QCOMPARE(f.router.current()->name(), QString("home"));
    }
    void errorsRetryTheActualRequestAndKeepTheFailurePage()
    {
        Fixture f;
        QVERIFY(f.open(ShareResource::Album, "12345"));
        const auto first = ShareResolveServiceTestAccess::request(f.shares);
        ShareResolveServiceTestAccess::reject(f.shares, first,
                                              {{"code", 500}, {"message", "fixture failure"}});
        QVERIFY(!f.shares.loading());
        QCOMPARE(f.shares.explanation(), QStringLiteral("fixture failure（错误码 500）"));
        f.shares.retry();
        const auto second = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(second && second != first);
        ShareResolveServiceTestAccess::absent(f.shares, second);
        QVERIFY(!f.shares.loading());
        QVERIFY(f.shares.explanation().contains(QStringLiteral("可能已被删除")));
        QCOMPARE(f.router.current()->name(), QString("share-resolve"));
        f.shares.retry();
        const auto third = ShareResolveServiceTestAccess::request(f.shares);
        QVERIFY(third && third != second);
        QVERIFY(f.shares.loading());
        ShareResolveServiceTestAccess::accept(f.shares, third, {{"id", 12345}});
        QCOMPARE(f.router.current()->name(), QString("album-detail"));
        f.shares.goBack();
        QCOMPARE(f.router.current()->name(), QString("home"));
    }
    void optionalFactsRemainUnknownRatherThanBecomingAResponseShapeGate()
    {
        for (const auto resource :
             {ShareResource::Artist, ShareResource::Album, ShareResource::Playlist}) {
            Fixture f;
            QVERIFY(f.open(resource, "12345"));
            const auto request = ShareResolveServiceTestAccess::request(f.shares);
            const QJsonObject partial{{"id", QJsonValue::Null}, {"name", ""}};
            if (resource == ShareResource::Playlist)
                ShareResolveServiceTestAccess::acceptList(f.shares, request, {partial});
            else
                ShareResolveServiceTestAccess::accept(f.shares, request, partial);
            QCOMPARE(f.router.current()->name(), shareResourceName(resource) + "-detail");
            QCOMPARE(f.router.current()->resourceId(), QString("12345"));
        }
    }
    void pluginSourceAcceptanceRemainsWithItsExistingOwner()
    {
        Fixture f;
        bool delegated = false;
        f.shares.setPluginOpener([&](const ShareTarget &target) {
            delegated = target.type == ShareResource::Plugin && target.id == "echo.spectrum" &&
                        target.query.value("source") == "https://example.org/index.json";
            f.router.navigate("home");
            return true;
        });
        QVERIFY(f.open(ShareResource::Plugin, "echo.spectrum",
                       {{"source", "https://example.org/index.json"},
                        {"path", "spectrum"},
                        {"version", "1.0.0"}}));
        QTRY_VERIFY(delegated);
        QTRY_COMPARE(f.router.current()->name(), QString("home"));
        QCOMPARE(ShareResolveServiceTestAccess::pending(f.shares), 0);
    }
    void playlistShareIdentityFollowsTheSourcePublicPriority()
    {
        QVariantMap facts{{"global_id", "public-number"},
                          {"creator_global_id", "collection_source"},
                          {"creator_id", 900001},
                          {"creator_list_id", 12},
                          {"public_id", 12345}};
        QCOMPARE(playlistShareId(facts, "fallback"), QString("collection_source"));
        facts["global_id"] = "collection_public";
        QCOMPARE(playlistShareId(facts, "fallback"), QString("collection_public"));
        facts["global_id"] = "public-number";
        facts["creator_global_id"] = "";
        QCOMPARE(playlistShareId(facts), QString("collection_3_900001_12_0"));
        facts.remove("creator_id");
        QCOMPARE(playlistShareId(facts), QString("public-number"));
        facts.remove("global_id");
        QCOMPARE(playlistShareId(facts), QString("12345"));
        facts.remove("public_id");
        QCOMPARE(playlistShareId(facts, "fallback"), QString("fallback"));
    }
};
QTEST_MAIN(ShareResolveTest)
#include "ShareResolveTest.moc"
