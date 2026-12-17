#include "PluginRuntimeTest.h"
#include "PluginRuntimeEcosystemFixture.h"
#include "EchoPluginKugou.h"
namespace EchoMusic
{
// Deterministic delivery/control-flow probes. Commands still enter the actual
// Rust FFI; these payloads are not evidence of a provider's wire acceptance.
class ApiClientTestAccess
{
public:
    static quint64 pending(ApiClient &api, const QString &operation)
    {
        for (auto i = api.m_pending.begin(); i != api.m_pending.end(); ++i)
            if (i->request.value("operation") == operation)
                return i.key();
        return 0;
    }
    static QJsonObject request(ApiClient &api, quint64 id)
    {
        return api.m_pending.value(id).request;
    }
    static void complete(ApiClient &api, quint64 id, const QByteArray &payload)
    {
        api.deliver(id, api.m_revision, 0, payload);
    }
    static void challenge(ApiClient &api, quint64 id)
    {
        api.deliver(id, api.m_revision, 5,
                    R"({"kind":"challenge","challenge":{"event_id":"fixture-event"}})");
    }
    static quint64 active(ApiClient &api)
    {
        return api.m_activeVerification;
    }
    static bool suspended(ApiClient &api, quint64 id)
    {
        return api.m_suspended.contains(id);
    }
    static void verified(ApiClient &api, const QString &event)
    {
        const auto active = api.m_suspended.value(api.m_activeVerification);
        if (active.eventId == event) {
            api.retryVerifiedEvent(active);
            return;
        }
        for (const auto &pending : std::as_const(api.m_suspended))
            if (pending.eventId == event) {
                const auto original = pending;
                api.retryVerifiedEvent(original);
                return;
            }
        qFatal("Verification fixture has no suspended request");
    }
};
} // namespace EchoMusic
void PluginRuntimeTest::ecosystemBusinessRequestsAndSharedVerification()
{
    Host host;
    QVERIFY(host.api.setNetworkTransport(1));
    QVERIFY(host.api.initializeRuntime());
    QVERIFY(host.api.setAccount(42, "fixture-token", "fixture-refresh"));
    auto *scope = ecosystem(host, "");
    QVERIFY(scope);
    QList<QJSValue> catalogRoots;
    for (const auto &method : EchoPluginKugou::methods()) {
        auto *invalid = scope->kugou()->request(method, {{"__unknown", true}});
        catalogRoots.append(host.engine.newQObject(invalid));
        QCOMPARE(invalid->state(), EchoPluginOperation::Failed);
        QCOMPARE(invalid->errorCode(), "InvalidArgument");
    }
    auto *search = scope->kugou()->request(
        "search", {{"kind", "song"}, {"keyword", "音乐"}, {"page", 2}, {"pageSize", 20}});
    auto keep = host.engine.newQObject(search);
    QCOMPARE(search->state(), EchoPluginOperation::Running);
    auto id = ApiClientTestAccess::pending(host.api, "search");
    QVERIFY(id);
    auto request = ApiClientTestAccess::request(host.api, id);
    QCOMPARE(request.value("query").toObject().value("keyword").toString(), "音乐");
    QCOMPARE(request.value("identity").toObject().value("userid").toInteger(), qint64(42));
    ApiClientTestAccess::complete(
        host.api, id, R"({"kind":"songs","page":{"page":2,"page_size":20,"total":0,"items":[]}})");
    QCOMPARE(search->state(), EchoPluginOperation::Succeeded);
    QVERIFY(!search->result().toMap().contains("identity"));
    auto *special = scope->kugou()->request("playlistDetails",
                                            {{"creatorId", "589524259"}, {"specialId", "8266680"}});
    catalogRoots.append(host.engine.newQObject(special));
    const auto specialRequest = ApiClientTestAccess::pending(host.api, "playlist_detail");
    QVERIFY(specialRequest);
    const auto body = ApiClientTestAccess::request(host.api, specialRequest);
    QCOMPARE(body["query"].toObject(),
             (QJsonObject{{"creator_id", 589524259}, {"special_id", 8266680}}));
    QCOMPARE(body["identity"].toObject()["userid"].toInteger(), 42);
    ApiClientTestAccess::complete(host.api, specialRequest,
                                  R"([{"global_id":"collection_3_589524259_26_0"}])");
    QCOMPARE(special->state(), EchoPluginOperation::Succeeded);
    for (const auto &invalid :
         {QVariantMap{{"specialId", "8266680"}},
          QVariantMap{{"ids", QVariantList{"global"}}, {"creatorId", "1"}, {"specialId", "2"}}}) {
        auto *op = scope->kugou()->request("playlistDetails", invalid);
        catalogRoots.append(host.engine.newQObject(op));
        QCOMPARE(op->errorCode(), "InvalidArgument");
    }
    auto *images = scope->kugou()->request(
        "audioImages",
        {{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')},
                                                {"audioId", "9007199254740993"},
                                                {"albumAudioId", "32042818"},
                                                {"filename", "歌手 - 歌曲, live"}}}}});
    auto imagesRoot = host.engine.newQObject(images);
    QCOMPARE(images->state(), EchoPluginOperation::Running);
    const auto imagesId = ApiClientTestAccess::pending(host.api, "images_audio");
    QVERIFY(imagesId);
    const auto imagesRequest = ApiClientTestAccess::request(host.api, imagesId);
    const auto imagesQuery = imagesRequest.value("query").toObject();
    QCOMPARE(imagesQuery.value("count").toInt(), 5);
    const auto resource = imagesQuery.value("resources").toArray()[0].toObject();
    QCOMPARE(resource.value("audio_id").toInteger(), qint64(9007199254740993LL));
    QCOMPARE(resource.value("filename").toString(), "歌手 - 歌曲, live");
    QCOMPARE(imagesRequest.value("identity").toObject().value("userid").toInteger(), qint64(0));
    QVERIFY(imagesRequest.value("identity").toObject().value("token").toString().isEmpty());
    ApiClientTestAccess::complete(
        host.api, imagesId,
        R"([[{"artist_id":"9007199254740993","images":{"3":[{"url":"https://example.com/portrait.jpg"}]}}],[]])");
    QCOMPARE(images->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(images->result().toList().size(), 2);
    QVERIFY(images->result().toList()[1].toList().isEmpty());
    auto *cancelImages = scope->kugou()->request(
        "audioImages", {{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')}}}}});
    auto cancelImagesRoot = host.engine.newQObject(cancelImages);
    cancelImages->cancel();
    QCOMPARE(cancelImages->state(), EchoPluginOperation::Canceled);
    QCOMPARE(ApiClientTestAccess::pending(host.api, "images_audio"), quint64(0));
    for (const auto &invalid : QVariantList{
             QVariantMap{{"resources", QVariantList{}}},
             QVariantMap{{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')},
                                                                {"unknown", true}}}}},
             QVariantMap{{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')}}}},
                         {"count", 51}}}) {
        auto *rejected = scope->kugou()->request("audioImages", invalid.toMap());
        catalogRoots.append(host.engine.newQObject(rejected));
        QCOMPARE(rejected->errorCode(), "InvalidArgument");
    }
    auto *history = scope->kugou()->request("userHistory", {{"cursor", "fixture-cursor"}});
    auto historyRoot = host.engine.newQObject(history);
    const auto historyId = ApiClientTestAccess::pending(host.api, "user_history");
    QVERIFY(historyId);
    QCOMPARE(ApiClientTestAccess::request(host.api, historyId)
                 .value("query")
                 .toObject()
                 .value("bp")
                 .toString(),
             QString("fixture-cursor"));
    ApiClientTestAccess::complete(
        host.api, historyId,
        R"({"user_id":"9007199254741005","cursor":"next-cursor","finished":false,"has_more":true,"items":[{"song_id":"9007199254740993","name":"示例歌曲","artist":"示例歌手","album":"示例专辑","album_id":"9007199254740995","audio_id":"9007199254740997","hash":"0123456789abcdef0123456789abcdef","cover":null,"duration_ms":272457,"bitrate":128,"play_count":7,"last_played_at":1760000000}]})");
    QCOMPARE(history->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(history->result().toMap().value("cursor").toString(), QString("next-cursor"));
    // Read the actual scriptResult property in the owning JS engine, not a
    // QVariant::toString() that could hide the public value's original type.
    host.engine.globalObject().setProperty("historyProbe", historyRoot);
    QCOMPARE(js(host, "typeof historyProbe.result.items[0].song_id").toString(), "string");
    QCOMPARE(js(host, "historyProbe.result.items[0].song_id").toString(), "9007199254740993");
    QVERIFY(js(host, "Array.isArray(historyProbe.result.items)").toBool());
    // The cursor limit is enforced in UTF-8 bytes at the plugin boundary, before
    // the backend; an overlong value is an argument error, not Unavailable.
    for (const auto &cursor : {QString(5000, QLatin1Char('a')), QString(1366, QChar(0x4e2d))}) {
        auto *longCursor = scope->kugou()->request("userHistory", {{"cursor", cursor}});
        catalogRoots.append(host.engine.newQObject(longCursor));
        QCOMPARE(longCursor->state(), EchoPluginOperation::Failed);
        QCOMPARE(longCursor->errorCode(), "InvalidArgument");
        QCOMPARE(ApiClientTestAccess::pending(host.api, "user_history"), quint64(0));
    }
    for (const auto &cursor : {QString(), QString(4096, QLatin1Char('a')),
                               QString(1365, QChar(0x4e2d)) + QLatin1Char('a')}) {
        auto *accepted = scope->kugou()->request("userHistory", {{"cursor", cursor}});
        catalogRoots.append(host.engine.newQObject(accepted));
        QCOMPARE(accepted->state(), EchoPluginOperation::Running);
        const auto acceptedId = ApiClientTestAccess::pending(host.api, "user_history");
        QVERIFY(acceptedId);
        const auto query =
            ApiClientTestAccess::request(host.api, acceptedId).value("query").toObject();
        QCOMPARE(query.contains("bp"), !cursor.isEmpty());
        QCOMPARE(query.value("bp").toString(), cursor);
        accepted->cancel();
    }
    auto *unknownHistory = scope->kugou()->request("userHistory");
    auto unknownRoot = host.engine.newQObject(unknownHistory);
    const auto unknownId = ApiClientTestAccess::pending(host.api, "user_history");
    QVERIFY(unknownId);
    ApiClientTestAccess::complete(
        host.api, unknownId,
        R"({"user_id":"42","cursor":"next","finished":null,"has_more":null,"items":[{"song_id":"123","play_count":null}]})");
    host.engine.globalObject().setProperty("historyProbe", unknownRoot);
    QVERIFY(js(host, "historyProbe.result.finished === null && historyProbe.result.has_more === "
                     "null && historyProbe.result.items[0].play_count === null")
                .toBool());
    host.engine.globalObject().deleteProperty("historyProbe");
    auto *lyric =
        scope->kugou()->request("lyric", {{"id", "fixture-lyric"}, {"accessKey", "fixture-key"}});
    auto lyricRoot = host.engine.newQObject(lyric);
    const auto lyricId = ApiClientTestAccess::pending(host.api, "lyric");
    QVERIFY(lyricId);
    ApiClientTestAccess::complete(
        host.api, lyricId,
        QJsonDocument(
            QJsonObject{
                {"format", "lrc"},
                {"encoding", "base64"},
                {"content", QString::fromLatin1(
                                QByteArray("[00:01][00:03]Repeated\n[00:02]Verse").toBase64())}})
            .toJson());
    QTRY_COMPARE(lyric->state(), EchoPluginOperation::Succeeded);
    const auto normalized = lyric->result().toMap();
    QVERIFY(normalized.contains("scrollable"));
    QCOMPARE(normalized.value("lines").toList().size(), 3);
    QCOMPARE(normalized.value("lines").toList()[2].toMap().value("start_ms").toLongLong(), 3000);
    auto *metadata =
        scope->kugou()->request("songMetadata", {{"ids", QVariantList{"9007199254740993"}}});
    auto metadataRoot = host.engine.newQObject(metadata);
    auto metadataId = ApiClientTestAccess::pending(host.api, "krm_audio");
    QVERIFY(metadataId);
    QCOMPARE(ApiClientTestAccess::request(host.api, metadataId)
                 .value("query")
                 .toObject()
                 .value("album_audio_ids")
                 .toArray()
                 .first()
                 .toInteger(),
             qint64(9007199254740993LL));
    QVERIFY(metadata->state() == EchoPluginOperation::Running);
    metadata->cancel();
    auto *identity = scope->kugou()->request("userInfo");
    auto identityRoot = host.engine.newQObject(identity);
    auto identityId = ApiClientTestAccess::pending(host.api, "user_info");
    QVERIFY(identityId);
    ApiClientTestAccess::complete(host.api, identityId, R"({"id":9007199254740993})");
    QCOMPARE(identity->result().toMap().value("id").toString(), "9007199254740993");
    auto *bad = scope->kugou()->request(
        "search", {{"kind", "invalid"}, {"keyword", "x"}, {"userid", 1}, {"token", "override"}});
    auto badRoot = host.engine.newQObject(bad);
    QCOMPARE(bad->state(), EchoPluginOperation::Failed);
    auto *write =
        scope->kugou()->request("createPlaylist", {{"title", "P0 fixture"}, {"isPrivate", true}});
    auto writeRoot = host.engine.newQObject(write);
    QCOMPARE(write->state(), EchoPluginOperation::Running);
    auto writeId = ApiClientTestAccess::pending(host.api, "playlist_add");
    QVERIFY(writeId);
    write->cancel();
    QCOMPARE(write->state(), EchoPluginOperation::Canceled);
    QCOMPARE(ApiClientTestAccess::pending(host.api, "playlist_add"), quint64(0));
    auto *challenge = scope->kugou()->request("searchHot");
    auto challengeRoot = host.engine.newQObject(challenge);
    auto challenged = ApiClientTestAccess::pending(host.api, "search_hot");
    QVERIFY(challenged);
    ApiClientTestAccess::challenge(host.api, challenged);
    QVERIFY(host.verification.open());
    QCOMPARE(ApiClientTestAccess::active(host.api), challenged);
    auto *explicitProof = scope->kugou()->verify("fixture-event");
    auto explicitRoot = host.engine.newQObject(explicitProof);
    QCOMPARE(explicitProof->state(), EchoPluginOperation::Running);
    explicitProof->cancel();
    QCOMPARE(explicitProof->state(), EchoPluginOperation::Canceled);
    QVERIFY(ApiClientTestAccess::suspended(host.api, challenged));
    QVERIFY(host.verification.open());
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Account
ApplicationWindow {id:win;required property VerificationService verification;width:700;height:500;visible:true;VerificationOverlay {anchors.fill:parent;service:win.verification}})",
                                  {{"verification", QVariant::fromValue(&host.verification)}});
    QVERIFY(window);
    challenge->cancel();
    QVERIFY(!host.verification.open());
    auto *standalone = scope->kugou()->verify("standalone-event");
    auto standaloneRoot = host.engine.newQObject(standalone);
    QTRY_VERIFY(host.verification.open());
    ApiClientTestAccess::verified(host.api, "standalone-event");
    QCOMPARE(standalone->state(), EchoPluginOperation::Succeeded);
    QVERIFY(standalone->result().toMap().value("verified").toBool());
    auto *login = scope->kugou()->verify("session-bound-login");
    auto loginRoot = host.engine.newQObject(login);
    QTRY_VERIFY(host.verification.open());
    QVERIFY(host.api.awaitLoginVerification(ApiClientTestAccess::active(host.api)));
    QCOMPARE(login->state(), EchoPluginOperation::Failed);
    QCOMPARE(login->errorCode(), "login_required");
    auto *old = scope->kugou()->request("userInfo");
    auto *oldImages = scope->kugou()->request(
        "audioImages", {{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')}}}}});
    auto oldImagesRoot = host.engine.newQObject(oldImages);
    auto oldRoot = host.engine.newQObject(old);
    QCOMPARE(old->state(), EchoPluginOperation::Running);
    QSignalSpy accountChanged(scope->kugou(), &EchoPluginKugou::accountChanged);
    host.api.setAccount(43, "another-token");
    QTRY_COMPARE(oldImages->state(), EchoPluginOperation::Canceled);
    QCOMPARE(ApiClientTestAccess::pending(host.api, "images_audio"), quint64(0));
    QTRY_VERIFY(!accountChanged.isEmpty());
    QCOMPARE(scope->kugou()->account().value("userId").toString(), "43");
    QCOMPARE(old->state(), EchoPluginOperation::Canceled);
    auto *current = scope->kugou()->request("userInfo");
    auto currentRoot = host.engine.newQObject(current);
    auto currentId = ApiClientTestAccess::pending(host.api, "user_info");
    QVERIFY(currentId);
    QCOMPARE(ApiClientTestAccess::request(host.api, currentId)
                 .value("identity")
                 .toObject()
                 .value("userid")
                 .toInteger(),
             qint64(43));
    auto *retiredImages = scope->kugou()->request(
        "audioImages", {{"resources", QVariantList{QVariantMap{{"hash", QString(32, 'a')}}}}});
    auto retiredImagesRoot = host.engine.newQObject(retiredImages);
    QCOMPARE(retiredImages->state(), EchoPluginOperation::Running);
    host.runtime.setEnabled(host.runtime.installationForId("ecosystem"), false);
    QTRY_COMPARE(current->state(), EchoPluginOperation::Canceled);
    QTRY_COMPARE(retiredImages->state(), EchoPluginOperation::Canceled);
    QCOMPARE(ApiClientTestAccess::pending(host.api, "images_audio"), quint64(0));
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("ecosystem")),
                 PluginRuntime::Disabled);
    QCOMPARE(ApiClientTestAccess::pending(host.api, "user_info"), quint64(0));
}

void PluginRuntimeTest::pluginOptionalBusinessResponses()
{
    Host host;
    QVERIFY(host.api.setNetworkTransport(1));
    QVERIFY(host.api.initializeRuntime());
    auto *scope = ecosystem(host, "");
    QVERIFY(scope);
    const QVariantMap args{{"albumAudioId", "64507176"}, {"albumId", "509214"}};
    auto check = [&](const QString &method, const QString &operation, const QVariantMap &parameters,
                     const QByteArray &payload) {
        auto *op = scope->kugou()->request(method, parameters);
        host.engine.globalObject().setProperty("reply", host.engine.newQObject(op));
        const auto request = ApiClientTestAccess::pending(host.api, operation);
        QVERIFY(request);
        ApiClientTestAccess::complete(host.api, request, payload);
        if (payload == "bad") {
            QCOMPARE(op->errorCode(), "InvalidResponse");
            return;
        }
        QCOMPARE(op->state(), EchoPluginOperation::Succeeded);
        if (payload.trimmed() == "null")
            QVERIFY(js(host, "reply.result === null").toBool());
        else if (payload == "42")
            QVERIFY(js(host, "reply.result === 42").toBool());
        else
            QVERIFY(js(host, "Array.isArray(reply.result.urls) && reply.result.urls.length === 2")
                        .toBool());
    };
    check("albumDynamicCover", "album_dycover", args, "null");
    check("albumDetail", "album_detail", {{"albumId", "509214"}}, " null\n");
    check("artistDetail", "artist_detail", {{"artistId", "123"}}, "null");
    check("albumDynamicCover", "album_dycover", args, R"({"album_id":"509214","urls":["a","b"]})");
    check("albumDynamicCover", "album_dycover", args, "bad");
    const QVariantMap byHash{{"hash", QString(32, 'a')}};
    check("commentCount", "comment_count", byHash, "null");
    check("commentCount", "comment_count", byHash, "42");
    check("commonHeadphoneEffect", "effects_match", {}, "null");
    check("videoUrl", "video_url", byHash, "null");
}
