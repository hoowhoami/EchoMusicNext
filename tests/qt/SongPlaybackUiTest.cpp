#include "SongCatalogActions.h"
#include "SongSourceCache.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiPartRegistration.h"
#include "EchoUiStructure.h"
#include <QWheelEvent>
#include "DelegateInstances.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPropertyAnimation>
#include <QJsonDocument>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <memory>
#include "SongCommands.h"
#include "SearchModel.h"
#include "SearchResultModel.h"
#include "ThemeStore.h"
#include "UiTypography.h"
#include "NativeWindow.h"
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlIncubationController>
#include <QQmlEngine>
#include <QQmlDebuggingEnabler>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace EchoMusic;
namespace EchoMusic
{
class SearchModelTestAccess
{
public:
    static void populate(SearchModel &model, const PlaybackTracks &tracks, bool lyric)
    {
        model.cancelRequests();
        model.beginResetModel();
        model.m_kind = lyric ? SearchModel::Kind::Lyric : SearchModel::Kind::Song;
        model.m_keyword = QStringLiteral("播放状态");
        auto &bucket = model.active();
        bucket = {};
        for (const auto &track : tracks)
            bucket.rows.append({track.title,
                                track.artist,
                                track.album,
                                {},
                                "0:20",
                                QStringLiteral("匹配歌词 Lyric"),
                                track.id,
                                track.durationMs,
                                track,
                                false});
        bucket.state = SearchModel::State::Ready;
        bucket.loaded = true;
        bucket.total = tracks.size();
        model.endResetModel();
        emit model.changed();
    }
};
} // namespace EchoMusic
namespace
{
QQuickItem *find(QQuickItem *root, const QString &name, const QString &track = {})
{
    if (root->isVisible() && root->objectName() == name &&
        (track.isEmpty() || root->property("resourceId").toString() == track))
        return root;
    for (auto *child : root->childItems())
        if (auto *item = find(child, name, track))
            return item;
    return nullptr;
}
QQuickItem *findVisualResource(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *item = findVisualResource(child, name))
            return item;
    return nullptr;
}
bool containsGlyphColor(const QImage &frame, QQuickItem *item, const QColor &color)
{
    const auto scene = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    const qreal ratio = frame.devicePixelRatio();
    const auto pixels =
        QRectF(scene.x() * ratio, scene.y() * ratio, scene.width() * ratio, scene.height() * ratio)
            .toAlignedRect()
            .intersected(frame.rect());
    int matches = 0;
    for (int y = pixels.top(); y <= pixels.bottom(); ++y)
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            const auto p = frame.pixelColor(x, y);
            if (qAbs(p.red() - color.red()) < 14 && qAbs(p.green() - color.green()) < 14 &&
                qAbs(p.blue() - color.blue()) < 14 && ++matches >= 3)
                return true;
        }
    return false;
}
} // namespace
class SongPlaybackUiTest final : public QObject
{
    Q_OBJECT
private slots:
    void deferredRowBodyPreservesInputIdentityAndCancellation()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlIncubationController paused;
        engine.setIncubationController(&paused);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import EchoMusic.Controls
import EchoMusic.Music
Window {
 visible:true; width:1100; height:220
 property int navigations:0
 EchoNavigationButton { objectName:"navigationProbe"; x:10;y:30;width:150;text:"推荐歌曲";glyph:"music";onClicked:navigations++ }
 SongRow {
  objectName:"pendingRow"; x:180;y:30;width:900
  geometry:SongListGeometry {rowCount:1}
  index:0;title:"First";artistText:"Artist";albumText:"Album"
  coverUrl:"";durationText:"3:05";extraText:"";resourceId:"1";albumId:""
  artistLinks:[{name:"Artist",id:"11"}]
  presentationReady:false;deferContentUntilReady:true;actionsAvailable:true
 }
})",
                          QUrl("qrc:/deferred-song-body.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        QPointer<QQuickItem> row = find(window->contentItem(), "pendingRow");
        QVERIFY(row && !find(row, "songTitleText"));
        row->setProperty("presentationReady", true);
        QVERIFY(paused.incubatingObjectCount() > 0);
        QVERIFY(!row->property("contentReady").toBool());
        auto *navigation = find(window->contentItem(), "navigationProbe");
        QVERIFY(navigation && Test::settleNativeItem(navigation));
        QVERIFY(!navigation->contains(QPointF(1, 1)));
        const auto point = navigation->mapToScene(navigation->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, point);
        QTest::mouseMove(window, point);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(root->property("navigations").toInt(), 1);
        QVERIFY(!row->property("contentReady").toBool());
        row->setProperty("resourceActive", false);
        QCOMPARE(paused.incubatingObjectCount(), 0);
        row->setProperty("resourceId", "2");
        row->setProperty("title", "Second");
        row->setProperty("resourceActive", true);
        QVERIFY(QTest::qWaitFor([&] {
            paused.incubateFor(2);
            return row->property("contentReady").toBool();
        }));
        QPointer<QQuickItem> title = find(row, "songTitleText");
        QVERIFY(title);
        QTRY_COMPARE(title->property("text").toString(), "Second");
        QVERIFY(!find(row, "songSearchSuffix"));
        QVERIFY(!find(row, "songSearchContextText"));
        row->setProperty("searchPresentation",
                         QVariantMap{{"suffix", QVariantMap{{"text", "（Live）"}}},
                                     {"auxiliary", QVariantMap{{"text", "《作品》片尾曲"}}}});
        QPointer<QQuickItem> suffix = find(row, "songSearchSuffix");
        QPointer<QQuickItem> context = find(row, "songSearchContextText");
        QVERIFY(suffix && context);
        row->setProperty("searchPresentation", QVariantMap{});
        QVERIFY(suffix && context && !suffix->isVisible() && !context->isVisible());
        row->setProperty("searchPresentation",
                         QVariantMap{{"suffix", QVariantMap{{"text", "（新版）"}}},
                                     {"auxiliary", QVariantMap{{"text", "新的说明"}}}});
        QCOMPARE(find(row, "songSearchSuffix"), suffix.data());
        QCOMPARE(find(row, "songSearchContextText"), context.data());
        QTRY_COMPARE(suffix->property("text").toString(), "（新版）");
        QTRY_COMPARE(context->property("text").toString(), "新的说明");
        row->setProperty("presentationReady", false);
        QVERIFY(title && !title->isVisible());
        row->setProperty("resourceId", "3");
        row->setProperty("presentationReady", true);
        QCOMPARE(find(row, "songTitleText"), title.data());
        QSignalSpy comments(row, SIGNAL(commentsRequested(QString)));
        QVERIFY(comments.isValid());
        const auto hover = row->mapToScene(row->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, hover);
        QTest::mouseMove(window, hover);
        auto *action = find(row, "songDetailsAction");
        QVERIFY(action && Test::settleNativeItem(action));
        const auto click = action->mapToScene(action->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, click);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, click);
        QCOMPARE(comments.count(), 1);
        QCOMPARE(comments.first().first().toString(), "3");
        root.reset();
        QVERIFY(!row && !title);
        root.reset(component.create());
        QVERIFY(root);
        window = qobject_cast<QQuickWindow *>(root.data());
        row = find(window->contentItem(), "pendingRow");
        QVERIFY(row);
        row->setProperty("presentationReady", true);
        QVERIFY(paused.incubatingObjectCount() > 0);
        root.reset();
        QVERIFY(!row);
        QCOMPARE(paused.incubatingObjectCount(), 0);
        engine.setIncubationController(nullptr);
        QCOMPARE(warnings.count(), 0);
    }
    void warmRowsCanCreateColdPlaceholdersWithoutBindingLoops()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api;
        PlaybackService playback(api, settings);
        SessionDatabase database(directory.path());
        SongCatalogModel catalog;
        catalog.enableSessionStorage(database);
        QJsonArray songs;
        for (int i = 1; i <= 1000; ++i)
            songs.append(QJsonObject{{"id", QString::number(i)},
                                     {"hash", QString::number(i, 16).rightJustified(32, '0')},
                                     {"title", QString("Cached song %1").arg(i)},
                                     {"artists", QJsonArray{QJsonObject{{"name", "Artist"}}}},
                                     {"duration_ms", 185000},
                                     {"privilege", 10}});
        catalog.replaceSongs(songs);
        QTRY_VERIFY(catalog.storageReady());
        QObject warmWindow;
        catalog.setPresentationWindow(&warmWindow, 0, 49);
        QTRY_VERIFY(catalog.data(catalog.index(49), SongCatalogModel::PresentationReady).toBool());
        SongCatalogActions actions(catalog, playback);
        ThemeStore theme(settings);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import EchoMusic.Music
import EchoMusic.Controls
Window {
 id: window
 required property SongCatalogModel catalog
 required property SongCatalogActions actions
 width:1100; height:800; visible:true
 EchoPageScrollContainer {
  id: viewport; anchors.fill:parent; scrollView:body.listView
  CatalogSongList {
   id:body; anchors.fill:parent
   collection:window.catalog; actions:window.actions; pageContainer:viewport
  }
 }
})",
                          QUrl("qrc:/warm-cold-rows.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"catalog", QVariant::fromValue(&catalog)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        engine.setIncubationController(window->incubationController());
        Test::DelegateInstances rows([](const QString &name) { return name == "songDelegate"; });
        Test::DelegateInstances placeholders(
            [](const QString &name) { return name == "songSkeletonRow"; });
        rows.watch(window->contentItem());
        placeholders.watch(window->contentItem());
        QVERIFY(Test::prepareNativeInput(window));
        QTRY_VERIFY(rows.created() > 0);
        auto *view = find(window->contentItem(), "discoverySongs");
        QVERIFY(view);
        // A warm source may still be incubating its first visible controls.
        // The placeholder covers that construction and hides at handoff.
        QTRY_VERIFY(find(window->contentItem(), "songTitleText"));
        QVERIFY(QTest::qWaitFor([&] {
            for (auto *item : window->contentItem()->findChildren<QQuickItem *>()) {
                if (item->objectName() == "songDelegate" && item->isVisible() &&
                    item->y() < view->height() && !item->property("contentReady").toBool())
                    return false;
                if (item->objectName() == "songSkeletonRow" && item->isVisible())
                    return false;
            }
            return true;
        }));
        catalog.clearPresentationWindow(&warmWindow);
        for (const auto position : {12000., 0., 24000., 6000., 0.}) {
            view->setProperty("contentY", position);
            QTest::qWait(70);
        }
        QTRY_VERIFY(placeholders.created() > 0);
        QCOMPARE(warnings.count(), 0);
        qInfo() << "Warm/cold row reuse: rows created" << rows.created() << "peak"
                << rows.peakLive() << "placeholders created" << placeholders.created();
        QVERIFY(placeholders.created() <= rows.created());
        // These discontinuous jumps include pending Qt releases/incubation;
        // steady scrolling has its own bounded-instance measurement below.
        engine.setIncubationController(nullptr);
        root.reset();
        QTRY_COMPARE(rows.live(), 0);
        QTRY_COMPARE(placeholders.live(), 0);
        database.shutdown();
    }
    void songRowsRetainLightweightControlsAcrossColdPresentations()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import EchoMusic.Music
