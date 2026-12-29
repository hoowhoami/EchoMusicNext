#include "DetailsService.h"
#include "AccountService.h"
#include "SharingCommands.h"
#include <algorithm>
#include "CommentExtent.h"
#include "CacheCost.h"
#include "BarrageController.h"
#include "ArtistDetailService.h"
#include "AlbumDetailService.h"
#include "PlaylistDetailService.h"
#include "ShellController.h"
#include "ShellSettings.h"
#include "ThemeStore.h"
#include "QmlImageNetworkFactory.h"
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMimeData>
#include "NetworkPreferences.h"
#include "WindowController.h"
#include "NativeWindow.h"
#include "RenderedInk.h"
#include <QFileInfo>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QVideoFrame>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTimer>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QAbstractItemModelTester>
#include <QDir>
#include <QImage>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQmlIncubationController>
#include <QQuickItem>
#include <QQuickWindow>
#include <QQuickImageProvider>
#include <QNativeGestureEvent>
#include <QWheelEvent>
#include <cmath>
#include <QPersistentModelIndex>
#include "SettingsStore.h"
#include <QStyleHints>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <QtMath>
#include <ctime>
#include <functional>
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#endif
using namespace EchoMusic;
namespace EchoMusic
{
class ArtistDetailContextTestAccess
{
public:
    static void ready(ArtistDetailContext &context, const QString &avatar)
    {
        context.m_detail = {{"id", 3520}, {"name", "Artist"}, {"avatar_url", avatar}};
        emit context.changed();
    }
};
class AlbumDetailContextTestAccess
{
public:
    static void ready(AlbumDetailContext &context, const QString &cover = {})
    {
        context.m_detail = {{"id", "960399"}, {"title", "专辑 Album"}};
        if (!cover.isEmpty())
            context.m_detail["cover_url"] = cover;
        context.m_complete = true;
        emit context.changed();
    }
};
class PlaylistDetailContextTestAccess
{
public:
    static void ready(PlaylistDetailContext &context, const QString &cover = {})
    {
        context.m_detail = {{"global_id", "141134598"},
                            {"title", "歌单 Playlist"},
                            {"creator_name", "歌手 Artist"}};
        if (!cover.isEmpty())
            context.m_detail["cover_url"] = cover;
        context.m_complete = true;
        emit context.changed();
    }
};
class ApiClientTestAccess
{
public:
    static QMap<quint64, QString> operations(ApiClient &api)
    {
        QMap<quint64, QString> result;
        for (auto it = api.m_pending.cbegin(); it != api.m_pending.cend(); ++it)
            result.insert(it.key(), it->request.value("operation").toString());
        return result;
    }
};
class PlaybackServiceTestAccess
{
public:
    static void hold(PlaybackService &p)
    {
        p.m_ready = false;
    }
    static void current(PlaybackService &p)
    {
        p.m_track =
            PlaybackTrack::fromDomain({{"id", "32042818"},
                                       {"hash", "105A2705BEEE36A8BED029A8E1A6311D"},
                                       {"title", "龙战骑士"},
                                       {"album_id", "960399"},
                                       {"artists", QJsonArray{QJsonObject{{"name", "周杰伦"}}}}});
        emit p.changed();
    }
};
class DetailsTestAccess
{
public:
    static void poster(MvDetailContext &context, const QString &url)
    {
        context.m_detail["cover_url"] = url;
        emit context.changed();
    }
    static void verifySharedCommentSource(CommentsController &c)
    {
        auto source = row(1);
        source.insert("content", QString(4096, QChar(0x4e2d)));
        source.insert("unknown", QJsonObject{{"nested", QJsonArray{QJsonValue::Null, false}}});
        c.stream("all").rows = {source};
        c.rebuild();
        QCOMPARE(c.model()->rowCount(), 1);
        const auto &projection = c.m_model.m_rows.first();
        QCOMPARE(projection.value("source").value<QJsonObject>(), source);
        const auto decorations = projection.value("entry").value<QJsonObject>();
        QVERIFY(!decorations.contains("content"));
        QVERIFY(!decorations.contains("body"));
        QVERIFY(jsonValueCost(decorations) * 4 < jsonValueCost(source));
        const auto visible = c.model()->data(c.model()->index(0), CommentsModel::Entry).toMap();
        QCOMPARE(visible.value("content").toString(), source.value("content").toString());
        QCOMPARE(QJsonObject::fromVariantMap(visible.value("unknown").toMap()),
                 source.value("unknown").toObject());
        QCOMPARE(c.m_model.geometryEntry(0).value("content").toString(),
                 source.value("content").toString());
    }
    static void finishDetailReads(SongDetailContext &c)
    {
        c.cancel();
        c.startComments();
    }
    static QJsonObject row(int id, bool own = false)
    {
        return {{"id", QString::number(id)},
                {"resource_id", "154262"},
                {"category_id", "2364"},
                {"resource_name", "开发验证歌曲"},
                {"content",
                 id == 1 ? QStringLiteral("中文评论与 Latin glyph alignment。\n第二行包含表情 "
                                          "🎵，保留换行与完整内容。")
                         : QStringLiteral("评论 %1 · Native virtual list").arg(id)},
                {"user_name", QStringLiteral("用户 Artist %1").arg(id)},
                {"user_id", own ? "42" : "77"},
                {"created_at", "2026-10-18 12:30:00"},
                {"location", "北京"},
                {"reply_count", id == 1 ? 10 : 0},
                {"reply_code", 0},
                {"likes", QJsonObject{{"count", id * 3}}},
                {"images", QJsonArray{}},
                {"membership", QJsonObject{}},
                {"identity", QJsonObject{}}};
    }
    static void comments(CommentsController &c, int count = 1000, const QString &key = "all")
    {
        QJsonArray rows;
        for (int i = 1; i <= count; ++i)
            rows.append(row(i, i == 1));
        auto &s = c.stream(key);
        s.rows = rows;
        s.loaded = true;
        s.more = false;
        s.total = count;
        c.m_categories = {QJsonObject{{"id", 1}, {"label", "音乐故事"}, {"cnt", 72}}};
        c.m_words = {QJsonObject{{"content", "思绪"}, {"count", 300}}};
        c.m_category = "1";
        c.m_word = "思绪";
        c.rebuild();
        emit c.changed();
    }
    static void styledThread(CommentsController &c)
    {
        comments(c, 0);
        auto root = row(1);
        root["user_name"] = QStringLiteral("竖");
        root["content"] = QStringLiteral("没看懂的是搞笑图片，看懂了就是童年");
        root["created_at"] = "2021-06-12 22:32:48";
        root["location"] = "";
        root["reply_count"] = 2;
        root["likes"] = QJsonObject{{"count", 1307}};
        auto first = row(2);
        first["user_name"] = QStringLiteral("没有尽头");
        first["content"] =
            QStringLiteral("小时候的你我他[微笑][微笑]//@清风:没看懂的是搞笑图片，看懂了就是童年");
        first["parent_id"] = "1";
        first["reply_code"] = 1;
        first["created_at"] = "2021-06-30 10:45:03";
        first["location"] = "";
        first["likes"] = QJsonObject{{"count", 67}};
        auto second = row(3);
        second["content"] = QStringLiteral("保留换行与 <b>原文</b> & 空格  ").repeated(10);
        second["parent_id"] = "1";
        second["reply_code"] = 1;
        second["created_at"] = "2021-07-21 20:46:06";
        auto &stream = c.stream("all");
        stream.rows = {root, row(4)};
        stream.total = 2;
        auto &floor = c.stream("thread:1");
        floor.rows = {first, second};
        floor.loaded = floor.expanded = true;
        floor.more = false;
        floor.total = 2;
        c.rebuild();
        emit c.changed();
    }
    static void indexHistory(SongDetailContext &c)
    {
        const QVariantList days{QVariantMap{{"date", "2026-12-19"}, {"position", 320}},
                                QVariantMap{{"date", "2026-12-18"}, {"position", 330}}};
        c.m_index["charts"] = QVariantList{
            QVariantMap{{"name", "酷狗TOP500"}, {"history", days}, {"appearances", 1330}},
            QVariantMap{{"name", "酷狗飙升榜"}, {"history", days}},
            QVariantMap{{"name", "百万收藏榜"}, {"appearances", 298}, {"best", 6}}};
        c.m_index["points"] = QVariantList{QVariantMap{{"timestamp", 1795190400}, {"index", 23.}},
                                           QVariantMap{{"timestamp", 1795276800}, {"index", 18.}},
                                           QVariantMap{{"timestamp", 1797696000}, {"index", 19.}}};
        c.m_index["summary"] = QVariantMap{{"index", 25454.05}, {"rank", 156}, {"listeners", 99}};
        emit c.indexChanged();
        emit c.rankingsChanged();
    }
    static void achievements(SongDetailContext &c)
    {
        c.m_ranking = {
            {"info", QJsonArray{QJsonObject{{"platform", 1}, {"platform_name", "酷狗音乐"}},
                                QJsonObject{{"platform", 2}, {"platform_name", "QQ音乐"}}}}};
        c.m_rankingDetails = {
            {"list", QJsonArray{QJsonObject{{"platform", 2}, {"name", "飙升榜"}},
                                QJsonObject{{"platform", 1}, {"name", "飙升榜"}},
                                QJsonObject{{"platform", 1},
                                            {"name", "TOP500榜"},
                                            {"count", 1319},
                                            {"top_ranking", 9}},
                                QJsonObject{{"platform", 1}, {"name", "潜力榜"}}}}};
        emit c.rankingsChanged();
    }
    static void seed(SongDetailContext &c, const QString &cover = {})
    {
        c.m_mix = 32042818;
        c.m_hash = "105A2705BEEE36A8BED029A8E1A6311D";
        c.m_detail = {{"title", "无奈的思绪 · Song Details"},
                      {"artist", "歌手 Artist"},
                      {"artist_id", 3520},
                      {"album", "专辑 Album"},
                      {"album_id", "960399"},
                      {"favorite_count", 42561},
                      {"comment_count", 12345},
                      {"ranking_summary", "见证歌曲的每一次登榜"}};
        if (!cover.isEmpty())
            c.m_detail["cover_url"] = cover;
        c.m_qualities = {"HQ", "SQ", "Hi-Res"};
        c.m_ranking = {{"info", QJsonArray{QJsonObject{{"platform", 1},
                                                       {"platform_name", "酷狗音乐榜"},
                                                       {"ranking_num", 3},
                                                       {"ranking_times", 12},
                                                       {"last_time", "2026-10-18"}}}}};
        c.m_rankingDetails = {{"list", QJsonArray{QJsonObject{{"platform", 1},
                                                              {"name", "飙升榜"},
                                                              {"platform_name", "酷狗音乐"},
                                                              {"count", 12},
                                                              {"top_ranking", 1}}}}};
        emit c.rankingsChanged();
        c.m_track = {{"id", "32042818"},
                     {"title", "无奈的思绪"},
                     {"hash", c.m_hash},
                     {"artists", QJsonArray{QJsonObject{{"name", "歌手 Artist"}}}},
                     {"album_id", "960399"}};
        c.updateSong();
        c.m_loaded = true;
        comments(c.m_comments);
    }
    static void variedComments(CommentsController &c, int count)
    {
        comments(c, count);
        auto &s = c.stream("all");
        for (int i = 0; i < s.rows.size(); ++i) {
            auto entry = s.rows[i].toObject();
            entry["content"] = QString("短句中文 Artist\n").repeated(1 + i % 9);
            s.rows[i] = entry;
        }
        singers(c);
        c.rebuild();
    }
    static void navigation(SongDetailContext &c, const QJsonValue &artist, const QJsonValue &album)
    {
        c.m_detail["artist_id"] = artist;
        c.m_detail["album_id"] = album;
        emit c.changed();
    }
    static void albumName(SongDetailContext &c, const QString &name)
    {
        c.m_detail["album"] = name;
        emit c.changed();
    }
    static void artists(SongDetailContext &c, const QJsonArray &artists)
    {
        c.m_detail["artists"] = artists;
        emit c.changed();
    }
    static void metadata(SongDetailContext &c, const QJsonObject &value)
    {
        constexpr quint64 id = 999001;
        c.m_pending.insert(id, {SongDetailContext::Metadata, c.m_api.sessionRevision(), c.m_epoch});
        c.accept(id, QJsonDocument(QJsonArray{value}).toJson());
    }
    static void seed(MvDetailContext &c)
    {
        QJsonArray sources{QJsonObject{{"hash", "00000000000000000000000000000001"},
                                       {"quality", "sd"},
                                       {"codec", "H.264"},
                                       {"width", 768},
                                       {"height", 432},
                                       {"size_bytes", 21549465},
                                       {"bit_rate", 637865}},
                           QJsonObject{{"hash", "00000000000000000000000000000002"},
                                       {"quality", "sd"},
                                       {"codec", "H.265"},
                                       {"size_bytes", 13098344},
                                       {"bit_rate", 388093}}};
        c.m_versions = {QJsonObject{{"id", 33958},
                                    {"title", "无奈的思绪 · MV"},
                                    {"artist", "歌手 Artist"},
                                    {"duration_ms", 270003},
                                    {"published_at", "2008-10-15"},
                                    {"play_count", 1240542},
                                    {"collection_count", 4357},
                                    {"download_count", 81197},
                                    {"recommendation_code", 1},
                                    {"sources", sources},
                                    {"tags", QJsonArray{QJsonObject{{"tag_name", "流行"}}}}},
                        QJsonObject{{"id", 756652}, {"title", "第二个版本"}, {"sources", sources}}};
        c.m_version = 0;
        c.applyVersion();
    }
    static void pending(CommentsController &c, quint64 id, const QString &key = "all",
                        quint32 page = 1)
    {
        auto &s = c.stream(key);
        c.m_pending.insert(id, {CommentsController::Operation::List,
                                key,
                                {},
                                c.m_epoch,
                                s.revision,
                                c.m_api.sessionRevision(),
                                page});
    }
    static void singers(CommentsController &c)
    {
        auto entry = row(9001);
        entry["user_name"] = "歌手 Artist";
        entry["content"] = "歌手说 · 与每一位听众分享音乐。";
        entry["reply_count"] = 1;
        c.stream("all").singerRows = {entry};
        c.rebuild();
        emit c.changed();
    }
    static void accept(CommentsController &c, quint64 id, const QJsonObject &v)
    {
        c.accept(id, QJsonDocument(v).toJson());
    }
    static void feedMutation(CommentsController &c, quint64 id, const QString &draft)
    {
        c.m_pending.insert(id, {CommentsController::Operation::Send,
                                {},
                                draft,
                                c.m_epoch,
                                0,
                                c.m_api.sessionRevision(),
                                0});
    }
    static void release(MvDetailContext &c)
    {
        c.releasePlayer();
    }
    static void choices(MvDetailContext &c)
    {
        c.m_versions = {QJsonObject{{"sources", QJsonArray{QJsonObject{{"hash", "high-hevc"},
                                                                       {"codec", "H.265"},
                                                                       {"quality", "fhd"},
                                                                       {"width", 3840},
                                                                       {"height", 2160}},
                                                           QJsonObject{{"hash", "compatible-h264"},
                                                                       {"codec", "H.264"},
                                                                       {"quality", "hd"},
                                                                       {"width", 1920},
                                                                       {"height", 1080},
                                                                       {"bit_rate", 3000000}},
                                                           QJsonObject{{"hash", "COMPATIBLE-H264"},
                                                                       {"codec", "MKV"},
                                                                       {"quality", "hd"},
                                                                       {"size_bytes", 123}}}}}};
        c.m_version = 0;
        c.applyVersion();
    }
    static void sources(MvDetailContext &c, const QJsonArray &sources)
    {
        c.m_versions = {QJsonObject{{"sources", sources}}};
        c.m_version = 0;
        c.applyVersion();
    }
    static void open(MvDetailContext &c, const QString &url)
    {
        c.openPlayer(url);
    }
};
} // namespace EchoMusic
namespace
{
QQuickItem *visual(QQuickItem *item, const QString &name, bool includeHidden = false)
{
    if (item->objectName() == name && (includeHidden || item->isVisible()))
        return item;
    for (auto *child : item->childItems())
        if (auto *found = visual(child, name, includeHidden))
            return found;
    return nullptr;
}
int visualCount(QQuickItem *item, const QString &name)
{
    int count = item->objectName() == name && item->isVisible() ? 1 : 0;
    for (auto *child : item->childItems())
        count += visualCount(child, name);
    return count;
}
QQuickItem *visualInBounds(QQuickItem *item, const QString &name, const QRectF &sceneBounds)
{
    if (item->objectName() == name && item->isVisible() &&
        sceneBounds.contains(item->mapToScene(QPointF(item->width() / 2, item->height() / 2))))
        return item;
    for (auto *child : item->childItems())
        if (auto *found = visualInBounds(child, name, sceneBounds))
            return found;
    return nullptr;
}
QQuickItem *interact(QQuickWindow *window, const std::function<QQuickItem *()> &resolve, bool press)
{
    QPointer<QQuickItem> target = resolve();
    if (target && target->window())
        window = target->window();
    if (!Test::prepareNativeInput(window)) {
        QTest::qFail("Native interaction window must be active", __FILE__, __LINE__);
        return nullptr;
    }
    QRectF previous;
    QPoint previousOrigin;
    QPointer<QQuickItem> previousTarget;
    int stable = 0;
    bool settled = false;
    for (int turn = 0; turn < 60; ++turn) {
        Test::FrameSpy frames(window);
        window->update();
        if (frames.isEmpty() && !frames.wait(1000))
            break;
        // Projection/restore can legitimately replace a delegate during polish.
        // Resolve its current instance rather than waiting on a retired one.
        target = resolve();
        if (!target) {
            stable = 0;
            previousTarget.clear();
            continue;
        }
        const auto bounds = target->mapRectToScene(target->boundingRect());
        const auto origin = window->mapToGlobal(QPoint());
        const bool ready = target->window() == window && target->isVisible() && !bounds.isEmpty() &&
                           QRectF(QPointF(), window->size()).contains(bounds.center()) &&
                           window->contentItem()->size() == QSizeF(window->size());
        stable = ready && target == previousTarget && bounds == previous && origin == previousOrigin
                     ? stable + 1
                     : 0;
        if (stable >= 2) {
            settled = true;
            break;
        }
        previous = bounds;
        previousOrigin = origin;
        previousTarget = target;
    }
    if (!settled) {
        QTest::qFail(qPrintable(QString("Native click geometry did not settle for %1: %2,%3 %4x%5")
                                    .arg(target ? target->objectName() : "retired")
                                    .arg(previous.x())
                                    .arg(previous.y())
                                    .arg(previous.width())
                                    .arg(previous.height())),
                     __FILE__, __LINE__);
        return nullptr;
    }
    const auto point =
        target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint();
    Test::moveNativePointer(window, point);
    if (press)
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
    return target;
}
void click(QQuickWindow *window, QQuickItem *item)
{
    QPointer<QQuickItem> target(item);
    QVERIFY2(target, "Native click target must be mounted");
    interact(window, [target] { return target.data(); }, true);
}
QList<QObject *> popups(QObject *host)
{
    QSet<QObject *> visited;
    QList<QObject *> found;
    const auto visit = [&](auto &&self, QObject *object) -> void {
        if (!object || visited.contains(object))
            return;
        visited.insert(object);
        if (object->inherits("QQuickPopup"))
            found.append(object);
        for (auto *child : object->children())
            self(self, child);
        if (auto *item = qobject_cast<QQuickItem *>(object))
            for (auto *child : item->childItems())
                self(self, child);
    };
    visit(visit, host);
    return found;
}
QString artworkFile(const QTemporaryDir &dir)
{
    QImage artwork(480, 240, QImage::Format_RGB32);
    artwork.fill(Qt::blue);
    const auto path = dir.filePath("detail cover.png");
    return artwork.save(path) ? QUrl::fromLocalFile(path).toString() : QString();
}
QObject *imagePreview(QQuickWindow *window)
{
    for (auto *popup : popups(window))
        if (popup->objectName() == "imagePreview")
            return popup;
    return nullptr;
}
void checkArtwork(QQuickWindow *window, const QString &url, const QString &title, qreal scale)
{
    auto *scene = window->contentItem();
    QVERIFY(!imagePreview(window));
    QQuickItem *button = nullptr;
    QTRY_VERIFY(button = visual(scene, "coverPreviewButton"));
    QCOMPARE(button->property("previewTitle").toString(), title);
    QVERIFY(button->isEnabled());
    const auto corner =
        title == "歌手头像" ? QPointF(button->width() * .1, button->height() * .1) : QPointF(1, 1);
    QVERIFY(!button->contains(corner));
    const auto outside = button->mapToScene(corner).toPoint();
    QTest::mouseMove(window, outside);
    QVERIFY(!button->property("hovered").toBool());
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, outside);
    QVERIFY(!imagePreview(window));
    click(window, button);
    QPointer<QObject> dialog;
    QTRY_VERIFY((dialog = imagePreview(window)) && dialog->property("opened").toBool());
    QCOMPARE(dialog->property("heading").toString(), title);
    QCOMPARE(dialog->property("uiScale").toReal(), scale);
    QVERIFY(!dialog->property("copyEnabled").toBool());
    QQuickItem *picture = nullptr;
    QTRY_VERIFY((picture = visual(scene, "imagePreviewImage")) &&
                picture->property("status").toInt() == 1);
    QCOMPARE(picture->property("source").toUrl(), QUrl(url));
    QCOMPARE(picture->scale(), 1.);
    // The complete landscape source survives the square or circular thumbnail.
    QTRY_VERIFY(picture->property("paintedHeight").toReal() > 0);
    QVERIFY(qAbs(picture->property("paintedWidth").toReal() -
                 2 * picture->property("paintedHeight").toReal()) < 2);
    QTest::keyClick(window, Qt::Key_Equal);
    QTRY_VERIFY(picture->scale() > 1.);
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!dialog);
    QVERIFY(!visual(scene, "imagePreviewImage", true));
}
void scrollTo(QQuickWindow *window, QQuickItem *scroll, QQuickItem *item)
{
    const auto center = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
    const auto top = scroll->mapToScene(QPointF());
    const auto y = scroll->property("contentY").toReal() +
                   (center.y() - top.y()) / scroll->scale() - scroll->height() / 2;
    scroll->setProperty(
        "contentY",
        qBound(0., y, qMax(0., scroll->property("contentHeight").toReal() - scroll->height())));
    window->update();
    QTest::qWait(60);
}
// Development-only, explicitly authorized current-account sampling. Never
// copies credentials to preferences, fixtures, logs or the application's store.
QJsonObject samplingSnapshot()
{
    QJsonObject result;
    const auto name = QStringLiteral("details-read-only-oracle");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(QDir::homePath() +
                           "/Library/Application Support/echo-music/echomusic.sqlite");
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        if (db.open() && db.transaction()) {
            QSqlQuery query(db);
            query.prepare("SELECT value_json FROM app_kv WHERE key=?");
            for (const auto &key : {"pinia:user", "pinia:device"}) {
                query.bindValue(0, key);
                if (query.exec() && query.next())
                    result.insert(key,
                                  QJsonDocument::fromJson(query.value(0).toByteArray()).object());
                query.finish();
            }
            db.rollback();
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
    return result;
}
} // namespace
class DetailsTest : public QObject
{
    Q_OBJECT
private slots:
    void mvPosterFollowsSharedDensityAndReleasesWhenInactive()
    {
        class Provider final : public QQuickImageProvider
        {
        public:
            Provider() : QQuickImageProvider(Image) {}
            QImage requestImage(const QString &, QSize *size, const QSize &) override
            {
                *size = QSize(64, 36);
                QImage image(*size, QImage::Format_RGB32);
                image.fill(Qt::green);
                return image;
            }
        };
        QTemporaryDir dir;
        SettingsStore preferences(dir.filePath("preferences.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, preferences, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("mv-detail", {}, "33958"));
        auto *detail = service.mvFor(router.current());
        DetailsTestAccess::poster(*detail, "image://mv-poster/first");
        ShellSettings settings(preferences);
        settings.setMvBarrageEnabled(false);
        ThemeStore theme(preferences);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        engine.addImageProvider("mv-poster", new Provider);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
import EchoMusic.Shell
Window {
    id: host
    required property MvDetailContext detail
    required property ShellSettings settings
    property real edge: 160
    property real zoom: 1
    visible: true; width: 800; height: 600
    Item {
        scale: host.zoom; transformOrigin: Item.TopLeft
        MvVideoSurface {
            objectName: "posterSurface"
            width: host.edge; height: width * 9 / 16
            detail: host.detail; settings: host.settings
        }
    }
})",
                          QUrl("qrc:/mv-poster-density.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"detail", QVariant::fromValue(detail)},
                                                   {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *surface = root->findChild<QQuickItem *>("posterSurface");
        auto *image = surface->findChild<QQuickItem *>("mvPosterImage");
        QVERIFY(image);
        const auto requiredWidth = [&](qreal edge, qreal zoom) {
            return qBound(32, qCeil(edge * zoom * window->effectiveDevicePixelRatio() / 32) * 32,
                          1600);
        };
        QTRY_COMPARE(image->property("status").toInt(), 1);
        QCOMPARE(image->property("sourceSize").toSize().width(), requiredWidth(160, 1));
        root->setProperty("zoom", 1.25);
        QTRY_COMPARE(image->property("sourceSize").toSize().width(), requiredWidth(160, 1.25));
        surface->setProperty("presented", false);
        QTRY_VERIFY(image->property("source").toUrl().isEmpty());
        root->setProperty("edge", 64);
        DetailsTestAccess::poster(*detail, "image://mv-poster/second");
        surface->setProperty("presented", true);
        QTRY_COMPARE(image->property("status").toInt(), 1);
        QCOMPARE(image->property("sourceSize").toSize().width(), requiredWidth(64, 1.25));
        surface->setProperty("outputActive", false);
        QTRY_VERIFY(image->property("source").toUrl().isEmpty());
        QCOMPARE(warnings.size(), 0);
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drained(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drained.size(), 1, 15000);
        api.shutdown();
    }
    void commentsProjectionSharesCanonicalPayloadAndKeepsGeometryText()
    {
        ApiClient api;
        CommentsController controller(api, false, nullptr);
        DetailsTestAccess::verifySharedCommentSource(controller);
    }
    void inputPlaceholderAndDocumentShareBaseline()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Details
import EchoMusic.Theme
Window {
 id: host; visible: true; width: 720; height: 420; color: Theme.main
 property real zoom: 1
 property real editorSize: 13
 property real paragraphHeight: 20
 Item {
  scale: host.zoom; transformOrigin: Item.TopLeft
  EchoTextArea {
   id: area; objectName: "alignmentArea"; x: 30; y: 30; width: 400; height: 64
   padding: 4; leftPadding: 4; rightPadding: 4; topPadding: 6; bottomPadding: 6
   font: Theme.font(host.editorSize, Theme.regularWeight)
   placeholderText: "写下你的评论… Write"; placeholderTextColor: color
   placeholderBaseline: host.paragraphHeight > 0 ? style.firstLineBaseline : NaN
   CommentTextStyle {
    id: style; document: host.paragraphHeight > 0 ? area.textDocument : null
    lineHeight: host.paragraphHeight > 0 ? host.paragraphHeight : 20
   }
  }
 }
})",
                          QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *area = visual(window->contentItem(), "alignmentArea");
        QVERIFY(area);
        auto *placeholder = visual(area, "inputPlaceholder");
        QVERIFY(placeholder);
        const auto captures = qEnvironmentVariable("ECHO_INPUT_ALIGNMENT_CAPTURES");
        if (!captures.isEmpty())
            QDir().mkpath(captures);
        // Keep one live editor while its font, paragraph style and transform
        // change. Compare painted pixels, not just the two QML item boxes.
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const auto size : {13., 17.}) {
                root->setProperty("editorSize", size);
                for (const auto lineHeight : {20., 20.8, 0.}) {
                    root->setProperty("paragraphHeight", lineHeight);
                    for (const auto zoom : {1., 1.25}) {
                        root->setProperty("zoom", zoom);
                        area->setFocus(false);
                        area->setProperty("text", QString());
                        QTest::qWait(40);
                        QTRY_COMPARE(area->mapToScene({400, 0}).x() - area->mapToScene({0, 0}).x(),
                                     400 * zoom);
                        const auto region =
                            area->mapRectToScene(QRectF(0, 0, area->width(), area->height()));
                        const qreal dpr = window->devicePixelRatio();
                        const auto pixels =
                            QRectF(region.topLeft() * dpr, region.size() * dpr).toAlignedRect();
                        const auto foreground = area->property("color").value<QColor>();
                        const auto emptyFrame = window->grabWindow();
                        const auto placeholderInk =
                            Test::renderedInkBounds(emptyFrame, pixels, foreground);
                        QVERIFY(placeholderInk);
                        QVERIFY(Test::prepareNativeInput(window));
                        area->forceActiveFocus();
                        area->setProperty("cursorVisible", true);
                        QTRY_VERIFY(area->hasActiveFocus());
                        auto *doc = area->property("textDocument").value<QQuickTextDocument *>();
                        QVERIFY(doc);
                        const auto *layout = doc->textDocument()->begin().layout();
                        const auto line = layout->lineAt(0);
                        const qreal nativeBaseline = area->property("topPadding").toReal() +
                                                     layout->position().y() + line.y() +
                                                     line.ascent();
                        if (lineHeight > 0)
                            QTRY_VERIFY(qAbs(placeholder->y() + placeholder->baselineOffset() -
                                             nativeBaseline) < .01);
                        QPointer<QQuickItem> cursor;
                        QQuickItem *glyph = nullptr;
                        QTRY_VERIFY((cursor = visual(area, "textCursor")) &&
                                    (glyph = visual(cursor, "textCursorGlyph")));
                        const qreal caretBaseline =
                            glyph->mapToItem(area, {0, 0}).y() +
                            QFontMetricsF(area->property("font").value<QFont>()).ascent();
                        // Device-grid snapping can move the painted caret by
                        // at most half a physical pixel from its native baseline.
                        QVERIFY(qAbs(caretBaseline - placeholder->y() -
                                     placeholder->baselineOffset()) <= .5 / (dpr * zoom) + .001);
                        const auto focusedFrame = window->grabWindow();
                        area->setFocus(false);
                        area->setProperty("text", area->property("placeholderText"));
                        area->setProperty("cursorVisible", false);
                        QTest::qWait(40);
                        const auto filledFrame = window->grabWindow();
                        const auto inputInk =
                            Test::renderedInkBounds(filledFrame, pixels, foreground);
                        QVERIFY(inputInk);
                        if (!captures.isEmpty()) {
                            const auto name = QString("/%1-font%2-line%3-zoom%4")
                                                  .arg(int(mode))
                                                  .arg(size)
                                                  .arg(lineHeight)
                                                  .arg(zoom);
                            QVERIFY(emptyFrame.save(captures + name + "-placeholder.png"));
                            QVERIFY(filledFrame.save(captures + name + "-typed.png"));
                            QVERIFY(focusedFrame.save(captures + name + "-focused.png"));
                        }
                        QVERIFY2(qAbs(placeholderInk->top() - inputInk->top()) <= 1,
                                 "Placeholder and typed glyph tops differ by more than one "
                                 "physical pixel");
                        QVERIFY2(qAbs(placeholderInk->bottom() - inputInk->bottom()) <= 1,
                                 "Placeholder and typed glyph bottoms differ by more than one "
                                 "physical pixel");
                    }
                }
            }
        }
        QCOMPARE(warnings.size(), 0);
    }
    void barrageDraftPlaceholderAndCaretStayAligned()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        BarrageController lyrics(api, nullptr, false, nullptr, true);
        BarrageController video(api, nullptr, false, nullptr, false);
        ShellSettings settings(prefs);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Details
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: host; visible: true; width: 1000; height: 800; color: Theme.main
 required property BarrageController lyricController
 required property BarrageController videoController
 required property ShellSettings settings
 property bool lyric: true
 property real zoom: 1
 property alias panel: owner.item
 function openPanel() { owner.open() }
 Item { id: anchor; x: 480; y: 760; width: 20; height: 20 }
 EchoPopupLoader {
  id: owner; hostItem: anchor
  sourceComponent: BarragePanel {
   controller: host.lyric ? host.lyricController : host.videoController
   settings: host.settings; lyric: host.lyric; uiScale: host.zoom; anchorItem: anchor
  }
 }
})",
                          QUrl());
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"lyricController", QVariant::fromValue(&lyrics)},
             {"videoController", QVariant::fromValue(&video)},
             {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        const auto captures = qEnvironmentVariable("ECHO_INPUT_ALIGNMENT_CAPTURES");
        if (!captures.isEmpty())
            QDir().mkpath(captures);
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const bool song : {true, false}) {
                root->setProperty("lyric", song);
                auto &controller = song ? lyrics : video;
                for (const auto zoom : {1., 1.25}) {
                    root->setProperty("zoom", zoom);
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "openPanel"));
                    QPointer<QObject> panel = root->property("panel").value<QObject *>();
                    QVERIFY(panel);
                    QTRY_VERIFY(panel->property("opened").toBool());
                    QVERIFY(Test::prepareNativeInput(window));
                    auto *area = visual(window->contentItem(),
                                        song ? "lyricBarrageDraft" : "mvBarrageDraft");
                    QVERIFY(area);
                    auto *send =
                        visual(window->contentItem(), song ? "lyricBarrageSend" : "mvBarrageSend");
                    QVERIFY(send);
                    QCOMPARE(send->width(), 36.);
                    QCOMPARE(send->property("glyph").toString(), QString("send"));
                    auto *placeholder = visual(area, "inputPlaceholder");
                    QVERIFY(placeholder);
                    controller.setDraft({});
                    area->setFocus(false);
                    area->setProperty("cursorVisible", false);
                    QTest::qWait(40);
                    const auto region =
                        area->mapRectToScene(QRectF(0, 0, area->width(), area->height()));
                    const qreal dpr = window->devicePixelRatio();
                    const auto pixels =
                        QRectF(region.topLeft() * dpr, region.size() * dpr).toAlignedRect();
                    const auto emptyFrame = window->grabWindow();
                    const auto emptyInk = Test::renderedInkBounds(
                        emptyFrame, pixels, area->property("placeholderTextColor").value<QColor>());
                    QVERIFY(emptyInk);
                    const auto checkCaret = [&]() {
                        area->forceActiveFocus();
                        area->setProperty("cursorVisible", true);
                        auto *glyph = visual(area, "textCursorGlyph");
                        if (!glyph)
                            return false;
                        const auto caretBaseline =
                            glyph->mapToItem(area, {0, 0}).y() +
                            QFontMetricsF(area->property("font").value<QFont>()).ascent();
                        return qAbs(caretBaseline - placeholder->y() -
                                    placeholder->baselineOffset()) <= .5 / (dpr * zoom) + .001;
                    };
                    QTRY_VERIFY(checkCaret());
                    const auto focusedFrame = window->grabWindow();
                    controller.setDraft(area->property("placeholderText").toString());
                    area->setFocus(false);
                    area->setProperty("cursorVisible", false);
                    QTest::qWait(40);
                    const auto typedFrame = window->grabWindow();
                    const auto typedInk = Test::renderedInkBounds(
                        typedFrame, pixels, area->property("color").value<QColor>());
                    QVERIFY(typedInk);
                    QVERIFY(qAbs(emptyInk->top() - typedInk->top()) <= 1);
                    QVERIFY(qAbs(emptyInk->bottom() - typedInk->bottom()) <= 1);
                    controller.setDraft({});
                    QTRY_VERIFY(area->property("text").toString().isEmpty());
                    QTRY_VERIFY(placeholder->isVisible());
                    QTRY_VERIFY(checkCaret());
                    if (!captures.isEmpty()) {
                        const auto name = QString("/barrage-%1-theme%2-zoom%3")
                                              .arg(song ? "lyrics" : "mv")
                                              .arg(int(mode))
                                              .arg(zoom);
                        QVERIFY(emptyFrame.save(captures + name + "-placeholder.png"));
                        QVERIFY(focusedFrame.save(captures + name + "-focused.png"));
                        QVERIFY(typedFrame.save(captures + name + "-typed.png"));
                        QVERIFY(window->grabWindow().save(captures + name + "-cleared.png"));
                    }
                    QVERIFY(QMetaObject::invokeMethod(panel, "close"));
                    QTRY_VERIFY(panel.isNull());
                }
            }
        }
        QCOMPARE(warnings.size(), 0);
        root.reset();
        lyrics.shutdown();
        video.shutdown();
        api.shutdown();
    }
    void songDetailEntryUsesTheCurrentQueue_data()
    {
        QTest::addColumn<bool>("menu");
        QTest::newRow("header-play") << false;
        QTest::newRow("menu-play-now") << true;
    }
    void songDetailEntryUsesTheCurrentQueue()
    {
        QFETCH(bool, menu);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setNetworkTransport(1));
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        PlaybackServiceTestAccess::hold(playback);
        PlaybackTrack original;
        original.id = "original";
        original.hash = QString(32, 'a');
        original.localPath = "/domain-only/original";
        playback.playTracks({original}, 0, "Original queue", "original-queue");
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {}, "32042818"));
        auto *song = service.songFor(router.current());
        QVERIFY(song);
        DetailsTestAccess::seed(*song);
        if (menu)
            song->actions()->playNow("32042818");
        else
            song->actions()->play();
        QCOMPARE(playback.sourceKey(), QString("original-queue"));
        QCOMPARE(playback.queueCatalog()->activeTitle(), QString("Original queue"));
        QCOMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(playback.queue()->at(0)->id, QString("original"));
        QCOMPARE(playback.trackId(), QString("32042818"));
        QVERIFY(!playback.queueCatalog()->modelForKey("queue:song-detail:32042818"));
        service.shutdown();
        router.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    void hashOnlyDetailSkipsUnavailableCatalogRequests()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        const QString hash(32, 'a');
        QStringList calls;
        api.addInterceptor(100, [&](const QJsonObject &request, ApiInterceptNext,
                                    ApiInterceptDone done) {
            const auto operation = request.value("operation").toString();
            calls.append(operation);
            if (operation == "privilege_lite") {
                const QJsonObject variant{{"quality", "128"}, {"hash", hash}, {"privilege", 0}};
                done({0, QJsonDocument(QJsonArray{QJsonObject{{"hash", hash},
                                                              {"song_id", QJsonValue::Null},
                                                              {"display_name", "Hash-only song"},
                                                              {"primary", variant},
                                                              {"variants", QJsonArray{variant}}}})
                             .toJson()});
            } else
                done({0, "0"});
            return std::function<void()>{};
        });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, true);
        service.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {}, hash));
        auto *detail = service.songFor(router.current());
        QVERIFY(detail);
        QTRY_COMPARE(detail->qualities(), QStringList{"SD"});
        QTRY_VERIFY(!detail->loading());
        QCOMPARE(detail->detail().value("title").toString(), QString("Hash-only song"));
        QVERIFY(detail->errorMessage().isEmpty());
        QCOMPARE(detail->songs()->count(), 1);
        QVERIFY(detail->songs()->trackProjection(hash));
        QVERIFY(!calls.contains("krm_audio"));
        QVERIFY(!calls.contains("play_page_related"));
        QVERIFY(std::none_of(calls.cbegin(), calls.cend(),
                             [](const QString &call) { return call.contains("ranking"); }));
        QCOMPARE(playback.queue()->rowCount(), 0);
        service.shutdown();
        router.shutdown();
        playback.shutdown();
        api.shutdown();
    }
    void commentThreadsMatchSourceLayout()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("song-comments", {}, "32042818"));
        auto *controller = service.songFor(router.current())->comments();
        DetailsTestAccess::styledThread(*controller);
        ShellSettings shell(prefs);
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: window
 required property CommentsController controller
 required property ShellSettings settings
 property bool compact: false
 visible: true; width: compact ? 520 : 1000; height: 900
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: parent.width / window.settings.uiScale
  height: parent.height / window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  CommentsView {
   anchors.fill: parent; controller: window.controller
   compact: window.compact; showSections: false
   contentInset: compact ? 16 : 24; uiScale: window.settings.uiScale
  }
 }
})",
                          QUrl("qrc:/comment-style-parity-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"controller", QVariant::fromValue(controller)},
                                                   {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *list = visual(window->contentItem(), "commentsList");
        QVERIFY(list);
        const auto rowAt = [&](int index) -> QQuickItem * {
            QQuickItem *loader = nullptr;
            QMetaObject::invokeMethod(list, "rowItemAt", Q_RETURN_ARG(QQuickItem *, loader),
                                      Q_ARG(int, index));
            return loader ? loader->property("item").value<QQuickItem *>() : nullptr;
        };
        const auto captures = qEnvironmentVariable("ECHO_COMMENT_PARITY_CAPTURES");
        if (!captures.isEmpty())
            QVERIFY(QDir().mkpath(captures));
        for (bool compact : {false, true})
            for (bool dark : {false, true})
                for (bool zoomed : {false, true}) {
                    root->setProperty("compact", compact);
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (zoomed)
                        for (int step = 0; step < 5; ++step)
                            shell.zoomIn();
                    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtBeginning"));
                    QQuickItem *main = nullptr, *heading = nullptr, *reply = nullptr,
                               *longReply = nullptr;
                    QTRY_VERIFY((main = rowAt(0)) && (heading = rowAt(1)) && (reply = rowAt(2)) &&
                                (longReply = rowAt(3)));
                    const auto replyReady = [](QQuickItem *item) {
                        return visual(item, "commentAvatar", true) &&
                               visual(item, "commentLikeCount", true) &&
                               visual(item, "commentRootTime", true) &&
                               visual(item, "commentReplyTime", true) &&
                               visual(item, "commentUserLine", true) &&
                               visual(item, "commentContent", true) &&
                               visual(item, "commentReplyDivider", true);
                    };
                    QTRY_VERIFY(replyReady(reply) && replyReady(longReply));
                    QTRY_VERIFY(qAbs(reply->height() - reply->implicitHeight()) < 1. &&
                                qAbs(longReply->height() - longReply->implicitHeight()) < 1.);
                    QTRY_VERIFY(visual(heading, "commentFloorCount"));
                    QTRY_COMPARE(list->property("rowSpacing").toReal(), 0.);
                    auto *mainSurface = visual(main, "commentCardSurface");
                    auto *headingSurface = visual(heading, "commentCardSurface");
                    QVERIFY(mainSurface && headingSurface);
                    QTRY_VERIFY(qAbs(mainSurface->mapToScene({0, mainSurface->height()}).y() -
                                     headingSurface->mapToScene({0, 0}).y()) < 1.);
                    QCOMPARE(visual(reply, "commentAvatar")->width(), 30.);
                    QCOMPARE(visual(reply, "commentAvatar")->height(), 30.);
                    QVERIFY(!visual(reply, "commentLikeCount", true)->isVisible());
                    QVERIFY(!visual(reply, "commentRootTime", true)->isVisible());
                    QVERIFY(visual(reply, "commentReplyTime")->isVisible());
                    QCOMPARE(visual(reply, "commentUserLine")
                                 ->property("font")
                                 .value<QFont>()
                                 .pixelSize(),
                             compact ? 11 : 12);
                    QCOMPARE(visual(reply, "commentContent")
                                 ->property("font")
                                 .value<QFont>()
                                 .pixelSize(),
                             compact ? 12 : 13);
                    QVERIFY(!visual(reply, "commentReplyDivider", true)->isVisible());
                    QVERIFY(visual(longReply, "commentReplyDivider", true)->isVisible());
                    QCOMPARE(visual(heading, "commentFloorCount")->property("text").toString(),
                             "2");
                    auto *body = visual(reply, "commentContent");
                    auto *time = visual(reply, "commentReplyTime");
                    QVERIFY(time->mapToItem(reply, {0, 0}).y() >
                            body->mapToItem(reply, {0, body->height()}).y());
                    auto *longBody = visual(longReply, "commentContent");
                    auto *document =
                        longBody->property("textDocument").value<QQuickTextDocument *>();
                    QVERIFY(document);
                    QVERIFY(document->textDocument()->toPlainText().contains("<b>原文</b>"));
                    QVERIFY(
                        document->textDocument()->toPlainText().endsWith(QStringLiteral("展开")));
                    if (!captures.isEmpty()) {
                        Test::FrameSpy frames(window);
                        window->update();
                        QTRY_VERIFY(!frames.isEmpty());
                        QVERIFY(window->grabWindow().save(captures +
                                                          QString("/%1-%2-%3.png")
                                                              .arg(compact ? "playback" : "detail")
                                                              .arg(dark ? "dark" : "light")
                                                              .arg(zoomed ? 125 : 100)));
                    }
                    QVERIFY(QMetaObject::invokeMethod(longBody, "linkActivated",
                                                      Q_ARG(QString, "comment:toggle")));
                    QTRY_VERIFY(controller->model()
                                    ->data(controller->model()->index(3), CommentsModel::Entry)
                                    .toMap()
                                    .value("content_expanded")
                                    .toBool());
                    QTRY_VERIFY(
                        document->textDocument()->toPlainText().endsWith(QStringLiteral("收起")));
                    controller->toggleContent("3");
                    QTRY_VERIFY(
                        document->textDocument()->toPlainText().endsWith(QStringLiteral("展开")));
                    const auto target =
                        controller->model()
                            ->data(controller->model()->index(2), CommentsModel::Entry)
                            .toMap();
                    controller->beginReply(target, "1");
                    QQuickItem *form = nullptr;
                    QTRY_VERIFY((form = visual(window->contentItem(), "floorReplyComposer")));
                    QVERIFY(form->property("nested").toBool());
                    auto *replyBody = visual(reply, "commentContent");
                    QVERIFY(replyBody);
                    QTRY_VERIFY(qAbs(form->mapToScene({0, 0}).x() -
                                     replyBody->mapToScene({0, 0}).x()) < 1.);
                    QTRY_VERIFY(qAbs(form->mapToScene({form->width(), 0}).x() -
                                     replyBody->mapToScene({replyBody->width(), 0}).x()) < 1.);
                    auto *cancel = visual(form, "cancelFloorReply");
                    QVERIFY(cancel);
                    QPointer<QQuickItem> retiringForm = form;
                    click(window, cancel);
                    QTRY_VERIFY(!retiringForm);
                }
        DetailsTestAccess::singers(*controller);
        for (bool compact : {false, true}) {
            root->setProperty("compact", compact);
            shell.resetZoom();
            QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtBeginning"));
            QQuickItem *singer = nullptr, *dividerRow = nullptr, *ordinary = nullptr;
            QTRY_VERIFY((singer = rowAt(1)) && (dividerRow = rowAt(2)) && (ordinary = rowAt(3)) &&
                        visual(singer, "commentCardSurface") &&
                        visual(dividerRow, "commentSingerDivider") &&
                        visual(ordinary, "commentCardSurface"));
            auto *singerCard = visual(singer, "commentCardSurface");
            auto *divider = visual(dividerRow, "commentSingerDivider");
            auto *ordinaryCard = visual(ordinary, "commentCardSurface");
            QVERIFY(singerCard && divider && ordinaryCard);
            const qreal gap = compact ? 12 : 16;
            QTRY_VERIFY(qAbs(divider->mapToScene({0, 0}).y() -
                             singerCard->mapToScene({0, singerCard->height()}).y() - gap) < 1.);
            QTRY_VERIFY(qAbs(ordinaryCard->mapToScene({0, 0}).y() -
                             divider->mapToScene({0, divider->height()}).y() - gap) < 1.);
        }
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void drawerDividersUseSameFloatingStyle()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService details(api, playback, router, false);
        details.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {}, "32042818"));
        auto *song = details.songFor(router.current());
        QVERIFY(song);
        const auto artwork = artworkFile(dir);
        QVERIFY(!artwork.isEmpty());
        DetailsTestAccess::seed(*song, artwork);
        auto *discussion = details.playbackDiscussion();
        DetailsTestAccess::comments(*discussion->comments(), 5);
        DetailsTestAccess::singers(*discussion->comments());
        ThemeStore theme(prefs);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Shell
