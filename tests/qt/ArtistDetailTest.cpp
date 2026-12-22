#include "ArtistDetailService.h"
#include "NativeWindow.h"
#include "NetworkPreferences.h"
#include "PlaybackService.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include <QAbstractItemModelTester>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include "SettingsStore.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class ArtistDetailContextTestAccess
{
public:
    static void seedWords(ArtistSection &section)
    {
        int frequency = 100;
        for (const auto *word :
             {"回忆", "微笑", "离开", "雨", "世界", "爱情", "笑", "时间", "过去", "故事"})
            section.m_words.append(QVariantMap{{"word", word}, {"frequency", frequency--}});
        section.m_word = 0;
        section.m_facts.insert("total", 30);
        emit section.wordsChanged();
        emit section.changed();
    }
    static void seedProgress(ArtistSection &section, const QVariant &percent)
    {
        section.m_facts = {{"percent", percent}, {"plays", 42}, {"total", 100}, {"follow_days", 5}};
        emit section.changed();
    }
    static void seedProfile(ArtistSection &section)
    {
        const QVariantMap partner{{"id", 95819}, {"name", "李伟菘"}, {"songs", 20}};
        const QVariantMap disabled{{"name", "匿名"}};
        const QVariantMap author{{"summary", "歌手。"},
                                 {"constellation", "狮子座"},
                                 {"collaborators", QVariantList{partner, disabled}}};
        section.m_facts = {{"author", author},
                           {"info", QVariantMap{{"monthly", 13854791}, {"yearly", 252213310}}}};
        emit section.changed();
    }
    static quint64 pendingId(const ArtistSection &section)
    {
        return section.m_pending.size() == 1 ? section.m_pending.constBegin().key() : 0;
    }
    static void respond(ArtistSection &section, quint64 id, const QJsonObject &value)
    {
        section.finish(id, QJsonDocument(value).toJson(), false);
    }
    static void pending(ArtistDetailContext &c, quint64 id, quint32 page)
    {
        c.m_requests.insert(id, {page, c.m_api.sessionRevision(), c.m_generation});
    }
    static void finishPending(ArtistDetailContext &c, quint64 id)
    {
        c.m_requests.remove(id);
        emit c.changed();
    }
    static void accept(ArtistDetailContext &c, quint64 id, const QJsonObject &value)
    {
        c.accept(id, QJsonDocument(value).toJson());
    }
    static void seed(ArtistDetailContext &c, const QString &name,
                     const QString &description = QStringLiteral("歌手介绍 Description"))
    {
        c.m_detail = {{"id", 3520},
                      {"name", name},
                      {"avatar_url", ""},
                      {"description", description},
                      {"birthday", "1979-01-18"},
                      {"fans", 25801816},
                      {"album_count", 49},
                      {"mv_count", 2826},
                      {"published", true}};
        c.m_actions.setQueueContext(name, "queue:artist:" + c.m_route.resourceId());
        emit c.changed();
    }
    static void setSize(ArtistDetailContext &c, quint32 size)
    {
        c.m_pageSize = size;
    }
    static void setDescription(ArtistDetailContext &c, const QString &description)
    {
        c.m_detail["description"] = description;
        emit c.changed();
    }
    static void setAvatar(ArtistDetailContext &c, const QString &url)
    {
        c.m_detail["avatar_url"] = url;
        emit c.changed();
    }
    static void albumPending(ArtistDetailContext &c, quint64 id, quint32 page)
    {
        if (!c.m_albumPublication.active())
            c.m_albumToken =
                c.m_albumPublication
                    .begin(c.m_api.sessionRevision(), c.m_route.resourceId() + ":" + c.m_albumSort,
                           c.m_albums.totalCount() > 0)
                    .token;
        c.m_albumRequests.insert(id, {page, c.m_api.sessionRevision(), c.m_albumGeneration});
    }
    static void acceptAlbum(ArtistDetailContext &c, quint64 id, const QJsonObject &value)
    {
        c.accept(id, QJsonDocument(value).toJson());
    }
    static void setAlbumSize(ArtistDetailContext &c, quint32 size)
    {
        c.m_albumPageSize = size;
    }
    static void fail(ArtistDetailContext &c, quint64 id)
    {
        c.fail(id, QByteArrayLiteral("{\"message\":\"sample artist failure\"}"));
    }
};
} // namespace EchoMusic
namespace
{
QJsonObject artistSong(int id)
{
    return {{"id", QString::number(id)},
            {"hash", QString("%1").arg(id, 32, 16, QChar('0'))},
            {"title", "中文 Song " + QString::number(id)},
            {"artists", QJsonArray{QJsonObject{{"id", 3520}, {"name", "周杰伦"}}}},
            {"album_id", "960399"},
            {"album_title", "专辑 Album"},
            {"duration_ms", 180000},
            {"cover_url", "https://example.test/cover.jpg"},
            {"privilege", 10}};
}
QJsonObject domainPage(int number, std::initializer_list<int> ids)
{
    QJsonArray items;
    for (int id : ids)
        items.append(artistSong(id));
    return {{"page", number}, {"page_size", 2}, {"total", 7}, {"items", items}};
}
QJsonObject albumItem(qint64 id, const QString &title, const QString &artist, const QString &cover,
                      const QString &published)
{
    QJsonArray artists;
    if (!artist.isEmpty())
        artists.append(QJsonObject{{"id", 3520}, {"name", artist}});
    return {{"id", id},
            {"title", title},
            {"artists", artists},
            {"cover_url", cover},
            {"published_at", published}};
}
QJsonObject albumPage(int page, int total, const QJsonArray &items, int size = 2)
{
    return {{"page", page}, {"page_size", size}, {"total", total}, {"items", items}};
}
QQuickItem *artistVisual(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *found = artistVisual(child, name))
            return found;
    return nullptr;
}
int artistVisualCount(QQuickItem *item, const QString &name)
{
    int count = item->objectName() == name;
    for (auto *child : item->childItems())
        count += artistVisualCount(child, name);
    return count;
}
QObject *artistObject(QObject *object, const QString &name)
{
    if (object->objectName() == name)
        return object;
    for (auto *child : object->children())
        if (auto *found = artistObject(child, name))
            return found;
    return nullptr;
}
} // namespace
class ArtistDetailTest : public QObject
{
    Q_OBJECT
private slots:
    void memoryAndWordsStayScopedToAccountAndSelection()
    {
        using Access = ArtistDetailContextTestAccess;
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        const auto interceptor =
            api.addInterceptor(100, [](const QJsonObject &, ApiInterceptNext, ApiInterceptDone) {
                return std::function<void()>([] {});
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, true);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        auto &memory = *context->memorySection();
        auto &words = *context->wordSection();
        QVERIFY(!memory.signedIn() && !memory.loading() && !words.loading());
        QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        QVERIFY(!Access::pendingId(memory));
        memory.setDialogVisible(true);
        QTRY_VERIFY(Access::pendingId(memory));
        QJsonArray first;
        for (int i = 1; i <= 50; ++i) {
            auto song = artistSong(i);
            song.remove("duration_ms");
            if (i < 3)
                song["metadata"] = QJsonObject{{"artist_listened", i == 2}};
            first.append(song);
        }
        Access::respond(memory, Access::pendingId(memory),
                        {{"items", first}, {"stats", QJsonObject{{"plays", 27}}}});
        QVERIFY(!Access::pendingId(memory));
        auto *model = memory.songs();
        QCOMPARE(model->count(), 50);
        QCOMPARE(memory.facts()["plays"].toInt(), 27);
        QVERIFY(memory.hasMore());
        QVERIFY(model->data(model->index(3), SongCatalogModel::DurationText).toString().isEmpty());
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(model->data(model->index(i), SongCatalogModel::ArtistListened).toBool(),
                     i == 1);
            QVERIFY(
                model->data(model->index(i), SongCatalogModel::DurationText).toString().isEmpty());
        }
        memory.more();
        QVERIFY(Access::pendingId(memory));
        Access::respond(memory, Access::pendingId(memory), {{"items", QJsonArray{artistSong(51)}}});
        QCOMPARE(model->count(), 51);
        QVERIFY(!memory.hasMore());
        memory.setDialogVisible(false);
        router.replaceQuery({{"tab", "words"}});
        QVERIFY(Access::pendingId(words));
        Access::respond(
            words, Access::pendingId(words),
            {{"words", QJsonArray{QJsonObject{{"word", "风"}}, QJsonObject{{"word", "雨"}}}}});
        QCOMPARE(words.wordIndex(), 0);
        const auto stale = Access::pendingId(words);
        QVERIFY(stale);
        words.selectWord(1);
        QVERIFY(Access::pendingId(words) && stale != Access::pendingId(words));
        Access::respond(words, stale, domainPage(1, {70}));
        QCOMPARE(words.songs()->count(), 0);
        Access::respond(words, Access::pendingId(words), domainPage(1, {71, 72}));
        QCOMPARE(words.songs()->count(), 2);
        memory.setDialogVisible(true);
        QVERIFY(!memory.loading());
        QCOMPARE(model->count(), 51);
        QVERIFY(api.setAccount(0, {}));
        QVERIFY(memory.facts().isEmpty() && !memory.signedIn());
        QCOMPARE(model->count(), 0);
        QCOMPARE(words.songs()->count(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.removeInterceptor(interceptor);
        api.shutdown();
    }
    void sortPreferencesAreSharedAcrossArtistsAndCachedRoutes()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ShellSettings shell(prefs);
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *first = service.contextFor(router.current());
        QCOMPARE(first->sort(), QString("new"));
        QCOMPARE(first->albumSort(), QString("new"));
        ArtistDetailContextTestAccess::seed(*first, "First");
        ArtistDetailContextTestAccess::pending(*first, 1001, 1);
        ArtistDetailContextTestAccess::accept(*first, 1001, domainPage(1, {1}));
        first->setSort("hot");
        ArtistDetailContextTestAccess::pending(*first, 1002, 1);
        ArtistDetailContextTestAccess::accept(*first, 1002, domainPage(1, {2}));
        QCOMPARE(first->songs()->count(), 1);
        first->ensureAlbums();
        ArtistDetailContextTestAccess::albumPending(*first, 1200, 1);
        ArtistDetailContextTestAccess::acceptAlbum(
            *first, 1200, albumPage(1, 1, {albumItem(960399, "Album", "First", "", "2026")}));
        QCOMPARE(first->albums()->count(), 1);
        QVERIFY(router.navigate("artist-detail", {}, "6743"));
        auto *second = service.contextFor(router.current());
        QVERIFY(second != first);
        QCOMPARE(second->sort(), QString("hot"));
        QCOMPARE(second->albumSort(), QString("new"));
        second->setSort("new");
        second->setAlbumSort("hot");
        router.back();
        QCOMPARE(service.contextFor(router.current()), first);
        QCOMPARE(first->sort(), QString("new"));
        QCOMPARE(first->albumSort(), QString("hot"));
        QCOMPARE(first->songs()->count(), 0); // The old order cannot survive the label change.
        QCOMPARE(first->albums()->count(), 0);
        QVERIFY(!first->albumsLoaded());
        first->setSort("invalid");
        first->setAlbumSort("invalid");
        QCOMPARE(shell.artistSongSort(), QString("new"));
        QCOMPARE(shell.artistAlbumSort(), QString("hot"));
        QCOMPARE(prefs.value("artists/songSort").toString(), QString("new"));
        QCOMPARE(prefs.value("artists/albumSort").toString(), QString("hot"));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void preferencesSurviveProcessRestart()
    {
        QTemporaryDir dir;
        for (const auto &stage :
             {"read-new-new", "write-hot-new", "read-hot-new", "write-new-hot", "read-new-hot",
              "write-hot-hot", "read-hot-hot", "write-new-new", "read-new-new"}) {
            QProcess child;
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("ECHO_ARTIST_PREFS_PROBE", dir.filePath("prefs.ini"));
            environment.insert("ECHO_ARTIST_PREFS_STAGE", stage);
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
        const auto path = qEnvironmentVariable("ECHO_ARTIST_PREFS_PROBE");
        if (path.isEmpty())
            QSKIP("Invoked only by the isolated process-restart test");
        const auto stage = qEnvironmentVariable("ECHO_ARTIST_PREFS_STAGE").split('-');
        QCOMPARE(stage.size(), 3);
        EchoMusic::SettingsStore prefs(path);
        ShellSettings shell(prefs);
        ApiClient api(DeviceIdentity::temporary());
        QTemporaryDir dir;
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        if (stage[0] == "write") {
            context->setSort(stage[1]);
            context->setAlbumSort(stage[2]);
        }
        QCOMPARE(context->sort(), stage[1]);
        QCOMPARE(context->albumSort(), stage[2]);
        QCOMPARE(shell.artistSongSort(), stage[1]);
        QCOMPARE(shell.artistAlbumSort(), stage[2]);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
        // Normal EchoMusic::SettingsStore destruction flushes the write. The next assertion
        // runs in another process, with no shared EchoMusic::SettingsStore in-memory cache.
    }
    void nullDetailKeepsItsMissingResourceMeaning()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "999999999"));
        auto *context = service.contextFor(router.current());
        ArtistDetailContextTestAccess::pending(*context, 8101, 0);
        ArtistDetailContextTestAccess::pending(*context, 8102, 1);
        ArtistDetailContextTestAccess::albumPending(*context, 8103, 1);
        emit api.succeeded(8101, "null");
        QCOMPARE(context->errorMessage(), QString("未找到此歌手"));
        QVERIFY(!context->detailLoading() && !context->songsLoading() && !context->albumsLoading());
        ArtistDetailContextTestAccess::accept(*context, 8102, {});
        ArtistDetailContextTestAccess::acceptAlbum(*context, 8103, {});
        QCOMPARE(context->songs()->count(), 0);
        QCOMPARE(context->albums()->count(), 0);
        service.shutdown();
        router.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    void pagedSongsAndProviderSort()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        QVERIFY(context);
        QAbstractItemModelTester check(context->songs(),
                                       QAbstractItemModelTester::FailureReportingMode::QtTest);
        ArtistDetailContextTestAccess::seed(*context, "周杰伦");
        ArtistDetailContextTestAccess::setSize(*context, 2);
        ArtistDetailContextTestAccess::pending(*context, 1001, 1);
        ArtistDetailContextTestAccess::pending(*context, 1002, 2);
        ArtistDetailContextTestAccess::pending(*context, 1003, 3);
        ArtistDetailContextTestAccess::accept(*context, 1002, domainPage(2, {3, 4}));
        QCOMPARE(context->songs()->count(), 0);
        ArtistDetailContextTestAccess::accept(*context, 1003, domainPage(3, {5}));
        QCOMPARE(context->songs()->count(), 0);
        ArtistDetailContextTestAccess::accept(*context, 1001, domainPage(1, {1, 2}));
        QCOMPARE(context->songs()->count(), 5);
        QVERIFY(context->complete());
        QCOMPARE(context->errorMessage(), QString());
        context->songs()->toggleSelected("2");
        const QPersistentModelIndex retained(context->songs()->index(1));
        context->reload();
        QCOMPARE(context->songs()->count(), 5);
        ArtistDetailContextTestAccess::pending(*context, 1040, 1);
        ArtistDetailContextTestAccess::accept(*context, 1040, domainPage(1, {2, 3}));
        QCOMPARE(context->songs()->count(), 5);
        ArtistDetailContextTestAccess::pending(*context, 1041, 2);
        ArtistDetailContextTestAccess::accept(*context, 1041, domainPage(2, {4}));
        QCOMPARE(context->songs()->count(), 3);
        QVERIFY(retained.isValid());
        QCOMPARE(retained.row(), 0);
        QVERIFY(retained.data(SongCatalogModel::Selected).toBool());
        context->reload();
        ArtistDetailContextTestAccess::pending(*context, 1042, 1);
        ArtistDetailContextTestAccess::fail(*context, 1042);
        QCOMPARE(context->songs()->count(), 3);
        // Switching between new and hot provider order resets the table.
        ArtistDetailContextTestAccess::pending(*context, 1050, 0);
        ArtistDetailContextTestAccess::albumPending(*context, 1051, 1);
        context->setSort("hot");
        QCOMPARE(context->sort(), QString("hot"));
        QCOMPARE(context->songs()->count(), 0);
        QVERIFY(!context->complete());
        QVERIFY(context->detailLoading());
        QVERIFY(context->albumsLoading());
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 1051, albumPage(1, 1, {albumItem(960399, "Album", "", "", "2026")}));
        QCOMPARE(context->albums()->count(), 1);
        ArtistDetailContextTestAccess::finishPending(*context, 1050);
        ArtistDetailContextTestAccess::pending(*context, 1101, 1);
        ArtistDetailContextTestAccess::accept(*context, 1101, domainPage(1, {9}));
        QCOMPARE(context->songs()->count(), 1);
        QCOMPARE(context->songs()->item(0)["resourceId"].toString(), QString("9"));
        context->setSort("invalid");
        QCOMPARE(context->sort(), QString("hot"));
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
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        ArtistDetailContextTestAccess::seed(*context, "周杰伦");
        ArtistDetailContextTestAccess::setSize(*context, 2);
        ArtistDetailContextTestAccess::pending(*context, 1201, 1);
        ArtistDetailContextTestAccess::pending(*context, 1202, 2);
        ArtistDetailContextTestAccess::pending(*context, 1203, 3);
        ArtistDetailContextTestAccess::accept(*context, 1201, domainPage(1, {1}));
        QCOMPARE(context->songs()->count(), 0);
        ArtistDetailContextTestAccess::accept(*context, 1202, domainPage(2, {2, 3}));
        ArtistDetailContextTestAccess::accept(*context, 1203, domainPage(3, {4, 5}));
        // The short first page establishes EOF; the other settled pages of the
        // same batch are discarded instead of being appended past the end.
        QCOMPARE(context->songs()->count(), 1);
        QVERIFY(context->complete());
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void failureAndSessionChange()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        // A failed detail is the page error while no album metadata exists.
        ArtistDetailContextTestAccess::pending(*context, 2001, 0);
        ArtistDetailContextTestAccess::fail(*context, 2001);
        QCOMPARE(context->errorMessage(), QString("sample artist failure"));
        QVERIFY(context->detail().isEmpty());
        // A failed song page keeps the detail and reports the song error.
        ArtistDetailContextTestAccess::seed(*context, "周杰伦");
        ArtistDetailContextTestAccess::pending(*context, 2002, 1);
        ArtistDetailContextTestAccess::fail(*context, 2002);
        QCOMPARE(context->songs()->count(), 0);
        QCOMPARE(context->errorMessage(), QString("sample artist failure"));
        ArtistDetailContextTestAccess::pending(*context, 3001, 1);
        api.advanceSession();
        QCOMPARE(context->songs()->count(), 0);
        QVERIFY(context->detail().isEmpty());
        ArtistDetailContextTestAccess::accept(*context, 3001, domainPage(1, {1}));
        QCOMPARE(context->songs()->count(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void backgroundAlbumRefreshKeepsAcceptedCardsUntilComplete()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {{"tab", "albums"}}, "3520"));
        auto *route = router.current();
        auto *context = service.contextFor(route);
        using A = ArtistDetailContextTestAccess;
        A::setAlbumSize(*context, 2);
        A::albumPending(*context, 88001, 1);
        A::acceptAlbum(*context, 88001,
                       albumPage(1, 1, {albumItem(1, "Old", "Singer", "", "2026")}));
        QCOMPARE(context->albums()->count(), 1);
        const QPersistentModelIndex retained(context->albums()->index(0));
        context->reloadAlbums();
        QCOMPARE(router.current(), route);
        QCOMPARE(service.contextFor(route), context);
        QCOMPARE(context->albums()->count(), 1);
        A::albumPending(*context, 88002, 1);
        A::acceptAlbum(*context, 88002,
                       albumPage(1, 3,
                                 {albumItem(1, "New", "Singer", "", "2026"),
                                  albumItem(2, "Second", "Singer", "", "2026")}));
        QCOMPARE(context->albums()->count(), 1);
        QCOMPARE(context->albums()->item(0).value("title").toString(), QString("Old"));
        A::albumPending(*context, 88003, 2);
        A::acceptAlbum(*context, 88003,
                       albumPage(2, 3, {albumItem(3, "Third", "Singer", "", "2026")}));
        QCOMPARE(context->albums()->count(), 3);
        QVERIFY(retained.isValid());
        QCOMPARE(context->albums()->item(0).value("title").toString(), QString("New"));
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void albumPagingSortAndEof()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        ArtistDetailContextTestAccess::seed(*context, "周杰伦");
        ArtistDetailContextTestAccess::setAlbumSize(*context, 2);
        context->ensureAlbums();
        QVERIFY(!context->albumsLoading());
        ArtistDetailContextTestAccess::albumPending(*context, 5001, 1);
        ArtistDetailContextTestAccess::albumPending(*context, 5002, 2);
        ArtistDetailContextTestAccess::albumPending(*context, 5003, 3);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 5001,
            albumPage(
                1, 3,
                {albumItem(960399, "魔杰座", "周杰伦", "https://example.test/a.jpg", "2008-10-15"),
                 albumItem(554150, "不能说的秘密", "", "https://example.test/b.jpg",
                           "2007-08-13")}));
        QCOMPARE(context->albums()->count(), 0);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 5002,
            albumPage(2, 3,
                      {albumItem(700001, "叶惠美", "周杰伦", "https://example.test/c.jpg",
                                 "2003-07-31")}));
        QCOMPARE(context->albums()->count(), 0);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 5003, albumPage(3, 3, {albumItem(700002, "Later page", "", "", "")}));
        QCOMPARE(context->albums()->count(), 3);
        QVERIFY(context->albumsLoaded());
        const auto item = context->albums()->item(0);
        QCOMPARE(item["resourceId"].toString(), QString("960399"));
        QCOMPARE(item["title"].toString(), QString("魔杰座"));
        QVERIFY(item["extraText"].toString().contains("周杰伦"));
        QVERIFY(item["extraText"].toString().contains("2008-10-15"));
        // Sorting resets the accumulated cards and the provider order.
        context->setAlbumSort("hot");
        QCOMPARE(context->albumSort(), QString("hot"));
        QCOMPARE(context->albums()->count(), 0);
        QVERIFY(!context->albumsLoaded());
        ArtistDetailContextTestAccess::albumPending(*context, 5101, 1);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 5101, albumPage(1, 1, {albumItem(1, "New order", "", "", "")}));
        QCOMPARE(context->albums()->count(), 1);
        QVERIFY(context->albumsLoaded());
        // A late page after EOF is ignored.
        ArtistDetailContextTestAccess::albumPending(*context, 5102, 2);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 5102, albumPage(2, 1, {albumItem(2, "Late", "", "", "")}));
        QCOMPARE(context->albums()->count(), 1);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void nativeArtistPage()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        AccountService account(api);
        ProfileService profile(api, account);
        SharingCommands sharing(account);
        playback.songCommands()->attachSharing(sharing);
        RouteController router;
        ShellSettings shell(prefs);
        ArtistDetailService service(api, playback, router, shell, false);
        service.attachProfile(profile);
        service.registerRoutes(router);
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
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Artists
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
                          QUrl("qrc:/artist-detail-runtime.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        window->requestActivate();
        if (QGuiApplication::platformName() != "offscreen")
            QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(router.navigate("artist-detail", {}, "3520"));
        auto *context = service.contextFor(router.current());
        QVERIFY(context);
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistDetailPage"));
        auto *pageItem = artistVisual(window->contentItem(), "artistDetailPage");
        QTRY_VERIFY(artistObject(pageItem, "artistIntroDialogOwner"));
        auto *introOwner = artistObject(pageItem, "artistIntroDialogOwner");
        QVERIFY(!introOwner->property("item").value<QObject *>());
        ArtistDetailContextTestAccess::pending(*context, 4001, 0);
        emit context->changed();
        QTRY_VERIFY(artistVisual(pageItem, "songDetailSkeleton"));
        // The route's short-lived construction surface uses the same shared
        // skin. Probe this page's own sustained loading state, never a sibling
        // whose owner is entitled to destroy it during the entry transition.
        auto *initialCover = artistVisual(pageItem, "songDetailInitialCoverSkeleton");
        auto *headerCover = artistVisual(pageItem, "songDetailCoverSkeleton");
        auto *initialPage = artistVisual(pageItem, "songDetailSkeleton");
        auto *detailViewport = artistVisual(window->contentItem(), "artistDetailViewport");
        QVERIFY(initialCover && headerCover && initialPage && detailViewport);
        QCOMPARE(initialCover->size(), QSizeF(150, 150));
        QCOMPARE(initialCover->mapToItem(pageItem, QPointF()).x(), 24.);
        auto *coverSlot = artistVisual(pageItem, "songDetailCoverSlot");
        QVERIFY(coverSlot);
        QCOMPARE(coverSlot->mapToItem(pageItem, QPointF()).x(), 24.);
        QVERIFY(!detailViewport->isVisible());
        for (const auto *tab : {"albums", "words", "songs"}) {
            router.replaceQuery({{"tab", tab}});
            QTRY_COMPARE(initialPage->property("currentTab").toInt(),
                         pageItem->property("tabIndex").toInt());
            auto *memory = artistVisual(initialPage, "loading-artistMemoryButton");
            QCOMPARE(memory && memory->isVisible(), QString::fromLatin1(tab) == "songs");
        }
        const auto skeletonArtifacts = qEnvironmentVariable("ECHO_ARTIST_ARTIFACTS");
        if (!skeletonArtifacts.isEmpty())
            QVERIFY(QDir().mkpath(skeletonArtifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                // Intermediate colors can coincide during a light/dark crossfade.
                QTRY_VERIFY(!theme.colorTransitionActive());
                for (auto *cover : {initialCover, headerCover}) {
                    initialPage->setVisible(cover == initialCover);
                    detailViewport->setVisible(cover == headerCover);
                    QTRY_COMPARE(cover->property("radius").toReal(), cover->width() / 2);
                    cover->setProperty("shimmer", false);
                    QTest::qWait(100);
                    auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    const auto origin = cover->mapToScene(QPointF());
                    const auto size =
                        cover->mapToScene(QPointF(cover->width(), cover->height())) - origin;
                    const auto dpr = frame.width() / qreal(window->width());
                    const auto colorAt = [&](QPointF point) {
                        return frame.pixelColor((point * dpr).toPoint());
                    };
                    const auto outside = colorAt(origin + QPointF(-4, size.y() / 2));
                    const auto corner = colorAt(origin + QPointF(size.x() * .02, size.y() * .02));
                    const auto center = colorAt(origin + size / 2);
                    const auto distance = [](QColor a, QColor b) {
                        return qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) +
                               qAbs(a.blue() - b.blue());
                    };
                    if (distance(center, outside) <= 2)
                        qWarning()
                            << "Skeleton probe" << cover->objectName() << dark << scale << origin
                            << size << cover->isVisible() << outside << corner << center;
                    if (!skeletonArtifacts.isEmpty())
                        QVERIFY(frame.save(skeletonArtifacts +
                                           QString("/skeleton-%1-%2-%3.png")
                                               .arg(cover == initialCover ? "initial" : "header")
                                               .arg(dark ? "dark" : "light")
                                               .arg(scale)));
                    QVERIFY2(distance(corner, outside) < 20,
                             "circular skeleton corner must expose background");
                    QVERIFY(distance(center, outside) > 2);
                }
            }
        shell.resetZoom();
        theme.setMode(ThemeStore::Light);
        detailViewport->setVisible(true);
        ArtistDetailContextTestAccess::finishPending(*context, 4001);
        QTRY_VERIFY(!artistVisual(window->contentItem(), "songDetailSkeleton"));
        ArtistDetailContextTestAccess::seed(
            *context, "中文与 Latin 歌手长名称",
            QStringLiteral("中文与 Latin 的完整歌手简介，用于检查截断和查看详情入口。 ")
                .repeated(10));
        QImage avatar(400, 400, QImage::Format_RGB32);
        avatar.fill(QColor("#4b5c6b"));
        QVERIFY(avatar.save(dir.filePath("artist-avatar.png")));
        const auto avatarUrl = QUrl::fromLocalFile(dir.filePath("artist-avatar.png")).toString();
        ArtistDetailContextTestAccess::setAvatar(*context, avatarUrl);
        QJsonArray songs;
        for (int i = 1; i <= 200; ++i) {
            auto song = artistSong(i);
            song["cover_url"] = avatarUrl;
            songs.append(song);
        }
        context->songs()->appendSongs(songs);
        QTRY_VERIFY(artistVisual(window->contentItem(), "songDelegate"));
        auto *header = artistVisual(window->contentItem(), "songDetailHeader");
        QVERIFY(header);
        auto *counts = artistVisual(header, "artistCountsLine");
        auto *fans = artistVisual(header, "artistFansLine");
        auto *typeTag = artistVisual(header, "songDetailTypeTag");
        auto *avatarCover = artistVisual(header, "artistDetailCover");
        QVERIFY(counts && fans && typeTag && avatarCover);
        QCOMPARE(typeTag->property("text").toString(), QString("ARTIST"));
        auto *introduction = artistVisual(header, "songDetailDescriptionPreview");
        QVERIFY(introduction);
        for (auto *text : {counts, fans, introduction})
            QCOMPARE(text->property("font").value<QFont>().pixelSize(), 11);
        QCOMPARE(header->property("coverSize").toReal(), 150.);
        QCOMPARE(header->property("expandedHeight").toReal(), 176.);
        const auto countCenter =
            counts->mapToItem(header, {0, counts->property("firstLineInkCenter").toReal()}).y();
        const auto fansCenter =
            fans->mapToItem(header, {0, fans->property("firstLineInkCenter").toReal()}).y();
        QCOMPARE(countCenter, fansCenter);
        QVERIFY(counts->property("text").toString().contains("200 首歌曲"));
        QVERIFY(counts->property("text").toString().contains("49 张专辑"));
        QVERIFY(counts->property("text").toString().contains("2826 MV"));
        QVERIFY(fans->property("text").toString().contains("2580.2万"));
        QVERIFY(fans->property("text").toString().contains("1979-01-18"));
        QCOMPARE(avatarCover->property("circular").toBool(), true);
        QTRY_COMPARE(avatarCover->property("source").toUrl(), QUrl(avatarUrl));
        QTRY_COMPARE(avatarCover->property("status").toInt(), 1);
        auto *sort = artistVisual(window->contentItem(), "artistSongSort");
        QVERIFY(sort);
        const auto artistActionsAbsent = [header] {
            for (const auto *name :
                 {"artistMemory", "artistFollow", "artistBlock", "detailShare"}) {
                for (const auto *suffix : {"Button", "Collapsed"}) {
                    if (artistVisual(header, QString::fromLatin1(name) + suffix))
                        return false;
                }
            }
            return true;
        };
        const auto sortIsLast = [header](QQuickItem *selector, bool pinned) {
            if (!selector->isVisible())
                return false;
            const auto right = selector->mapRectToItem(header, selector->boundingRect());
            qreal previous = 0;
            for (const auto *name :
                 {"artistMemory", "artistFollow", "artistBlock", "detailShare"}) {
                const auto id = QString::fromLatin1(name) + (pinned ? "Collapsed" : "Button");
                auto *button = artistVisual(header, id);
                if (!button || !button->isVisible())
                    return false;
                const auto rect = button->mapRectToItem(header, button->boundingRect());
                if (rect.left() < previous || qAbs(rect.center().y() - right.center().y()) > .5)
                    return false;
                previous = rect.right();
            }
            return header->boundingRect().contains(right) && right.left() >= previous &&
                   right.left() - previous <= 8;
        };
        QCOMPARE(artistVisual(header, "artistSongSort"), sort);
        QTRY_VERIFY(sortIsLast(sort, false));
        auto *tabTools = artistVisual(pageItem, "artistTabToolbarRow");
        QVERIFY(tabTools && artistVisual(tabTools, "artistSongFilter") &&
                artistVisual(tabTools, "artistLocate"));
        QCOMPARE(sort->property("currentIndex").toInt(), 0);
        QMetaObject::invokeMethod(sort, "activated", Q_ARG(int, 1));
        QTRY_COMPARE(context->sort(), QString("hot"));
        QCOMPARE(context->songs()->count(), 0);
        // The real route's filter and collapse behavior is shared with songs.
        context->songs()->appendSongs(songs);
        context->songs()->setQuery("Song 20");
        QTRY_VERIFY(context->songs()->count() > 0 && context->songs()->count() < 200);
        context->songs()->setQuery(QString());
        auto *list = artistVisual(window->contentItem(), "discoverySongs");
        QVERIFY(list);
        QTRY_COMPARE_WITH_TIMEOUT(header->property("progress").toReal(), 0., 3000);
        list->setProperty("contentY", 500);
        QTRY_COMPARE(header->property("progress").toReal(), 1.);
        QTRY_VERIFY(sortIsLast(sort, true));
        QTRY_VERIFY(sort->isVisible() && sort->mapToItem(tabTools, {0, sort->height()}).y() <= 0);
        list->setProperty("contentY", -list->property("topMargin").toReal());
        QTRY_COMPARE(header->property("progress").toReal(), 0.);
        QVERIFY(QMetaObject::invokeMethod(introOwner, "open", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(introOwner->property("item").value<QObject *>());
        auto *dialog = introOwner->property("item").value<QObject *>();
        QCOMPARE(dialog->property("heading").toString(), QString("歌手介绍"));
        QVERIFY(QMetaObject::invokeMethod(introOwner, "close"));
        QTRY_VERIFY(!introOwner->property("item").value<QObject *>());
        // Load the albums tab on its first activation.
        auto *albumsTab = artistVisual(window->contentItem(), "artistTabAlbums");
        QVERIFY(albumsTab);
        const auto tabCenter =
            albumsTab->mapToScene(QPointF(albumsTab->width() / 2, albumsTab->height() / 2))
                .toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tabCenter);
        QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("albums"));
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistAlbumGrid"));
        auto *albumGrid = artistVisual(window->contentItem(), "artistAlbumGrid");
        QVERIFY(albumGrid->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(albumGrid->property("opacity").toDouble(), 1., 2000);
        auto *tabIndicator = artistVisual(window->contentItem(), "detailTabIndicator");
        QVERIFY(tabIndicator);
        auto *tabRow = artistVisual(window->contentItem(), "artistTabToolbarRow");
        auto *divider = artistVisual(window->contentItem(), "artistTabDivider");
        QVERIFY(tabRow && divider);
        QTRY_COMPARE(tabRow->height(), 56.);
        QCOMPARE(divider->mapToScene(QPointF()).y(), tabRow->mapToScene(QPointF(0, 55)).y());
        QTRY_COMPARE_WITH_TIMEOUT(tabIndicator->width(), 16., 2000);
        QVERIFY(tabIndicator->mapToScene(QPointF(0, tabIndicator->height())).y() <
                divider->mapToScene(QPointF()).y());
        QTRY_COMPARE_WITH_TIMEOUT(tabIndicator->x() + tabIndicator->width() / 2,
                                  albumsTab->x() + albumsTab->property("titleCenter").toReal(),
                                  2000);
        QVERIFY(!artistVisual(window->contentItem(), "discoverySongs")->isVisible());
        QVERIFY(!artistVisual(header, "catalogPlayAll")->isVisible());
        ArtistDetailContextTestAccess::albumPending(*context, 6001, 1);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 6001,
            albumPage(1, 2,
                      {albumItem(960399, "魔杰座", "周杰伦", avatarUrl, "2008-10-15"),
                       albumItem(554150, "不能说的秘密", "周杰伦", avatarUrl, "2007-08-13")},
                      30));
        QTRY_COMPARE_WITH_TIMEOUT(artistVisualCount(albumGrid, "contentDelegate"), 2, 3000);
        auto *albumSort = artistVisual(window->contentItem(), "artistAlbumSort");
        auto *albumFilter = artistVisual(window->contentItem(), "artistAlbumFilter");
        QVERIFY(albumSort && albumFilter && albumSort->isVisible() && albumFilter->isVisible());
        QVERIFY(!artistVisual(window->contentItem(), "artistSongSort")->isVisible());
        QCOMPARE(artistVisual(header, "artistAlbumSort"), albumSort);
        QCOMPARE(artistVisual(tabRow, "artistAlbumFilter"), albumFilter);
        QTRY_VERIFY(artistActionsAbsent());
        QVERIFY(!artistVisual(header, "catalogBatch")->isVisible());
        QVERIFY(!albumGrid->property("headerItem").value<QQuickItem *>());
        QVERIFY(!artistVisual(pageItem, "artistAlbumTotal"));
        QVERIFY(albumSort->mapToItem(tabRow, {0, albumSort->height()}).y() <= 0);
        context->albums()->setQuery("魔杰");
        QTRY_COMPARE(context->albums()->count(), 1);
        context->albums()->setQuery(QString());
        QTRY_COMPARE(context->albums()->count(), 2);
        QCOMPARE(albumSort->property("currentIndex").toInt(), 1); // Latest is the default.
        QMetaObject::invokeMethod(albumSort, "activated", Q_ARG(int, 0));
        QTRY_COMPARE(context->albumSort(), QString("hot"));
        QTRY_COMPARE(context->albums()->count(), 0);
        ArtistDetailContextTestAccess::albumPending(*context, 6002, 1);
        ArtistDetailContextTestAccess::acceptAlbum(
            *context, 6002,
            albumPage(1, 1, {albumItem(1, "新专辑", "周杰伦", avatarUrl, "2026")}, 30));
        QTRY_COMPARE(context->albums()->count(), 1);
        const auto albumsArtifacts = qEnvironmentVariable("ECHO_ARTIST_ALBUM_ARTIFACTS");
        if (!albumsArtifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(albumsArtifacts));
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QTest::qWait(200);
                    QVERIFY(window->grabWindow().save(albumsArtifacts +
                                                      QString("/artist-albums-%1-%2.png")
                                                          .arg(dark ? "dark" : "light")
                                                          .arg(scale)));
                }
        }
        // Switch back: the song table and playback actions return. Restore the
        // base zoom first so the click uses the same logical geometry as the
        // earlier tab switch (the screenshot loop leaves 125% active).
        theme.setMode(ThemeStore::Light);
        shell.resetZoom();
        QTest::qWait(150);
        auto *songsTab = artistVisual(window->contentItem(), "artistTabSongs");
        QVERIFY(songsTab);
        const auto songsCenter =
            songsTab->mapToScene(QPointF(songsTab->width() / 2, songsTab->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, songsCenter);
        QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("songs"));
        QTRY_VERIFY(artistVisual(window->contentItem(), "discoverySongs")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(
            artistVisual(window->contentItem(), "catalogSongList")->property("opacity").toDouble(),
            1., 2000);
        QTRY_VERIFY(artistVisual(header, "catalogPlayAll")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(detailViewport->property("scrollTop").toReal(), 0., 1000);
        QTRY_COMPARE(header->property("progress").toReal(), 0.);
        const auto artifacts = qEnvironmentVariable("ECHO_ARTIST_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                QTest::qWait(200);
                const auto frame = window->grabWindow();
                QVERIFY(!frame.isNull());
                if (!artifacts.isEmpty())
                    QVERIFY(frame.save(
                        artifacts +
                        QString("/artist-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
            }
        // Repeated top-level tab changes cannot accumulate column-header height.
        for (int i = 0; i < 3; ++i) {
            router.replaceQuery({{"tab", "albums"}});
            QTest::qWait(40);
            QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 0.);
            router.replaceQuery({{"tab", "songs"}});
            QTest::qWait(40);
            QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 0.);
        }
        QJsonArray cards;
        for (int i = 1; i <= 30; ++i)
            cards.append(QJsonObject{
                {"id", i}, {"title", "Album " + QString::number(i)}, {"cover_url", avatarUrl}});
        router.replaceQuery({{"tab", "albums"}});
        context->albums()->replaceCards(cards);
        QTRY_VERIFY(albumGrid->property("contentHeight").toReal() > albumGrid->height());
        QTest::qWait(40);
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 300.)));
        QTRY_COMPARE(header->property("progress").toReal(), 1.);
        QCOMPARE(artistVisual(header, "artistAlbumSort"), albumSort);
        QVERIFY(albumSort->isVisible() && albumSort->isEnabled());
        QTRY_VERIFY(artistActionsAbsent());
        QVERIFY(!artistVisual(header, "catalogBatchCollapsed")->isVisible());
        auto *sortBackground = albumSort->property("background").value<QQuickItem *>();
        QVERIFY(sortBackground);
        QTest::mouseMove(window, {12, 12});
        QTRY_VERIFY(!sortBackground->isVisible());
        QTRY_VERIFY(albumSort->mapToItem(tabRow, {0, albumSort->height()}).y() <= 0);
        QVERIFY(albumSort->mapToItem(header, {0, 0}).y() >= 0);
        QVERIFY(!artistVisual(pageItem, "artistAlbumTotal"));
        if (!albumsArtifacts.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(albumsArtifacts + "/artist-albums-sticky.png"));
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          albumSort->mapToScene(albumSort->boundingRect().center()).toPoint());
        QTRY_VERIFY(albumSort->property("popupActive").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!albumSort->property("popupActive").toBool());
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 0.)));
        QTRY_COMPARE(header->property("progress").toReal(), 0.);
        router.replaceQuery({{"tab", "songs"}});
        QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 0.);
        context->songs()->toggleSelected("1");
        // An explicit page command also wins over a still-pending tab restore.
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 100.)));
        QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 100.);
        router.replaceQuery({{"tab", "albums"}});
        QTRY_COMPARE_WITH_TIMEOUT(detailViewport->property("scrollTop").toReal(), 100., 2000);
        router.replaceQuery({{"tab", "songs"}});
        QTRY_COMPARE_WITH_TIMEOUT(detailViewport->property("scrollTop").toReal(), 100., 2000);
        QCOMPARE(context->songs()->selectedCount(), 1);
        QCOMPARE(context->songs()->count(), 200);
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 0.)));
        QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 0.);
        // Returning from albums restores the action row on the next polish.
        // Capture geometry only after that layout is presented.
        QTRY_COMPARE(artistVisual(header, "songDetailActions")->height(), 36.);
        QTRY_COMPARE(tabIndicator->x() + tabIndicator->width() / 2,
                     songsTab->x() + songsTab->property("titleCenter").toReal());
        QTRY_COMPARE(artistVisual(pageItem, "catalogSongList")->opacity(), 1.);
        QVERIFY(!window->grabWindow().isNull());
        const auto originalSize = window->size();
        for (int width : {800, 420, 320}) {
            window->resize(qRound(width * shell.uiScale()), 500);
            QTRY_COMPARE(header->width(), qreal(width));
            QTRY_COMPARE(header->property("actionsBelowCover").toBool(), width < 620);
            auto *locate = artistVisual(pageItem, "artistLocate");
            QVERIFY(locate);
            QTRY_VERIFY(locate->mapToItem(pageItem, QPointF(locate->width(), 0)).x() <=
                        pageItem->width());
            auto *actions = artistVisual(header, "songDetailActions");
            auto *slot = artistVisual(header, "songDetailCoverSlot");
            QVERIFY(actions && slot);
            if (width < 620)
                QTRY_VERIFY(actions->mapToItem(header, QPointF()).y() >=
                            slot->mapToItem(header, QPointF(0, slot->height())).y());
            QTRY_VERIFY(actions->mapToItem(header, QPointF()).x() >= 0);
            QTRY_VERIFY(actions->mapToItem(header, QPointF(actions->width(), 0)).x() <=
                        header->width());
            QVERIFY(Test::settleNativeItem(actions));
            QTRY_VERIFY(sortIsLast(sort, false));
            QVERIFY(!window->grabWindow().isNull());
            if (!skeletonArtifacts.isEmpty())
                QVERIFY(window->grabWindow().save(skeletonArtifacts +
                                                  QString("/artist-%1.png").arg(width)));
            QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 300.)));
            QTRY_COMPARE(header->property("progress").toReal(), 1.);
            QVERIFY(Test::settleNativeItem(sort));
            QTRY_VERIFY(sortIsLast(sort, true));
            if (!skeletonArtifacts.isEmpty())
                QVERIFY(window->grabWindow().save(skeletonArtifacts +
                                                  QString("/artist-sticky-%1.png").arg(width)));
            QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 0.)));
            QTRY_COMPARE(header->property("progress").toReal(), 0.);
        }
        window->resize(originalSize);
        QTRY_COMPARE(header->width(), originalSize.width() / shell.uiScale());
        QTRY_COMPARE(artistVisual(header, "songDetailCoverSlot")->width(), 150.);
        QVERIFY(!window->grabWindow().isNull());
        const auto coverSize = avatarCover->size();
        auto *factsRow = artistVisual(header, "artistFactsRow");
        const auto facts = factsRow->mapRectToItem(header, factsRow->boundingRect());
        const auto intro = introduction->parentItem()->mapRectToItem(
            header, introduction->parentItem()->boundingRect());
        ArtistDetailContextTestAccess::setDescription(*context, "");
        QTest::qWait(100);
        QCOMPARE(header->property("coverSize").toReal(), 150.);
        QCOMPARE(header->property("expandedHeight").toReal(), 176.);
        QCOMPARE(avatarCover->size(), coverSize);
        QCOMPARE(factsRow->mapRectToItem(header, factsRow->boundingRect()), facts);
        QCOMPARE(introduction->parentItem()->mapRectToItem(
                     header, introduction->parentItem()->boundingRect()),
                 intro);
        using Access = ArtistDetailContextTestAccess;
        router.replaceQuery({{"tab", "words"}});
        QJsonArray matches;
        for (int i = 0; i < 30; ++i) {
            auto match = artistSong(i + 1);
            match["cover_url"] = avatarUrl;
            matches.append(match);
        }
        auto *wordBadge = artistVisual(pageItem, "detailTabBadge-2");
        QVERIFY(wordBadge && !wordBadge->isVisible());
        QVERIFY(!artistVisual(pageItem, "artistTabMemory"));
        QVERIFY(!artistVisual(pageItem, "artistTabProfile"));
        auto *words = context->wordSection();
        words->songs()->replaceSongs(matches);
        Access::seedWords(*words);
        auto *cloud = artistVisual(pageItem, "artistWordCloud");
        auto *table = artistVisual(pageItem, "songListHeader");
        QVERIFY(cloud && table);
        QTRY_VERIFY(cloud->isVisible());
        QTRY_VERIFY(artistActionsAbsent());
        QVERIFY(artistVisual(header, "catalogPlayAll")->isVisible());
        QVERIFY(artistVisual(header, "catalogBatch")->isVisible());
        QVERIFY(!sort->isVisible() && !albumSort->isVisible());
        for (int width : {1060, 920, 640, 480, 320}) {
            window->resize(qRound(width * shell.uiScale()), 800);
            QTRY_COMPARE(header->width(), qreal(width));
            QVERIFY(Test::settleNativeItem(cloud));
            QCOMPARE(wordBadge->isVisible(), width >= 740);
            if (wordBadge->isVisible())
                QCOMPARE(wordBadge->property("displayText").toString(), QString("30"));
            QTRY_COMPARE(detailViewport->property("scrollTop").toReal(), 0.);
            QCOMPARE(cloud->mapToItem(table, {0., cloud->height()}).y(), 0.);
            auto *caption = artistVisual(cloud, "artistWordMatches");
            QVERIFY(caption && caption->isVisible());
            QCOMPARE(caption->property("text").toString(), QString("“回忆” 匹配 30 首"));
            const auto captionBounds = caption->mapRectToItem(cloud, caption->boundingRect());
            auto *card = artistVisual(cloud, "artistWordCard");
            QVERIFY(card);
            const auto cardBounds = card->mapRectToItem(cloud, card->boundingRect());
            QCOMPARE(cardBounds.right() - captionBounds.right(), 18.);
            QCOMPARE(captionBounds.top() - cardBounds.top(), 14.);
            QVERIFY(cardBounds.contains(captionBounds));
            QRectF wordBounds;
            QList<QRectF> regions;
            for (int i = 0; i < 10; ++i) {
                auto *word = artistVisual(cloud, "artistWord-" + QString::number(i));
                QVERIFY(word && word->isVisible() && word->width() > 0.);
                const auto bounds = word->mapRectToItem(cloud, word->boundingRect());
                QVERIFY(cardBounds.contains(bounds));
                wordBounds |= bounds;
                QVERIFY(!bounds.intersects(captionBounds));
                for (const auto &other : regions)
                    QVERIFY(!bounds.intersects(other));
                regions.append(bounds);
            }
            QCOMPARE(wordBounds.top() - cardBounds.top(),
                     cardBounds.bottom() - wordBounds.bottom());
            if (width == 1060) {
                QCOMPARE(wordBounds.top() - cardBounds.top(), 14.);
                if (!artifacts.isEmpty()) {
                    QTest::qWait(200);
                    QVERIFY(window->grabWindow().save(artifacts + "/artist-words.png"));
                }
            }
        }
        QSignalSpy picked(cloud, SIGNAL(picked(int)));
        auto *second = artistVisual(cloud, "artistWord-1");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          second->mapToScene(second->boundingRect().center()).toPoint());
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked.first().first().toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 400.)));
        // Only playback and batch remain, even on a narrow pinned word list.
        QTRY_COMPARE(header->height(), 56.);
        QTRY_COMPARE(table->mapToItem(pageItem, QPointF()).y(), 112.);
        QVERIFY(!header->property("wrapActions").toBool());
        QVERIFY(artistActionsAbsent());
        QVERIFY(artistVisual(header, "catalogBatchCollapsed")->isVisible());
        window->resize(qRound(640 * shell.uiScale()), 800);
        QTRY_COMPARE(header->width(), 640.);
        QTRY_COMPARE(header->height(), 56.);
        QTRY_COMPARE(table->mapToItem(pageItem, QPointF()).y(), 112.);
        if (!artifacts.isEmpty()) {
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(artifacts + "/artist-words-sticky.png"));
        }
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 0.)));
        auto *filter = artistVisual(pageItem, "artistSongFilter");
        QVERIFY(filter && Test::settleNativeItem(filter));
        filter->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_2);
        QTest::keyClick(window, Qt::Key_7);
        QTRY_COMPARE(words->songs()->query(), QString("27"));
        QTRY_COMPARE(words->songs()->count(), 1);
        QVERIFY(context->songs()->query().isEmpty());
        window->resize(originalSize);
        router.replaceQuery({{"tab", "songs"}});
        QTRY_VERIFY(sortIsLast(sort, false));
        auto *memoryOwner = artistObject(pageItem, "artistMemoryDialogOwner");
        QVERIFY(memoryOwner && !memoryOwner->property("item").value<QObject *>());
        auto *memoryButton = artistVisual(header, "artistMemoryButton");
        QVERIFY(memoryButton && Test::settleNativeItem(memoryButton));
        auto *memory = context->memorySection();
        auto heard = matches.at(0).toObject();
        heard["metadata"] = QJsonObject{{"artist_listened", true}};
        matches[0] = heard;
        memory->songs()->replaceSongs(matches);
        QVERIFY(QMetaObject::invokeMethod(memoryButton, "click"));
        QTRY_VERIFY(memoryOwner->property("opened").toBool());
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistMemoryList"));
        QVERIFY(!artistVisual(window->contentItem(), "artistMemoryFilter"));
        QVERIFY(!artistVisual(window->contentItem(), "artistMemoryMore"));
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistMemorySong-0"));
        QVERIFY(artistVisual(window->contentItem(), "artistMemorySong-0")
                    ->property("artistListened")
                    .toBool());
        QVERIFY(!artistVisual(window->contentItem(), "artistMemorySong-1")
                     ->property("artistListened")
                     .toBool());
        QCOMPARE(memory->songs()->count(), 30);
        QVERIFY(QMetaObject::invokeMethod(memoryOwner, "close"));
        QTRY_VERIFY(!memoryOwner->property("item").value<QObject *>());
        router.replaceQuery({{"tab", "words"}});
        QTRY_VERIFY(artistActionsAbsent());
        QTRY_COMPARE(filter->property("text").toString(), QString("27"));
        auto *clear = artistVisual(filter, "clearTextAction");
        QVERIFY(clear && Test::settleNativeItem(clear));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          clear->mapToScene(clear->boundingRect().center()).toPoint());
        QTRY_COMPARE(words->songs()->count(), 30);
        Access::seedProgress(*memory, "37.5%");
        router.replaceQuery({{"tab", "words"}, {"dialog", "memory"}});
        QTRY_VERIFY(memoryOwner->property("opened").toBool());
        QTRY_VERIFY(!router.current()->query().contains("dialog"));
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistMemoryList"));
        auto *progress = artistVisual(window->contentItem(), "artistListenPercent");
        auto *fill = artistVisual(window->contentItem(), "artistListenFill");
        QVERIFY(progress && fill);
        QVERIFY(Test::settleNativeItem(fill));
        QCOMPARE(progress->property("text").toString(), QString("37.5%"));
        QCOMPARE(fill->width(), fill->parentItem()->width() * 0.375);
        Access::seedProgress(*memory, 100);
        QCOMPARE(fill->width(), fill->parentItem()->width());
        Access::seedProgress(*memory, 0);
        QCOMPARE(progress->property("text").toString(), QString("0%"));
        QCOMPARE(fill->width(), 0.);
        Access::seedProgress(*memory, 101);
        QVERIFY(!fill->isVisible());
        Access::seedProgress(*memory, {});
        QCOMPARE(progress->property("text").toString(), QString("—"));
        QVERIFY(!fill->isVisible());
        window->resize(originalSize);
        QVERIFY(QMetaObject::invokeMethod(memoryOwner, "close"));
        QTRY_VERIFY(!memoryOwner->property("item").value<QObject *>());
        QTRY_VERIFY(wordBadge->isVisible());
        QCOMPARE(wordBadge->property("displayText").toString(), QString("30"));
        QCOMPARE(memory->songs()->count(), 30);
        router.replaceQuery({{"tab", "songs"}});
        window->resize(qRound(740 * shell.uiScale()), 800);
        QTRY_COMPARE(header->width(), 740.);
        auto *lastTab = artistVisual(pageItem, "artistTabWords");
        QVERIFY(lastTab && Test::settleNativeItem(lastTab));
        QVERIFY(lastTab->mapToItem(sort, QPointF(lastTab->width(), 0)).x() <= 0.);
        QVERIFY(filter->width() >= 80.);
        window->resize(originalSize);
        ArtistDetailContextTestAccess::seedProfile(*context->profileSection());
        QVERIFY(QMetaObject::invokeMethod(introOwner, "open", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(introOwner->property("opened").toBool());
        QTRY_VERIFY(artistVisual(window->contentItem(), "artistListenerCount"));
        auto *summary = artistVisual(window->contentItem(), "artistSummary");
        QVERIFY(summary);
        const auto text = summary->property("text").toString();
        QVERIFY(text.contains("狮子座") && !text.contains("·"));
        auto *partner = artistVisual(window->contentItem(), "artistCollaborator-95819");
        auto *unknown = artistVisual(window->contentItem(), "artistCollaborator-");
        QVERIFY(partner && partner->isEnabled());
        QVERIFY(unknown && !unknown->isEnabled());
        QVERIFY(Test::settleNativeItem(partner));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          partner->mapToScene(partner->boundingRect().center()).toPoint());
        QTRY_COMPARE(router.current()->resourceId(), QString("95819"));
        router.back();
        QTRY_COMPARE(router.current()->resourceId(), QString("3520"));
        QCOMPARE(router.current()->query()["tab"].toString(), QString("songs"));
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN_WRAPPER(ArtistDetailTest, QTEST_MAIN_SETUP())
#include "ArtistDetailTest.moc"