Window {
 visible:true; width:1100; height:180
 SongRow {
  objectName:"retainedRow"; width:parent.width; y:40
  geometry:SongListGeometry { rowCount:1 }
  index:0; title:"Song"; artistText:"First"; albumText:"Album"
  coverUrl:""; durationText:"3:05"; extraText:""; resourceId:"1"; albumId:""
  artistLinks:[{name:"First",id:"11"}]
  privilegeTags:[{label:"VIP",color:"#f59e0b"}]
  qualityLabel:"FLAC"; showOriginal:true; original:true
 }
})",
                          QUrl("qrc:/retained-song-controls.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *row = find(window->contentItem(), "retainedRow");
        QVERIFY(row);
        QPointer<QQuickItem> artist = find(row, "artistLink-0");
        QPointer<QQuickItem> badge = find(row, "songPrivilegeTag");
        QPointer<QQuickItem> quality = find(row, "songQualityTag");
        QPointer<QQuickItem> original = find(row, "songOriginalTag");
        QVERIFY(artist && badge && quality && original);
        QSignalSpy requested(row, SIGNAL(artistRequested(QString)));
        QVERIFY(requested.isValid());
        for (int i = 0; i < 5; ++i) {
            row->setProperty("artistLinks", QVariantList{});
            row->setProperty("privilegeTags", QVariantList{});
            row->setProperty("qualityLabel", "");
            row->setProperty("original", false);
            QVERIFY(artist && badge && quality && original);
            QVERIFY(!artist->isVisible() && !badge->isVisible() && !quality->isVisible() &&
                    !original->isVisible());
            const auto id = QString::number(100 + i);
            row->setProperty("artistLinks",
                             QVariantList{QVariantMap{{"name", "Next"}, {"id", id}}});
            row->setProperty("privilegeTags",
                             QVariantList{QVariantMap{{"label", "SVIP"}, {"color", "#06b6d4"}}});
            row->setProperty("qualityLabel", "Hi-Res");
            row->setProperty("original", true);
            QCOMPARE(find(row, "artistLink-0"), artist.data());
            QCOMPARE(find(row, "songPrivilegeTag"), badge.data());
            QCOMPARE(find(row, "songQualityTag"), quality.data());
            QCOMPARE(find(row, "songOriginalTag"), original.data());
            QCOMPARE(badge->property("text").toString(), "SVIP");
            QCOMPARE(quality->property("text").toString(), "Hi-Res");
            QTRY_VERIFY(artist->isVisible() && artist->width() > 0);
            QTest::mouseClick(
                window, Qt::LeftButton, Qt::NoModifier,
                artist->mapToScene(QPointF(artist->width() / 2, artist->height() / 2)).toPoint());
            QCOMPARE(requested.count(), i + 1);
            QCOMPARE(requested.last().first().toString(), id);
        }
        row->setProperty("privilegeTags",
                         QVariantList{QVariantMap{{"label", "VIP"}, {"color", "#06b6d4"}},
                                      QVariantMap{{"label", "限定"}, {"color", "#f59e0b"}}});
        QCOMPARE(find(row, "songPrivilegeTag"), badge.data());
        row->setProperty("privilegeTags", QVariantList{});
        QVERIFY(badge);
        QVERIFY(!badge->isVisible());
        QCOMPARE(warnings.count(), 0);
        root.reset();
        QVERIFY(!artist && !badge && !quality && !original);
    }
    void sharedCatalogLoadAndScrollResponsiveness()
    {
        if (qEnvironmentVariable("ECHO_RUN_UI_PERF") != "1")
            QSKIP("Opt-in Release shared catalog loading/scrolling measurement");
        const bool residentControl = qEnvironmentVariable("ECHO_PERF_SOURCE") == "resident";
        const bool minimalDelegate = qEnvironmentVariable("ECHO_PERF_DELEGATE") == "minimal";
        const auto observation = qEnvironmentVariable("ECHO_PERF_UI_OBSERVER");
        const bool namedTargets = observation == "named" || observation == "named-many";
        const bool observeUi = observation == "1" || namedTargets;
        const bool withNavigation = qEnvironmentVariable("ECHO_PERF_NAVIGATION") == "1";
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api;
        PlaybackService playback(api, settings);
        SessionDatabase database(directory.path());
        SongSourceCache source(database);
        SongCatalogModel catalog;
        if (!residentControl)
            catalog.enableSessionStorage(database);
        SongCatalogActions actions(catalog, playback);
        ThemeStore theme(settings);
        std::unique_ptr<Test::DelegateInstances> instances;
        std::unique_ptr<Test::DelegateInstances> loadingInstances;
        if (qEnvironmentVariable("ECHO_COUNT_DELEGATES") == "1") {
            instances = std::make_unique<Test::DelegateInstances>(
                [](const QString &name) { return name == "songDelegate"; });
            loadingInstances = std::make_unique<Test::DelegateInstances>(
                [](const QString &name) { return name == "songSkeletonRow"; });
        }
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Music
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: window
 required property SongCatalogModel catalog
 required property SongCatalogActions actions
 readonly property var scrollbar: body.listView.ScrollBar.vertical
 property bool navigationProbe: false
 property int navigationClicks: 0
 width: navigationProbe ? 1280 : 1100; height: 800; visible: true; color: Theme.main
 EchoNavigationButton {
  objectName:"loadingNavigation"; visible:window.navigationProbe
  x:12; y:40; width:156; text:"推荐歌曲"; glyph:"music"
  onClicked:window.navigationClicks++
 }
 EchoPageScrollContainer {
  id: viewport; x:window.navigationProbe ? 180 : 0; width:1100; height:parent.height; scrollView: body.listView
  CatalogSongList {
   id: body; anchors.fill: parent
   collection: window.catalog; actions: window.actions; pageContainer: viewport
  }
 }
})",
                          QUrl("qrc:/catalog-responsiveness.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"navigationProbe", withNavigation},
                                                   {"catalog", QVariant::fromValue(&catalog)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        if (instances)
            instances->watch(window->contentItem());
        if (loadingInstances)
            loadingInstances->watch(window->contentItem());
        engine.setIncubationController(window->incubationController());
        auto *uiRegistry = EchoUiPartRegistry::forEngine(engine);
        QHash<QString, QPointer<EchoUiPartRegistration>> observedUi;
        int uiAdditions = 0;
        int automaticAdditions = 0;
        const int extraObservers = observation == "named-many" ? 32 : 0;
        QObject uiObserver, toolbar, playbackAction;
        auto extraConsumers = std::make_unique<QObject>();
        if (namedTargets) {
            // Reproduce persistent toolbar lookups and the detail header observation
            // while the unrelated production song delegates scroll and recycle.
            connect(uiRegistry, &EchoUiPartRegistry::added, &uiObserver, [&](auto *part) {
                if (part->automatic())
                    ++automaticAdditions;
            });
            uiRegistry->acquireStructureFor(
                &toolbar, {{"owner", "@host"}, {"key", "playerbar-action-share"}});
            uiRegistry->acquireStructureFor(
                &playbackAction, {{"key", "lyricOffsetAction-0"}, {"surface", "playback"}});
        }
        if (observeUi) {
            const QVariantMap selector =
                namedTargets ? QVariantMap{{"owner", "@host"},
                                           {"role", "control.button"},
                                           {"ancestor", QVariantMap{{"key", "songPageHeader"}}}}
                             : QVariantMap{{"role", "control.iconButton"}};
            const auto observe = [&, selector](EchoUiPartRegistration *part) {
                if (!EchoUiPartRegistry::matches(*part, selector) ||
                    observedUi.contains(part->identity()))
                    return;
                observedUi.insert(part->identity(), part);
                ++uiAdditions;
                part->acquireState();
                uiRegistry->address(part);
            };
            connect(uiRegistry, &EchoUiPartRegistry::added, &uiObserver, observe);
            connect(uiRegistry, &EchoUiPartRegistry::removed, &uiObserver, [&](const QString &id) {
                if (auto part = observedUi.take(id))
                    part->releaseState();
            });
            connect(uiRegistry, &EchoUiPartRegistry::structureChanged, &uiObserver,
                    [&, selector, observe] {
                        for (auto *part : uiRegistry->query(selector))
                            observe(part);
                    });
            uiRegistry->acquireStructureFor(&uiObserver, selector);
            for (auto *part : uiRegistry->query(selector))
                observe(part);
            // Stress independent lookups for absent controls, not 32 copies
            // of a plugin's JS business logic.
            for (int i = 0; i < extraObservers; ++i) {
                auto *consumer = new QObject(extraConsumers.get());
                const QVariantMap lookup{
                    {"role", "control.button"},
                    {"ancestor", QVariantMap{{"key", QString("otherHeader%1").arg(i)}}}};
                uiRegistry->acquireStructureFor(consumer, lookup);
                connect(uiRegistry, &EchoUiPartRegistry::added, consumer, [lookup](auto *part) {
                    QVERIFY(!EchoUiPartRegistry::matches(*part, lookup));
                });
                connect(uiRegistry, &EchoUiPartRegistry::structureChanged, consumer,
                        [uiRegistry, lookup] { QVERIFY(uiRegistry->query(lookup).isEmpty()); });
            }
        }
        QVERIFY(Test::prepareNativeInput(window));
        auto *view = find(window->contentItem(), "discoverySongs");
        QVERIFY(view);
        QQmlComponent controlDelegate(&engine);
        if (minimalDelegate) {
            controlDelegate.setData(R"(import QtQuick
Item {
 required property string title
 required property string artistText
 required property string albumText
 required property string durationText
 width: ListView.view.width; height: 60
 Text { x: 70; y: 5; text: parent.title; font.pixelSize: 13 }
 Text { x: 70; y: 28; text: parent.artistText; font.pixelSize: 12 }
 Text { x: 550; y: 20; text: parent.albumText; font.pixelSize: 12 }
 Text { x: 980; y: 20; text: parent.durationText; font.pixelSize: 12 }
})",
                                    QUrl("qrc:/catalog-control-delegate.qml"));
            QVERIFY2(controlDelegate.isReady(), qPrintable(controlDelegate.errorString()));
            QVERIFY(view->setProperty("delegate", QVariant::fromValue(&controlDelegate)));
        }
        QJsonArray songs;
        for (int i = 0; i < 5000; ++i)
            songs.append(QJsonObject{
                {"id", QString::number(i + 1)},
                {"hash", QString::number(i + 1, 16).rightJustified(32, '0')},
                {"title", QString("歌曲 %1 中文 Long title").arg(i)},
                {"artists", QJsonArray{QJsonObject{{"id", "50"}, {"name", "歌手 Artist"}}}},
                {"album_title", "专辑 Album"},
                {"album_id", "12345"},
                {"duration_ms", 185000},
                {"privilege", 10},
                {"metadata",
                 QJsonObject{{"opaque", QString(4000, 'x')},
                             {"resources", QJsonArray{QJsonObject{{"quality", "flac"},
                                                                  {"hash", QString(32, 'b')}}}}}}});
        // Give an external sampler time to attach before the initial model
        // publication. The wait is outside all measured loading intervals.
        QTest::qWait(qBound(0, qEnvironmentVariableIntValue("ECHO_PERF_LOAD_DELAY_MS"), 5000));
        QElapsedTimer clock;
        clock.start();
        QList<double> gaps;
        qint64 previous = 0;
        QTimer heartbeat;
        heartbeat.setTimerType(Qt::PreciseTimer);
        heartbeat.setInterval(5);
        connect(&heartbeat, &QTimer::timeout, &heartbeat, [&] {
            const auto now = clock.nsecsElapsed();
            if (previous)
                gaps.append(double(now - previous) / 1e6);
            previous = now;
        });
        QTimer navigationInput;
        int loadingClicks = 0;
        bool navigationHovered = false;
        if (withNavigation) {
            auto *navigation = find(window->contentItem(), "loadingNavigation");
            QVERIFY(navigation);
            navigationInput.setInterval(32);
            connect(&navigationInput, &QTimer::timeout, &navigationInput, [&, navigation] {
                const auto point =
                    navigation->mapToScene(navigation->boundingRect().center()).toPoint();
                Test::moveNativePointer(window, point);
                QTest::mouseMove(window, point);
                navigationHovered |= navigation->property("hovered").toBool();
                const int before = root->property("navigationClicks").toInt();
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
                if (root->property("navigationClicks").toInt() == before + 1)
                    ++loadingClicks;
            });
            navigationInput.start();
        }
        heartbeat.start();
        QEventLoop loaded;
        QString error;
        qint64 ingestNs = 0;
        QTimer::singleShot(10, &loaded, [&] {
            const auto start = clock.nsecsElapsed();
            if (residentControl) {
                catalog.replaceSongs(songs);
                catalog.setPresentationWindow(&source, 0, catalog.count() - 1);
                ingestNs = clock.nsecsElapsed() - start;
                loaded.quit();
                return;
            }
            source.cache(songs, &loaded, [&, start](auto rows, auto failure) {
                error = failure;
                catalog.replaceCachedRows(rows);
                ingestNs = clock.nsecsElapsed() - start;
                loaded.quit();
            });
        });
        QTimer watchdog;
        watchdog.setSingleShot(true);
        connect(&watchdog, &QTimer::timeout, &loaded, &QEventLoop::quit);
        watchdog.start(30000);
        loaded.exec();
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(catalog.count(), 5000);
        double firstRowReadyMs = 0;
        if (!minimalDelegate) {
            const int visibleRows = int(std::ceil(view->height() / 60.));
            const auto viewportReady = [&] {
                for (int row = 0; row < visibleRows; ++row) {
                    QQuickItem *delegate = nullptr;
                    if (!QMetaObject::invokeMethod(view, "itemAtIndex",
                                                   Q_RETURN_ARG(QQuickItem *, delegate),
                                                   Q_ARG(int, row)))
                        return false;
                    auto *title = delegate ? find(delegate, "songTitleText") : nullptr;
                    if (!title || title->width() <= 0 || title->height() <= 0 ||
                        title->property("text").toString().isEmpty())
                        return false;
                    if (row == 0 && firstRowReadyMs == 0)
                        firstRowReadyMs = double(clock.nsecsElapsed()) / 1e6;
                }
                return true;
            };
            // Poll readiness from the native event loop. qWaitFor sleeps the
            // GUI thread between processEvents calls and distorts both input
            // heartbeat gaps and native incubation progress in a timing test.
            QEventLoop preparing;
            QTimer readyProbe, readyTimeout;
            readyProbe.setInterval(5);
            readyTimeout.setSingleShot(true);
            connect(&readyProbe, &QTimer::timeout, &preparing, [&] {
                if (viewportReady())
                    preparing.quit();
            });
            connect(&readyTimeout, &QTimer::timeout, &preparing, &QEventLoop::quit);
            readyProbe.start();
            readyTimeout.start(30000);
            if (!viewportReady())
                preparing.exec();
            QVERIFY(viewportReady());
            Test::FrameSpy readyFrame(window);
            window->update();
            QVERIFY(!readyFrame.isEmpty() || readyFrame.wait());
        }
        const auto firstViewportReadyMs = double(clock.nsecsElapsed()) / 1e6;
        navigationInput.stop();
        if (withNavigation) {
            QVERIFY(loadingClicks > 0);
            QVERIFY(navigationHovered);
        }
        QEventLoop settled;
        QTimer::singleShot(300, &settled, &QEventLoop::quit);
        settled.exec();
        const int initialInstances = instances ? instances->created() : 0;
        if (instances)
            QVERIFY2(initialInstances > 0 && initialInstances < 70,
                     "Initial song view constructed the full source");
        const auto loadMax = *std::max_element(gaps.cbegin(), gaps.cend());
        if (qEnvironmentVariable("ECHO_PERF_LOAD_ONLY") == "1") {
            qInfo().noquote()
                << "catalog-load-responsiveness"
                << QJsonDocument(
                       QJsonObject{{"platform", QGuiApplication::platformName()},
                                   {"rows", catalog.count()},
                                   {"source", residentControl ? "resident-control" : "disk"},
                                   {"delegate", minimalDelegate ? "minimal-control" : "production"},
                                   {"uiObserver", observeUi},
                                   {"navigationProbe", withNavigation},
                                   {"loadingNavigationClicks", loadingClicks},
                                   {"loadMs", double(ingestNs) / 1e6},
                                   {"firstRowReadyMs", firstRowReadyMs},
                                   {"firstViewportReadyMs", firstViewportReadyMs},
                                   {"loadingHeartbeatMaxMs", loadMax}})
                       .toJson(QJsonDocument::Compact);
            heartbeat.stop();
        } else {
            auto *uiStructure = uiRegistry->findChild<EchoUiStructure *>();
            const auto initialDiscoveryPasses = uiStructure ? uiStructure->discoveryPassCount() : 0;
            gaps.clear();
            previous = 0;
            QList<double> frames;
            qint64 previousFrame = 0;
            QObject receiver;
            connect(window, &QQuickWindow::frameSwapped, &receiver, [&] {
                const auto now = clock.nsecsElapsed();
                if (previousFrame)
                    frames.append(double(now - previousFrame) / 1e6);
                previousFrame = now;
            });
            const bool dragScrollbar = qEnvironmentVariable("ECHO_SCROLL_INPUT") == "drag";
            const bool trackpad = qEnvironmentVariable("ECHO_SCROLL_INPUT") == "trackpad";
            QList<double> inputDurations;
            QPropertyAnimation scroll(view, "contentY");
            scroll.setDuration(4000);
            scroll.setStartValue(0.);
            scroll.setEndValue(12000.);
            scroll.setEasingCurve(QEasingCurve::Linear);
            QEventLoop scrolling;
            connect(&scroll, &QAbstractAnimation::finished, &scrolling, &QEventLoop::quit);
            QTimer drag;
            drag.setTimerType(Qt::PreciseTimer);
            drag.setInterval(16);
            if (trackpad) {
                drag.setInterval(8);
                const auto began = clock.nsecsElapsed();
                auto sent = std::make_shared<int>(0);
                auto timestamp = std::make_shared<ulong>(1000);
                const auto send = [&, timestamp](int pixels, Qt::ScrollPhase phase) {
                    const QPointF position = view->mapToScene(QPointF(200, 300));
                    QWheelEvent event(position, window->mapToGlobal(position.toPoint()),
                                      QPoint(0, -pixels), QPoint(0, -pixels * 2), Qt::NoButton,
                                      Qt::NoModifier, phase, false,
                                      Qt::MouseEventSynthesizedBySystem);
                    event.setTimestamp(*timestamp += 8);
                    const auto before = clock.nsecsElapsed();
                    QCoreApplication::sendEvent(window, &event);
                    inputDurations.append(double(clock.nsecsElapsed() - before) / 1e6);
                };
                send(0, Qt::ScrollBegin);
                connect(&drag, &QTimer::timeout, &scrolling, [&, began, sent, send] {
                    const auto progress = qMin(1., double(clock.nsecsElapsed() - began) / 4e9);
                    const int desired = qRound(12000 * progress);
                    send(desired - *sent, Qt::ScrollUpdate);
                    *sent = desired;
                    if (progress >= 1) {
                        send(0, Qt::ScrollEnd);
                        drag.stop();
                        scrolling.quit();
                    }
                });
                drag.start();
            } else if (dragScrollbar) {
                auto *bar =
                    qobject_cast<QQuickItem *>(root->property("scrollbar").value<QObject *>());
                QVERIFY(bar);
                auto *thumb =
                    qobject_cast<QQuickItem *>(bar->property("contentItem").value<QObject *>());
                QVERIFY(thumb && thumb->height() > 0);
                const auto start =
                    thumb->mapToScene(QPointF(thumb->width() / 2, thumb->height() / 2)).toPoint();
                const auto travel =
                    (bar->property("availableHeight").toReal() - thumb->height()) * .6;
                QVERIFY(travel > 0);
                QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
                QVERIFY(bar->property("pressed").toBool());
                const auto began = clock.nsecsElapsed();
                connect(&drag, &QTimer::timeout, &scrolling, [&, start, travel, began] {
                    const auto progress = qMin(1., double(clock.nsecsElapsed() - began) / 4e9);
                    const auto before = clock.nsecsElapsed();
                    const auto position = start + QPoint(0, qRound(travel * progress));
                    QTest::mouseMove(window, position, 0);
                    inputDurations.append(double(clock.nsecsElapsed() - before) / 1e6);
                    if (progress >= 1) {
                        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, position);
                        drag.stop();
                        scrolling.quit();
                    }
                });
                drag.start();
            } else {
                scroll.start();
            }
            scrolling.exec();
            if (dragScrollbar) {
                QVERIFY(!inputDurations.isEmpty());
            }
            heartbeat.stop();
            QVERIFY(!frames.isEmpty());
            std::sort(frames.begin(), frames.end());
            std::sort(inputDurations.begin(), inputDurations.end());
            qInfo().noquote()
                << "catalog-responsiveness"
                << QJsonDocument(
                       QJsonObject{
                           {"platform", QGuiApplication::platformName()},
                           {"source", residentControl ? "resident-control" : "disk"},
                           {"delegate", minimalDelegate ? "minimal-control" : "production"},
                           {"uiObserver", observeUi},
                           {"uiAdditions", uiAdditions},
                           {"automaticAdditions", automaticAdditions},
                           {"namedTargets", namedTargets},
                           {"extraObservers", extraObservers},
                           {"uiDiscoveryPasses",
                            qint64(uiStructure
                                       ? uiStructure->discoveryPassCount() - initialDiscoveryPasses
                                       : 0)},
                           {"rows", catalog.count()},
                           {"input", trackpad        ? "trackpad-pixel-phase"
                                     : dragScrollbar ? "scrollbar-drag"
                                                     : "contentY-animation"},
                           {"finalContentY", view->property("contentY").toReal()},
                           {"inputEventCount", inputDurations.size()},
                           {"inputEventMaxMs",
                            inputDurations.isEmpty() ? 0 : inputDurations.last()},
                           {"countingDelegates", bool(instances)},
                           {"initialDelegateInstances", initialInstances},
                           {"peakDelegateInstancesIncludingPool",
                            instances ? instances->peakLive() : 0},
                           {"totalDelegateInstancesCreated", instances ? instances->created() : 0},
                           {"loadingRowInstancesCreated",
                            loadingInstances ? loadingInstances->created() : 0},
                           {"peakLoadingRowInstances",
                            loadingInstances ? loadingInstances->peakLive() : 0},
                           {"loadMs", double(ingestNs) / 1e6},
                           {"firstViewportReadyMs", firstViewportReadyMs},
                           {"loadingHeartbeatMaxMs", loadMax},
                           {"scrollHeartbeatMaxMs", *std::max_element(gaps.cbegin(), gaps.cend())},
                           {"scrollFrameCount", frames.size()},
                           {"scrollFrameP95Ms", frames[frames.size() * 95 / 100]},
                           {"scrollFrameMaxMs", frames.last()}})
                       .toJson(QJsonDocument::Compact);
            if (dragScrollbar)
                QVERIFY(view->property("contentY").toReal() > 150000);
            if (trackpad)
                QVERIFY(view->property("contentY").toReal() > 10000);
        }
        if (observeUi) {
            for (auto part : observedUi)
                if (part)
                    part->releaseState();
            observedUi.clear();
            extraConsumers.reset();
            uiRegistry->releaseStructure(&uiObserver);
            if (namedTargets) {
                uiRegistry->releaseStructure(&toolbar);
                uiRegistry->releaseStructure(&playbackAction);
            }
            disconnect(uiRegistry, nullptr, &uiObserver, nullptr);
        }
        catalog.setPresentationWindow(window, -1, -1);
        engine.setIncubationController(nullptr);
        root.reset();
        if (instances) {
            QVERIFY(instances->peakLive() < 70);
            QTRY_COMPARE(instances->live(), 0);
            QVERIFY(loadingInstances->created() <= instances->created());
            QTRY_COMPARE(loadingInstances->live(), 0);
        }
        QCOMPARE(warnings.count(), 0);
        database.shutdown();
    }
    void elidedSongTitleShowsFullToolTip_data()
    {
        compactSearchPresentation_data();
    }
    void elidedSongTitleShowsFullToolTip()
    {
        QFETCH(bool, dark);
        QFETCH(double, scale);
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
import EchoMusic.Theme
Window {
    id: host
    property real zoom: 1
    width: 960; height: 220; visible: true; color: Theme.main
    SongRow {
        objectName: "tooltipSongRow"
        x: 20; y: 60; width: (host.width - 40) / host.zoom
        scale: host.zoom; transformOrigin: Item.TopLeft
        geometry: SongListGeometry { rowCount: 1 }
        index: 0
        title: "Boom Clap (From the Motion Picture Das Schicksal ist ein mieser Verraeter) - Live & Encore"
        artistText: "Charli xcx"; artistLinks: []
        albumText: "The Fault in Our Stars"; albumId: ""
        coverUrl: ""; durationText: "2:49"; extraText: ""; resourceId: "tooltip-song"
        playbackAvailable: true; actionsAvailable: true
    }
})",
                          QUrl("qrc:/elided-song-title-tooltip.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties({{"zoom", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *row = find(window->contentItem(), "tooltipSongRow");
        QVERIFY(row);
        auto *title = find(row, "songTitleRow");
        auto *label = find(row, "songTitleText");
        auto *tip = row->findChild<QObject *>("songTitleToolTip");
        QVERIFY(title && label && tip);
        const auto fullTitle = row->property("title").toString();
        Test::moveNativePointer(window, {2, 2});
        Test::FrameSpy frames(window);
        window->update();
        QTRY_VERIFY(!frames.isEmpty());
        QTRY_VERIFY(title->property("truncated").toBool());
        QCOMPARE(tip->property("popup").value<QObject *>(), nullptr);
        const auto hoverState = [&] {
            return QString("title at %1,%2 size %3x%4; pointer in title %5,%6; requested %7 "
                           "eligible %8")
                .arg(label->mapToScene({0, 0}).x())
                .arg(label->mapToScene({0, 0}).y())
                .arg(label->width())
                .arg(label->height())
                .arg(label->mapFromGlobal(QCursor::pos()).x())
                .arg(label->mapFromGlobal(QCursor::pos()).y())
                .arg(tip->property("requestedVisible").toBool())
                .arg(tip->property("eligible").toBool());
        };
        const auto hoverTitle = [&] {
            // Elision and the title slot can settle on different polish frames.
            QVERIFY(Test::settleNativeItem(label));
            Test::moveNativePointer(
                window, label->mapToScene({label->width() / 2, label->height() / 2}).toPoint());
        };
        hoverTitle();
        QObject *popup = nullptr;
        QTRY_VERIFY2((popup = tip->property("popup").value<QObject *>()), qPrintable(hoverState()));
        QTRY_VERIFY(tip->property("visible").toBool());
        QCOMPARE(popup->property("text").toString(), fullTitle);
        const auto captures = qEnvironmentVariable("ECHO_SONG_TITLE_TOOLTIP_CAPTURES");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            Test::FrameSpy shown(window);
            window->update();
            QTRY_VERIFY(!shown.isEmpty());
            QVERIFY(window->grabWindow().save(
                captures + QString("/song-title-tip-%1-%2.png").arg(dark).arg(scale)));
        }
        QPointer<QObject> retired = popup;
        row->setProperty("title", QStringLiteral("短歌名"));
        QTRY_VERIFY(!title->property("truncated").toBool());
        QTRY_VERIFY(retired.isNull());
        hoverTitle();
        QTest::qWait(tip->property("delay").toInt() + 100);
        QCOMPARE(tip->property("requestedVisible").toBool(), false);
        QCOMPARE(tip->property("popup").value<QObject *>(), nullptr);
        Test::moveNativePointer(window, {2, 2});
        row->setProperty("title", fullTitle);
        QTRY_VERIFY(title->property("truncated").toBool());
        Test::FrameSpy restored(window);
        window->update();
        QTRY_VERIFY(!restored.isEmpty());
        hoverTitle();
        QTRY_VERIFY2((popup = tip->property("popup").value<QObject *>()), qPrintable(hoverState()));
        QTRY_VERIFY(tip->property("visible").toBool());
        retired = popup;
        row->setProperty("resourceActive", false);
        QTRY_VERIFY(retired.isNull());
        QCOMPARE(warnings.size(), 0);
    }
    void sharedRowKeepsTitlesAndContextCompact_data()
    {
        compactSearchPresentation_data();
    }
    void sharedRowKeepsTitlesAndContextCompact()
    {
        QFETCH(bool, dark);
        QFETCH(double, scale);
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        const QVariantList rows{
            QVariantMap{{"title", "The Sound of Silence"},
                        {"artist", "Simon & Garfunkel"},
                        {"aux", "译名 : 寂静之声"},
                        {"quality", "Hi-Res"},
                        {"vip", true},
                        {"original", true}},
            QVariantMap{{"title", "The Sounds of Silence"},
                        {"artist", "Simon & Garfunkel"},
                        {"aux", "译名 : 寂静之声"},
                        {"quality", "Hi-Res"},
                        {"original", true}},
            QVariantMap{{"title", "寂静之声"},
                        {"artist", "jaycd"},
                        {"suffix", "(钢琴纯音乐)"},
                        {"quality", "Hi-Res"}},
            QVariantMap{{"title", "寂静之声"},
                        {"artist", "光启"},
                        {"suffix", "(空灵版)"},
                        {"quality", "Hi-Res"},
                        {"vip", true}},
            QVariantMap{{"title", "The Sounds Of Silence"},
                        {"artist", "Bandari"},
                        {"suffix", "(寂静之声)"},
                        {"quality", "SQ"},
                        {"vip", true}},
            QVariantMap{{"title", "寂静之声"}, {"artist", "花应繁"}, {"suffix", "(口琴版)"}},
            QVariantMap{{"title", "The Sound of Silence"},
                        {"artist", "自由印第安"},
                        {"suffix", "(寂静之声)"}}};
        QQmlComponent component(&engine);
        component.setData(R"QML(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Music
Window {
 id: window
 required property var rows
 property real uiScale: 1
 visible: true; width: 1200; height: 600; color: Theme.main
 Column {
  y: 20; width: window.width / window.uiScale
  scale: window.uiScale; transformOrigin: Item.TopLeft
  Repeater {
   model: window.rows
   delegate: SongRow {
    required property var modelData
    objectName: "fitRow-" + index
    width: parent.width
    geometry: SongListGeometry { rowCount: 7 }
    title: modelData.title; artistText: modelData.artist
    artistLinks: [{name: modelData.artist, id:"33351"}]
    albumText: "专辑"; albumId:"1"; durationText:"3:05"; extraText:""; coverUrl:""
    resourceId: String(index + 1)
    qualityLabel: modelData.quality || ""
    privilegeTags: modelData.vip ? [{label:"VIP",color:"#F59E0B"}] : []
    original: modelData.original || false; showOriginal: true
    searchPresentation: ({title:{text:modelData.title,highlights:[]},suffix:{text:modelData.suffix||"",highlights:[]},auxiliary:{text:modelData.aux||"",highlights:[]}})
   }
  }
 }
})QML",
                          QUrl("qrc:/shared-row-compact-regression.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"rows", rows}, {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        Test::FrameSpy ready(window);
        window->update();
        QTRY_VERIFY(ready.size() > 0);
        for (int i = 0; i < rows.size(); ++i) {
            auto *row = find(window->contentItem(), "fitRow-" + QString::number(i));
            QVERIFY(row);
            auto *title = find(row, "songTitleRow");
            QVERIFY(title);
            QVERIFY2(!title->property("truncated").toBool(),
                     qPrintable(rows[i].toMap().value("title").toString()));
            auto *titleText = find(row, "songTitleText");
            QVERIFY(titleText);
            QCOMPARE(titleText->property("text").toString(),
                     rows[i].toMap().value("title").toString());
            if (i < 2) {
                auto *artists = find(row, "songArtistRow");
                auto *context = find(row, "songSearchContext");
                QVERIFY(artists && context);
                const auto artistRight =
                    artists->mapRectToItem(row, artists->boundingRect()).right();
                const auto contextLeft =
                    context->mapRectToItem(row, context->boundingRect()).left();
                QVERIFY2(qAbs(contextLeft - artistRight - 8.) < 0.1,
                         qPrintable(QString("metadata gap=%1").arg(contextLeft - artistRight)));
            }
        }
        const auto report = qEnvironmentVariable("ECHO_UI_REPORT_DIR");
        if (!report.isEmpty()) {
            QDir().mkpath(report);
            QVERIFY(window->grabWindow().save(
                report + QString("/seven-rows-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
        }
        auto *first = find(window->contentItem(), "fitRow-0");
        auto *album = find(first, "songAlbumLink");
        auto *duration = find(first, "songDurationText");
        auto *favorite = find(first, "songFavoriteAction");
        auto *title = find(first, "songTitleText");
        QVERIFY(album && duration && favorite && title);
        for (int width : {420, 272, 640}) {
            window->resize(qRound(width * scale), window->height());
            QTRY_COMPARE(album->isVisible(), width >= 540);
            QTRY_COMPARE(duration->isVisible(), width >= 360);
            QVERIFY(favorite->isVisible());
            QTRY_VERIFY(title->width() >= 60);
            QTRY_VERIFY(favorite->mapToItem(first, QPointF(favorite->width(), 0)).x() <=
                        first->width() + 1);
            const auto frame = window->grabWindow();
            QVERIFY(!frame.isNull());
            if (!report.isEmpty())
                QVERIFY(frame.save(report + QString("/rows-%1-%2-%3.png")
                                                .arg(width)
                                                .arg(dark ? "dark" : "light")
                                                .arg(scale)));
        }
        QCOMPARE(warnings.size(), 0);
    }

    void compactSearchPresentation_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("scale");
        QTest::newRow("light-100") << false << 1.;
        QTest::newRow("light-125") << false << 1.25;
        QTest::newRow("dark-100") << true << 1.;
        QTest::newRow("dark-125") << true << 1.25;
    }
    void compactSearchPresentation()
    {
        QFETCH(bool, dark);
        QFETCH(double, scale);
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"QML(
import QtQuick
import EchoMusic.Theme
import EchoMusic.Music
Window {
 id: window
 property real uiScale: 1
 visible: true; width: 820; height: 240
 color: Theme.main
 Item {
  width: window.width / window.uiScale; height: window.height / window.uiScale
  scale: window.uiScale; transformOrigin: Item.TopLeft
  SongRow {
   objectName: "compactRow"; width: parent.width; y: 40
   geometry: SongListGeometry { rowCount: 1 }
   index: 0; title: "サイレント・ヴォイス"; artistText: "Benjamin、澤野弘之、mpi"
   albumText: "GUNDAM SINGLES HISTORY"; coverUrl: ""; durationText: "4:28"; extraText: ""
   resourceId: "32635132"; albumId: "100"
   artistLinks: [{name:"Benjamin",id:"177130"},{name:"澤野弘之",id:"819321"},{name:"mpi",id:"170949"}]
   searchPresentation: ({title:{text:"サイレント・ヴォイス", highlights:[]}, suffix:{text:"(寂静之声)",highlights:[]}, auxiliary:{text:"《机动战士高达ZZ》动画第26-47集OP",highlights:[{start:1,length:8}]}})
  }
 }
})QML",
                          QUrl("qrc:/compact-search-row.qml"));
        QScopedPointer<QObject> root(component.createWithInitialProperties({{"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *row = find(window->contentItem(), "compactRow");
        QVERIFY(row);
        QTRY_COMPARE(row->height(), 60.);
        auto *context = find(row, "songSearchContextText");
        auto *artists = find(row, "songArtistRow");
        auto *suffix = find(row, "songSearchSuffix");
        QVERIFY(context && artists && suffix);
        auto *episode = find(context, "songSearchContextDetail");
        QVERIFY(episode);
        QCOMPARE(episode->property("text").toString(), QString("动画第26-47集OP"));
        QTRY_VERIFY(context->width() > 0);
        QCOMPARE(context->property("text").toString(),
                 QString("《机动战士高达ZZ》动画第26-47集OP"));
        Test::FrameSpy laidOut(window);
        window->update();
        QTRY_VERIFY(laidOut.size() > 0);
        QTRY_VERIFY2(
            artists->width() <= context->parentItem()->parentItem()->width() * 0.4 + 0.5,
            qPrintable(QString("artists=%1 frame=%2 preferred=%3")
                           .arg(artists->width())
                           .arg(context->parentItem()->parentItem()->width())
                           .arg(QQmlProperty::read(artists, "Layout.preferredWidth").toDouble())));
        QVERIFY(artists->mapRectToScene(artists->boundingRect()).right() <
                context->mapRectToScene(context->boundingRect()).left());
        auto *label = qvariant_cast<QQuickItem *>(context->property("textItem"));
        QVERIFY(label);
        const bool visibleWorkMatch = label->property("text").toString().contains("<font color=");
        if (scale == 1.)
            QVERIFY(visibleWorkMatch);
        Test::moveNativePointer(window, QPoint(window->width() - 4, window->height() - 4));
        QTest::qWait(60);
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        if (visibleWorkMatch)
            QVERIFY(containsGlyphColor(frame, context, theme.accentText()));
        const auto report = qEnvironmentVariable("ECHO_UI_REPORT_DIR");
        if (!report.isEmpty()) {
            QDir().mkpath(report);
            QVERIFY(frame.save(
                report + QString("/compact-%1-%2.png").arg(dark ? "dark" : "light").arg(scale)));
        }
        // This server pattern also highlights an isolated detail character.
        // Keep that range when the work name is completely elided.
        auto presentation = row->property("searchPresentation").toMap();
        presentation["auxiliary"] =
            QVariantMap{{"text", "《机动战士Z高达》动画第1-23集OP"},
                        {"highlights", QVariantList{QVariantMap{{"start", 1}, {"length", 4}},
                                                    QVariantMap{{"start", 6}, {"length", 2}},
                                                    QVariantMap{{"start", 9}, {"length", 1}}}}};
        row->setProperty("searchPresentation", presentation);
        QTRY_COMPARE(episode->property("text").toString(), QString("动画第1-23集OP"));
        auto *detailLabel = qvariant_cast<QQuickItem *>(episode->property("textItem"));
        QVERIFY(detailLabel);
        QTRY_VERIFY(detailLabel->property("text").toString().contains("<font color="));
        QCOMPARE(warnings.size(), 0);
    }

    void songRowActivationHonorsAvailability()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
Window {
 visible: true; width: 1000; height: 160
 SongRow {
  objectName: "activationRow"; width: parent.width; y: 40
  geometry: SongListGeometry { rowCount: 1 }
  index: 0; title: "歌曲 Song"; artistText: "歌手 Artist"
  albumText: ""; coverUrl: ""; durationText: "3:00"; extraText: ""
  resourceId: "123"; artistLinks: []; albumId: ""
  playbackAvailable: true
 }
})",
                          QUrl("qrc:/song-row-activation.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *row = find(window->contentItem(), "activationRow");
        QVERIFY(row);
        QSignalSpy activated(row, SIGNAL(activateRequested(QString)));
        QSignalSpy toggled(row, SIGNAL(playRequested(QString)));
        QVERIFY(activated.isValid() && toggled.isValid());
        const auto point = row->mapToScene({120, row->height() / 2}).toPoint();
        const auto doubleClick = [&] {
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, point);
        };
        doubleClick();
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.takeFirst().first().toString(), QString("123"));
        QCOMPARE(toggled.size(), 0);
        row->setProperty("playbackAvailable", false);
        doubleClick();
        QCOMPARE(activated.size(), 0);
        row->setProperty("playbackAvailable", true);
        row->setProperty("resourceActive", false);
        doubleClick();
        QCOMPARE(activated.size(), 0);
        row->setProperty("resourceActive", true);
        row->setProperty("active", true);
        row->setProperty("playbackLoading", true);
        doubleClick();
        QCOMPARE(activated.size(), 0);
        // Loading another song must not block choosing this row.
        row->setProperty("active", false);
        doubleClick();
        QCOMPARE(activated.size(), 1);
    }
    void songRowButtonsAnimateWithoutRerasterizing()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
import EchoMusic.Theme
Window {
 id: host
 width: 1080; height: 220; visible: true; color: Theme.main
 property real zoom: 1
 property int playRequests: 0
 SongRow {
  objectName: "hoverSongRow"
  x: 16.3; y: 50.6; width: (host.width - 32) / host.zoom
  scale: host.zoom; transformOrigin: Item.TopLeft
  geometry: SongListGeometry { rowCount: 1 }
  index: 0; title: "歌曲 Song"; artistText: "歌手 Artist"
  albumText: "专辑 Album"; coverUrl: ""; durationText: "4:25"
  extraText: ""; resourceId: "123"; artistLinks: []; albumId: ""
  playbackAvailable: true; actionsAvailable: true
  onPlayRequested: host.playRequests++
 }
})",
                          QUrl("qrc:/song-row-hover.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && Test::prepareNativeInput(window));
        auto *row = find(window->contentItem(), "hoverSongRow");
        QVERIFY(row);
        const auto capture = qEnvironmentVariable("ECHO_SONG_ROW_HOVER_CAPTURES");
        if (!capture.isEmpty())
            QVERIFY(QDir().mkpath(capture));
        const auto center = [](QQuickItem *item) {
            return item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
        };
        for (auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            QTRY_VERIFY(!theme.colorTransitionActive());
            for (qreal zoom : {1., 1.25}) {
                root->setProperty("zoom", zoom);
                const auto neutral = row->mapToScene({200, 30}).toPoint();
                QColor idlePlayColor;
                for (const auto &name :
                     {"songIndexPlay", "songMvAction", "songDetailsAction", "songFavoriteAction"}) {
                    Test::moveNativePointer(window, neutral);
                    QTRY_VERIFY(row->property("hovered").toBool());
                    auto *button = find(row, name);
                    QVERIFY(button);
                    if (QByteArray(name) == "songIndexPlay")
                        QVERIFY(!button->findChild<QObject *>("iconButtonToolTip"));
                    if (QByteArray(name) == "songMvAction") {
                        QTRY_VERIFY(button->findChild<QObject *>("iconButtonToolTip"));
                        QCOMPARE(button->findChild<QObject *>("iconButtonToolTip")
                                     ->property("text")
                                     .toString(),
                                 QString("播放 MV"));
                    }
                    if (QByteArray(name) == "songFavoriteAction") {
                        QTRY_VERIFY(button->findChild<QObject *>("iconButtonToolTip"));
                        auto *hint = button->findChild<QObject *>("iconButtonToolTip");
                        QCOMPARE(hint->property("text").toString(), QString("收藏"));
                        row->setProperty("favorite", true);
                        QCOMPARE(hint->property("text").toString(), QString("取消收藏"));
                        row->setProperty("favorite", false);
                        QCOMPARE(hint->property("text").toString(), QString("收藏"));
                    }
                    QTRY_COMPARE(button->property("visualScale").toReal(), 1.);
                    if (QByteArray(name) == "songIndexPlay")
                        idlePlayColor = button->property("foreground").value<QColor>();
                    QPointer<QQuickItem> image;
                    QTRY_VERIFY((image = find(button, "iconImage")) &&
                                image->property("status").toInt() == 1);
                    const QPointer<QQuickItem> surface = find(button, "iconAlignedSurface");
                    QVERIFY(surface);
                    const auto raster = image->property("sourceSize");
                    const auto position = surface->position();
                    const auto size = surface->size();
                    const auto hit = button->mapRectToScene(button->boundingRect());
                    QSignalSpy rasters(image, SIGNAL(sourceSizeChanged()));
                    QSignalSpy scales(button, SIGNAL(visualScaleChanged()));
                    QElapsedTimer elapsed;
                    Test::moveNativePointer(window, center(button));
                    QTRY_VERIFY(button->property("hovered").toBool());
                    elapsed.start();
                    while (elapsed.elapsed() < 220) {
                        Test::moveNativePointer(window, center(button));
                        QVERIFY(surface && image);
                        const auto value = button->property("visualScale").toReal();
                        QVERIFY(value >= 1. && value <= 1.1);
                        QCOMPARE(button->scale(), 1.);
                        QCOMPARE(button->mapRectToScene(button->boundingRect()), hit);
                        QCOMPARE(surface->position(), position);
                        QCOMPARE(surface->size(), size);
                        QCOMPARE(image->property("sourceSize"), raster);
                        QVERIFY(!window->grabWindow().isNull());
                        QTest::qWait(8);
                    }
                    Test::moveNativePointer(window, center(button));
                    QTRY_COMPARE(button->property("visualScale").toReal(), 1.1);
                    QVERIFY(scales.size() >= 3);
                    QCOMPARE(rasters.size(), 0);
                    const auto foreground = button->property("foreground").value<QColor>();
                    QCOMPARE(foreground, QByteArray(name) == "songFavoriteAction"
                                             ? QColor("#dc2626")
                                             : theme.property("accentText").value<QColor>());
                    QVERIFY(!button->property("hoverBackground").toBool());
                    if (!capture.isEmpty())
                        QVERIFY(window->grabWindow().save(
                            capture + QString("/%1-%2-%3.png").arg(int(mode)).arg(zoom).arg(name)));
                    Test::moveNativePointer(window, neutral);
                    QTest::qWait(32);
                    const qreal reversing = button->property("visualScale").toReal();
                    Test::moveNativePointer(window, center(button));
                    QVERIFY(qAbs(button->property("visualScale").toReal() - reversing) < .025);
                    QTRY_COMPARE(button->property("visualScale").toReal(), 1.1);
                }
                auto *play = find(row, "songIndexPlay");
                QVERIFY(play);
                Test::moveNativePointer(window, center(play));
                QTRY_COMPARE(play->property("visualScale").toReal(), 1.1);
                row->setProperty("playbackAvailable", false);
                QTRY_COMPARE(play->property("visualScale").toReal(), 1.);
                QCOMPARE(play->property("foreground").value<QColor>(), idlePlayColor);
                row->setProperty("playbackAvailable", true);
                QPointer<QObject> retired = find(play, "iconImage");
                row->setProperty("resourceActive", false);
                QTRY_COMPARE(play->property("visualScale").toReal(), 1.);
                QTRY_VERIFY(retired.isNull());
                row->setProperty("resourceActive", true);
                theme.setMotionEnabled(false);
                Test::moveNativePointer(window, neutral);
                QTRY_COMPARE(play->property("visualScale").toReal(), 1.);
                Test::moveNativePointer(window, center(play));
                QCOMPARE(play->property("visualScale").toReal(), 1.1);
                theme.setMotionEnabled(true);
                Test::moveNativePointer(window, {2, 2});
                row->setProperty("active", true);
                row->setProperty("playing", true);
                QTRY_COMPARE(play->property("glyph").toString(), QString("pause"));
                QCOMPARE(play->property("foreground").value<QColor>(),
                         theme.property("accentText").value<QColor>());
                row->setProperty("active", false);
                row->setProperty("playing", false);
            }
        }
        QCOMPARE(root->property("playRequests").toInt(), 0);
        QCOMPARE(warnings.size(), 0);
    }
    void batchDrawerSelectionLayoutAndLifetime()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings, nullptr, directory.filePath("playback.sqlite"));
        SongCatalogModel catalog;
        QJsonArray songs;
        for (int i = 0; i < 200; ++i)
            songs.append(
                QJsonObject{{"id", QString::number(i + 1)},
                            {"title", QString("歌曲 Song %1 长标题布局测试").arg(i + 1)},
                            {"artists", QJsonArray{QJsonObject{{"name", "歌手 Artist"}}}}});
        catalog.replaceSongs(songs);
        SongCatalogActions actions(catalog, playback);
        ThemeStore theme(settings);
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Music
            import EchoMusic.Controls
            import EchoMusic.Theme
            Window {
                id: window
                required property SongCatalogModel catalog
                required property SongCatalogActions actions
                property real uiScale: 1
                property alias drawer: owner.item
                function openBatch(): void { owner.open(); }
                width: 1100; height: 800; visible: true; color: Theme.main
                EchoBackdropRoot { anchors.fill: parent }
                Item {
                    id: host
                    anchors.fill: parent
                    EchoPopupLoader {
                        id: owner
                        hostItem: host
                        sourceComponent: SongCatalogBatchDrawer {
                            collection: window.catalog
                            actions: window.actions
                            uiScale: window.uiScale
                            enableRemove: true
                        }
                    }
                }
            }
        )",
                          QUrl());
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"catalog", QVariant::fromValue(&catalog)},
                                                   {"actions", QVariant::fromValue(&actions)}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        const auto captures = qEnvironmentVariable("ECHO_PANEL_CAPTURES");
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            theme.setMode(mode);
            for (const qreal scale : {1., 1.25}) {
                root->setProperty("uiScale", scale);
                for (const int width : {1100, 390}) {
                    window->resize(width, 800);
                    QVERIFY(Test::prepareNativeInput(window));
                    QTest::qWait(80);
                    QVERIFY(!root->property("drawer").value<QObject *>());
                    QVERIFY(QMetaObject::invokeMethod(root.data(), "openBatch"));
                    QPointer<QObject> drawer = root->property("drawer").value<QObject *>();
                    QVERIFY(drawer);
                    QTRY_VERIFY(drawer->property("opened").toBool());
                    QTRY_VERIFY(drawer->property("contentReady").toBool());
                    auto *surface = drawer->property("background").value<QQuickItem *>();
                    QVERIFY(surface);
                    QCOMPARE(QQmlProperty(surface, "border.width").read().toReal(), 0.);
                    QPointer<QQuickItem> roundedMask;
                    if (surface->property("shaderEffectsSupported").toBool()) {
                        QTRY_VERIFY((
                            roundedMask = findVisualResource(
                                drawer->property("contentItem").value<QQuickItem *>()->parentItem(),
                                "popupContentRoundedMask")));
                    } else {
                        QVERIFY(!findVisualResource(
                            drawer->property("contentItem").value<QQuickItem *>()->parentItem(),
                            "popupContentRoundedMask"));
                    }
                    auto *list = find(window->contentItem(), "discoveryBatchSongs");
                    auto *selection = find(window->contentItem(), "batchSelectAll");
                    auto *footer = find(window->contentItem(), "batchFooter");
                    QVERIFY(list && selection && footer);
                    QTRY_VERIFY(find(window->contentItem(), "batchSongRow"));
                    QCOMPARE(catalog.selectedCount(), 0);
                    const auto point = selection->mapToScene({9, 9}).toPoint();
                    qInfo() << "Batch viewport/scale/point:" << window->size() << scale << point
                            << drawer->property("x") << drawer->property("width")
                            << drawer->property("parent").value<QQuickItem *>()->size();
                    QVERIFY(window->contentItem()->boundingRect().contains(point));
                    Test::moveNativePointer(window, point);
                    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
                    QTRY_COMPARE(catalog.selectedCount(), 200);
                    auto *row = find(window->contentItem(), "batchSongRow");
                    auto *check = find(row, "batchSongCheck");
                    QVERIFY(check);
                    const auto firstCheck = check->mapToScene({9, 9}).toPoint();
                    Test::moveNativePointer(window, firstCheck);
                    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, firstCheck);
                    QTRY_COMPARE(catalog.selectedCount(), 199);
                    QCOMPARE(selection->property("checkState").toInt(), int(Qt::PartiallyChecked));
                    QVERIFY(qAbs(check->mapToScene({0, 0}).x() -
                                 selection->mapToScene({0, 0}).x()) < .6);
                    const auto footerRect = footer->mapRectToScene(footer->boundingRect());
                    const auto listRect = list->mapRectToScene(list->boundingRect());
                    QVERIFY(listRect.bottom() <= footerRect.top() + .5);
                    const auto footerButtons = footer->findChildren<QQuickItem *>();
                    for (auto *button : footerButtons) {
                        if (!button->isVisible() || !button->property("glyph").isValid())
                            continue;
                        const auto rect = button->mapRectToScene(button->boundingRect());
                        QVERIFY2(footerRect.adjusted(-.5, -.5, .5, .5).contains(rect),
                                 qPrintable(button->property("text").toString()));
                    }
                    int instantiated = 0;
                    for (auto *item : list->findChildren<QQuickItem *>())
                        instantiated += item->objectName() == "batchSongRow";
                    QVERIFY(instantiated < 40);
                    QTest::qWait(80);
                    QVERIFY(drawer && drawer->property("opened").toBool());
                    if (!captures.isEmpty()) {
                        QVERIFY(QDir().mkpath(captures));
                        QVERIFY(window->grabWindow().save(
                            captures +
                            QString("/batch-%1-%2-%3.png").arg(int(mode)).arg(scale).arg(width)));
                    }
                    if (mode == ThemeStore::Light && scale == 1. && width == 1100) {
                        auto *remove = find(window->contentItem(), "batchRemove");
                        QVERIFY(remove);
                        const auto removePoint =
                            remove->mapToScene({remove->width() / 2, remove->height() / 2})
                                .toPoint();
                        Test::moveNativePointer(window, removePoint);
                        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, removePoint);
                        auto *owner = drawer->findChild<QObject *>("batchRemoveConfirmOwner");
                        QVERIFY(owner);
                        QPointer<QObject> confirmation;
                        QTRY_VERIFY((confirmation = owner->property("item").value<QObject *>()));
                        QTRY_VERIFY(confirmation->property("opened").toBool());
                        QVERIFY(QMetaObject::invokeMethod(confirmation, "close"));
                        QTRY_VERIFY(confirmation.isNull());
                        QVERIFY(drawer && drawer->property("opened").toBool());
                    }
                    QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
                    QTRY_VERIFY(drawer.isNull());
                    QVERIFY(roundedMask.isNull());
                }
            }
        }
        root.reset();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
    void currentRowFollowsTheNativePlayer_data()
    {
        QTest::addColumn<bool>("searchMode");
        QTest::addColumn<bool>("lyric");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<qreal>("scale");
        QTest::addColumn<bool>("singleSong");
        for (const int mode : {0, 1, 2})
            for (const bool dark : {false, true})
                for (const qreal scale : {1.0, 1.25})
                    QTest::newRow(qPrintable(QString("%1-%2-%3")
                                                 .arg(mode == 0   ? "catalog"
                                                      : mode == 1 ? "search"
                                                                  : "lyric",
                                                      dark ? "dark" : "light")
                                                 .arg(scale)))
                        << (mode != 0) << (mode == 2) << dark << scale << false;
        for (const int mode : {0, 1, 2})
            QTest::newRow(qPrintable(QString("single-song-%1").arg(mode)))
                << (mode != 0) << (mode == 2) << false << qreal(1) << true;
    }
    void currentRowFollowsTheNativePlayer()
    {
        QFETCH(bool, searchMode);
        QFETCH(bool, lyric);
        QFETCH(bool, dark);
        QFETCH(qreal, scale);
        QFETCH(bool, singleSong);
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        PlaybackService playback(api, settings, nullptr, directory.filePath("playback.sqlite"));
        playback.setVolume(0);
        playback.preferences()->setQueueMode(singleSong ? "single" : "context");
        const auto coverPath = directory.filePath("cover.png");
        QImage coverArt(120, 120, QImage::Format_RGB32);
        coverArt.fill(QColor("#14a6b8"));
        QVERIFY(coverArt.save(coverPath));
        PlaybackTracks tracks;
        QJsonArray songs;
        for (int i = 0; i < 2; ++i) {
            const auto path = directory.filePath(QString("silence-%1.wav").arg(i));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QDataStream out(&file);
            out.setByteOrder(QDataStream::LittleEndian);
            constexpr quint32 bytes = 48000 * 20 * 4;
            out.writeRawData("RIFF", 4);
            out << quint32(bytes + 36);
            out.writeRawData("WAVEfmt ", 8);
            out << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
                << quint16(4) << quint16(16);
            out.writeRawData("data", 4);
            out << bytes;
            const auto silence = QByteArray(bytes, 0);
            QCOMPARE(out.writeRawData(silence.constData(), silence.size()), silence.size());
            file.close();
            PlaybackTrack track;
            track.id = QString::number(i + 1);
            track.localPath = path;
            track.title = i ? QStringLiteral("第二首 Other") : QStringLiteral("当前播放 中文 Song");
            track.cover = QUrl::fromLocalFile(coverPath).toString();
            track.artist = QStringLiteral("歌手 Artist");
            track.album = i ? QString() : QStringLiteral("专辑 Album");
            track.albumId = i ? 0 : 12345;
            track.catalogMetadata.insert(
                "artist_refs", QJsonArray{QJsonObject{{"id", "456"}, {"name", track.artist}},
                                          QJsonObject{{"name", QStringLiteral("无ID Guest")}}});
            track.durationMs = 20000;
            tracks.append(track);
            songs.append(QJsonObject{{"id", track.id},
                                     {"local_path", track.localPath},
                                     {"hash", QString(32, u'a')},
                                     {"title", track.title},
                                     {"cover_url", track.cover},
                                     {"album_title", track.album},
                                     {"album_id", QString::number(track.albumId)},
                                     {"duration_ms", 20000},
                                     {"privilege", 0},
                                     {"artists", track.catalogMetadata.value("artist_refs")}});
        }
        SongCatalogModel catalog;
        catalog.replaceSongs(songs);
        SongCatalogActions actions(catalog, playback);
        actions.setQueueContext("Original queue", "song-row-test");
        SearchModel search(api);
        search.attachPlayback(playback);
        SearchModelTestAccess::populate(search, tracks, lyric);
        connect(&search, &SearchModel::tracksPlayRequested, &playback,
                &PlaybackService::playFromSelection);
        ThemeStore theme(settings);
        theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import EchoMusic.Music
import EchoMusic.Search
import EchoMusic.Theme
Window {
 id: window
 required property SongCatalogModel catalog
 required property SongCatalogActions actions
 required property SearchModel search
 required property bool searchMode
 required property real uiScale
 visible: true; width: 1100; height: 800
 color: Theme.main
 Item {
  width: window.width / window.uiScale; height: window.height / window.uiScale
  scale: window.uiScale; transformOrigin: Item.TopLeft
  SongCatalogView {
   anchors.fill: parent; visible: !window.searchMode; resourceActive: visible
   collection: window.catalog; actions: window.actions
   headerComponent: Component { SongDetailHeader { heading: "播放状态" } }
  }
  SearchPage {
   anchors.fill: parent; visible: window.searchMode; pageActive: visible
   service: window.search; viewportWidth: width
  }
 }
})",
                          QUrl("qrc:/song-playback-state-test.qml"));
        QScopedPointer<QObject> root(
            component.createWithInitialProperties({{"catalog", QVariant::fromValue(&catalog)},
                                                   {"actions", QVariant::fromValue(&actions)},
                                                   {"search", QVariant::fromValue(&search)},
                                                   {"searchMode", searchMode},
                                                   {"uiScale", scale}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        Test::moveNativePointer(window, QPoint(window->width() - 4, window->height() - 4));
        playback.playTracks(tracks, 0, "Original queue", "song-row-test");
        QTRY_VERIFY2_WITH_TIMEOUT(playback.playing() && playback.positionMs() > 500,
                                  qPrintable(QString("playing=%1 loading=%2 error=%3")
                                                 .arg(playback.playing())
                                                 .arg(playback.loading())
                                                 .arg(playback.errorMessage())),
                                  15000);
        auto *row = find(window->contentItem(), "songDelegate", "1");
        QTRY_VERIFY((row = find(window->contentItem(), "songDelegate", "1")));
        const auto clickMetadata = [&](QQuickItem *item) {
            QVERIFY(item);
            const auto point = item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
        };
        QSignalSpy artists(playback.songCommands(), &SongCommands::artistRequested);
        QSignalSpy albums(playback.songCommands(), &SongCommands::albumRequested);
        auto *firstArtist = find(row, "artistLink-0");
        auto *guestArtist = find(row, "artistLink-1");
        QVERIFY(firstArtist && guestArtist);
        QVERIFY(firstArtist->isEnabled());
        QVERIFY(!guestArtist->isEnabled());
        const auto queueSize = playback.queue()->rowCount();
        clickMetadata(firstArtist);
        QCOMPARE(artists.size(), 1);
        QCOMPARE(artists.first().first().toString(), QString("456"));
        firstArtist->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(artists.size(), 2);
        clickMetadata(guestArtist);
        QCOMPARE(artists.size(), 2);
        auto *album = find(row, "songAlbumLink");
        QVERIFY(album);
        QVERIFY(album->isEnabled());
        clickMetadata(album);
        QCOMPARE(albums.size(), 1);
        QCOMPARE(albums.first().first().toString(), QString("12345"));
        QCOMPARE(playback.queue()->rowCount(), queueSize);
        QVERIFY(playback.playing());
        auto *otherRow = find(window->contentItem(), "songDelegate", "2");
        QVERIFY(otherRow);
        auto *missingAlbum = find(otherRow, "songAlbumText");
        QVERIFY(missingAlbum);
        QCOMPARE(missingAlbum->property("text").toString(), QString("-"));
        QVERIFY(!find(otherRow, "songAlbumLink")->isEnabled());
        Test::moveNativePointer(window, QPoint(window->width() - 4, window->height() - 4));
        QTRY_VERIFY(!row->property("hovered").toBool());
        auto *play = find(row, "songIndexPlay");
        QVERIFY(play);
        QTRY_VERIFY(row->property("active").toBool());
        QVERIFY(row->property("highlighted").toBool());
        QVERIFY(!row->property("hovered").toBool());
        Test::moveNativePointer(window, row->mapToScene({row->width() / 2, 30}).toPoint());
        QTRY_VERIFY(row->property("hovered").toBool());
        for (auto *item : row->findChildren<QQuickItem *>())
            QVERIFY2(item->property("glyph").toString() != "dots",
                     "Song rows expose their context actions through right click and keyboard");
        Test::moveNativePointer(window, QPoint(window->width() - 4, window->height() - 4));
        QTRY_VERIFY(!row->property("hovered").toBool());
        // Transparent row actions keep their native button identity and tab
        // target, but not an icon tree. Keyboard focus recreates it immediately.
        auto *mv = find(row, "songMvAction");
        QVERIFY(mv);
        QTRY_VERIFY(!mv->property("visualContentActive").toBool());
        QVERIFY(!find(mv, "iconImage"));
        mv->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(mv->hasActiveFocus());
        QTRY_VERIFY(mv->property("visualContentActive").toBool());
        QTRY_VERIFY(find(mv, "iconImage"));
        QPointer<QObject> retiredIcon = find(mv, "iconImage");
        otherRow->forceActiveFocus(Qt::MouseFocusReason);
        QTRY_VERIFY(!mv->hasActiveFocus());
        QTRY_VERIFY(!mv->property("visualContentActive").toBool());
        QTRY_VERIFY(retiredIcon.isNull());
        auto *inactivePlay = otherRow->findChild<QQuickItem *>("songIndexPlay");
        QVERIFY(inactivePlay);
        QVERIFY(!inactivePlay->property("visualContentActive").toBool());
        QVERIFY(play->isVisible());
        QCOMPARE(play->property("glyph").toString(), QString("pause"));
        QCOMPARE(play->property("text").toString(), QString("暂停"));
        const auto accent = theme.property("accentText").value<QColor>();
        window->update();
        QTest::qWait(100);
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        const auto capture = qEnvironmentVariable("ECHO_SONG_PLAYBACK_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            QVERIFY(
                frame.save(capture + '/' + QString::fromLatin1(QTest::currentDataTag()) + ".png"));
        }
        for (const auto &name :
             {"songTitleText", "songArtistText", "songAlbumText", "songDurationText"}) {
            auto *text = find(row, QString::fromLatin1(name));
            QVERIFY(text);
            QCOMPARE(text->property("color").value<QColor>(), accent);
            if (!containsGlyphColor(frame, text, accent))
                qWarning() << name << text->property("text")
                           << text->mapRectToScene(QRectF(0, 0, text->width(), text->height()))
                           << frame.size() << frame.devicePixelRatio();
            QVERIFY2(containsGlyphColor(frame, text, accent), name);
        }
        const auto source = playback.sourceRevision();
        const auto position = playback.positionMs();
        const auto click = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              play->mapToScene({play->width() / 2, play->height() / 2}).toPoint());
        };
        click();
        QTRY_VERIFY(!playback.playing());
        QCOMPARE(play->property("glyph").toString(), QString("play"));
        QVERIFY(row->property("active").toBool());
        QCOMPARE(playback.sourceRevision(), source);
        QVERIFY(playback.positionMs() >= position - 50);
        click();
        QTRY_VERIFY(playback.playing());
        QCOMPARE(play->property("glyph").toString(), QString("pause"));
        QCOMPARE(playback.sourceRevision(), source);
        QCOMPARE(playback.queue()->rowCount(), 2);
        QCOMPARE(playback.queueTitle(), QString("Original queue"));
        // A real engine track change updates both bound row state and colors.
        playback.next();
        QTRY_COMPARE_WITH_TIMEOUT(playback.trackId(), QString("2"), 10000);
        QTRY_VERIFY(playback.playing());
        QTRY_VERIFY(!row->property("active").toBool());
        auto *next = find(window->contentItem(), "songDelegate", "2");
        QVERIFY(next);
        QTRY_VERIFY(next->property("active").toBool());
        QCOMPARE(find(next, "songIndexPlay")->property("glyph").toString(), QString("pause"));
        const auto doubleClick = [&](QQuickItem *target) {
            auto *title = find(target, "songTitleText");
            if (!title)
                return false;
            const auto point =
                title->mapToScene({title->width() / 2, title->height() / 2}).toPoint();
            Test::moveNativePointer(window, point);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, point);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, point);
            return true;
        };
        if (searchMode) {
            search.results()->setQuery("中文 Song");
            QTRY_COMPARE(search.results()->rowCount(), 1);
        } else {
            catalog.setQuery("中文 Song");
            QTRY_COMPARE(catalog.count(), 1);
        }
        QTRY_VERIFY((row = find(window->contentItem(), "songDelegate", "1")));
        QSignalSpy activated(row, SIGNAL(activateRequested(QString)));
        QSignalSpy toggled(row, SIGNAL(playRequested(QString)));
        QVERIFY(activated.isValid() && toggled.isValid());
        QVERIFY(doubleClick(row));
        QCOMPARE(activated.size(), 1);
        QCOMPARE(toggled.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(playback.trackId(), QString("1"), 10000);
        QTRY_VERIFY(playback.playing() && !playback.loading());
        const auto activatedQueueSize = singleSong && searchMode ? 1 : 2;
        QCOMPARE(playback.queue()->rowCount(), activatedQueueSize);
        QVERIFY(doubleClick(row));
        QTRY_COMPARE(activated.size(), 2);
        QTRY_VERIFY(playback.playing() && !playback.loading());
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        QVERIFY(doubleClick(row));
        QTRY_VERIFY(playback.playing());
        QCOMPARE(playback.queue()->rowCount(), activatedQueueSize);
        // Batch selection remains an explicit command, independent of current-row emphasis.
        QCOMPARE(catalog.selectedCount(), 0);
        root.reset();
        search.shutdown();
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    }
};
int main(int argc, char **argv)
{
    QQuickStyle::setStyle("Basic");
    QGuiApplication app(argc, argv);
    const int profilerPort = qEnvironmentVariableIntValue("ECHO_QML_PROFILE_PORT");
    if (profilerPort > 0 && profilerPort <= 65535) {
        QQmlDebuggingEnabler::enableDebugging(true);
        QQmlDebuggingEnabler::setServices(QQmlDebuggingEnabler::profilerServices());
        if (!QQmlDebuggingEnabler::startTcpDebugServer(
                profilerPort, QQmlDebuggingEnabler::WaitForClient, QStringLiteral("127.0.0.1")))
            return 1;
    }
    configureUiTypography();
    SongPlaybackUiTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "SongPlaybackUiTest.moc"
