#include "SearchModel.h"
#include "SessionCacheLoss.h"
#include <QTcpServer>
#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "CatalogRead.h"
#include "SearchResultModel.h"
#include "SearchSuggestionModel.h"
#include "StorageService.h"
#include <QTemporaryDir>
#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

using namespace EchoMusic;
namespace EchoMusic
{
class SearchModelTestAccess
{
public:
    // Canonical domain/control-flow seam. No provider fixture or HTTP acceptance
    // is inferred from these synthetic display records; Rust owns wire parsing.
    static quint64 request(const SearchModel &model)
    {
        return model.active().request;
    }
    static int residentRows(const SearchModel &model)
    {
        return model.active().rows.size();
    }
    static quint64 prepare(SearchModel &model, ApiClient &api, quint32 page,
                           SearchModel::Kind kind = SearchModel::Kind::Song)
    {
        model.cancelRequests();
        model.m_kind = kind;
        model.m_keyword = QStringLiteral("测试");
        auto &bucket = model.active();
        bucket.revision = api.sessionRevision();
        bucket.pendingPage = page;
        if (page == 1)
            bucket.token =
                bucket.publication
                    .begin(bucket.revision, model.m_keyword + ":" + QString::number(int(kind)),
                           bucket.loaded)
                    .token;
        bucket.state = page == 1 ? SearchModel::State::Loading : SearchModel::State::LoadingMore;
        bucket.request = api.capabilities();
        return bucket.request;
    }
    static quint64 pending(SearchModel &model, ApiClient &api, SearchModel::Kind kind,
                           quint32 page = 1)
    {
        auto &bucket = model.m_buckets[std::size_t(kind)];
        bucket.revision = api.sessionRevision();
        bucket.pendingPage = page;
        if (page == 1)
            bucket.token =
                bucket.publication
                    .begin(bucket.revision, model.m_keyword + ":" + QString::number(int(kind)),
                           bucket.loaded)
                    .token;
        bucket.state = SearchModel::State::Loading;
        bucket.request = api.capabilities(); // Local FFI capability request, no HTTP.
        return bucket.request;
    }
    static void succeed(SearchModel &model, quint64 id, const QByteArray &payload)
    {
        model.succeeded(id, payload);
    }
    static quint64 prepareHot(SearchModel &model, ApiClient &api)
    {
        model.m_hotRevision = api.sessionRevision();
        model.m_hotRequest = api.capabilities(); // Offline lifecycle seam.
        return model.m_hotRequest;
    }
    static quint64 pendingHot(SearchModel &model)
    {
        return model.m_hotRequest;
    }
    static void fail(SearchModel &model, quint64 id)
    {
        model.failed(id, 5, QByteArrayLiteral("sensitive raw error"));
    }
    static quint64 suggestionPending(SearchSuggestionModel &model, ApiClient &api)
    {
        model.m_debounce.stop();
        model.m_requestedQuery = model.m_query;
        model.m_request = api.capabilities(); // Offline request identity seam.
        return model.m_request;
    }
    static void suggest(SearchSuggestionModel &model, quint64 id, const QByteArray &payload)
    {
        model.succeeded(id, payload);
    }
    static quint64 defaultPending(SearchSuggestionModel &model, ApiClient &api)
    {
        model.m_started = true;
        model.m_defaultRequest = api.capabilities();
        return model.m_defaultRequest;
    }
    static quint64 defaultRequest(const SearchSuggestionModel &model)
    {
        return model.m_defaultRequest;
    }
    static bool suggestionTimerActive(const SearchSuggestionModel &model)
    {
        return model.m_debounce.isActive();
    }
};
} // namespace EchoMusic
class SearchModelTest : public QObject
{
    Q_OBJECT
    static QByteArray songs(int page, int count, int total)
    {
        QJsonArray items;
        for (int i = 0; i < count; ++i) {
            items.append(
                QJsonObject{{"id", QString::number(page * 100 + i)},
                            {"title", QStringLiteral("歌曲 %1").arg(i)},
                            {"artists", QJsonArray{QJsonObject{{"id", 1}, {"name", "歌手"}}}},
                            {"album_title", "专辑"},
                            {"cover_url", ""},
                            {"duration_ms", 185000}});
        }
        return QJsonDocument(QJsonObject{{"kind", "songs"},
                                         {"page", QJsonObject{{"page", page},
                                                              {"page_size", 30},
                                                              {"total", total},
                                                              {"items", items}}}})
            .toJson();
    }
    static void drain(ApiClient &api)
    {
        QSignalSpy closed(&api, &ApiClient::closed);
        api.shutdown();
        if (closed.isEmpty())
            QVERIFY(closed.wait(5000));
    }
private slots:
    void searchPresentationSurvivesWindowRetirementWithoutLeakingToPlayback()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.path());
        ApiClient api(DeviceIdentity::temporary());
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        {
            SearchModel cached(api), dense(api);
            cached.attachMetadata(metadata, false);
            const QJsonObject presentation{
                {"title",
                 QJsonObject{{"text", "The Sound of Silence"}, {"highlights", QJsonArray{}}}},
                {"auxiliary",
                 QJsonObject{{"text", "译名 : 寂静之声"},
                             {"highlights", QJsonArray{QJsonObject{{"start", 5}, {"length", 4}}}}}},
                {"suffix",
                 QJsonObject{{"text", "(Acoustic Version)"}, {"highlights", QJsonArray{}}}}};
            const QJsonObject song{
                {"id", "101854141"},
                {"hash", QString(32, 'a')},
                {"title", "The Sound of Silence"},
                {"search_presentation", presentation},
                {"artists", QJsonArray{QJsonObject{{"name", "Simon & Garfunkel"}, {"id", 33351}}}}};
            const auto payload =
                QJsonDocument(
                    QJsonObject{{"page", QJsonObject{{"total", 1}, {"items", QJsonArray{song}}}}})
                    .toJson();
            for (auto *model : {&cached, &dense})
                SearchModelTestAccess::succeed(
                    *model, SearchModelTestAccess::prepare(*model, api, 1), payload);
            QTRY_COMPARE(cached.count(), 1);
            auto *catalog = cached.catalog();
            QVERIFY(catalog);
            QObject viewport;
            for (int cycle = 0; cycle < 2; ++cycle) {
                catalog->setPresentationWindow(&viewport, 0, 0);
                QTRY_VERIFY(cached.data(cached.index(0), SearchModel::PresentationReady).toBool());
                QCOMPARE(cached.data(cached.index(0), SearchModel::SearchPresentation).toMap(),
                         presentation.toVariantMap());
                QCOMPARE(dense.data(dense.index(0), SearchModel::SearchPresentation).toMap(),
                         presentation.toVariantMap());
                const auto tracks = readCatalogTracks(catalog);
                QCOMPARE(tracks.size(), 1);
                QCOMPARE(tracks[0].title, QString("The Sound of Silence"));
                QVERIFY(!tracks[0].toDomain().contains("search_presentation"));
                QVERIFY(
                    !SongMetadataService::observationInput(song).contains("search_presentation"));
                catalog->clearPresentationWindow(&viewport);
                cached.setPageActive(false);
                QTRY_VERIFY(!cached.data(cached.index(0), SearchModel::PresentationReady).toBool());
                cached.setPageActive(true);
            }
        }
        metadata.shutdown();
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
    }

    void sameQueryRefreshRetainsUntilReplacementAndFailure_data()
    {
        QTest::addColumn<bool>("sql");
        QTest::newRow("standalone") << false;
        QTest::newRow("session-sql") << true;
    }
    void sameQueryRefreshRetainsUntilReplacementAndFailure()
    {
        QFETCH(bool, sql);
        QTemporaryDir dir;
        SessionDatabase database(dir.filePath("session"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        SearchModel model(api);
        if (sql)
            model.attachMetadata(metadata, false);
        auto request = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, request, songs(1, 3, 3));
        QTRY_COMPARE(model.count(), 3);
        model.search("测试", SearchModel::Kind::Song);
        request = SearchModelTestAccess::request(model);
        QVERIFY(request);
        QCOMPARE(model.count(), 3);
        SearchModelTestAccess::fail(model, request);
        QCOMPARE(model.count(), 3);
        model.retry();
        request = SearchModelTestAccess::request(model);
        SearchModelTestAccess::succeed(model, request, songs(2, 1, 1));
        QTRY_COMPARE(model.count(), 1);
        QCOMPARE(model.data(model.index(0), SearchModel::ResourceId).toString(), QString("200"));
        model.search("新关键词", SearchModel::Kind::Song);
        QCOMPARE(model.count(), 0);
        SearchModelTestAccess::succeed(model, request, songs(1, 3, 3));
        QCOMPARE(model.count(), 0);
        model.shutdown();
        drain(api);
    }
    void mvCoversReachResultsAndMissingCoversStayEmpty()
    {
        ApiClient api(DeviceIdentity::temporary());
        {
            SearchModel model(api);
            const auto request =
                SearchModelTestAccess::prepare(model, api, 1, SearchModel::Kind::Mv);
            const QJsonObject covered{
                {"id", 117613},
                {"title", "晴天"},
                {"hash", "mv-a"},
                {"artists", QJsonArray{QJsonObject{{"id", 3520}, {"name", "周杰伦"}}}},
                {"duration_ms", 317000},
                {"thumbnail_file", "20200620174316264397.jpg"},
                {"cover_url", "https://imge.kugou.com/mvhdpic/400/20200620174316264397.jpg"}};
            const QJsonObject missing{
                {"id", 117614}, {"title", "缺少封面"}, {"thumbnail_file", ""}, {"cover_url", ""}};
            SearchModelTestAccess::succeed(
                model, request,
                QJsonDocument(
                    QJsonObject{{"kind", "mvs"},
                                {"page", QJsonObject{{"page", 1},
                                                     {"total", 2},
                                                     {"items", QJsonArray{covered, missing}}}}})
                    .toJson());
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.data(model.index(0), SearchModel::CoverUrl).toString(),
                     QString("https://imge.kugou.com/mvhdpic/400/20200620174316264397.jpg"));
            QCOMPARE(model.results()
                         ->data(model.results()->index(0, 0), SearchModel::CoverUrl)
                         .toString(),
                     model.data(model.index(0), SearchModel::CoverUrl).toString());
            QVERIFY(model.data(model.index(1), SearchModel::CoverUrl).toString().isEmpty());
            QCOMPARE(model.data(model.index(0), SearchModel::DurationText).toString(),
                     QString("5:17"));
        }
        drain(api);
    }
    void totalLossRefetchesPreviouslyAcceptedSearchPagesAndKeepsPresentationControls()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.filePath("session"));
        ApiClient api(DeviceIdentity::temporary());
        QTcpServer transport;
        QVERIFY(transport.listen(QHostAddress::LocalHost));
        QVERIFY(api.setNetworkTransport(transport.serverPort()));
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        {
            SearchModel model(api);
            model.attachMetadata(metadata, false);
            model.setPageActive(true);
            for (int page = 1; page <= 2; ++page) {
                const auto request = SearchModelTestAccess::prepare(model, api, page);
                SearchModelTestAccess::succeed(model, request, songs(page, 30, 100));
                QTRY_COMPARE(model.count(), page * 30);
            }
            model.results()->setQuery("歌曲");
            model.results()->toggleSort(SearchResultModel::Title);
            QTRY_VERIFY(!model.catalog()->querying());
            const auto query = model.catalog()->query();
            const auto sort = model.catalog()->sortField();
            int finalQueries = 0;
            QObject recoveryMonitor;
            connect(model.catalog(), &SongCatalogModel::cacheRecoveryChanged, &recoveryMonitor,
                    [&] {
                        if (!model.catalog()->cacheRecovering() && model.catalog()->querying()) {
                            QVERIFY(model.cacheRecovering());
                            ++finalQueries;
                        }
                    });
            QVERIFY(loseSessionCache(database));
            QVERIFY(model.cacheRecovering());
            QVERIFY(SearchModelTestAccess::request(model));
            QCOMPARE(model.keyword(), QString("测试"));
            SearchModelTestAccess::succeed(model, SearchModelTestAccess::request(model),
                                           songs(1, 30, 100));
            QTRY_COMPARE(model.count(), 30);
            QTRY_VERIFY(SearchModelTestAccess::request(model));
            QVERIFY(model.cacheRecovering());
            SearchModelTestAccess::succeed(model, SearchModelTestAccess::request(model),
                                           songs(2, 30, 100));
            QTRY_COMPARE(model.count(), 60);
            QTRY_VERIFY(!model.cacheRecovering() && !model.catalog()->querying());
            QVERIFY(finalQueries > 0);
            QCOMPARE(model.catalog()->query(), query);
            QCOMPARE(model.catalog()->sortField(), sort);
            QVERIFY(!SearchModelTestAccess::request(
                model)); // No background enumeration of unseen pages.
            QCOMPARE(model.state(), SearchModel::State::Ready);
        }
        drain(api);
    }
    void rowPlaybackKeepsKeywordResultsWhilePlayAllUsesLocalFilter()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.path());
        ApiClient api(DeviceIdentity::temporary());
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        {
            SearchModel cached(api), dense(api);
            cached.attachMetadata(metadata, false);
            for (auto *model : {&cached, &dense}) {
                SearchModelTestAccess::succeed(
                    *model, SearchModelTestAccess::prepare(*model, api, 1), songs(1, 4, 4));
                QTRY_COMPARE(model->count(), 4);
                auto *results = model->results();
                results->toggleSort(SearchResultModel::Index);
                results->toggleSort(SearchResultModel::Index);
                results->setQuery("歌曲 2");
                QTRY_COMPARE(results->rowCount(), 1);
                QSignalSpy play(model, &SearchModel::tracksPlayRequested);
                for (bool activate : {false, true}) {
                    if (activate)
                        model->activateSong("102");
                    else
                        model->playSong("102");
                    QTRY_COMPARE(play.size(), 1);
                    const auto args = play.takeFirst();
                    const auto tracks = args[0].value<PlaybackTracks>();
                    QCOMPARE(tracks.size(), 4);
                    for (int i = 0; i < 4; ++i)
                        QCOMPARE(tracks[i].id, QString::number(103 - i));
                    QCOMPARE(args[1].toInt(), 1);
                    QCOMPARE(args[3].toString(), QString("search/测试"));
                    QVERIFY(args[4].toBool());
                    QCOMPARE(results->rowCount(), 1);
                }
                model->playAll();
                QTRY_COMPARE(play.size(), 1);
                const auto args = play.takeFirst();
                const auto tracks = args[0].value<PlaybackTracks>();
                QCOMPARE(tracks.size(), 1);
                QCOMPARE(tracks.first().id, QString("102"));
                QVERIFY(!args[4].toBool());
            }
        }
        metadata.shutdown();
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        drain(api);
    }
    void cachedSongAndLyricWindowsMatchDenseQueriesAndReadCompleteSources()
    {
        QTemporaryDir directory;
        SessionDatabase database(directory.path());
        ApiClient api(DeviceIdentity::temporary());
        SongMetadataService metadata(api);
        metadata.enableSqlIndex(database);
        {
            SearchModel cached(api), dense(api);
            cached.attachMetadata(metadata, false);
            QAbstractItemModelTester tester(&cached,
                                            QAbstractItemModelTester::FailureReportingMode::QtTest);
            QAbstractItemModelTester resultTester(
                cached.results(), QAbstractItemModelTester::FailureReportingMode::QtTest);
            for (auto kind : {SearchModel::Kind::Song, SearchModel::Kind::Lyric}) {
                QJsonArray items;
                for (int i = 0; i < 600; ++i) {
                    QJsonObject song{
                        {"id", QString::number(i + 1)},
                        {"hash", QString(32, 'a')},
                        {"title", i % 2 ? " Éclair " : "eclair"},
                        {"artists", QJsonArray{QJsonObject{{"name", QString::number(i % 7)}}}},
                        {"album_title", QString::number(i % 9)},
                        {"original", i % 2 == 1},
                        {"metadata", QJsonObject{{"resources", QJsonArray{QJsonObject{
                                                                   {"opaque", QString(4000, 'x')},
                                                                   {"unknown", QJsonValue::Null}}}},
                                                 {"plugin_data", QJsonObject{{"exact", i}}}}}};
                    items.append(
                        kind == SearchModel::Kind::Lyric
                            ? QJsonObject{{"song", song}, {"excerpt", QString::number(600 - i)}}
                            : song);
                }
                const auto payload =
                    QJsonDocument(
                        QJsonObject{{"page", QJsonObject{{"total", 600}, {"items", items}}}})
                        .toJson();
                SearchModelTestAccess::succeed(
                    cached, SearchModelTestAccess::prepare(cached, api, 1, kind), payload);
                SearchModelTestAccess::succeed(
                    dense, SearchModelTestAccess::prepare(dense, api, 1, kind), payload);
                QTRY_COMPARE(cached.count(), 600);
                QCOMPARE(SearchModelTestAccess::residentRows(cached), 0);
                QVERIFY(cached.catalog());
                for (const auto field :
                     {SearchResultModel::Title, SearchResultModel::Artist, SearchResultModel::Album,
                      SearchResultModel::Duration, SearchResultModel::Index}) {
                    cached.results()->toggleSort(field);
                    dense.results()->toggleSort(field);
                    cached.results()->setQuery(" ÉCL ");
                    dense.results()->setQuery(" ÉCL ");
                    QTRY_VERIFY(!cached.catalog()->querying());
                    QCOMPARE(cached.results()->rowCount(), dense.results()->rowCount());
                    for (int i = 0; i < dense.results()->rowCount(); ++i)
                        QCOMPARE(cached.results()->data(cached.results()->index(i, 0),
                                                        SearchModel::ResourceId),
                                 dense.results()->data(dense.results()->index(i, 0),
                                                       SearchModel::ResourceId));
                }
                const auto tracks = readCatalogTracks(cached.catalog());
                QCOMPARE(tracks.size(), 300);
                const auto resource =
                    tracks.first().catalogMetadata.value("resources").toArray().first().toObject();
                QCOMPARE(resource.value("opaque").toString().size(), 4000);
                QVERIFY(resource.value("unknown").isNull());
                QVERIFY(tracks.first().catalogMetadata.contains("plugin_data"));
                QTRY_VERIFY(
                    cached.results()
                        ->data(cached.results()->index(0, 0), SearchModel::PresentationReady)
                        .toBool());
                QCOMPARE(cached.results()
                             ->data(cached.results()->index(0, 0), SearchModel::DurationText)
                             .toString(),
                         QString("0:00"));
            }
        }
        metadata.shutdown();
        QSignalSpy closed(&database, &SessionDatabase::closed);
        database.shutdown();
        QTRY_COMPARE(closed.size(), 1);
        drain(api);
    }
    void recommendationsFollowPopupRatherThanResultsRoute()
    {
        ApiClient api;
        SearchModel model(api);
        // Already-defined Rust domain JSON, not an upstream response fixture.
        const QByteArray response(
            R"([{"title":"推荐","keywords":[{"keyword":"音乐","reason":""}]}])");
        model.setDiscoveryActive(true);
        const auto request = SearchModelTestAccess::prepareHot(model, api);
        QVERIFY(request);
        model.setPageActive(false);
        QCOMPARE(SearchModelTestAccess::pendingHot(model), request);
        SearchModelTestAccess::succeed(model, request, response);
        QCOMPARE(model.hotGroups()->rowCount(), 1);
        const auto closing = SearchModelTestAccess::prepareHot(model, api);
        model.setDiscoveryActive(false);
        QCOMPARE(SearchModelTestAccess::pendingHot(model), quint64(0));
        SearchModelTestAccess::succeed(model, closing, QByteArray("[]"));
        QCOMPARE(model.hotGroups()->rowCount(), 1); // Late empty result cannot erase cache.
        model.setDiscoveryActive(true);
        const auto oldSession = SearchModelTestAccess::prepareHot(model, api);
        api.advanceSession();
        QCOMPARE(SearchModelTestAccess::pendingHot(model), quint64(0));
        SearchModelTestAccess::succeed(model, oldSession, response);
        QCOMPARE(model.hotGroups()->rowCount(), 0);
        drain(api);
    }
    void disablingDefaultSearchCancelsAndRejectsLateResult()
    {
        ApiClient api(DeviceIdentity::temporary());
        SearchModel model(api);
        auto &suggestions = *model.suggestions();
        // Fresh models do not request the optional recommended placeholder.
        suggestions.initialize();
        QCOMPARE(SearchModelTestAccess::defaultRequest(suggestions), quint64(0));
        SearchSuggestionModel pending(api, nullptr);
        pending.setDefaultEnabled(true);
        const auto canceled = SearchModelTestAccess::defaultPending(pending, api);
        // A response already queued before disabling must not restore promotions.
        pending.setDefaultEnabled(false);
        QCOMPARE(SearchModelTestAccess::defaultRequest(pending), quint64(0));
        SearchModelTestAccess::suggest(
            pending, canceled, R"({"promotions":[{"main_title":"迟到推荐词","subtitle":"广告"}]})");
        QVERIFY(pending.defaultKeyword().isEmpty());
        QVERIFY(pending.promotions().isEmpty());
        pending.shutdown();
        suggestions.shutdown();
        api.shutdown();
    }
    void suggestionsRejectChangedQueryClosedPopupAndOldSession()
    {
        ApiClient api;
        SearchModel model(api);
        auto &suggestions = *model.suggestions();
        QAbstractItemModelTester tester(&suggestions,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const auto payload = QByteArrayLiteral(
            R"({"groups":[{"title":"单曲","items":[{"text":"测试一"},{"text":"测试二"}]},{"title":"MV","items":[{"text":"不显示的视频建议"}]}]})");
        suggestions.setActive(true);
        suggestions.setQuery(QStringLiteral("测试"));
        QVERIFY(SearchModelTestAccess::suggestionTimerActive(suggestions));
        auto stale = SearchModelTestAccess::suggestionPending(suggestions, api);
        suggestions.setQuery(QStringLiteral("另一个词"));
        SearchModelTestAccess::suggest(suggestions, stale, payload);
        QCOMPARE(suggestions.rowCount(), 0);
        auto current = SearchModelTestAccess::suggestionPending(suggestions, api);
        SearchModelTestAccess::suggest(suggestions, current, payload);
        QCOMPARE(suggestions.rowCount(), 2);
        QCOMPARE(suggestions.textAt(0), QStringLiteral("测试一"));
        QVERIFY(suggestions.data(suggestions.index(0), SearchSuggestionModel::GroupStart).toBool());
        QVERIFY(
            !suggestions.data(suggestions.index(1), SearchSuggestionModel::GroupStart).toBool());
        QVERIFY(!suggestions.loading());
        QVERIFY(suggestions.textAt(-1).isEmpty());
        suggestions.setQuery(QStringLiteral("关闭"));
        stale = SearchModelTestAccess::suggestionPending(suggestions, api);
        suggestions.setActive(false);
        QVERIFY(!SearchModelTestAccess::suggestionTimerActive(suggestions));
        SearchModelTestAccess::suggest(suggestions, stale, payload);
        QCOMPARE(suggestions.rowCount(), 0);
        suggestions.setActive(true);
        stale = SearchModelTestAccess::suggestionPending(suggestions, api);
        api.advanceSession();
        SearchModelTestAccess::suggest(suggestions, stale, payload);
        QCOMPARE(suggestions.rowCount(), 0);
        suggestions.shutdown();
        QVERIFY(!SearchModelTestAccess::suggestionTimerActive(suggestions));
        drain(api);
    }
    void songRowsExposeVipAndQualityBadgesFromCatalogMetadata()
    {
        ApiClient api;
        SearchModel model(api);
        const auto id = SearchModelTestAccess::prepare(model, api, 1);
        const QByteArray payload = QByteArrayLiteral(
            R"({"kind":"songs","page":{"page":1,"page_size":30,"total":1,"items":[)"
            R"({"id":"32100650","hash":"B3A52A7A958BF0AED0EBFBA2E9A818B7",)"
            R"("title":"晴天","artists":[{"id":3520,"name":"周杰伦"}],)"
            R"("album_title":"叶惠美","cover_url":"","duration_ms":269000,"privilege":10,)"
            R"("metadata":{"payment_type":3,"old_copyright_code":0,"originality_code":1,)"
            R"("resources":[{"quality":"flac","hash":"0A69169202DE95AAF24A9944CCF0730D"}],)"
            R"("rights":{"quality_map":{"attr0":16}}}}]}})");
        SearchModelTestAccess::succeed(model, id, payload);
        QCOMPARE(model.count(), 1);
        const auto row = model.index(0);
        const auto tags = model.data(row, SearchModel::PrivilegeTags).toList();
        QCOMPARE(tags.size(), 1);
        QCOMPARE(tags.first().toMap().value("label").toString(), QStringLiteral("VIP"));
        QCOMPARE(model.data(row, SearchModel::QualityLabel).toString(), QStringLiteral("SQ"));
        // The page binds the proxy model, so forwarded roles must match.
        const auto projected = model.results()->index(0, 0);
        QCOMPARE(model.results()->data(projected, SearchModel::QualityLabel).toString(),
                 QStringLiteral("SQ"));
        QCOMPARE(model.results()->data(projected, SearchModel::PrivilegeTags).toList().size(), 1);
        drain(api);
    }
    void liveAnonymousSearchAndPagination()
    {
        if (qEnvironmentVariable("ECHO_LIVE_SEARCH") != QStringLiteral("1"))
            QSKIP("Opt-in anonymous read-only integration; ordinary CI stays offline");
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        tester.setUseFetchMore(false);
        for (auto kind :
             {SearchModel::Kind::Song, SearchModel::Kind::Playlist, SearchModel::Kind::Album,
              SearchModel::Kind::Artist, SearchModel::Kind::Lyric, SearchModel::Kind::Mv}) {
            model.search(QStringLiteral("周杰伦"), kind);
            QTRY_VERIFY_WITH_TIMEOUT(model.state() == SearchModel::State::Ready ||
                                         model.state() == SearchModel::State::Error,
                                     25000);
            QCOMPARE(model.state(), SearchModel::State::Ready);
            QVERIFY(model.count() > 0);
            const auto firstCount = model.count();
            if (model.hasMore()) {
                model.loadMore();
                QTRY_VERIFY_WITH_TIMEOUT(model.state() == SearchModel::State::Ready ||
                                             model.state() == SearchModel::State::Error,
                                         25000);
                QCOMPARE(model.state(), SearchModel::State::Ready);
                QVERIFY(model.count() > firstCount);
            }
            qInfo() << "Anonymous category" << kind << "visible rows" << model.count()
                    << "remote total" << model.total();
        }
        model.showDiscovery();
        QCOMPARE(model.count(), 0);
        drain(api);
    }
    void paginationErrorKeepsRowsAndEmptyPageTerminates()
    {
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto id = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 61));
        QCOMPARE(model.count(), 30);
        QCOMPARE(model.total(), 61);
        QVERIFY(model.hasMore());
        QCOMPARE(model.data(model.index(0), SearchModel::DurationText).toString(),
                 QStringLiteral("3:05"));
        id = SearchModelTestAccess::prepare(model, api, 2);
        SearchModelTestAccess::fail(model, id);
        QCOMPARE(model.count(), 30);
        QVERIFY(model.hasMore());
        QCOMPARE(model.state(), SearchModel::State::Error);
        QVERIFY(!model.errorMessage().contains(QStringLiteral("sensitive")));
        id = SearchModelTestAccess::prepare(model, api, 2);
        SearchModelTestAccess::succeed(model, id, songs(2, 30, 61));
        QCOMPARE(model.count(), 60);
        id = SearchModelTestAccess::prepare(model, api, 3);
        SearchModelTestAccess::succeed(model, id, songs(3, 0, 61));
        QCOMPARE(model.count(), 60);
        QVERIFY(!model.hasMore());
        drain(api);
    }
    void oldRequestAndOldSessionCannotRestoreResults()
    {
        ApiClient api;
        SearchModel model(api);
        const auto old = SearchModelTestAccess::prepare(model, api, 1);
        model.showDiscovery();
        const auto current = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, old, songs(1, 30, 30));
        QCOMPARE(model.count(), 0);
        SearchModelTestAccess::succeed(model, current, songs(1, 30, 30));
        QCOMPARE(model.count(), 30);
        const auto sessionRequest = SearchModelTestAccess::prepare(model, api, 2);
        api.advanceSession();
        QCOMPARE(model.count(), 0);
        SearchModelTestAccess::succeed(model, sessionRequest, songs(2, 30, 60));
        QCOMPARE(model.count(), 0);
        drain(api);
    }
    void requestCategoryOwnsResultsWithoutKindOrPageEchoApproval()
    {
        ApiClient api;
        SearchModel model(api);
        auto id = SearchModelTestAccess::prepare(model, api, 1, SearchModel::Kind::Album);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 30));
        QCOMPARE(model.state(), SearchModel::State::Ready);
        QCOMPARE(model.kind(), SearchModel::Kind::Album);
        QCOMPARE(model.count(), 30);
        id = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, id, songs(2, 35, 1));
        QCOMPARE(model.state(), SearchModel::State::Ready);
        QCOMPARE(model.count(), 35);
        QCOMPARE(model.total(), 1);
        drain(api);
    }
    void categoryCacheAndPresentationRemainIndependent()
    {
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester sourceTester(
            &model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester proxyTester(
            model.results(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        auto id = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 60));
        const auto firstId = model.results()->index(0, 0).data(SearchModel::ResourceId).toString();
        const auto lastId = model.results()->index(29, 0).data(SearchModel::ResourceId).toString();
        QCOMPARE(model.results()->indexOf(lastId), 29);
        QCOMPARE(model.results()->indexOf(QString{}), -1);
        QCOMPARE(model.results()->indexOf(QStringLiteral("missing")), -1);
        model.results()->setQuery(QStringLiteral("歌曲 29"));
        QCOMPARE(model.results()->rowCount(), 1);
        QCOMPARE(model.results()->indexOf(lastId), 0);
        QCOMPARE(model.results()->indexOf(firstId), -1);
        model.results()->toggleSort(SearchResultModel::Title);
        SearchModelTestAccess::pending(model, api, SearchModel::Kind::Album);
        model.setKind(SearchModel::Kind::Album);
        QCOMPARE(model.count(), 0);
        QCOMPARE(model.results()->query(), QString{});
        model.setKind(SearchModel::Kind::Song);
        QCOMPARE(model.count(), 30);
        QCOMPARE(model.state(), SearchModel::State::Ready);
        QCOMPARE(model.results()->query(), QStringLiteral("歌曲 29"));
        QCOMPARE(model.results()->rowCount(), 1);
        QCOMPARE(model.results()->sortDirection(), SearchResultModel::Ascending);
        model.results()->toggleSort(SearchResultModel::Title);
        QCOMPARE(model.results()->sortDirection(), SearchResultModel::Descending);
        QCOMPARE(model.results()->indexOf(lastId), 0);
        model.results()->setQuery({});
        QCOMPARE(model.results()->indexOf(
                     model.results()->index(0, 0).data(SearchModel::ResourceId).toString()),
                 0);
        model.results()->toggleSort(SearchResultModel::Title);
        QCOMPARE(model.results()->sortField(), SearchResultModel::Unsorted);
        model.showDiscovery();
        QCOMPARE(model.results()->query(), QString{});
        QCOMPARE(model.results()->rowCount(), 0);
        drain(api);
    }
    void backgroundCategoryCompletesWithoutChangingActiveRows()
    {
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const auto songRequest = SearchModelTestAccess::prepare(model, api, 1);
        const auto albumRequest =
            SearchModelTestAccess::pending(model, api, SearchModel::Kind::Album);
        model.setKind(SearchModel::Kind::Album);
        const auto payload =
            QJsonDocument(
                QJsonObject{
                    {"kind", "albums"},
                    {"page",
                     QJsonObject{{"page", 1},
                                 {"page_size", 30},
                                 {"total", 1},
                                 {"items", QJsonArray{QJsonObject{{"id", 1},
                                                                  {"title", "专辑"},
                                                                  {"artists", QJsonArray{}},
                                                                  {"published_at", "2026-01-01"},
                                                                  {"cover_url", ""}}}}}}})
                .toJson();
        SearchModelTestAccess::succeed(model, albumRequest, payload);
        QCOMPARE(model.count(), 1);
        const auto audioRequest =
            SearchModelTestAccess::pending(model, api, SearchModel::Kind::Audiobook);
        model.setKind(SearchModel::Kind::Audiobook);
        SearchModelTestAccess::succeed(model, audioRequest,
                                       QByteArray(payload).replace("专辑", "有声"));
        QCOMPARE(model.data(model.index(0), SearchModel::Title).toString(), QStringLiteral("有声"));
        model.setKind(SearchModel::Kind::Album);
        QCOMPARE(model.count(), 1);
        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        SearchModelTestAccess::succeed(model, songRequest, songs(1, 30, 30));
        QCOMPARE(model.count(), 1);
        QCOMPARE(inserts.count(), 0);
        QCOMPARE(model.data(model.index(0), SearchModel::Title).toString(), QStringLiteral("专辑"));
        model.setKind(SearchModel::Kind::Song);
        QCOMPARE(model.count(), 30);
        QCOMPARE(model.state(), SearchModel::State::Ready);
        drain(api);
    }
    void reentrantAccountChangeDefersResetAndRejectsOldData()
    {
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        connect(&model, &QAbstractItemModel::rowsInserted, &api, &ApiClient::advanceSession);
        const auto id = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 30));
        QTRY_COMPARE(model.count(), 0);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 30));
        QCOMPARE(model.count(), 0);
        drain(api);
    }
    void historyIsBoundedAndShutdownDrainsWrites()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("music.sqlite"));
        {
            StorageService storage;
            QSignalSpy ready(&storage, &StorageService::initialized);
            QSignalSpy closed(&storage, &StorageService::closed);
            storage.initialize(path);
            QTRY_COMPARE(ready.count(), 1);
            for (int i = 0; i < 25; ++i)
                storage.recordSearch(QString::number(i));
            storage.recordSearch(QStringLiteral("  7  "));
            storage.shutdown();
            QTRY_COMPARE(closed.count(), 1);
        }
        StorageService reopened;
        QSignalSpy ready(&reopened, &StorageService::initialized);
        reopened.initialize(path);
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(reopened.searchHistory().size(), 20);
        QCOMPARE(reopened.searchHistory().first(), QStringLiteral("7"));
        QVERIFY(!reopened.searchHistory().contains(QStringLiteral("0")));
        reopened.removeSearch(QStringLiteral("7"));
        QTRY_COMPARE(reopened.searchHistory().first(), QStringLiteral("24"));
        reopened.clearSearches();
        QTRY_VERIFY(reopened.searchHistory().isEmpty());
        QSignalSpy closed(&reopened, &StorageService::closed);
        reopened.shutdown();
        QTRY_COMPARE(closed.count(), 1);
    }
    void reentrantRowObserverQueuesReset()
    {
        ApiClient api;
        SearchModel model(api);
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        connect(&model, &QAbstractItemModel::rowsInserted, &model, [&] { model.showDiscovery(); });
        const auto id = SearchModelTestAccess::prepare(model, api, 1);
        SearchModelTestAccess::succeed(model, id, songs(1, 30, 30));
        QCOMPARE(model.count(), 30);
        QTRY_COMPARE(model.count(), 0);
        QCOMPARE(model.state(), SearchModel::State::Idle);
        drain(api);
    }
};
QTEST_GUILESS_MAIN(SearchModelTest)
#include "SearchModelTest.moc"