Window {
 id: host
 required property PlaybackDiscussion discussion
 required property SongDetailContext detail
 required property PlaybackService playback
 required property RouteController router
 property int kind: 0
 property real zoom: 1
 readonly property alias currentDrawer: owner.item
 visible: true; width: 1000; height: 900; color: Theme.main
 EchoBackdropRoot {
  anchors.fill: parent
  Rectangle { anchors.fill: parent; color: Theme.main }
 }
 EchoPopupLoader {
  id: owner
  hostItem: host.contentItem
  sourceComponent: host.kind === 0 ? comments : host.kind === 1 ? song : skin
 }
 Component { id: comments; PlaybackCommentDrawer { service: host.discussion; uiScale: host.zoom } }
 Component { id: song; PlaybackSongDetailDrawer { detailContext: host.detail; router: host.router; uiScale: host.zoom } }
 Component { id: skin; LyricSkinDrawer { playback: host.playback; uiScale: host.zoom } }
 function openDrawer(index: int): void { kind = index; owner.open(); }
 function closeDrawer(): void { owner.close(); }
})",
                          QUrl("qrc:/playback-singer-divider.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"discussion", QVariant::fromValue(discussion)},
                                                   {"detail", QVariant::fromValue(song)},
                                                   {"router", QVariant::fromValue(&router)},
                                                   {"playback", QVariant::fromValue(&playback)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        const auto artifacts = qEnvironmentVariable("ECHO_DETAILS_ARTIFACTS");
        const QStringList names{"playbackCommentHeaderDivider", "songDetailHeaderDivider",
                                "lyricSkinHeaderDivider"};
        QHash<QString, QColor> referenceLines;
        QHash<QString, QColor> referenceColors;
        for (int kind = 0; kind < names.size(); ++kind) {
            QVERIFY(QMetaObject::invokeMethod(root.data(), "openDrawer", Q_ARG(int, kind)));
            QObject *drawer = nullptr;
            QTRY_VERIFY((drawer = root->property("currentDrawer").value<QObject *>()) &&
                        drawer->property("opened").toBool());
            if (kind == 1) {
                checkArtwork(window, artwork, "歌曲封面", root->property("zoom").toReal());
                QVERIFY(drawer->property("opened").toBool());
            }
            for (bool gray : {false, true})
                for (bool dark : {false, true})
                    for (qreal scale : {1., 1.25}) {
                        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                        theme.setFloatingFrosted(gray);
                        if (gray) {
                            const auto background = dark ? "#343434" : "#d5d5d5";
                            const QVariantMap variant{
                                {"palette", QVariantMap{{"main", background},
                                                        {"elevated", background},
                                                        {"border", dark ? "#353535" : "#d6d6d6"}}}};
                            QVERIFY(theme.overrides().put("comment-gray-background",
                                                          {{"light", variant}, {"dark", variant}},
                                                          0, {}));
                        } else {
                            theme.overrides().remove("comment-gray-background");
                        }
                        root->setProperty("zoom", scale);
                        QQuickItem *divider = nullptr;
                        QTRY_VERIFY(
                            (divider = visual(window->contentItem(),
                                              kind == 0 ? "commentSingerDivider" : names[kind])));
                        QCOMPARE(divider->property("thickness").toReal(), 1.);
                        auto *paint = visual(divider, "dividerAlignedSurface");
                        QVERIFY(paint && paint->width() > 100 && paint->height() > 0);
                        Test::FrameSpy frames(window);
                        window->update();
                        QTRY_VERIFY(frames.size() > 0);
                        // Material capture can require another scene update after palette/zoom.
                        window->update();
                        QTRY_VERIFY(frames.size() > 1);
                        const auto image = window->grabWindow();
                        QVERIFY(!image.isNull());
                        const auto ratio = qreal(image.width()) / window->width();
                        const auto center =
                            paint->mapToScene({paint->width() / 2, paint->height() / 2});
                        const QPoint pixel(qFloor(center.x() * ratio), qFloor(center.y() * ratio));
                        const auto line = image.pixelColor(pixel);
                        const auto background = image.pixelColor(pixel + QPoint(0, -6));
                        if (!artifacts.isEmpty()) {
                            QDir().mkpath(artifacts);
                            QVERIFY(image.save(artifacts + QString("/drawer-%1-%2-%3-%4.png")
                                                               .arg(kind)
                                                               .arg(gray ? "gray" : "default")
                                                               .arg(dark ? "dark" : "light")
                                                               .arg(scale)));
                        }
                        QVERIFY2(
                            qAbs(line.red() - background.red()) +
                                    qAbs(line.green() - background.green()) +
                                    qAbs(line.blue() - background.blue()) >
                                30,
                            qPrintable(QString("gray=%1 dark=%2 scale=%3 line=%4 background=%5")
                                           .arg(gray)
                                           .arg(dark)
                                           .arg(scale)
                                           .arg(line.name())
                                           .arg(background.name())));
                        auto *header = visual(window->contentItem(), names[kind]);
                        QVERIFY(header);
                        QCOMPARE(header->property("thickness").toReal(), 1.);
                        QVERIFY(qAbs(header->width() - drawer->property("width").toReal()) < 1.);
                        auto *headerPaint = visual(header, "dividerAlignedSurface");
                        QVERIFY(headerPaint);
                        const auto headerCenter = headerPaint->mapToScene(
                            {headerPaint->width() / 2, headerPaint->height() / 2});
                        const QPoint headerPixel(qFloor(headerCenter.x() * ratio),
                                                 qFloor(headerCenter.y() * ratio));
                        const auto headerLine = image.pixelColor(headerPixel);
                        const auto headerBackground = image.pixelColor(headerPixel + QPoint(0, -6));
                        QVERIFY(qAbs(headerLine.red() - headerBackground.red()) +
                                    qAbs(headerLine.green() - headerBackground.green()) +
                                    qAbs(headerLine.blue() - headerBackground.blue()) >
                                30);
                        const auto paletteKey = QString("%1/%2/%3").arg(gray).arg(dark).arg(scale);
                        if (kind == 0) {
                            referenceLines.insert(paletteKey, headerLine);
                            referenceColors.insert(paletteKey,
                                                   header->property("lineColor").value<QColor>());
                            QCOMPARE(line, headerLine);
                        } else {
                            QCOMPARE(header->property("lineColor").value<QColor>(),
                                     referenceColors.value(paletteKey));
                            // The same RGBA can differ by one 8-bit level after separate frosted
                            // captures. Keep the source color exact and bound that quantization.
                            const auto reference = referenceLines.value(paletteKey);
                            QVERIFY(qAbs(headerLine.red() - reference.red()) <= 1 &&
                                    qAbs(headerLine.green() - reference.green()) <= 1 &&
                                    qAbs(headerLine.blue() - reference.blue()) <= 1);
                        }
                        qInfo() << "drawer_divider_paint" << kind << gray << dark << scale
                                << line.name() << background.name() << headerLine.name()
                                << headerBackground.name();
                    }
            QVERIFY(QMetaObject::invokeMethod(root.data(), "closeDrawer"));
            QTRY_VERIFY(!root->property("currentDrawer").value<QObject *>());
        }
        root.reset();
        details.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void singerCommentsStaySeparateFromPagination()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {}, "32042818"));
        auto *c = service.songFor(router.current())->comments();
        QAbstractItemModelTester tester(c->model(),
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        DetailsTestAccess::pending(*c, 2001);
        DetailsTestAccess::accept(*c, 2001,
                                  {{"comments", QJsonArray{DetailsTestAccess::row(1)}},
                                   {"singer_comments", QJsonArray{DetailsTestAccess::row(9001)}},
                                   {"total", 2}});
        auto kind = [c](int index) {
            return c->model()->data(c->model()->index(index), CommentsModel::Kind).toString();
        };
        QCOMPARE(c->model()->rowCount(), 4);
        QCOMPARE(kind(0), "singerHeading");
        QCOMPARE(kind(1), "singerComment");
        QCOMPARE(kind(2), "singerDivider");
        QCOMPARE(kind(3), "comment");
        QVERIFY(c->hasSingerComments());
        QCOMPARE(c->comment("9001").value("id").toString(), "9001");
        QVERIFY(c->hasMore());
        DetailsTestAccess::pending(*c, 2002, "all", 2);
        DetailsTestAccess::accept(
            *c, 2002, {{"comments", QJsonArray{DetailsTestAccess::row(2)}}, {"total", 2}});
        QCOMPARE(c->model()->rowCount(), 5);
        QVERIFY(!c->hasMore());
        QCOMPARE(c->totalText(), "2");
        c->setTab(1);
        QVERIFY(!c->hasSingerComments());
        DetailsTestAccess::comments(*c, 2, "category:1");
        QCOMPARE(c->model()->rowCount(), 2);
        QCOMPARE(kind(0), "comment");
        c->setTab(0);
        QCOMPARE(kind(0), "singerHeading");
        c->toggleThread("9001");
        QCOMPARE(kind(2), "threadHeading");
        api.advanceSession();
        QCOMPARE(c->model()->rowCount(), 0);
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void commentImageDraftFollowsSession()
    {
        QTemporaryDir dir;
        ApiClient api(DeviceIdentity::temporary());
        CommentsController c(api, false, nullptr);
        c.configure(ApiClient::CommentResource::Music, "123", "Song", 123);
        c.setPresented(true);
        QImage image(2304, 1152, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        const auto url = QUrl::fromLocalFile(dir.filePath("picture.png"));
        QVERIFY(image.save(url.toLocalFile()));
        c.addImages({url});
        QTRY_VERIFY(!c.busy());
        QCOMPARE(c.imagePreviews().size(), 1);
        QVERIFY(c.imagePreviews().first().startsWith("data:image/png;base64,"));
        c.setTab(3);
        QCOMPARE(c.tab(), 3);
        c.setTab(4);
        QCOMPARE(c.tab(), 4);
        QCOMPARE(c.imagePreviews().size(), 1);
        c.removeImage(0);
        QVERIFY(c.imagePreviews().isEmpty());
        image = QImage(16, 16, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(url.toLocalFile()));
        c.addImages(QList<QUrl>(10, url));
        QTRY_COMPARE(c.imagePreviews().size(), 9);
        DetailsTestAccess::feedMutation(c, 1004, {});
        DetailsTestAccess::accept(c, 1004, {{"accepted", true}});
        QVERIFY(c.imagePreviews().isEmpty());
        c.addImages({url});
        api.advanceSession();
        QTest::qWait(100);
        QVERIFY(!c.busy());
        QVERIFY(c.imagePreviews().isEmpty());
        api.shutdown();
    }
    void commentPictureSources()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        ApiClient api(DeviceIdentity::temporary());
        CommentsController controller(api, false, nullptr);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine, "EchoMusic.Details", "CommentRow");
        const QStringList urls{"http://webimg.bssdl.kugou.com/a.jpg?key=a%2Fb",
                               "https://cmtimgbssdl.kugou.com/b.jpg"};
        for (bool reply : {false, true}) {
            QVariantList images{QVariantMap{{"url", "https://img.kugou.com.invalid/a.jpg"}},
                                QVariantMap{{"url", "file:///tmp/a.jpg"}}};
            for (const auto &url : urls)
                images.append(QVariantMap{{"url", url}});
            QScopedPointer<QObject> root(component.createWithInitialProperties(
                {{"controller", QVariant::fromValue(&controller)},
                 {"entry", QVariantMap{{"images", images}}},
                 {"rootId", "1"},
                 {"replyRow", reply},
                 {"resourceActive", false},
                 {"width", 720}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *grid = visual(qobject_cast<QQuickItem *>(root.data()), "commentPictures");
            QVERIFY(grid);
            QStringList sources;
            for (auto *tile : grid->childItems()) {
                if (tile->objectName() != "commentPicture")
                    continue;
                auto *cover = tile->property("contentItem").value<QQuickItem *>();
                QVERIFY(cover);
                sources.append(cover->property("source").toUrl().toString());
            }
            QCOMPARE(sources, urls);
        }
    }
    void commentPreviewZoomAndPan_data()
    {
        QTest::addColumn<qreal>("uiScale");
        QTest::newRow("default") << 1.;
        QTest::newRow("scaled-dialog") << 1.25;
    }
    void commentPreviewZoomAndPan()
    {
        QFETCH(qreal, uiScale);
        QTemporaryDir dir;
        SettingsStore settings(dir.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMotionEnabled(false);
        ApiClient api(DeviceIdentity::temporary());
        CommentsController comments(api, false, nullptr);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
Window {
    id: host
    width: 900; height: 760; visible: true
    required property CommentsController controller
    CommentMedia { anchors.fill: parent; controller: host.controller; uiScale: 1 }
})",
                          QUrl("qrc:/preview-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"controller", QVariant::fromValue(&comments)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *scene = window->contentItem();
        auto *media = visual(scene, "commentMedia");
        QVERIFY(media);
        QVERIFY(media->setProperty("uiScale", uiScale));
        QVariantList pictures;
        for (const QSize size : {QSize(120, 800), QSize(900, 120)}) {
            QImage image(size, QImage::Format_RGB32);
            image.fill(Qt::blue);
            const auto path = dir.filePath(QString::number(size.width()) + ".png");
            QVERIFY(image.save(path));
            pictures.append(QVariantMap{{"url", QUrl::fromLocalFile(path).toString()}});
        }
        const auto open = [&] {
            return QMetaObject::invokeMethod(media, "preview", Q_ARG(QVariant, QVariant(pictures)),
                                             Q_ARG(int, 0));
        };
        QVERIFY(open());
        QTRY_VERIFY(!popups(window).isEmpty());
        QPointer<QObject> dialog = popups(window).first();
        auto *stage = visual(scene, "imagePreviewStage");
        auto *picture = visual(scene, "imagePreviewImage");
        auto *badge = visual(scene, "imagePreviewZoom", true);
        QVERIFY(stage && picture && badge);
        QTRY_VERIFY(stage->property("ready").toBool());
        const auto center = stage->mapToScene(stage->boundingRect().center()).toPoint();
        const auto offset = [&] {
            return picture->mapToScene(picture->boundingRect().center()) -
                   stage->mapToScene(stage->boundingRect().center());
        };
        // A native trackpad pinch reaches the window separately from pixel scrolling.
        QPointingDevice pad("preview pad", 9006, QInputDevice::DeviceType::TouchPad,
                            QPointingDevice::PointerType::Finger,
                            QInputDevice::Capability::Position, 2, 0);
        const auto pinch = [&](QPoint anchor, int fingers, std::initializer_list<qreal> changes) {
            const auto send = [&](Qt::NativeGestureType type, qreal value) {
                QNativeGestureEvent event(type, &pad, fingers, anchor, anchor,
                                          window->mapToGlobal(anchor), value, {});
                QGuiApplication::sendEvent(window, &event);
            };
            send(Qt::BeginNativeGesture, 0);
            for (const auto change : changes)
                send(Qt::ZoomNativeGesture, change);
            send(Qt::EndNativeGesture, 0);
        };
        const auto anchor = center + QPoint(0, 80);
        QPointingDevice mouse("preview mouse", 9007, QInputDevice::DeviceType::Mouse,
                              QPointingDevice::PointerType::Generic,
                              QInputDevice::Capability::Position, 1, 3);
        const auto scroll = [&](const QPointingDevice &device, QPoint pixels, QPoint angle,
                                Qt::ScrollPhase phase = Qt::NoScrollPhase) {
            QWheelEvent event(anchor, window->mapToGlobal(anchor), pixels, angle, Qt::NoButton,
                              Qt::NoModifier, phase, false, Qt::MouseEventNotSynthesized, &device);
            QGuiApplication::sendEvent(window, &event);
            QVERIFY(event.isAccepted());
        };
        scroll(pad, {}, {}, Qt::ScrollBegin);
        scroll(pad, {14, 25}, {28, 50}, Qt::ScrollUpdate);
        scroll(pad, {}, {}, Qt::ScrollEnd);
        QCOMPARE(picture->scale(), 1.);
        QCOMPARE(picture->position(), QPointF());
        QCOMPARE(dialog->property("index").toInt(), 0);
        pinch(anchor, 2, {.25, .2});
        QVERIFY(qAbs(picture->scale() - 1.5) < .001);
        scroll(pad, {0, 12}, {}, Qt::ScrollMomentum);
        QVERIFY(qAbs(offset().y() + 40) < 1);
        QCOMPARE(picture->x(), 0.);
        QCOMPARE(badge->property("text").toString(), "150%");
        pinch(anchor, 0, {-.2});
        QVERIFY(qAbs(picture->scale() - 1.2) < .001);
        QVERIFY(qAbs(offset().y() + 16) < 1);
        const auto beforePan = offset().y();
        scroll(pad, {}, {}, Qt::ScrollBegin);
        scroll(pad, {20, 12}, {40, 24}, Qt::ScrollUpdate);
        QCOMPARE(picture->x(), 0.);
        QCOMPARE(offset().y(), beforePan + 12);
        scroll(pad, {0, 6}, {0, 12}, Qt::ScrollMomentum);
        QCOMPARE(offset().y(), beforePan + 18);
        scroll(pad, {}, {}, Qt::ScrollEnd);
        scroll(pad, {0, -400}, {0, -800});
        QCOMPARE(picture->y(), -stage->property("limitY").toReal());
        QVERIFY(qAbs(picture->scale() - 1.2) < .001);
        QTest::keyClick(window, Qt::Key_0);
        scroll(mouse, {20, 0}, {});
        QCOMPARE(picture->scale(), 1.);
        // Cocoa may also report pixel deltas for a notched mouse wheel.
        scroll(mouse, {0, 20}, {0, 120});
        QVERIFY(qAbs(picture->scale() - 1.2) < .001);
        QVERIFY(qAbs(offset().y() + 16) < 1);
        QVERIFY(badge->isVisible());
        QCOMPARE(badge->property("text").toString(), "120%");
        QContextMenuEvent event(QContextMenuEvent::Mouse, center, window->mapToGlobal(center));
        QGuiApplication::sendEvent(window, &event);
        QTRY_COMPARE(popups(window).size(), 2);
        auto menus = popups(window);
        menus.removeAll(dialog);
        QPointer<QObject> menu = menus.first();
        QCOMPARE(menu->objectName(), "commentCopyMenu");
        QCOMPARE(menu->property("image"), pictures.first().toMap().value("url"));
        pinch(anchor, 2, {.5});
        QVERIFY(qAbs(picture->scale() - 1.2) < .001);
        QVERIFY(qAbs(offset().y() + 16) < 1);
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu && stage->property("ready").toBool());
        QTest::mousePress(window, Qt::LeftButton, {}, center);
        QTest::mouseMove(window, center + QPoint(175, 220));
        QCOMPARE(picture->x(), 0.);
        QVERIFY(stage->property("limitY").toReal() > 0);
        QCOMPARE(picture->y(), stage->property("limitY").toReal());
        QTest::keyClick(window, Qt::Key_0);
        QTest::mouseMove(window, center - QPoint(0, 120));
        QTest::mouseRelease(window, Qt::LeftButton, {}, center);
        QCOMPARE(picture->y(), 0.);
        QCOMPARE(picture->scale(), 1.);
        QVERIFY(!badge->isVisible());
        for (int i = 0; i < 14; ++i)
            scroll(mouse, {}, {0, 120});
        QVERIFY(qAbs(picture->scale() - std::pow(1.2, 10)) < .001);
        for (int i = 0; i < 10; ++i)
            QTest::keyClick(window, Qt::Key_Minus);
        QCOMPARE(picture->scale(), 1.);
        QTest::keyClick(window, Qt::Key_Equal);
        QVERIFY(picture->scale() > 1);
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(dialog->property("index").toInt(), 1);
        QTRY_VERIFY(stage->property("ready").toBool());
        QCOMPARE(picture->scale(), 1.);
        QTest::keyClick(window, Qt::Key_Plus);
        QVERIFY(stage->property("limitX").toReal() > 0);
        QCOMPARE(stage->property("limitY").toReal(), 0.);
        scroll(pad, {18, 0}, {}, Qt::ScrollMomentum);
        QCOMPARE(picture->position(), QPointF());
        scroll(pad, {-22, 5}, {-44, 10});
        QCOMPARE(offset(), QPointF(-22, 0));
        scroll(pad, {-500, 0}, {});
        QCOMPARE(picture->x(), -stage->property("limitX").toReal());
        QCOMPARE(dialog->property("index").toInt(), 1);
        QVERIFY(qAbs(picture->scale() - 1.2) < .001);
        QTest::mouseDClick(window, Qt::LeftButton, {}, center);
        QCOMPARE(picture->scale(), 1.);
        scroll(mouse, {}, {0, 120});
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog);
        QVERIFY(open());
        QTRY_VERIFY(visual(scene, "imagePreviewImage"));
        QCOMPARE(visual(scene, "imagePreviewImage")->scale(), 1.);
        root.reset();
        comments.shutdown();
        api.shutdown();
    }
    void commentMediaOffscreen_data()
    {
        QTest::addColumn<bool>("legacy");
        QTest::newRow("newest") << false;
        if (qEnvironmentVariableIsSet("ECHO_COMMENT_MEDIA_LIVE"))
            QTest::newRow("original-http") << true;
    }
    void commentMediaOffscreen()
    {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Uses an isolated clipboard");
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ThemeStore theme(prefs);
        ApiClient api(DeviceIdentity::temporary());
        QmlImageNetworkFactory factory(dir.filePath("images"));
        QQmlEngine engine;
        engine.setNetworkAccessManagerFactory(&factory);
        theme.attachToEngine(engine);
        const bool live = qEnvironmentVariableIsSet("ECHO_COMMENT_MEDIA_LIVE");
        QFETCH(bool, legacy);
        CommentsController c(api, live, nullptr);
        if (legacy)
            c.configure(ApiClient::CommentResource::Music, "129113484", "Song", 129113484,
                        "b25a7e1a0bbe69bd7d82dc16f223a13a");
        else
            c.configure(ApiClient::CommentResource::Music, "27602112", "Song", 27602112,
                        "7898F6BEEB0C7FF6EA33B9F96C0977D3");
        c.setPresented(true);
        if (!live)
            DetailsTestAccess::comments(c, 5);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
import EchoMusic.Theme
Window {
 id:window
 required property CommentsController controller
 visible:true
 width:860
 height:720
 color:Theme.main
 CommentsView {anchors.fill:parent;controller:window.controller;contentInset:24;compact:window.width<500;showSections:!compact}
})",
                          QUrl("qrc:/comment-media-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"controller", QVariant::fromValue(&c)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *scene = window->contentItem();
        QTRY_VERIFY(visual(scene, "commentAddImage"));
        QVERIFY(!visual(scene, "commentAddImage")->isEnabled());
        auto *tabs = visual(scene, "commentSections");
        QVERIFY(tabs);
        QCOMPARE(tabs->property("labels").toStringList(),
                 QStringList({"全部", "热度", "时间", "分类", "热词"}));
        QVERIFY(QMetaObject::invokeMethod(tabs, "picked", Q_ARG(int, 1)));
        QCOMPARE(c.tab(), 3);
        QVERIFY(QMetaObject::invokeMethod(tabs, "picked", Q_ARG(int, 2)));
        QCOMPARE(c.tab(), 4);
        if (legacy)
            QVERIFY(QMetaObject::invokeMethod(tabs, "picked", Q_ARG(int, 0)));
        QTRY_VERIFY_WITH_TIMEOUT(!c.loading() && c.model()->rowCount() > 0, 20000);
        QTRY_VERIFY(visual(scene, "commentContent"));
        auto *body = visual(scene, "commentContent");
        const auto at = body->mapToScene(QPointF(6, 6)).toPoint();
        QContextMenuEvent menuEvent(QContextMenuEvent::Mouse, at, window->mapToGlobal(at));
        QGuiApplication::sendEvent(window, &menuEvent);
        QTRY_VERIFY(!popups(window).isEmpty());
        QPointer<QObject> menu = popups(window).first();
        QCOMPARE(menu->objectName(), "commentCopyMenu");
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu);
        c.copyContent(tabs, "复制正文", {});
        QCOMPARE(QGuiApplication::clipboard()->text(), "复制正文");
        QImage example(64, 64, QImage::Format_RGB32);
        example.fill(Qt::blue);
        const auto path = dir.filePath("image.png");
        QVERIFY(example.save(path));
        c.addImages({QUrl::fromLocalFile(path)});
        QTRY_COMPARE(c.imagePreviews().size(), 1);
        QTRY_VERIFY(visual(scene, "commentDraftThumbnail"));
        QTRY_VERIFY(visual(scene, "commentDraftThumbnail")->property("hasArtwork").toBool());
        const auto output = qEnvironmentVariable("ECHO_COMMENT_MEDIA_ARTIFACTS");
        if (!output.isEmpty())
            QVERIFY(QDir().mkpath(output));
        auto *counter = visual(scene, "commentCharacterCount");
        auto *picker = visual(scene, "commentAddImage");
        auto *send = visual(scene, "commentSend");
        QVERIFY(counter && picker && send);
        for (int width : {860, 460}) {
            window->setWidth(width);
            theme.setMode(width == 460 ? ThemeStore::Dark : ThemeStore::Light);
            QVERIFY(Test::settleNativeItem(send));
            QVERIFY(counter->x() + counter->width() < picker->x());
            QVERIFY(picker->x() + picker->width() < send->x());
            if (!output.isEmpty()) {
                QTest::qWait(300); // Let the palette and thumbnail fade settle for the capture.
                QVERIFY(window->grabWindow().save(output + QString("/comments-%1.png").arg(width)));
            }
        }
        QTRY_COMPARE(tabs->property("labels").toStringList(),
                     QStringList({"全部", "热度", "时间"}));
        if (live) {
            int row = -1;
            QUrl url;
            for (int i = 0; i < c.model()->rowCount(); ++i) {
                auto images = c.model()
                                  ->data(c.model()->index(i), CommentsModel::Entry)
                                  .toMap()
                                  .value("images")
                                  .toList();
                if (images.isEmpty())
                    continue;
                url = images.first().toMap().value("url").toUrl();
                row = i;
                break;
            }
            QVERIFY(row >= 0);
            if (legacy)
                QCOMPARE(url.scheme(), "http");
            auto *list = visual(scene, "commentsList");
            QVERIFY(list);
            auto *view = visual(scene, "commentsView");
            QVERIFY(view);
            c.copyContent(view, "<文字>&图片", url);
            QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::clipboard()->mimeData()->hasImage(), 15000);
            QCOMPARE(QGuiApplication::clipboard()->text(), "<文字>&图片");
            QVERIFY(
                QGuiApplication::clipboard()->mimeData()->html().contains("&lt;文字&gt;&amp;图片"));
            for (int step = 0; step < 40 && !visual(scene, "commentPicture"); ++step) {
                list->setProperty("contentY", step * 200.);
                QTest::qWait(60);
            }
            auto *tile = visual(scene, "commentPicture");
            QVERIFY(tile);
            auto *thumbnail = visual(tile, "coverImage", true);
            QVERIFY(thumbnail);
            QTRY_COMPARE(thumbnail->property("source").toUrl(), url);
            QTRY_COMPARE_WITH_TIMEOUT(thumbnail->property("status").toInt(), 1, 15000);
            QVERIFY(QMetaObject::invokeMethod(tile, "click"));
            QTRY_VERIFY(!popups(window).isEmpty());
            QPointer<QObject> preview = popups(window).first();
            QCOMPARE(preview->objectName(), "imagePreview");
            QTRY_VERIFY(visual(scene, "imagePreviewImage"));
            auto *picture = visual(scene, "imagePreviewImage");
            QCOMPARE(picture->property("source").toUrl(), url);
            QTRY_COMPARE_WITH_TIMEOUT(picture->property("status").toInt(), 1, 15000);
            QVERIFY(QMetaObject::invokeMethod(preview, "close"));
            QTRY_VERIFY(!preview);
        }
        root.reset();
        c.shutdown();
        api.shutdown();
    }
    void incrementalCommentsAndStaleSession()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {{"mixSongId", "32042818"}}, "32042818"));
        auto *c = service.songFor(router.current());
        QVERIFY(c);
        auto *comments = c->comments();
        QAbstractItemModelTester tester(comments->model(),
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        DetailsTestAccess::pending(*comments, 1001);
        DetailsTestAccess::accept(
            *comments, 1001,
            {{"comments", QJsonArray{DetailsTestAccess::row(1), DetailsTestAccess::row(2)}},
             {"total", 72}});
        QCOMPARE(comments->model()->rowCount(), 2);
        QVERIFY(comments->hasMore());
        QSignalSpy reset(comments->model(), &QAbstractItemModel::modelReset);
        QSignalSpy inserted(comments->model(), &QAbstractItemModel::rowsInserted);
        DetailsTestAccess::pending(*comments, 1002, "all", 2);
        DetailsTestAccess::accept(
            *comments, 1002, {{"comments", QJsonArray{DetailsTestAccess::row(3)}}, {"total", 72}});
        QCOMPARE(comments->model()->rowCount(), 3);
        QCOMPARE(reset.size(), 0);
        QCOMPARE(inserted.size(), 1);
        DetailsTestAccess::pending(*comments, 1005, "all", 3);
        auto updated = DetailsTestAccess::row(3);
        updated["content"] = "同一评论更新资料";
        DetailsTestAccess::accept(*comments, 1005,
                                  {{"comments", QJsonArray{updated}}, {"total", 72}});
        QCOMPARE(comments->model()->rowCount(), 3);
        QVERIFY(!comments->hasMore());
        QCOMPARE(comments->model()
                     ->data(comments->model()->index(2), CommentsModel::Entry)
                     .toMap()
                     .value("content")
                     .toString(),
                 QString("同一评论更新资料"));
        QCOMPARE(reset.size(), 0);
        DetailsTestAccess::pending(*comments, 1003);
        api.advanceSession();
        DetailsTestAccess::accept(*comments, 1003,
                                  {{"comments", QJsonArray{DetailsTestAccess::row(4)}}});
        QCOMPARE(comments->model()->rowCount(), 0);
        comments->setDraft(QString::fromUtf8("保留草稿🎵"));
        DetailsTestAccess::feedMutation(*comments, 1004, comments->draft());
        comments->setDraft("用户已继续编辑");
        DetailsTestAccess::accept(*comments, 1004, {{"accepted", true}});
        QCOMPARE(comments->draft(), QString("用户已继续编辑"));
        QVERIFY(router.navigate("mv-detail", {}, "33958"));
        auto *mv = service.mvFor(router.current());
        DetailsTestAccess::choices(*mv);
        QCOMPARE(mv->sources().size(), 2);
        QCOMPARE(mv->sources().first().toMap().value("codec").toString(), QString("H.265"));
        QCOMPARE(mv->sources().last().toMap().value("codec").toString(), QString("H.264"));
        QCOMPARE(mv->sources().last().toMap().value("width").toInt(), 1920);
        QCOMPARE(mv->sources().last().toMap().value("size_bytes").toInt(), 123);
        QCOMPARE(mv->sourceHash(), QString("COMPATIBLE-H264"));
        DetailsTestAccess::open(*mv, "https://example.invalid/unpresented-video.mp4");
        QVERIFY(!mv->player());
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void defaultMvQualitySelectsResolutionAndPreservesManualChoice()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("preferences.ini"));
        settings.setValue("playback/defaultMvQuality", "auto");
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings);
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        QVERIFY(router.navigate("mv-detail", {{"hash", "entry-540"}}, "123"));
        auto *mv = service.mvFor(router.current());
        const QJsonArray sources{
            QJsonObject{{"hash", "entry-540"}, {"quality", "qhd"}, {"codec", "H.264"}},
            QJsonObject{{"hash", "high-1080"}, {"quality", "fhd"}, {"codec", "H.265"}},
            QJsonObject{{"hash", "compatible-1080"}, {"quality", "fhd"}, {"codec", "H.264"}},
            QJsonObject{{"hash", "middle-720"}, {"quality", "hd"}, {"codec", "H.264"}}};
        DetailsTestAccess::sources(*mv, sources);
        QCOMPARE(playback.preferences()->defaultMvQuality(), QString("fhd"));
        QVERIFY(!settings.contains("playback/defaultMvQuality"));
        QCOMPARE(mv->sourceHash(), QString("compatible-1080"));
        playback.preferences()->setDefaultMvQuality("hd");
        QCOMPARE(mv->sourceHash(), QString("middle-720"));
        playback.preferences()->setDefaultMvQuality("qhd");
        QCOMPARE(mv->sourceHash(), QString("entry-540"));
        playback.preferences()->setDefaultMvQuality("ld");
        QCOMPARE(mv->sourceHash(), QString("entry-540"));
        mv->selectSource("middle-720");
        playback.preferences()->setDefaultMvQuality("fhd");
        QCOMPARE(mv->sourceHash(), QString("middle-720"));
        DetailsTestAccess::sources(*mv, sources);
        QCOMPARE(mv->sourceHash(), QString("middle-720"));
        PlaybackPreferences restored(settings);
        QCOMPARE(restored.defaultMvQuality(), QString("fhd"));
        restored.setDefaultMvQuality("unsupported");
        QCOMPARE(restored.defaultMvQuality(), QString("fhd"));
        restored.setDefaultMvQuality("auto");
        QCOMPARE(restored.defaultMvQuality(), QString("fhd"));
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void commentAndDetailEntrypointsStaySeparate()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        PlaybackServiceTestAccess::hold(playback);
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        ShellController shell(prefs, router);
        shell.attachPlayback(playback);
        service.attachShell(shell);
        PlaybackServiceTestAccess::current(playback);
        const auto queueSize = playback.queue()->rowCount();
        QSignalSpy opened(&shell, &ShellController::songPageOpened);
        QSignalSpy mvOpened(&shell, &ShellController::mvPageOpened);
        QVERIFY(shell.invokePlayerCommand(ShellController::Comments));
        QCOMPARE(router.current()->name(), QString("song-comments"));
        QCOMPARE(router.current()->resourceId(), QString("32042818"));
        QVERIFY(!router.current()->query().contains("mainTab"));
        QVERIFY(service.songFor(router.current()));
        QVERIFY(shell.invokePlayerCommand(ShellController::SongDetails));
        QCOMPARE(router.current()->name(), QString("song-detail"));
        QCOMPARE(opened.size(), 2);
        QCOMPARE(playback.queue()->rowCount(), queueSize);
        auto *actions = shell.playerbarActions();
        bool found = false;
        for (int row = 0; row < actions->rowCount(); ++row) {
            const auto index = actions->index(row);
            if (actions->data(index, ShellActionModel::KeyRole).toString() != "host/song-details")
                continue;
            found = true;
            QCOMPARE(actions->data(index, ShellActionModel::TitleRole).toString(),
                     QString("歌曲详情"));
            QCOMPARE(actions->data(index, ShellActionModel::PreferredRole).toInt(),
                     int(ShellActionModel::More));
        }
        QVERIFY(found);
        auto *detail = service.songFor(router.current());
        DetailsTestAccess::seed(*detail);
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent menu(&engine);
        menu.setData("import EchoMusic.Music\nSongContextMenu { songId: \"32042818\" }", QUrl());
        QScopedPointer<QObject> menuObject(menu.createWithInitialProperties(
            {{"commands", QVariant::fromValue(detail->actions())}}));
        QVERIFY2(menuObject, qPrintable(menu.errorString()));
        auto *entry = menuObject->findChild<QObject *>("songMenuDetails");
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QString("歌曲详情"));
        QSignalSpy detailRequested(playback.songCommands(), &SongCommands::detailsRequested);
        QVERIFY(QMetaObject::invokeMethod(entry, "triggered"));
        QCOMPARE(detailRequested.size(), 1);
        shell.setLyricPageActive(true);
        QSignalSpy popup(&shell, &ShellController::playbackPopupRequested);
        QVERIFY(shell.invokePlayerCommand(ShellController::Comments));
        QCOMPARE(popup.size(), 1);
        QCOMPARE(popup[0][0].toString(), QString("comments"));
        QCOMPARE(router.current()->name(), QString("song-detail"));
        const auto *beforeDetails = router.current();
        const auto openedBefore = opened.size();
        QVERIFY(shell.invokePlayerCommand(ShellController::SongDetails));
        QCOMPARE(popup.last()[0].toString(), QString("song-details"));
        QCOMPARE(router.current(), beforeDetails);
        QCOMPARE(opened.size(), openedBefore);
        QVERIFY(shell.invokePlayerCommand(ShellController::Mv));
        QCOMPARE(router.current()->name(), QString("mv-detail"));
        QCOMPARE(mvOpened.size(), 1);
        PlaybackTrack missingId;
        missingId.id = "missing-catalog-id";
        playback.songCommands()->openMv(missingId);
        QCOMPARE(mvOpened.size(), 1);
        service.shutdown();
        router.shutdown();
        playback.songCommands()->openMv(playback.currentTrack());
        QCOMPARE(mvOpened.size(), 1);
        playback.shutdown();
        api.shutdown();
    }
    void songRankingHistory()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService details(api, playback, router, false);
        details.registerRoutes(router);
        QVERIFY(router.navigate("song-detail", {}, "32042818"));
        auto *song = details.songFor(router.current());
        QVERIFY(song);
        ThemeStore theme(prefs);
        theme.setMotionEnabled(true);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Details
import EchoMusic.Shell
Window {
    id: host
    required property SongDetailContext detail
    required property RouteController router
    visible: true
    width: 800
    height: 800
    flags: Qt.Tool | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    EchoPopupLoader {
        id: owner
        hostItem: host.contentItem
        sourceComponent: PlaybackSongDetailDrawer {
            detailContext: host.detail
            router: host.router
        }
    }
    Loader {
        id: surface
        anchors.fill: parent
        active: false
        sourceComponent: EchoPageScrollContainer {
            id: viewport
            objectName: "rankingViewport"
            scrollView: comments.listView
            CommentsView {
                id: comments
                anchors.fill: parent
                controller: host.detail.comments
                pageContainer: viewport
                topMargin: 196
                showComments: false
                detailContent: Component {
                    SongDetailContent {
                        width: comments.listView.width
                        detail: host.detail
                        router: host.router
                    }
                }
            }
        }
    }
    function showPage(): void { surface.active = true; }
    function showDetails(): void { owner.open(); }
    function hideDetails(): void { owner.close(); }
})",
                          QUrl("qrc:/song-ranking-history.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"detail", QVariant::fromValue(song)}, {"router", QVariant::fromValue(&router)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *scene = window->contentItem();
        QVERIFY(QMetaObject::invokeMethod(window, "showDetails"));
        QTRY_VERIFY(visual(scene, "playbackSongDetailScroll"));
        DetailsTestAccess::indexHistory(*song);
        QCOMPARE(song->rankings().size(), 1);
        QTRY_VERIFY(visual(scene, "songIndexMetric-2"));
        QTRY_VERIFY(visual(scene, "songIndexWindows"));
        auto *plot = visual(scene, "songIndexPlot");
        QVERIFY(plot);
        QTRY_VERIFY(plot->width() > 0 &&
                    qAbs(plot->property("step").toDouble() * 30 - plot->width()) < 0.01);
        int nearest = -1;
        QVERIFY(QMetaObject::invokeMethod(plot, "nearest", Q_RETURN_ARG(int, nearest),
                                          Q_ARG(double, plot->width() * 0.3)));
        QCOMPARE(nearest, 1);
        QPointer<QQuickItem> number = visual(scene, "songIndexMetric-2");
        QTRY_VERIFY(visual(number, "rollingDigitValue"));
        QTRY_VERIFY(visual(number, "rollingDigitValue")->property("text").toInt() > 0);
        QVERIFY(visual(number, "rollingDigitValue")->property("text").toInt() < 9);
        theme.setMotionEnabled(false);
        QTRY_VERIFY(!visual(number, "rollingDigitValue", true));
        QCOMPARE(number->property("text").toString(), "99");
        QVERIFY(!visual(scene, "songDailyPosition", true));
        auto *toggle = visual(scene, "songRankingToggle");
        QVERIFY(toggle && QMetaObject::invokeMethod(toggle, "click"));
        QTRY_COMPARE(visualCount(scene, "songDailyPosition"), 4);
        DetailsTestAccess::achievements(*song);
        const auto groups = song->rankings();
        QCOMPARE(groups.size(), 2);
        const auto rows = groups[0].toMap()["items"].toList();
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows[0].toMap()["name"].toString(), "TOP500榜");
        QCOMPARE(rows[0].toMap()["count"].toInt(), 1319);
        QCOMPARE(rows[1].toMap()["history"].toList().size(), 2);
        QCOMPARE(rows[2].toMap()["count"].toInt(), 298);
        QCOMPARE(rows[3].toMap()["name"].toString(), "潜力榜");
        const auto other = groups[1].toMap()["items"].toList();
        QCOMPARE(other.size(), 1);
        QVERIFY(!other[0].toMap().contains("history"));
        QTRY_COMPARE(visualCount(scene, "songDailyPosition"), 4);
        QCOMPARE(visual(scene, "songDailyPosition")->property("text").toString(), "第 320 名");
        QCOMPARE(visual(scene, "songIndexMetric-2"), number.data());
        toggle = visual(scene, "songRankingToggle");
        QVERIFY(toggle && QMetaObject::invokeMethod(toggle, "click"));
        QTRY_VERIFY(!visual(scene, "songDailyPosition", true));
        QVERIFY(QMetaObject::invokeMethod(window, "hideDetails"));
        QTRY_VERIFY(!number);
        window->resize(800, 440);
        QVERIFY(QMetaObject::invokeMethod(window, "showPage"));
        QTRY_VERIFY(visual(scene, "rankingViewport") && visual(scene, "songRankingToggle"));
        auto *viewport = visual(scene, "rankingViewport");
        toggle = visual(scene, "songRankingToggle");
        auto settle = [&] {
            Test::FrameSpy frame(window);
            window->update();
            QTRY_VERIFY(frame.size() > 0);
        };
        settle();
        QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 10000.)));
        settle();
        const auto offset = viewport->property("scrollTop").toReal();
        QVERIFY(offset > 0);
        const auto before = toggle->mapToItem(viewport, QPointF{}).y();
        for (int i = 0; i < 2; ++i) {
            QVERIFY(QMetaObject::invokeMethod(toggle, "click"));
            QTRY_COMPARE(visualCount(scene, "songDailyPosition"), i == 0 ? 4 : 0);
            settle();
            QCOMPARE(viewport->property("scrollTop").toReal(), offset);
            QCOMPARE(toggle->mapToItem(viewport, QPointF{}).y(), before);
        }
        root.reset();
        details.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void songRouteTypeNormalization()
    {
        RouteController router;
        for (const auto &name : {QString("song-detail"), QString("song-comments")}) {
            QVERIFY(router.registerPage({name, "/" + name + "/:id", QUrl("qrc:/song.qml")}));
            for (const auto *type : {"music", "album", "playlist"}) {
                const QVariantMap query{{"type", type}, {"hash", "abc"}};
                QVERIFY(router.navigate(name, query, "123"));
                QCOMPARE(router.current()->query(), query);
            }
            QVERIFY(!router.navigate(name, {{"type", 12}}, "123"));
            router.replaceQuery({{"type", "invalid"}, {"hash", "abc"}});
            QCOMPARE(router.current()->query().value("type").toString(), "music");
            QCOMPARE(router.current()->query().value("hash").toString(), "abc");
            QVERIFY(router.replace(name, {{"type", ""}}, "123"));
            QCOMPARE(router.current()->query().value("type").toString(), "music");
        }
    }
    void commentReadsDoNotWaitForDetailsAndDetailsDoNotLoadComments()
    {
        QTemporaryDir dir;
        SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        QStringList calls;
        ApiInterceptDone related;
        QHash<int, ApiInterceptDone> trends;
        const auto interceptor = api.addInterceptor(
            100, [&](const QJsonObject &request, ApiInterceptNext, ApiInterceptDone done) {
                calls.append(request.value("operation").toString());
                if (calls.last() == "song_exponent_trend")
                    trends.insert(request["query"].toObject()["days"].toInt(), std::move(done));
                if (calls.last() == "play_page_related")
                    related = std::move(done);
                return std::function<void()>([] {});
            });
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, true);
        service.registerRoutes(router);
        const QVariantMap query{{"mixSongId", "32042818"},
                                {"artistId", "3520"},
                                {"hash", "105A2705BEEE36A8BED029A8E1A6311D"}};
        auto comments = query;
        comments.insert("type", "");
        QVERIFY(router.navigate("song-comments", comments, "32042818"));
        QCOMPARE(router.current()->query().value("type").toString(), "music");
        QVERIFY(service.songFor(router.current()));
        QTRY_VERIFY(!calls.isEmpty());
        QVERIFY(std::all_of(calls.begin(), calls.end(),
                            [](const QString &call) { return call.startsWith("comment_"); }));
        calls.clear();
        auto unknown = query;
        unknown.insert("type", "unknown");
        QVERIFY(router.navigate("song-detail", unknown, "32042818"));
        QCOMPARE(router.current()->query().value("type").toString(), "music");
        auto *detail = service.songFor(router.current());
        QVERIFY(detail);
        QTRY_VERIFY(calls.contains("privilege_lite"));
        QVERIFY(!calls.contains("comment_music_main"));
        DetailsTestAccess::metadata(*detail, {{"id", "32042818"}});
        QTRY_VERIFY(calls.contains("song_exponent") && calls.contains("song_exponent_rank") &&
                    calls.contains("song_exponent_trend"));
        QTRY_VERIFY(calls.contains("play_page_related"));
        detail->retryListening();
        QCOMPARE(calls.count("play_page_related"), 1);
        QVERIFY(related);
        related(
            {0,
             R"({"listeners":120,"artist":"周杰伦","artist_id":"3520","provider_extension":{"raw":true}})"});
        QTRY_COMPARE(detail->listening().value("listeners").toInt(), 120);
        QCOMPARE(detail->listening().value("artist_id").toString(), QString("3520"));
        QVERIFY(!detail->listening().contains("provider_extension"));
        QTRY_VERIFY(trends.contains(30));
        detail->selectTrendDays(90);
        QTRY_VERIFY(trends.contains(90));
        trends.take(30)({0, R"({"points":[{"timestamp":123,"index":99}]})"});
        QVERIFY(!detail->musicIndex().contains("points"));
        trends.take(90)(
            {0,
             R"({"points":[{"timestamp":1795190400,"index":0},{"timestamp":1797696000,"index":23.1}]})"});
        QTRY_COMPARE(detail->musicIndex().value("points").toList().size(), 2);
        detail->selectTrendDays(365);
        QCOMPARE(detail->trendDays(), 90);
        detail->selectTrendDays(366);
        QTRY_VERIFY(trends.contains(366));
        trends.take(366)({1, R"({"message":"unavailable"})"});
        QTRY_VERIFY(detail->musicIndex().contains("trendError"));
        detail->retryTrend();
        QTRY_VERIFY(trends.contains(366));
        trends.take(366)({0, R"({"points":[]})"});
        QTRY_VERIFY(detail->musicIndex().contains("points"));
        detail->selectTrendDays(90);
        QCOMPARE(detail->musicIndex().value("points").toList().size(), 2);
        detail->selectTrendDays(366);
        QVERIFY(detail->musicIndex().value("points").toList().isEmpty());
        detail->retryIndex();
        QCOMPARE(calls.count("song_exponent_trend"), 4);
        QCOMPARE(calls.count("song_exponent_rank"), 1);
        QCOMPARE(calls.count("song_exponent"), 1);
        DetailsTestAccess::finishDetailReads(*detail);
        QTRY_VERIFY(calls.contains("favorite_count") && calls.contains("comment_count"));
        QVERIFY(std::none_of(calls.begin(), calls.end(), [](const QString &call) {
            return call.startsWith("comment_music_main");
        }));
        QVERIFY(api.setAccount(43, "second-fixture-only"));
        QVERIFY(detail->listening().isEmpty());
        service.shutdown();
        router.shutdown();
        playback.shutdown();
        api.removeInterceptor(interceptor);
        api.shutdown();
    }
    void detailNavigationUsesTypeAndAssociatedIdentities()
    {
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        ShellController commands(prefs, router);
        auto track = PlaybackTrack::fromDomain(
            {{"id", "1"},
             {"title", "两位歌手"},
             {"artists", QJsonArray{QJsonObject{{"id", 3520}, {"name", "歌手 A"}},
                                    QJsonObject{{"id", 6743}, {"name", "歌手 B"}}}},
             {"album_id", "960399"}});
        commands.attachPlayback(playback);
        service.attachShell(commands);
        playback.songCommands()->openDetails(track);
        QVERIFY(router.current());
        QCOMPARE(router.current()->name(), QString("song-detail"));
        QVERIFY(!router.current()->query().contains("artists"));
        auto *context = service.songFor(router.current());
        QVERIFY(context);
        QCOMPARE(context->artistLinks().size(), 2);
        QCOMPARE(context->artistLinks()[0].toMap()["id"].toString(), QString("3520"));
        QCOMPARE(context->artistLinks()[1].toMap()["id"].toString(), QString("6743"));
        DetailsTestAccess::metadata(
            *context, {{"id", "1"},
                       {"album_id", "2603117"},
                       {"artists", QJsonArray{QJsonObject{{"id", 6743}, {"name", "云朵"}}}}});
        QCOMPARE(context->artistLinks()[0].toMap()["id"].toString(), QString("6743"));
        QCOMPARE(context->albumNavigationId(), QString("960399"));
        QVERIFY(router.navigate("song-detail", {}, "2"));
        context = service.songFor(router.current());
        for (const auto &invalid : {QJsonValue("0"), QJsonValue(0), QJsonValue(-1),
                                    QJsonValue("invalid"), QJsonValue()}) {
            DetailsTestAccess::navigation(*context, invalid, invalid);
            QVERIFY(context->artistNavigationId().isEmpty());
            QVERIFY(context->albumNavigationId().isEmpty());
        }
        DetailsTestAccess::navigation(*context, 6743, "2603117");
        QCOMPARE(context->artistNavigationId(), QString("6743"));
        QCOMPARE(context->albumNavigationId(), QString("2603117"));
        DetailsTestAccess::artists(*context, {QJsonObject{{"id", 6743}, {"name", "云朵"}},
                                              QJsonObject{{"name", "仅名称歌手"}}});
        QCOMPARE(context->artistLinks().size(), 2);
        QCOMPARE(context->artistLinks()[0].toMap()["id"].toString(), QString("6743"));
        QVERIFY(context->artistLinks()[1].toMap()["id"].toString().isEmpty());
        // Unlike list/player links, a detail album ID needs no album display name.
        QVERIFY(context->detail()["album"].toString().isEmpty());
        for (const auto &type : {QString("album"), QString("playlist")}) {
            QVERIFY(router.navigate("song-detail",
                                    {{"type", type}, {"artistId", "3520"}, {"albumId", "960399"}},
                                    type));
            context = service.songFor(router.current());
            QVERIFY(context->artistNavigationId().isEmpty());
            QVERIFY(context->albumNavigationId().isEmpty());
            DetailsTestAccess::artists(*context, {QJsonObject{{"id", 6743}, {"name", "云朵"}}});
            QVERIFY(context->artistLinks()[0].toMap()["id"].toString().isEmpty());
        }
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void nativeMvControlAlignment()
    {
        const auto clip = qEnvironmentVariable("ECHO_DETAILS_TEST_VIDEO");
        if (clip.isEmpty())
            QSKIP("Opt-in real local video decoder and native MV control pixels");
        QVERIFY(QFileInfo::exists(clip));
        QTemporaryDir directory;
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, preferences, nullptr, directory.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        ShellSettings settings(preferences);
        settings.setMvBarrageEnabled(false);
        ThemeStore theme(preferences);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &items) {
            for (const auto &item : items)
                warnings.append(item.toString());
        });
        QVERIFY(router.navigate("mv-detail", {}, "33958"));
        auto *mv = service.mvFor(router.current());
        DetailsTestAccess::seed(*mv);
        mv->setPresented(true);
        mv->setVolume(0);
        mv->setNetworkPreferences(nullptr);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Details
import EchoMusic.Shell
import EchoMusic.Theme
Window {
    id: window
    required property MvDetailContext detail
    required property ShellSettings settings
    property real uiScale: 1
    property bool full: false
    visible: true; width: 1150; height: 800; color: Theme.main
    Item {
        width: window.width / window.uiScale; height: window.height / window.uiScale
        scale: window.uiScale; transformOrigin: Item.TopLeft
        MvVideoSurface {
            x: window.full ? 0 : 32; y: window.full ? 0 : 32
            width: parent.width - (window.full ? 0 : 64)
            height: window.full ? parent.height : width * 9 / 16
            detail: window.detail; settings: window.settings; fullScreen: window.full
        }
    }
})",
                          QUrl("qrc:/mv-control-alignment.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"detail", QVariant::fromValue(mv)}, {"settings", QVariant::fromValue(&settings)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        DetailsTestAccess::open(*mv,
                                QUrl::fromLocalFile(QFileInfo(clip).absoluteFilePath()).toString());
        QTRY_VERIFY_WITH_TIMEOUT(mv->player() && mv->duration() > 10000, 15000);
        if (mv->playing())
            mv->toggle();
        QTRY_VERIFY(!mv->playing());
        mv->seek(5000);
        QTRY_VERIFY(qAbs(mv->position() - 5000) < 250);
        const auto path = qEnvironmentVariable("ECHO_MV_CONTROL_ARTIFACTS");
        if (!path.isEmpty())
            QVERIFY(QDir().mkpath(path));
        for (bool dark : {false, true})
            for (qreal scale : {1., 1.25})
                for (bool full : {false, true}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    root->setProperty("uiScale", scale);
                    root->setProperty("full", full);
                    QTest::qWait(150);
                    auto *seek = visual(window->contentItem(), "mvSeek");
                    auto *volume = visual(window->contentItem(), "mvVolume");
                    QVERIFY(seek && volume);
                    auto *track = seek->property("background").value<QQuickItem *>();
                    auto *volumeTrack = volume->property("background").value<QQuickItem *>();
                    QVERIFY(track && volumeTrack);
                    const qreal center = track->mapToScene(track->boundingRect().center()).y();
                    QCOMPARE(volumeTrack->mapToScene(volumeTrack->boundingRect().center()).y(),
                             center);
                    auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    const qreal pixel = qreal(window->width()) / frame.width();
                    for (const auto &name : {"mvPlayPause", "mvPositionText", "mvDurationText",
                                             "mvMute", "mvFullscreen"}) {
                        auto *control = visual(window->contentItem(), name);
                        QVERIFY(control);
                        const auto ink = Test::renderedInkCenter(frame, window, control, Qt::white);
                        QVERIFY2(ink, name);
                        QVERIFY2(qAbs(*ink - center) <= pixel,
                                 qPrintable(QString("%1 ink=%2 track=%3 physical delta=%4")
                                                .arg(name)
                                                .arg(*ink)
                                                .arg(center)
                                                .arg(qAbs(*ink - center) / pixel)));
                    }
                    const auto progress =
                        Test::renderedInkCenter(frame, window, seek, theme.accent());
                    QVERIFY(progress);
                    QVERIFY(qAbs(*progress - center) <= pixel);
                    if (!path.isEmpty())
                        QVERIFY(frame.save(path + QString("/mv-controls-%1-%2-%3.png")
                                                      .arg(dark ? "dark" : "light")
                                                      .arg(int(scale * 100))
                                                      .arg(full ? "full" : "normal")));
                }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        mv->setPresented(false);
        root.reset();
        service.shutdown();
        router.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void commentRowsKeepIdentityAcrossMetadataAndInsertions()
    {
        CommentsModel model;
        QAbstractItemModelTester tester(&model,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const auto row = [](int id, int likes = 0) {
            return QVariantMap{
                {"entry", QVariantMap{{"id", QString::number(id)}, {"likes", likes}}},
                {"kind", "comment"},
                {"rootId", QString::number(id)}};
        };
        model.replace({row(1), row(2), row(3)});
        QPersistentModelIndex first(model.index(0)), last(model.index(2));
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        model.replace({row(1, 10), row(2), row(3), row(4)});
        QCOMPARE(removed.size(), 0);
        QVERIFY(first.isValid() && last.isValid());
        QCOMPARE(first.data(CommentsModel::Entry).toMap()["likes"].toInt(), 10);
        model.replace({row(1, 20), row(9), row(2), row(3, 30), row(4)});
        QCOMPARE(removed.size(), 0);
        QCOMPARE(last.row(), 3);
        QCOMPARE(last.data(CommentsModel::Entry).toMap()["likes"].toInt(), 30);
        model.replace({row(1, 21), row(2), row(3, 31), row(4)});
        QCOMPARE(removed.size(), 1);
        QVERIFY(first.isValid() && last.isValid());
        QCOMPARE(last.row(), 2);
    }
    void commentExtentWorkloadCosts()
    {
        if (!qEnvironmentVariableIsSet("ECHO_COMMENTS_PERF"))
            QSKIP("Opt-in Release workload measurement");
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        ThemeStore theme(prefs);
        QVERIFY(router.navigate("song-comments", {}, "32042818"));
        auto *song = service.songFor(router.current());
        DetailsTestAccess::seed(*song);
        for (int count : {30, 400, 2000}) {
            DetailsTestAccess::variedComments(*song->comments(), count);
            QList<double> cold, reflow;
            for (int repeat = 0; repeat < 5; ++repeat) {
                CommentExtent extent;
                extent.setBodyFont(
                    theme.styledFont(theme.applicationFont(), 14, 400, 0, false, false));
                extent.setTimeFont(
                    theme.styledFont(theme.applicationFont(), 10, 400, 0, false, false));
                extent.setQuoteFont(
                    theme.styledFont(theme.applicationFont(), 12, 400, 0, false, false));
                extent.setLayoutWidth(760);
                QSignalSpy ready(&extent, &CommentExtent::changed);
                QElapsedTimer elapsed;
                elapsed.start();
                extent.setController(song->comments());
                while (ready.isEmpty() && elapsed.elapsed() < 10000)
                    QCoreApplication::processEvents();
                QVERIFY(!ready.isEmpty());
                cold.append(elapsed.nsecsElapsed() / 1e6);
                QVERIFY(extent.totalHeight() > count * 100);
                ready.clear();
                // Font invalidation exercises the same uncached text layout as
                // settled width reflow, without counting its 40ms debounce.
                elapsed.restart();
                extent.setBodyFont(
                    theme.styledFont(theme.applicationFont(), 15, 400, 0, false, false));
                while (ready.isEmpty() && elapsed.elapsed() < 10000)
                    QCoreApplication::processEvents();
                QVERIFY(!ready.isEmpty());
                reflow.append(elapsed.nsecsElapsed() / 1e6);
            }
            std::sort(cold.begin(), cold.end());
            std::sort(reflow.begin(), reflow.end());
            qInfo() << "comment_extent_perf" << count << "cold_median_ms" << cold[2]
                    << "cold_max_ms" << cold.last() << "reflow_median_ms" << reflow[2]
                    << "reflow_max_ms" << reflow.last();
        }
        service.shutdown();
        router.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void commentScrollKeepsVisibleRowsStable_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("zoomed");
        QTest::addColumn<int>("rowCount");
        for (bool dark : {false, true})
            for (bool zoomed : {false, true})
                for (int count : {30, 400})
                    QTest::newRow(qPrintable(QString("%1-%2-%3")
                                                 .arg(dark ? "dark" : "light")
                                                 .arg(zoomed ? 125 : 100)
                                                 .arg(count)))
                        << dark << zoomed << count;
    }
    void commentScrollKeepsVisibleRowsStable()
    {
        QTest::failOnWarning(QRegularExpression(".*TableView::forceLayout.*"));
        QFETCH(bool, dark);
        QFETCH(bool, zoomed);
        QFETCH(int, rowCount);
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"));
        RouteController router;
        DetailsService service(api, playback, router, false);
        service.registerRoutes(router);
        ShellSettings shell(prefs);
        ThemeStore theme(prefs);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        if (zoomed)
            for (int i = 0; i < 5; ++i)
                shell.zoomIn();
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible: true; width: 840; height: 740
 Rectangle { anchors.fill: parent; color: Theme.main }
 Item {
  width: window.width / window.settings.uiScale
  height: window.height / window.settings.uiScale
  scale: window.settings.uiScale; transformOrigin: Item.TopLeft
  RouteHost { anchors.fill: parent; router: window.router; settings: window.settings }
 }
})",
                          QUrl("qrc:/comment-scroll-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        QVERIFY(router.navigate("song-comments", {}, "32042818"));
        auto *song = service.songFor(router.current());
        DetailsTestAccess::seed(*song);
        DetailsTestAccess::variedComments(*song->comments(), rowCount);
        song->comments()->toggleContent("9");
        QTRY_VERIFY(visual(window->contentItem(), "commentContent"));
        auto *list = visual(window->contentItem(), "commentsList");
        QVERIFY(list);
        QTRY_VERIFY(list->property("contentHeight").toReal() > rowCount * 100);
        QTest::qWait(60);
        QVERIFY2(qAbs(list->property("contentY").toReal() + list->property("topMargin").toReal()) <
                     1.,
                 "Fresh comments page must start above its complete flow header");
        QVERIFY(Test::prepareNativeInput(window));
        QElapsedTimer clock;
        clock.start();
        const auto positions = [&] {
            QMap<QString, qreal> result;
            const auto visit = [&](auto &&self, QQuickItem *item) -> void {
                if (!item || !item->isVisible())
                    return;
                if (item->objectName() == "commentContent") {
                    const auto y = item->mapToScene(QPointF()).y();
                    if (y > 70 && y < window->height() - 120) {
                        auto *owner = item->parentItem();
                        while (owner && !owner->property("rootId").isValid())
                            owner = owner->parentItem();
                        if (owner)
                            result.insert(owner->property("rootId").toString(), y);
                    }
                }
                for (auto *child : item->childItems())
                    self(self, child);
            };
            visit(visit, list);
            return result;
        };
        const auto settledPositions = [&](QMap<QString, qreal> &result) {
            QMap<QString, qreal> previous;
            qreal previousExtent = -1;
            int stable = 0;
            for (int turn = 0; turn < 60; ++turn) {
                Test::FrameSpy rendered(window);
                window->update();
                if (rendered.isEmpty() && !rendered.wait(1000))
                    return false;
                const auto current = positions();
                const auto height = list->property("contentHeight").toReal();
                stable = !list->property("moving").toBool() && current == previous &&
                                 height == previousExtent
                             ? stable + 1
                             : 0;
                if (stable >= 3) {
                    result = current;
                    return !result.isEmpty();
                }
                previous = current;
                previousExtent = height;
            }
            return false;
        };
        const bool measure = qEnvironmentVariableIsSet("ECHO_COMMENTS_PERF");
        const auto footprint = []() -> qint64 {
#ifdef Q_OS_MACOS
            task_vm_info_data_t info{};
            mach_msg_type_number_t size = TASK_VM_INFO_COUNT;
            if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info),
                          &size) == KERN_SUCCESS)
                return static_cast<qint64>(info.phys_footprint);
#endif
            return -1;
        };
        if (measure) {
            const auto idleCpu = std::clock();
            QElapsedTimer idleWall;
            idleWall.start();
            QTest::qWait(1000);
            qInfo() << "comment_perf_idle_cpu_percent"
                    << 100. * (std::clock() - idleCpu) / CLOCKS_PER_SEC /
                           (idleWall.nsecsElapsed() / 1e9);
        }
        const auto scrollCpu = std::clock();
        const auto initialFootprint = footprint();
        QElapsedTimer scrollWall;
        scrollWall.start();
        qreal worstBackstep = 0;
        qreal extentMin = list->property("contentHeight").toReal(), extentMax = extentMin;
        for (int direction : {-1, 1}) {
            auto previous = positions();
            for (int frame = 0; frame < 150; ++frame) {
                if (frame % 6 == 0) {
                    const QPointF point(window->width() / 2., window->height() * .7);
                    QWheelEvent wheel(point, window->mapToGlobal(point.toPoint()), {},
                                      QPoint(0, direction * 120), Qt::NoButton, Qt::NoModifier,
                                      Qt::NoScrollPhase, false);
                    wheel.setTimestamp(clock.elapsed() + 1);
                    QCoreApplication::sendEvent(window, &wheel);
                }
                QTest::qWait(16);
                const auto current = positions();
                extentMin = qMin(extentMin, list->property("contentHeight").toReal());
                extentMax = qMax(extentMax, list->property("contentHeight").toReal());
                for (const auto &[id, y] : current.asKeyValueRange())
                    if (previous.contains(id)) {
                        const qreal backstep = (y - previous[id]) * -direction;
                        if (backstep > worstBackstep) {
                            worstBackstep = backstep;
                            qInfo() << "comment_scroll_backstep" << worstBackstep << "frame"
                                    << frame << "direction" << direction << "contentY"
                                    << list->property("contentY") << "originY"
                                    << list->property("originY");
                        }
                    }
                previous = current;
            }
            QTRY_VERIFY(!list->property("moving").toBool());
            if (direction == -1) {
                QMap<QString, qreal> anchored;
                QVERIFY2(settledPositions(anchored),
                         "Comment geometry did not settle before pagination");
                QVERIFY(!anchored.isEmpty());
                QVERIFY(list->property("contentY").toReal() > 500);
                auto updated = DetailsTestAccess::row(1);
                updated["content"] = "短句中文 Artist\n";
                updated["likes"] = QJsonObject{{"count", 1234}};
                DetailsTestAccess::pending(*song->comments(), 900001, "all", 2);
                DetailsTestAccess::accept(
                    *song->comments(), 900001,
                    {{"comments", QJsonArray{updated, DetailsTestAccess::row(rowCount + 1)}},
                     {"total", rowCount + 1}});
                QMap<QString, qreal> after;
                QVERIFY2(settledPositions(after),
                         "Comment geometry did not settle after pagination");
                int retained = 0;
                for (const auto &[id, y] : anchored.asKeyValueRange())
                    if (after.contains(id)) {
                        ++retained;
                        QVERIFY2(qAbs(after[id] - y) <= 1.,
                                 qPrintable(QString("Pagination displaced comment %1: %2 -> %3, "
                                                    "contentY=%4 originY=%5")
                                                .arg(id)
                                                .arg(y)
                                                .arg(after[id])
                                                .arg(list->property("contentY").toReal())
                                                .arg(list->property("originY").toReal())));
                    }
                qInfo() << "comment_pagination_retained_anchors" << retained << "of"
                        << anchored.size();
                QVERIFY2(retained > 0,
                         "Pagination removed every visible comment and lost the scroll anchor");
            }
        }
        if (measure)
            qInfo() << "comment_perf_scroll" << rowCount << "cpu_percent_one_core"
                    << 100. * (std::clock() - scrollCpu) / CLOCKS_PER_SEC /
                           (scrollWall.nsecsElapsed() / 1e9)
                    << "wall_ms" << scrollWall.elapsed() << "footprint_before_bytes"
                    << initialFootprint << "footprint_after_bytes" << footprint()
                    << "comment_bodies" << visualCount(window->contentItem(), "commentContent");
        qInfo() << "comment_scroll_worst_backstep" << worstBackstep;
        qInfo() << "comment_scroll_estimated_extent" << extentMin << extentMax;
        QVERIFY2(extentMax / extentMin < 1.10,
                 "Scrolling changed the whole-page height estimate by more than 10 percent");
        QVERIFY2(worstBackstep <= 1.,
                 qPrintable(QString("Visible comment moved against wheel direction by %1px")
                                .arg(worstBackstep)));
        QCOMPARE(visualCount(window->contentItem(), "commentContent") < 30, true);
        bool expanded = false;
        auto *model = song->comments()->model();
        for (int i = 0; i < model->rowCount(); ++i) {
            const auto entry = model->data(model->index(i), CommentsModel::Entry).toMap();
            if (entry.value("id").toString() == "9")
                expanded = entry.value("content_expanded").toBool();
        }
        QVERIFY(expanded);
        const QQmlProperty wheelRunning(list, "EchoWheelScroll.running", qmlContext(list));
        QVERIFY(wheelRunning.isValid());
        QTRY_VERIFY(!wheelRunning.read().toBool());
        QTRY_VERIFY(!list->property("moving").toBool());
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
        QQuickItem *lastRow = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(list, "rowItemAt",
                                              Q_RETURN_ARG(QQuickItem *, lastRow),
                                              Q_ARG(int, model->rowCount() - 1)) &&
                    lastRow);
        QTest::qWait(80);
        const auto lastBottom = lastRow->mapToScene(QPointF(0, lastRow->height())).y();
        qInfo() << "comment_scroll_last_bottom" << lastBottom;
        QVERIFY(lastBottom > window->height() - 350 && lastBottom < window->height() - 40);
        service.shutdown();
        router.shutdown();
        root.reset();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
    void detailHeaderRowsMatchPlaylist()
    {
        productionRoutes(true);
    }
    void detailCoverPreviews()
    {
        productionRoutes(true, true);
    }
    void nativeProductionRoutes()
    {
        productionRoutes(false);
    }

private:
    void productionRoutes(bool headerOnly, bool previews = false)
    {
        QTest::failOnWarning(QRegularExpression(".*TableView::forceLayout.*"));
        QTest::failOnWarning(QRegularExpression(".*DelegateModel::cancel.*"));
        const auto tabPolicy = QGuiApplication::styleHints()->tabFocusBehavior();
        QGuiApplication::styleHints()->setTabFocusBehavior(Qt::TabFocusAllControls);
        const auto restoreTabPolicy = qScopeGuard(
            [tabPolicy] { QGuiApplication::styleHints()->setTabFocusBehavior(tabPolicy); });
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(DeviceIdentity::temporary());
        if (!headerOnly)
            QVERIFY(api.setAccount(42, "fixture-only-never-sent"));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        UserPlaylistModel library(api);
        PlaylistMutationService mutations(api);
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        RouteController router;
        WindowController windows(prefs, false);
        DetailsService service(api, playback, router, false, nullptr, nullptr, &windows);
        service.registerRoutes(router);
        service.setNetworkPreferences(&network);
        AlbumDetailService albums(api, playback, router, false);
        albums.registerRoutes(router);
        ShellSettings shell(prefs);
        ArtistDetailService artistCatalog(api, playback, router, shell, false);
        artistCatalog.registerRoutes(router);
        PlaylistOrderModel order(api, mutations);
        SongMetadataService songMetadata(api);
        PlaylistDetailService playlists(api, playback, library, mutations, order, songMetadata,
                                        router, false);
        playlists.registerRoutes(router);
        ShellController commands(prefs, router);
        commands.attachPlayback(playback);
        ThemeStore theme(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList errors;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &w) {
            for (const auto &e : w)
                errors.append(e.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Details
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 required property WindowController windows
 Shortcut { sequence: "F11"; autoRepeat: false; onActivated: window.windows.toggleFullscreen() }
 visible: true; width: 1150; height: 800
 Rectangle {anchors.fill:parent;color:Theme.main}
 Item {width:parent.width/window.settings.uiScale;height:parent.height/window.settings.uiScale;scale:window.settings.uiScale;transformOrigin:Item.TopLeft
 RouteHost {anchors.fill:parent;router:window.router;settings:window.settings}}
})",
                          QUrl("qrc:/details-native-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"router", QVariant::fromValue(&router)},
                                                   {"settings", QVariant::fromValue(&shell)},
                                                   {"windows", QVariant::fromValue(&windows)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        windows.attach(window);
        auto closeRoutes = [&] {
            // The final scroll schedules asynchronous view delegates. Let the
            // native window's controller finish them before destroying the test
            // window and its incubation controller ahead of the engine.
            const auto settled = [&] {
                auto *controller = engine.incubationController();
                if (!controller)
                    return true;
                controller->incubateFor(10);
                return controller->incubatingObjectCount() == 0;
            };
            QTRY_VERIFY(settled());
            QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
            artistCatalog.shutdown();
            service.shutdown();
            commands.shutdown();
            albums.shutdown();
            playlists.shutdown();
            order.close();
            mutations.cancel();
            router.shutdown();
            // Retiring the routes can itself queue final view work. Drain it
            // while the window-owned incubation controller still exists.
            QTRY_VERIFY(settled());
            root.reset();
            windows.shutdown();
            QSignalSpy drain(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
            api.shutdown();
        };
        if (headerOnly) {
            AccountService account(api);
            SharingCommands sharing(account);
            playback.songCommands()->attachSharing(sharing);
            playback.attachLibrary(library, mutations);
            theme.setMotionEnabled(false);
            if (previews) {
                const auto url = artworkFile(dir);
                QVERIFY(!url.isEmpty());
                for (const auto &route :
                     {QString("playlist-detail"), QString("album-detail"), QString("artist-detail"),
                      QString("song-detail"), QString("song-comments")}) {
                    const QString id = route == "playlist-detail" ? "141134598"
                                       : route == "album-detail"  ? "960399"
                                       : route == "artist-detail" ? "3520"
                                                                  : "32042818";
                    QVERIFY(router.navigate(route, {{"mixSongId", "32042818"}}, id));
                    QString title;
                    if (route == "playlist-detail") {
                        auto *context = playlists.contextFor(router.current());
                        PlaylistDetailContextTestAccess::ready(*context);
                        QTRY_VERIFY(visual(window->contentItem(), "songDetailCoverSlot"));
                        QVERIFY(!visual(window->contentItem(), "coverPreviewButton"));
                        PlaylistDetailContextTestAccess::ready(*context, url);
                        title = "歌单封面";
                    } else if (route == "album-detail") {
                        AlbumDetailContextTestAccess::ready(*albums.contextFor(router.current()),
                                                            url);
                        title = "专辑封面";
                    } else if (route == "artist-detail") {
                        ArtistDetailContextTestAccess::ready(
                            *artistCatalog.contextFor(router.current()), url);
                        title = "歌手头像";
                    } else {
                        DetailsTestAccess::seed(*service.songFor(router.current()), url);
                        title = "歌曲封面";
                    }
                    for (bool dark : {false, true}) {
                        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                        shell.resetZoom();
                        if (dark)
                            for (int i = 0; i < 5; ++i)
                                shell.zoomIn();
                        checkArtwork(window, url, title, shell.uiScale());
                        QCOMPARE(router.current()->name(), route);
                        QVERIFY(playback.currentTrack().id.isEmpty());
                    }
                }
                // The same target stays clickable after the header collapses to a 32px cover.
                window->setHeight(360);
                auto *header = visual(window->contentItem(), "songDetailHeader");
                QVERIFY(header);
                auto *viewport = header->parentItem()->property("container").value<QObject *>();
                QVERIFY(viewport);
                QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 120.)));
                QTRY_COMPARE(header->height(), 56.);
                auto *button = visual(header, "coverPreviewButton");
                QVERIFY(button);
                click(window, button);
                QPointer<QObject> preview;
                QTRY_VERIFY((preview = imagePreview(window)) &&
                            preview->property("opened").toBool());
                // A failed high-resolution request may use only the original displayed image.
                QQuickItem *picture = nullptr;
                QTRY_VERIFY((picture = visual(window->contentItem(), "imagePreviewImage")) &&
                            picture->property("status").toInt() == 1);
                const auto missing = QUrl::fromLocalFile(dir.filePath("missing-large-cover.png"));
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(".*missing-large-cover[.]png.*"));
                QVERIFY(preview->setProperty("artwork", missing));
                QTRY_VERIFY(picture->property("useFallback").toBool());
                QTRY_COMPARE(picture->property("status").toInt(), 1);
                QCOMPARE(picture->property("source").toUrl(), QUrl(url));
                errors.removeIf(
                    [](const QString &error) { return error.contains("missing-large-cover.png"); });
                DetailsTestAccess::seed(*service.songFor(router.current()));
                QTRY_VERIFY(!preview);
                QVERIFY(!visual(window->contentItem(), "coverPreviewButton"));
                closeRoutes();
                QVERIFY2(errors.isEmpty(), qPrintable(errors.join("\n")));
                return;
            }
            const auto output = qEnvironmentVariable("ECHO_DETAIL_HEADER_ARTIFACTS");
            if (!output.isEmpty())
                QVERIFY(QDir().mkpath(output));
            for (const auto &route :
                 {QString("playlist-detail"), QString("song-detail"), QString("song-comments")}) {
                const bool playlist = route == "playlist-detail";
                // Reserve enough scroll range for the short song information page.
                window->setHeight(playlist ? 800 : 320);
                const QString tag = playlist                 ? "PLAYLIST"
                                    : route == "song-detail" ? "SONG"
                                                             : "COMMENT";
                QVERIFY(router.navigate(route, {{"mixSongId", "32042818"}},
                                        playlist ? "141134598" : "32042818"));
                if (playlist)
                    PlaylistDetailContextTestAccess::ready(*playlists.contextFor(router.current()));
                else
                    DetailsTestAccess::seed(*service.songFor(router.current()));
                auto *scene = window->contentItem();
                QTRY_VERIFY(visual(scene, "songDetailTypeTag") &&
                            visual(scene, "songDetailTypeTag")->property("text").toString() == tag);
                for (bool dark : {false, true}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (dark)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    for (int width : {1150, 480}) {
                        window->setWidth(width);
                        QTest::qWait(150);
                        auto *header = visual(scene, "songDetailHeader");
                        QVERIFY(header);
                        QCOMPARE(header->height(), 176.);
                        QCOMPARE(header->property("coverSize").toReal(), 150.);
                        QList<QRectF> rows;
                        for (const auto &name :
                             {"songDetailTitleRow", "songDetailPrimaryDetails",
                              playlist ? "songDetailDescription" : "songDetailSecondaryDetails",
                              "songDetailActions"}) {
                            auto *item = visual(header, name);
                            QVERIFY2(item, name);
                            rows.append(item->mapRectToItem(header, item->boundingRect()));
                        }
                        qInfo() << tag << width << shell.uiScale() << rows;
                        for (int i = 1; i < rows.size(); ++i)
                            QVERIFY(qAbs(rows[i].top() - rows[i - 1].bottom() - 15.) <= 1.);
                        const auto frame = window->grabWindow();
                        QVERIFY(!frame.isNull());
                        if (!output.isEmpty())
                            QVERIFY(frame.save(output + QString("/%1-%2-%3.png")
                                                            .arg(route)
                                                            .arg(width)
                                                            .arg(shell.uiScale())));
                        if (playlist)
                            continue;
                        QVERIFY(!visual(header, "songAddCollapsed"));
                        QVERIFY(!visual(header, "songShareCollapsed"));
                        auto *viewport =
                            header->parentItem()->property("container").value<QObject *>();
                        QVERIFY(viewport);
                        QVERIFY(
                            QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 120.)));
                        QTRY_COMPARE(header->height(), 56.);
                        QTRY_VERIFY(visual(header, "songAddCollapsed"));
                        auto *add = visual(header, "songAddCollapsed");
                        auto *share = visual(header, "songShareCollapsed");
                        QVERIFY(share && add->isEnabled() && share->isEnabled());
                        QCOMPARE(add->property("tooltipText").toString(), "添加到");
                        QCOMPARE(share->property("tooltipText").toString(), "分享");
                        QVERIFY(!visual(header, "songDetailActions"));
                        QVERIFY(Test::settleNativeItem(share));
                        QVERIFY(share->mapToItem(header, QPointF(share->width(), 0)).x() <=
                                header->width());
                        const auto sticky = window->grabWindow();
                        QVERIFY(!sticky.isNull());
                        // The icon tint is translucent. Measure the painted
                        // strokes against the local background after compositing.
                        const qreal density = qreal(sticky.width()) / window->width();
                        for (auto *button : {add, share}) {
                            const auto box = button->mapRectToScene(button->boundingRect());
                            const auto area = QRectF(box.topLeft() * density, box.size() * density)
                                                  .toAlignedRect();
                            QVERIFY(sticky.rect().contains(area));
                            const int background = qGray(sticky.pixel(area.topLeft()));
                            int strokes = 0;
                            for (int y = area.top(); y <= area.bottom(); ++y)
                                for (int x = area.left(); x <= area.right(); ++x)
                                    if (qAbs(qGray(sticky.pixel(x, y)) - background) > 60)
                                        ++strokes;
                            QVERIFY2(strokes > 10, qPrintable(button->objectName()));
                        }
                        if (!output.isEmpty())
                            QVERIFY(sticky.save(output + QString("/%1-%2-%3-sticky.png")
                                                             .arg(route)
                                                             .arg(width)
                                                             .arg(shell.uiScale())));
                        // Only the offscreen platform owns an isolated clipboard.
                        if (QGuiApplication::platformName() == "offscreen") {
                            QSignalSpy opened(playback.libraryActions(),
                                              &PlaybackLibraryActions::dialogRequested);
                            QSignalSpy copied(&sharing, &SharingCommands::copied);
                            const auto press = [window](QQuickItem *button) {
                                QTest::mouseClick(
                                    window, Qt::LeftButton, Qt::NoModifier,
                                    button->mapToScene(button->boundingRect().center()).toPoint());
                            };
                            press(add);
                            QTRY_COMPARE(opened.size(), 1);
                            QCOMPARE(copied.size(), 0);
                            press(share);
                            QTRY_COMPARE(copied.size(), 1);
                            const auto target = parseShareTarget(copied.first().first().toString());
                            QVERIFY(target);
                            QCOMPARE(target->id, "105a2705beee36a8bed029a8e1a6311d");
                            QCOMPARE(target->query.value("albumAudioId"), "32042818");
                            QVERIFY(playback.currentTrack().id.isEmpty());
                        }
                        QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
                        QTRY_VERIFY(visual(header, "songDetailActions"));
                        QVERIFY(!visual(header, "songAddCollapsed"));
                        QVERIFY(!visual(header, "songShareCollapsed"));
                    }
                    window->setWidth(1150);
                    shell.resetZoom();
                    QVERIFY(Test::settleNativeItem(visual(scene, "songDetailActions")));
                }
            }
            closeRoutes();
            return;
        }
        window->requestActivate();
        QVERIFY(Test::prepareNativeInput(window));
        QVERIFY(router.navigate(
            "song-detail",
            {{"mixSongId", "32042818"}, {"hash", "105A2705BEEE36A8BED029A8E1A6311D"}}, "32042818"));
        auto *song = service.songFor(router.current());
        QElapsedTimer projectionTime;
        projectionTime.start();
        DetailsTestAccess::seed(*song);
        const auto projectionMs = projectionTime.elapsed();
        QTRY_VERIFY_WITH_TIMEOUT(visual(window->contentItem(), "songDetailPage"), 4000);
        QTRY_VERIFY_WITH_TIMEOUT(visual(window->contentItem(), "songRankingToggle"), 4000);
        QCOMPARE(visual(window->contentItem(), "songDetailTypeTag")->property("text").toString(),
                 QString("SONG"));
        QTRY_VERIFY2(visual(window->contentItem(), "songArtistLink") &&
                         visual(window->contentItem(), "songAlbumLink"),
                     qPrintable(errors.join('\n')));
        Test::FrameSpy headerFrame(window);
        window->update();
        QTRY_VERIFY(headerFrame.size() > 0);
        auto *hiddenChips = visual(window->contentItem(), "commentFilterChips", true);
        QVERIFY(hiddenChips);
        QCOMPARE(hiddenChips->property("count").toInt(), 0);
        auto *artistLink = visual(window->contentItem(), "songArtistLink");
        auto *albumLink = visual(window->contentItem(), "songAlbumLink");
        QVERIFY(artistLink && albumLink);
        // This branch exercises the scalar route fallback; named artists keep
        // their own identities and must not inherit a scalar ID.
        DetailsTestAccess::artists(*song, {});
        DetailsTestAccess::navigation(*song, "0", "0");
        QTRY_VERIFY(visual(artistLink, "artistLink-0"));
        QTRY_VERIFY(!visual(artistLink, "artistLink-0")->isEnabled() && !albumLink->isEnabled());
        QPointer<RouteContext> originalRoute = router.current();
        click(window, visual(artistLink, "artistLink-0"));
        click(window, albumLink);
        QCOMPARE(router.current(), originalRoute.data());
        DetailsTestAccess::navigation(*song, "3520", "960399");
        QTRY_VERIFY2(
            visual(artistLink, "artistLink-0")->isEnabled() && albumLink->isEnabled(),
            qPrintable(QString("artists=%1 album=%2 artistWidth=%3 linkWidth=%4 artistEnabled=%5 "
                               "albumEnabled=%6")
                           .arg(QString::fromUtf8(QJsonDocument::fromVariant(song->artistLinks())
                                                      .toJson(QJsonDocument::Compact)))
                           .arg(song->albumNavigationId())
                           .arg(visual(artistLink, "artistLink-0")->width())
                           .arg(artistLink->width())
                           .arg(visual(artistLink, "artistLink-0")->isEnabled())
                           .arg(albumLink->isEnabled())));
        click(window, albumLink);
        QTRY_COMPARE(router.current()->name(), QString("album-detail"));
        QCOMPARE(router.current()->resourceId(), QString("960399"));
        QTRY_VERIFY(!originalRoute);
        router.back();
        QTRY_COMPARE(router.current()->name(), QString("song-detail"));
        QCOMPARE(router.current()->resourceId(), QString("32042818"));
        originalRoute = router.current();
        song = service.songFor(router.current());
        QVERIFY(song);
        DetailsTestAccess::seed(*song);
        QTRY_VERIFY(visual(window->contentItem(), "songRankingToggle"));
        // Album readability must not depend on how many artists precede it.
        QJsonArray manyArtists;
        const QStringList primaryNames{"李宸希",    "周昭妍（Miumiu）", "拯救世界的狗子", "祈Inory",
                                       "东尼ookii", "贾逸可",           "Vicky宣宣"};
        for (int i = 0; i < 23; ++i)
            manyArtists.append(
                QJsonObject{{"id", 10000 + i},
                            {"name", i < primaryNames.size() ? primaryNames[i]
                                                             : QString("参与歌手 %1").arg(i + 1)}});
        const auto albumOutput = qEnvironmentVariable("ECHO_DETAILS_ARTIFACTS");
        if (!albumOutput.isEmpty())
            QVERIFY(QDir().mkpath(albumOutput));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                window->setWidth(scale > 1. ? 850 : 1150);
                DetailsTestAccess::artists(*song, manyArtists);
                int albumCase = 0;
                for (const auto &name :
                     QStringList{QString(), QString("专辑 Album"),
                                 QString("北京欢迎你 · 多歌手合辑 · 完整专辑名称").repeated(6)}) {
                    DetailsTestAccess::albumName(*song, name);
                    Test::FrameSpy albumReady(window);
                    window->update();
                    QTRY_VERIFY(albumReady.size() > 0);
                    auto *artists = visual(window->contentItem(), "songArtistLink");
                    auto *album = visual(window->contentItem(), "songAlbumLink");
                    QVERIFY(artists && album);
                    QVERIFY(artists->property("hiddenCount").toInt() > 0);
                    auto *labelContent =
                        qvariant_cast<QQuickItem *>(album->property("labelContent"));
                    QVERIFY(labelContent);
                    auto *label = visual(album, "buttonLabel");
                    QVERIFY(label);
                    auto *textItem = qvariant_cast<QQuickItem *>(label->property("textItem"));
                    QVERIFY(textItem);
                    const auto expected = name.isEmpty() ? QString("单曲") : name;
                    QCOMPARE(album->property("text").toString(), expected);
                    QVERIFY(!textItem->property("text").toString().isEmpty());
                    if (albumCase < 2) {
                        QVERIFY(!labelContent->property("truncated").toBool());
                        QCOMPARE(textItem->property("text").toString(), expected);
                    } else {
                        QVERIFY(labelContent->property("truncated").toBool());
                        QVERIFY(textItem->property("text").toString().startsWith("北京"));
                    }
                    auto *tip = album->parentItem()->findChild<QObject *>("songAlbumToolTip");
                    QVERIFY(tip);
                    QCOMPARE(tip->property("text").toString(), expected);
                    const auto reservedWidth = album->width();
                    QVERIFY(reservedWidth > 20);
                    const auto artistRight =
                        artists->mapRectToScene(artists->boundingRect()).right();
                    const auto albumBounds = album->mapRectToScene(album->boundingRect());
                    QVERIFY(albumBounds.left() > artistRight);
                    QVERIFY(albumBounds.right() <= window->width());
                    DetailsTestAccess::artists(*song, QJsonArray{manyArtists.first()});
                    Test::FrameSpy singleReady(window);
                    window->update();
                    QTRY_VERIFY(singleReady.size() > 0);
                    QCOMPARE(album->width(), reservedWidth);
                    DetailsTestAccess::artists(*song, manyArtists);
                    if (!albumOutput.isEmpty()) {
                        Test::FrameSpy captureReady(window);
                        window->update();
                        QTRY_VERIFY(captureReady.size() > 0);
                        QVERIFY(window->grabWindow().save(albumOutput +
                                                          QString("/album-many-%1-%2-%3.png")
                                                              .arg(dark ? "dark" : "light")
                                                              .arg(scale)
                                                              .arg(albumCase)));
                    }
                    ++albumCase;
                }
            }
        DetailsTestAccess::albumName(*song, "专辑 Album");
        shell.resetZoom();
        window->setWidth(1150);
        theme.setMode(ThemeStore::Light);
        const QJsonArray artistRows{
            QJsonObject{{"id", 3520}, {"name", "歌手 Artist"}},
            QJsonObject{{"id", 6743}, {"name", "云朵"}},
            QJsonObject{{"id", 12345}, {"name", QString("长歌手 Long Artist ").repeated(12)}},
            QJsonObject{{"id", 12346}, {"name", "屏外歌手"}}};
        DetailsTestAccess::artists(*song, artistRows);
        auto *ranking = visual(window->contentItem(), "songRankingToggle");
        QVERIFY2(ranking, qPrintable(errors.join('\n')));
        auto *detailList = visual(window->contentItem(), "commentsList");
        QVERIFY(detailList);
        auto *detailViewport =
            detailList->parentItem()->property("pageContainer").value<QObject *>();
        QVERIFY(detailViewport);
        // The wrapped information grid can put the ranking below the fold.
        Test::FrameSpy rankingLayout(window);
        window->update();
        QTRY_VERIFY(rankingLayout.size() > 0);
        auto *viewportItem = qobject_cast<QQuickItem *>(detailViewport);
        QVERIFY(viewportItem);
        const auto rankingCenter =
            ranking->mapToItem(viewportItem, ranking->boundingRect().center());
        const auto rankingOffset = detailViewport->property("scrollTop").toReal() +
                                   rankingCenter.y() - viewportItem->height() / 2;
        QVERIFY(
            QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, rankingOffset)));
        click(window, ranking);
        QVERIFY(QMetaObject::invokeMethod(detailViewport, "scrollTo", Q_ARG(double, 0.)));
        const auto artifacts = qEnvironmentVariable("ECHO_DETAILS_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                window->setWidth(scale > 1. ? 850 : 1150);
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                QTest::qWait(150);
                artistLink = visual(window->contentItem(), "songArtistLink");
                auto *firstArtist = visual(artistLink, "artistLink-0");
                auto *secondArtist = visual(artistLink, "artistLink-1");
                auto *clippedArtist = visual(artistLink, "artistLink-2");
                auto *hiddenArtist = visual(artistLink, "artistLink-3");
                QVERIFY(firstArtist && secondArtist);
                QVERIFY(!clippedArtist && !hiddenArtist);
                QVERIFY(firstArtist->isEnabled() && secondArtist->isEnabled());
                QCOMPARE(firstArtist->width(), firstArtist->implicitWidth());
                QCOMPARE(secondArtist->width(), secondArtist->implicitWidth());
                QCOMPARE(artistLink->property("hiddenCount").toInt(), 2);
                auto *overflow = visual(artistLink, "artistOverflowButton");
                QVERIFY(overflow && overflow->isEnabled());
                QCOMPARE(overflow->property("text").toString(), QString("+2"));
                QVERIFY(Test::prepareNativeInput(window));
                firstArtist->forceActiveFocus(Qt::TabFocusReason);
                QTRY_VERIFY(firstArtist->hasActiveFocus());
                QTest::keyClick(window, Qt::Key_Tab);
                QTRY_VERIFY(secondArtist->hasActiveFocus());
                QTest::keyClick(window, Qt::Key_Tab);
                QTRY_VERIFY(overflow->hasActiveFocus());
                QTest::keyClick(window, Qt::Key_Space);
                QTRY_COMPARE(popups(window).size(), 1);
                QPointer<QObject> artistPopup = popups(window).first();
                QCOMPARE(artistPopup->objectName(), QString("artistOverflowMenu"));
                auto *completeName = artistPopup->findChild<QObject *>("artistOverflowEntry-2");
                QVERIFY(completeName);
                QCOMPARE(completeName->property("text").toString(),
                         artistRows[2].toObject().value("name").toString());
                QVERIFY(completeName->property("enabled").toBool());
                QTest::keyClick(window, Qt::Key_Escape);
                QTRY_VERIFY(!artistPopup);
                QTRY_COMPARE(popups(window).size(), 0);
                QCOMPARE(router.current(), originalRoute.data());
                for (const auto &target : {QString("3520"), QString("6743")}) {
                    Test::FrameSpy readyFrame(window);
                    window->update();
                    QTRY_VERIFY(readyFrame.size() > 0);
                    const auto artistRowReady = [&] {
                        auto *row = visual(window->contentItem(), "songArtistLink");
                        auto *first = row ? visual(row, "artistLink-0") : nullptr;
                        auto *second = row ? visual(row, "artistLink-1") : nullptr;
                        if (!first || !second)
                            return false;
                        const auto a = first->mapToScene(QPointF());
                        const auto b = second->mapToScene(QPointF());
                        return b.x() > a.x() + first->width() && qAbs(a.y() - b.y()) < 1.;
                    };
                    // A newly incubated page can exist before its nested Row
                    // positioner has polished, even after an earlier frame.
                    QTRY_VERIFY(artistRowReady());
                    auto *targetLink = visual(visual(window->contentItem(), "songArtistLink"),
                                              target == "3520" ? "artistLink-0" : "artistLink-1");
                    qInfo()
                        << "artist_target" << target << "enabled" << targetLink->isEnabled()
                        << "visible" << targetLink->isVisible() << "scene"
                        << targetLink->mapToScene(QPointF()) << "progress"
                        << visual(window->contentItem(), "songDetailHeader")->property("progress");
                    click(window, targetLink);
                    QTRY_COMPARE(router.current()->name(), QString("artist-detail"));
                    QCOMPARE(router.current()->resourceId(), target);
                    QTRY_VERIFY(!originalRoute);
                    router.back();
                    QTRY_COMPARE(router.current()->name(), QString("song-detail"));
                    QCOMPARE(router.current()->resourceId(), QString("32042818"));
                    originalRoute = router.current();
                    song = service.songFor(router.current());
                    QVERIFY(song);
                    DetailsTestAccess::seed(*song);
                    DetailsTestAccess::artists(*song, artistRows);
                    QTRY_VERIFY(visual(window->contentItem(), "songArtistLink"));
                    QTRY_VERIFY(
                        visual(visual(window->contentItem(), "songArtistLink"), "artistLink-1"));
                }
                window->update();
                Test::FrameSpy swapped(window);
                QTRY_VERIFY_WITH_TIMEOUT(swapped.size() > 0, 3000);
                auto frame = window->grabWindow();
                QVERIFY(!frame.isNull());
                if (!artifacts.isEmpty())
                    QVERIFY(frame.save(
                        artifacts +
                        QString("/song-detail-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
            }
        shell.resetZoom();
        window->setWidth(1150);
        theme.setMode(ThemeStore::Light);
        QVariantMap commentQuery = router.current()->query();
        QVERIFY(router.navigate("song-comments", commentQuery, "32042818"));
        song = service.songFor(router.current());
        QVERIFY(song);
        DetailsTestAccess::seed(*song);
        QTRY_VERIFY(visual(window->contentItem(), "commentDraft"));
        QCOMPARE(service.songFor(router.current()), song);
        QTRY_VERIFY(visual(window->contentItem(), "commentReply"));
        auto *sections = visual(window->contentItem(), "commentSections");
        QVERIFY(sections);
        QVERIFY(sections->mapToScene(QPointF()).y() < 300);
        QQuickItem *artist = nullptr;
        QTRY_VERIFY(artist = visual(window->contentItem(), "songArtistLink"));
        QCOMPARE(visual(window->contentItem(), "songDetailTypeTag")->property("text").toString(),
                 QString("COMMENT"));
        QVERIFY(artist->mapToScene(QPointF()).x() < 300);
        QVERIFY(visualCount(window->contentItem(), "commentContent") < 50);
        qInfo() << "fixture_rows=1000 model_prepare_ms=" << projectionMs
                << "visible_comment_delegates="
                << visualCount(window->contentItem(), "commentContent");
        auto *body = visual(window->contentItem(), "commentContent");
        QVERIFY(body);
        auto *document = body->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(document && document->textDocument());
        QCOMPARE(document->textDocument()->begin().blockFormat().lineHeight(), 24.5);
        QCOMPARE(document->textDocument()->begin().blockFormat().lineHeightType(),
                 QTextBlockFormat::FixedHeight);
        QCOMPARE(popups(window).size(), 0);
        // Switch before buffer incubation settles, as the live category
        // response can arrive immediately after entering the comments tab.
        for (int cycle = 0; cycle < 3; ++cycle) {
            song->comments()->setTab(1);
            DetailsTestAccess::comments(*song->comments(), 20, "category:1");
            song->comments()->setTab(2);
            DetailsTestAccess::comments(*song->comments(), 15, "word:思绪");
            song->comments()->setTab(0);
            QTest::qWait(1);
        }
        QTRY_VERIFY(visual(window->contentItem(), "commentReply"));
        auto *reply = visual(window->contentItem(), "commentReply");
        auto *page = visual(window->contentItem(), "songDetailPage");
        QVERIFY(page);
        QVERIFY(!visual(window->contentItem(), "floorReplyComposer"));
        auto *commentList = visual(window->contentItem(), "commentsList");
        QVERIFY(commentList);
        auto *songViewport =
            commentList->parentItem()->property("pageContainer").value<QObject *>();
        QVERIFY(songViewport);
        QVERIFY(QMetaObject::invokeMethod(songViewport, "scrollTo", Q_ARG(double, 0.)));
        QVERIFY(!visual(window->contentItem(), "songDetailMainTabs"));
        QVERIFY(!visual(window->contentItem(), "songInformationSection"));
        QTRY_COMPARE_WITH_TIMEOUT(songViewport->property("scrollTop").toReal(), 0., 1000);
        const auto commentControl = [&](const QString &name) {
            auto *container = qobject_cast<QQuickItem *>(
                commentList->parentItem()->property("pageContainer").value<QObject *>());
            const auto top =
                container
                    ? container
                          ->mapToScene(QPointF(0, container->property("occlusionHeight").toReal()))
                          .y()
                    : 0.;
            return visualInBounds(window->contentItem(), name,
                                  QRectF(0, top, window->width(), window->height() - top - 100));
        };
        for (int cycle = 0; cycle < 3; ++cycle) {
            // Category replacement can preserve a viewport offset while the
            // virtual rows are reflowing. Use an on-screen native target.
            QVERIFY(QMetaObject::invokeMethod(commentList, "positionViewAtBeginning"));
            Test::FrameSpy commentFrame(window);
            window->update();
            QTRY_VERIFY(commentFrame.size() > 0);
            QTRY_VERIFY(reply = commentControl("commentReply"));
            click(window, reply);
            QTRY_VERIFY(visual(window->contentItem(), "floorReplyComposer"));
            QPointer<QQuickItem> editor = visual(window->contentItem(), "floorReplyComposer");
            auto *cancel = visual(window->contentItem(), "cancelFloorReply");
            QVERIFY(cancel);
            click(window, cancel);
            QTRY_VERIFY(!editor);
            QTRY_VERIFY(!visual(window->contentItem(), "floorReplyComposer"));
        }
        auto *remove = visual(window->contentItem(), "commentDelete");
        QVERIFY(remove);
        for (int cycle = 0; cycle < 3; ++cycle) {
            QVERIFY(QMetaObject::invokeMethod(commentList, "positionViewAtBeginning"));
            QTRY_VERIFY(remove = commentControl("commentDelete"));
            click(window, remove);
            QTRY_COMPARE(popups(window).size(), 1);
            QPointer<QObject> popup = popups(window).first();
            QTRY_VERIFY(visual(window->contentItem(), "popconfirmCancel"));
            click(window, visual(window->contentItem(), "popconfirmCancel"));
            QTRY_VERIFY(!popup);
            QTRY_COMPARE(popups(window).size(), 0);
        }
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                for (int tab : {0, 1, 2}) {
                    song->comments()->setTab(tab);
                    // Reset through the page owner, which also preserves the
                    // hero/main-tabs inset above the ListView's own header.
                    auto *container =
                        commentList->parentItem()->property("pageContainer").value<QObject *>();
                    QVERIFY(container);
                    QVERIFY(QMetaObject::invokeMethod(container, "resetPosition"));
                    Test::FrameSpy commentFrame(window);
                    window->update();
                    QTRY_VERIFY(commentFrame.size() > 0);
                    auto *header = visual(window->contentItem(), "songPageHeader");
                    auto *subTabs = visual(window->contentItem(), "commentSections");
                    QVERIFY(header && subTabs);
                    QTRY_VERIFY(qAbs(subTabs->mapToScene(QPointF()).y() -
                                     header->mapToScene(QPointF(0, header->height())).y() -
                                     10 * scale) < 1.);
                    QQuickItem *firstRow = nullptr;
                    QTRY_VERIFY(QMetaObject::invokeMethod(commentList, "rowItemAt",
                                                          Q_RETURN_ARG(QQuickItem *, firstRow),
                                                          Q_ARG(int, 0)) &&
                                firstRow);
                    QTRY_VERIFY(qAbs(firstRow->mapToScene(QPointF()).y() -
                                     subTabs->mapToScene(QPointF(0, subTabs->height())).y() -
                                     (16 + (tab ? 54 : 0)) * scale) < 1.);
                    qInfo() << "comment_spacing" << tab << scale << "main_bottom"
                            << header->mapToScene(QPointF(0, header->height())).y()
                            << "sections_top" << subTabs->mapToScene(QPointF()).y()
                            << "first_row_top" << firstRow->mapToScene(QPointF()).y();
                    auto *selection = visual(subTabs, "tabSelection");
                    auto *selectedTab =
                        visual(subTabs, "tab-" + QString::number(tab ? tab + 2 : 0));
                    QVERIFY(selection && selectedTab);
                    QTRY_VERIFY(qAbs(selection->x() - selectedTab->x()) < .01);
                    Test::FrameSpy settledFrame(window);
                    window->update();
                    QTRY_VERIFY(settledFrame.size() > 0);
                    auto frame = window->grabWindow();
                    QVERIFY(!frame.isNull());
                    if (!artifacts.isEmpty())
                        QVERIFY(frame.save(artifacts + QString("/song-comments-%1-%2-tab%3.png")
                                                           .arg(dark ? "dark" : "light")
                                                           .arg(scale)
                                                           .arg(tab)));
                }
            }
        DetailsTestAccess::singers(*song->comments());
        song->comments()->setTab(0);
        for (bool dark : {false, true})
            for (const auto scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                auto *container =
                    commentList->parentItem()->property("pageContainer").value<QObject *>();
                QVERIFY(QMetaObject::invokeMethod(container, "resetPosition"));
                QTRY_VERIFY(visual(window->contentItem(), "commentSingerHeading"));
                const auto rowAt = [&](int index) {
                    QQuickItem *item = nullptr;
                    QMetaObject::invokeMethod(commentList, "rowItemAt",
                                              Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, index));
                    return item;
                };
                QQuickItem *singer = nullptr, *dividerRow = nullptr, *ordinary = nullptr;
                QTRY_VERIFY((singer = rowAt(1)) && (dividerRow = rowAt(2)) &&
                            (ordinary = rowAt(3)));
                auto *heading = visual(window->contentItem(), "commentSingerHeading");
                auto *tabs = visual(window->contentItem(), "commentSections");
                auto *singerCard = visual(singer, "commentCardSurface");
                auto *divider = visual(dividerRow, "commentSingerDivider");
                auto *ordinaryCard = visual(ordinary, "commentCardSurface");
                QVERIFY(heading && tabs && singerCard && divider && ordinaryCard);
                auto *selection = visual(tabs, "tabSelection");
                auto *selectedTab = visual(tabs, "tab-0");
                QVERIFY(selection && selectedTab);
                QTRY_VERIFY(qAbs(selection->x() - selectedTab->x()) < .01);
                QTRY_VERIFY(qAbs(heading->mapToScene({0, 0}).y() -
                                 tabs->mapToScene({0, tabs->height()}).y() - 18 * scale) < 1.);
                QTRY_VERIFY(qAbs(singerCard->mapToScene({0, 0}).y() -
                                 heading->mapToScene({0, heading->height()}).y() - 10 * scale) <
                            1.);
                QTRY_VERIFY(qAbs(divider->mapToScene({0, 0}).y() -
                                 singerCard->mapToScene({0, singerCard->height()}).y() -
                                 16 * scale) < 1.);
                QTRY_VERIFY(qAbs(ordinaryCard->mapToScene({0, 0}).y() -
                                 divider->mapToScene({0, divider->height()}).y() - 16 * scale) <
                            1.);
                auto *content = visual(window->contentItem(), "commentContent");
                auto *toggle = visual(window->contentItem(), "commentThreadToggle");
                QVERIFY(content && toggle);
                auto *label = toggle->property("contentItem").value<QQuickItem *>();
                QVERIFY(label);
                QTRY_VERIFY(qAbs(label->mapToScene(QPointF()).x() -
                                 content->mapToScene(QPointF()).x()) < .01);
                QCOMPARE(toggle->property("leftPadding").toReal(), 0.);
                Test::FrameSpy frame(window);
                window->update();
                QTRY_VERIFY(frame.size() > 0);
                if (!artifacts.isEmpty())
                    QVERIFY(
                        window->grabWindow().save(artifacts + QString("/singer-comments-%1-%2.png")
                                                                  .arg(dark ? "dark" : "light")
                                                                  .arg(scale)));
            }
        shell.resetZoom();
        for (const auto &route : {QString("album-detail"), QString("playlist-detail")}) {
            const auto resource = route == "album-detail" ? "960399" : "141134598";
            QVERIFY(router.navigate(route, {{"tab", "comments"}}, resource));
            if (route == "album-detail")
                AlbumDetailContextTestAccess::ready(*albums.contextFor(router.current()));
            else
                PlaylistDetailContextTestAccess::ready(*playlists.contextFor(router.current()));
            auto *controller = route == "album-detail"
                                   ? albums.contextFor(router.current())->comments()
                                   : playlists.contextFor(router.current())->comments();
            auto *detailRoute = router.current();
            DetailsTestAccess::comments(*controller, 30);
            // The LRU retains domain contexts, while every return recreates
            // the page and its delegates. Reacquire the current visual tree.
            QPointer<QQuickItem> activePage, catalog;
            const auto currentCatalog = [&] {
                activePage =
                    visual(window->contentItem(),
                           route == "album-detail" ? "albumDetailPage" : "playlistDetailPage");
                if (!activePage ||
                    activePage->property("context").value<RouteContext *>() != router.current())
                    return false;
                catalog = visual(activePage, "songCatalogView");
                return bool(catalog);
            };
            QTRY_VERIFY(currentCatalog());
            QTRY_VERIFY(visual(catalog, "commentDraft"));
            QCOMPARE(catalog->property("toolbarHeight").toReal(), 56.);
            QTRY_VERIFY(visual(window->contentItem(), "detailTabIndicator"));
            QTRY_VERIFY(visual(window->contentItem(), "detailTabIndicator")->width() > 0);
            QPointer<QQuickItem> editor = visual(catalog, "commentDraft");
            QQuickItem *songsTab = nullptr;
            QTRY_VERIFY((songsTab = visual(catalog, "detailTab-0")));
            QTRY_VERIFY(songsTab->isEnabled());
            QSignalSpy tabClicked(songsTab, SIGNAL(clicked()));
            click(window, songsTab);
            QTRY_COMPARE(tabClicked.size(), 1);
            QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("songs"));
            QTRY_VERIFY(!editor);
            auto *songs = route == "album-detail" ? albums.contextFor(router.current())->songs()
                                                  : playlists.contextFor(router.current())->songs();
            songs->replaceSongs({QJsonObject{
                {"id", "32042818"},
                {"hash", "105A2705BEEE36A8BED029A8E1A6311D"},
                {"title", "行内入口曲目"},
                {"album_id", "960399"},
                {"artists", QJsonArray{QJsonObject{{"id", 3520}, {"name", "Artist"}}}}}});
            for (const auto &entry : {QString("songDetailsAction"), QString("songMvAction")}) {
                QTRY_VERIFY(currentCatalog());
                QPointer<QQuickItem> button;
                QTRY_VERIFY((button = visual(catalog, entry)) && button->isEnabled());
                button = interact(
                    window,
                    [&]() -> QQuickItem * {
                        return currentCatalog() ? visual(catalog, entry) : nullptr;
                    },
                    false);
                QTRY_VERIFY(button && button->opacity() > .9);
                QCOMPARE(button->property("hoverBackground").toBool(), false);
                QPointer<QQuickItem> retiredPage = activePage;
                click(window, button);
                QCOMPARE(router.current()->name(), entry == "songDetailsAction"
                                                       ? QString("song-comments")
                                                       : QString("mv-detail"));
                if (entry == "songMvAction") {
                    QCOMPARE(router.current()->query().value("albumAudioId").toString(),
                             QString("32042818"));
                    QVERIFY(!router.current()->query().contains("hash"));
                    QTRY_VERIFY(visual(window->contentItem(), "mvDetailPage"));
                } else {
                    QCOMPARE(router.current()->query().value("artistId").toString(),
                             QString("3520"));
                    QTRY_VERIFY(visual(window->contentItem(), "songDetailPage"));
                }
                QVERIFY(playback.currentTrack()
                            .id.isEmpty()); // Row action never changes the playing song.
                QTRY_VERIFY(retiredPage.isNull());
                router.back();
                QTRY_COMPARE(router.current()->name(), route);
                QCOMPARE(router.current(), detailRoute);
                QTRY_VERIFY(currentCatalog());
            }
            QPointer<QQuickItem> commentsTab;
            QTRY_VERIFY((commentsTab = visual(catalog, "detailTab-1")) && commentsTab->isEnabled());
            QSignalSpy commentsPicked(commentsTab, SIGNAL(clicked()));
            click(window, commentsTab);
            QTRY_COMPARE(commentsPicked.size(), 1);
            QTRY_COMPARE(router.current()->query().value("tab").toString(), QString("comments"));
            QTRY_VERIFY(visual(window->contentItem(), "commentDraft"));
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    QTest::qWait(100);
                    if (!artifacts.isEmpty())
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/%1-comments-%2-%3.png")
                                                                      .arg(route)
                                                                      .arg(dark ? "dark" : "light")
                                                                      .arg(scale)));
                }
            shell.resetZoom();
            auto *viewport = catalog->property("pageContainer").value<QObject *>();
            QVERIFY(viewport);
            for (int count : {0, 3, 80}) {
                QJsonArray rows;
                for (int i = 1; i <= count; ++i)
                    rows.append(QJsonObject{{"id", QString::number(i)},
                                            {"title", "Song " + QString::number(i)}});
                songs->replaceSongs(rows);
                for (int height : {500, 800}) {
                    window->resize(1150, height);
                    QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 0.)));
                    for (int cycle = 0; cycle < 3; ++cycle) {
                        router.replaceQuery({{"tab", "songs"}});
                        QTest::qWait(40);
                        QTRY_COMPARE_WITH_TIMEOUT(catalog->property("scrollTop").toReal(), 0.,
                                                  1000);
                        router.replaceQuery({{"tab", "comments"}});
                        QTest::qWait(40);
                        QTRY_COMPARE_WITH_TIMEOUT(catalog->property("scrollTop").toReal(), 0.,
                                                  1000);
                    }
                }
                if (count == 80) {
                    QVERIFY(QMetaObject::invokeMethod(viewport, "scrollTo", Q_ARG(double, 120.)));
                    QTRY_COMPARE(catalog->property("scrollTop").toReal(), 120.);
                    router.replaceQuery({{"tab", "songs"}});
                    QTest::qWait(80);
                    QTRY_COMPARE_WITH_TIMEOUT(catalog->property("scrollTop").toReal(), 120., 1000);
                    router.replaceQuery({{"tab", "comments"}});
                    QTest::qWait(80);
                    QTRY_COMPARE_WITH_TIMEOUT(catalog->property("scrollTop").toReal(), 120., 1000);
                }
            }
            window->resize(1150, 800);
        }
        QVERIFY(router.navigate("mv-detail", {}, "33958"));
        auto *mv = service.mvFor(router.current());
        DetailsTestAccess::seed(*mv);
        QTRY_VERIFY_WITH_TIMEOUT(visual(window->contentItem(), "mvDetailPage"), 4000);
        auto *next = visual(window->contentItem(), "mvNextVersion");
        QVERIFY2(next, qPrintable(errors.join('\n')));
        auto *mvScroll = visual(window->contentItem(), "mvPageScroll");
        QVERIFY(mvScroll);
        scrollTo(window, mvScroll, next);
        click(window, next);
        QTRY_COMPARE(mv->versionIndex(), 1);
        auto *prev = visual(window->contentItem(), "mvPreviousVersion");
        click(window, prev);
        QTRY_COMPARE(mv->versionIndex(), 0);
        for (int cycle = 0; cycle < 3; ++cycle) {
            auto *barrage = visual(window->contentItem(), "mvBarrageButton");
            QVERIFY(barrage);
            scrollTo(window, mvScroll, barrage);
            click(window, barrage);
            QTRY_COMPARE(popups(window).size(), 1);
            QPointer<QObject> popup = popups(window).first();
            QTRY_VERIFY(visual(window->contentItem(), "mvBarrageDraft"));
            QTRY_VERIFY(popup->property("opened").toBool());
            mv->barrage()->setDraft("草稿 🎵");
            QVERIFY(Test::prepareNativeInput(window));
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!popup);
            QTRY_COMPARE(popups(window).size(), 0);
            QCOMPARE(mv->barrage()->draft(), QString("草稿 🎵"));
        }
        const auto clip = qEnvironmentVariable("ECHO_DETAILS_TEST_VIDEO");
        if (!clip.isEmpty()) {
            QVERIFY(QFileInfo::exists(clip));
            mv->setVolume(0);
            // Local generated decoder fixture. Online Range/proxy playback is
            // exercised independently by liveProductionChains below.
            mv->setNetworkPreferences(nullptr);
            DetailsTestAccess::open(
                *mv, QUrl::fromLocalFile(QFileInfo(clip).absoluteFilePath()).toString());
            QTRY_VERIFY_WITH_TIMEOUT(mv->player() && mv->duration() > 10000, 15000);
            QTRY_VERIFY_WITH_TIMEOUT(mv->position() > 150, 10000);
            QPointer<QMediaPlayer> player = mv->player();
            QPointer<QAudioOutput> audio = player->audioOutput();
            auto *output = visual(window->contentItem(), "mvVideoOutput");
            QVERIFY(output);
            auto *sink = output->property("videoSink").value<QVideoSink *>();
            QVERIFY(sink);
            QTRY_VERIFY_WITH_TIMEOUT(sink->videoFrame().isValid(), 10000);
            mvScroll->setProperty("contentY", 0);
            click(window, visual(window->contentItem(), "mvPlayPause"));
            QTRY_VERIFY(!mv->playing());
            const auto paused = mv->position();
            QTest::qWait(200);
            QVERIFY(qAbs(mv->position() - paused) < 60);
            mv->seek(5000);
            QTRY_VERIFY(qAbs(mv->position() - 5000) < 200);
            for (int cycle = 0; cycle < 9; ++cycle) {
                const int entry = cycle / 3;
                qInfo() << "mv_fullscreen_cycle" << cycle << "entry" << entry << "exit"
                        << cycle % 3;
                if (windows.fullscreen() || windows.maximized())
                    window->showNormal();
                if (entry == 1)
                    window->showMaximized();
                else if (entry == 2)
                    windows.toggleFullscreen();
                QTRY_COMPARE(windows.fullscreen(), entry == 2);
                QTRY_COMPARE(windows.maximized(), entry == 1);
                // Let the test's prior host-state setup reach the platform
                // before injecting a separate user click into the MV surface.
                QTest::qWait(100);
                auto *fullscreen = visual(window->contentItem(), "mvFullscreen");
                QVERIFY(fullscreen);
                click(window, fullscreen);
                QTRY_COMPARE(popups(window).size(), 1);
                QPointer<QObject> popup = popups(window).first();
                QTRY_VERIFY(windows.fullscreen());
                QTRY_VERIFY(popup && popup->property("opened").toBool());
                QCOMPARE(mv->player(), player.data());
                QVERIFY(Test::prepareNativeInput(window));
                if (cycle % 3 == 0)
                    QTest::keyClick(window, Qt::Key_Escape);
                else if (cycle % 3 == 1)
                    QTest::keyClick(window, Qt::Key_F11);
                else {
                    auto *video = popup->property("contentItem").value<QQuickItem *>();
                    QVERIFY(video);
                    click(window, visual(video, "mvFullscreen"));
                }
                QTRY_VERIFY(!popup);
                QTRY_COMPARE(windows.fullscreen(), entry == 2);
                QTRY_COMPARE(windows.maximized(), entry == 1);
                QTRY_COMPARE(popups(window).size(), 0);
                QCOMPARE(mv->player(), player.data());
                if (entry == 2)
                    windows.toggleFullscreen();
            }
            window->hide();
            QTRY_VERIFY(!player && !audio);
            QVERIFY(!sink->videoFrame().isValid());
            window->show();
            QVERIFY(QTest::qWaitForWindowExposed(window));
        }
        for (bool dark : {false, true})
            for (double scale : {1., 1.25}) {
                theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                shell.resetZoom();
                if (scale > 1.)
                    for (int i = 0; i < 5; ++i)
                        shell.zoomIn();
                QTest::qWait(150);
                auto frame = window->grabWindow();
                QVERIFY(!frame.isNull());
                if (!artifacts.isEmpty())
                    QVERIFY(frame.save(
                        artifacts +
                        QString("/mv-detail-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
                mvScroll->setProperty(
                    "contentY",
                    qMax(0., mvScroll->property("contentHeight").toReal() - mvScroll->height()));
                QTest::qWait(80);
                if (!artifacts.isEmpty())
                    QVERIFY(window->grabWindow().save(
                        artifacts +
                        QString("/mv-sources-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
                mvScroll->setProperty("contentY", 0);
            }
        closeRoutes();
    }
private slots:
    void liveProductionChains()
    {
        QTest::failOnWarning(QRegularExpression(".*DelegateModel::cancel.*"));
        if (!qEnvironmentVariableIsSet("ECHO_DETAILS_LIVE"))
            QSKIP("Opt-in current-account read-only native production routes/media");
        const auto snapshot = samplingSnapshot();
        const auto user = snapshot.value("pinia:user").toObject().value("info").toObject();
        const auto device = snapshot.value("pinia:device").toObject().value("info").toObject();
        QVERIFY(!user.value("token").toString().isEmpty());
        DeviceIdentity identity{device.value("mid").toVariant().toString(),
                                device.value("dfid").toString(),
                                device.value("guid").toString(),
                                device.value("mac").toString(),
                                "EchoMusicNext",
                                device.value("uuid").toString(),
                                device.value("renderFingerprint").toString()};
        QTemporaryDir dir;
        EchoMusic::SettingsStore prefs(dir.filePath("prefs.ini"));
        prefs.setValue("playback/volume", 0.);
        ApiClient api(identity);
        QVERIFY(api.setAccount(user.value("userid").toVariant().toULongLong(),
                               user.value("token").toString(), user.value("t1").toString()));
        NetworkPreferences network(prefs, api);
        network.installApplicationTransport();
        PlaybackService playback(api, prefs, nullptr, dir.filePath("playback.sqlite"), &network);
        PlaybackServiceTestAccess::current(playback);
        RouteController router;
        WindowController windows(prefs, false);
        CommentAuthorService authors(api, true);
        DetailsService service(api, playback, router, true, nullptr, &authors, &windows);
        service.registerRoutes(router);
        service.setNetworkPreferences(&network);
        ShellController commands(prefs, router);
        commands.attachPlayback(playback);
        ThemeStore theme(prefs);
        ShellSettings shell(prefs);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const auto &list) {
            for (const auto &warning : list)
                warnings.append(warning.toString());
        });
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Details
Window {
 id: window
 required property RouteController router
 required property ShellSettings settings
 visible:true; width:1150; height:800
 Item {
   width: window.width / window.settings.uiScale
   height: window.height / window.settings.uiScale
   scale: window.settings.uiScale
   transformOrigin: Item.TopLeft
   Rectangle {anchors.fill:parent;color:Theme.main}
   RouteHost {anchors.fill:parent;router:window.router;settings:window.settings}
 }
})",
                          QUrl("qrc:/details-live-test.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties(
            {{"router", QVariant::fromValue(&router)}, {"settings", QVariant::fromValue(&shell)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        windows.attach(window);
        QMap<quint64, QString> seen;
        QStringList trace;
        const auto record = [&] {
            const auto operations = ApiClientTestAccess::operations(api);
            for (const auto &[id, operation] : operations.asKeyValueRange())
                if (!seen.contains(id)) {
                    seen.insert(id, operation);
                    trace.append(operation);
                    qInfo().noquote() << "LIVE operation=" << operation;
                }
        };
        QTimer poll;
        connect(&poll, &QTimer::timeout, this, record);
        poll.start(5);
        connect(&api, &ApiClient::succeeded, &poll, [&](quint64, const QByteArray &) { record(); });
        connect(&api, &ApiClient::failed, &poll, [&](quint64 id, int, const QByteArray &b) {
            const auto error = QJsonDocument::fromJson(b).object();
            qInfo().noquote() << "LIVE failure operation=" << seen.value(id)
                              << "kind=" << error.value("kind").toString()
                              << "code=" << error.value("code").toInt();
            record();
        });
        if (qEnvironmentVariableIsSet("ECHO_DETAILS_SINGER_ONLY")) {
            QVERIFY(router.navigate("song-detail", {{"mixSongId", "266705785"}, {"tab", "comment"}},
                                    "266705785"));
            auto *song = service.songFor(router.current());
            QVERIFY(song);
            QTRY_VERIFY_WITH_TIMEOUT(!song->loading() && !song->comments()->loading() &&
                                         visual(window->contentItem(), "commentSingerHeading"),
                                     45000);
            auto *comments = song->comments();
            QCOMPARE(comments->model()
                         ->data(comments->model()->index(1), CommentsModel::Kind)
                         .toString(),
                     "singerComment");
            const auto singer =
                comments->model()->data(comments->model()->index(1), CommentsModel::Entry).toMap();
            QVERIFY(!singer.value("content").toString().isEmpty());
            QVERIFY(singer.value("reply_count").toInt() > 0);
            const auto artifacts = qEnvironmentVariable("ECHO_DETAILS_ARTIFACTS");
            if (!artifacts.isEmpty())
                QVERIFY(QDir().mkpath(artifacts));
            for (bool dark : {false, true})
                for (double scale : {1., 1.25}) {
                    theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
                    shell.resetZoom();
                    if (scale > 1.)
                        for (int i = 0; i < 5; ++i)
                            shell.zoomIn();
                    auto *list = visual(window->contentItem(), "commentsList");
                    QVERIFY(list);
                    auto *container =
                        list->parentItem()->property("pageContainer").value<QObject *>();
                    QVERIFY(QMetaObject::invokeMethod(container, "resetPosition"));
                    Test::FrameSpy frame(window);
                    window->update();
                    QTRY_VERIFY(frame.size() > 0);
                    if (!artifacts.isEmpty())
                        QVERIFY(
                            window->grabWindow().save(artifacts + QString("/live-singer-%1-%2.png")
                                                                      .arg(dark ? "dark" : "light")
                                                                      .arg(scale)));
                }
            auto *toggle = visual(window->contentItem(), "commentThreadToggle");
            QVERIFY(toggle);
            click(window, toggle);
            QTRY_VERIFY_WITH_TIMEOUT(trace.contains("comment_floor") &&
                                         visual(window->contentItem(), "commentThreadToggle")
                                                 ->property("text")
                                                 .toString() == "收起回复",
                                     25000);
            QTRY_VERIFY_WITH_TIMEOUT(
                comments->model()->rowCount() > 4 &&
                    comments->model()
                            ->data(comments->model()->index(3), CommentsModel::Kind)
                            .toString() == "reply",
                25000);
            qInfo() << "LIVE singer_comment=" << singer.value("id").toString()
                    << "reply_count=" << singer.value("reply_count").toInt()
                    << "expanded_model_rows=" << comments->model()->rowCount();
            if (!artifacts.isEmpty())
                QVERIFY(window->grabWindow().save(artifacts + "/live-singer-expanded.png"));
            click(window, visual(window->contentItem(), "commentThreadToggle"));
            QTRY_VERIFY(visual(window->contentItem(), "commentThreadToggle")
                            ->property("text")
                            .toString()
                            .startsWith("查看"));
            record();
            QVERIFY(trace.indexOf("comment_music_main") >= 0);
            QVERIFY(trace.indexOf("user_batch_union_vipinfo") >
                    trace.indexOf("comment_music_main"));
            QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
            poll.stop();
            commands.shutdown();
            service.shutdown();
            authors.shutdown();
            router.shutdown();
            root.reset();
            windows.shutdown();
            QSignalSpy drain(&playback, &PlaybackService::closed);
            playback.shutdown();
            QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
            api.shutdown();
            return;
        }
        QVERIFY(commands.invokePlayerCommand(ShellController::Comments));
        QCOMPARE(router.current()->name(), QString("song-comments"));
        QCOMPARE(router.current()->query().value("mixSongId").toString(), QString("32042818"));
        auto *song = service.songFor(router.current());
        QVERIFY(song);
        record();
        QTRY_VERIFY_WITH_TIMEOUT(!song->loading() && !song->comments()->loading() &&
                                     song->comments()->model()->rowCount() > 0,
                                 45000);
        QTRY_VERIFY_WITH_TIMEOUT(song->detail().contains("comment_count"), 30000);
        QVERIFY2(song->errorMessage().isEmpty(), qPrintable(song->errorMessage()));
        QCOMPARE(song->detail().value("artist").toString(), QString("周杰伦"));
        qInfo() << "LIVE comments rows=" << song->comments()->model()->rowCount();
        for (const auto &operation :
             {"comment_music_main", "user_batch_union_vipinfo", "favorite_count", "comment_count"})
            QVERIFY2(trace.contains(operation), operation);
        QVERIFY(trace.indexOf("comment_music_main") < trace.indexOf("user_batch_union_vipinfo"));
        QVERIFY(trace.indexOf("user_batch_union_vipinfo") < trace.indexOf("comment_count"));
        QVERIFY(!trace.contains("song_ranking") && !trace.contains("song_ranking_filter"));
        QTRY_VERIFY(visual(window->contentItem(), "commentContent"));
        QVERIFY(!visual(window->contentItem(), "songDetailMainTabs"));
        const auto artifacts = qEnvironmentVariable("ECHO_DETAILS_ARTIFACTS");
        if (!artifacts.isEmpty()) {
            QVERIFY(QDir().mkpath(artifacts));
            QVERIFY(window->grabWindow().save(artifacts + "/live-song-comments.png"));
        }
        // Real category, hot-word and floor commands share the same native UI
        // model. These are reads; publishing awaits an actual human proof.
        auto *comments = song->comments();
        comments->setTab(1);
        QTRY_VERIFY_WITH_TIMEOUT(!comments->loading() && comments->model()->rowCount() > 0, 25000);
        comments->setTab(2);
        QTRY_VERIFY_WITH_TIMEOUT(!comments->loading() && comments->model()->rowCount() > 0, 25000);
        comments->setTab(0);
        const auto first =
            comments->model()->data(comments->model()->index(0), CommentsModel::Entry).toMap();
        comments->toggleThread(first.value("id").toString());
        QTRY_VERIFY_WITH_TIMEOUT(trace.contains("comment_floor"), 25000);
        QVERIFY(commands.invokePlayerCommand(ShellController::Mv));
        QCOMPARE(router.current()->name(), QString("mv-detail"));
        QCOMPARE(router.current()->query().value("albumAudioId").toString(), QString("32042818"));
        QVERIFY(!router.current()->query().contains("hash"));
        auto *mv = service.mvFor(router.current());
        mv->setVolume(0);
        record();
        QTRY_VERIFY_WITH_TIMEOUT(mv->player() && mv->duration() > 0, 45000);
        QTRY_VERIFY_WITH_TIMEOUT(mv->position() > 200, 15000);
        QCOMPARE(mv->versionCount(), 2);
        QCOMPARE(mv->sources().size(), 4);
        auto *output = visual(window->contentItem(), "mvVideoOutput");
        QVERIFY(output);
        QPointer<QVideoSink> sink = output->property("videoSink").value<QVideoSink *>();
        QVERIFY(sink);
        QTRY_VERIFY_WITH_TIMEOUT(sink->videoFrame().isValid(), 15000);
        qInfo() << "LIVE native_video_frame=" << sink->videoFrame().size()
                << "duration_ms=" << mv->duration();
        if (qEnvironmentVariableIsSet("ECHO_DETAILS_COLLECTION_WRITE")) {
            auto *collection = mv->collection();
            const auto videoId = mv->detail().value("id").toString();
            QTRY_VERIFY_WITH_TIMEOUT(collection->loaded(), 25000);
            const auto initiallyCollected = collection->contains(videoId);
            auto restore = qScopeGuard([&] {
                // Undo only a known accepted mutation; an uncertain write is
                // observed separately, never automatically resent.
                if (!collection->pending(videoId) &&
                    collection->contains(videoId) != initiallyCollected) {
                    collection->toggle(videoId);
                    QElapsedTimer timeout;
                    timeout.start();
                    while (collection->pending(videoId) && timeout.elapsed() < 25000)
                        QTest::qWait(25);
                }
                qInfo() << "LIVE collection_cache_restored="
                        << (!collection->pending(videoId) &&
                            collection->contains(videoId) == initiallyCollected);
            });
            QSignalSpy mutations(collection, &VideoCollectionService::mutated);
            auto *button = visual(window->contentItem(), "mvCollection");
            QVERIFY(button);
            scrollTo(window, visual(window->contentItem(), "mvPageScroll"), button);
            click(window, button);
            QTRY_COMPARE_WITH_TIMEOUT(mutations.size(), 1, 25000);
            QCOMPARE(collection->contains(videoId), !initiallyCollected);
            click(window, button);
            QTRY_COMPARE_WITH_TIMEOUT(mutations.size(), 2, 25000);
            QCOMPARE(collection->contains(videoId), initiallyCollected);
        }
        if (!artifacts.isEmpty())
            QVERIFY(window->grabWindow().save(artifacts + "/live-mv.png"));
        shell.setMvBarrageEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(!mv->barrage()->loading() && !mv->barrage()->empty(), 25000);
        QPointer<QMediaPlayer> oldPlayer = mv->player();
        mv->selectSource(mv->sources().last().toMap().value("hash").toString());
        QTRY_VERIFY(!oldPlayer);
        QTRY_VERIFY_WITH_TIMEOUT(mv->player() && mv->position() > 100, 45000);
        oldPlayer = mv->player();
        QPointer<QAudioOutput> oldAudio = oldPlayer->audioOutput();
        router.back();
        QTRY_VERIFY(!oldPlayer && !oldAudio);
        QVERIFY(!sink || !sink->videoFrame().isValid());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        poll.stop();
        commands.shutdown();
        service.shutdown();
        authors.shutdown();
        router.shutdown();
        root.reset();
        windows.shutdown();
        QSignalSpy drain(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(drain.size(), 1, 15000);
        api.shutdown();
    }
};
QTEST_MAIN(DetailsTest)
#include "DetailsTest.moc"
