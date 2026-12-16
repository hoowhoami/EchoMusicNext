#include "DesktopPagesTest.h"
#include "DesktopPagesTestFixture.h"
#include "AppearanceCatalog.h"
#include "GlassThemeFixture.h"
#include "DiscoveryRouteCoordinator.h"
#include "DiscoveryService.h"
#include <QPainter>
#include <QQuickImageProvider>

namespace
{
// Local artwork and domain projections keep visual checks independent of the
// provider, personal accounts and audio output. These are not API fixtures.
class DesignArtwork final : public QQuickImageProvider
{
public:
    DesignArtwork() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override
    {
        const auto side = qBound(32, qMax(requested.width(), requested.height()), 768);
        *size = QSize(side, side);
        QImage image(*size, QImage::Format_ARGB32_Premultiplied);
        const QList<QColor> colors{QColor("#5b7282"), QColor("#b57f66"), QColor("#9d9981"),
                                   QColor("#54695e"), QColor("#76758d"), QColor("#c3a572")};
        const auto color = colors[id.toInt() % colors.size()];
        QPainter painter(&image);
        QLinearGradient gradient(0, 0, side, side);
        gradient.setColorAt(0, color.lighter(135));
        gradient.setColorAt(1, color.darker(165));
        painter.fillRect(image.rect(), gradient);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 45));
        painter.drawEllipse(QPointF(side * .65, side * .35), side * .42, side * .42);
        painter.setBrush(QColor(0, 0, 0, 50));
        painter.drawEllipse(QPointF(side * .3, side * .92), side * .7, side * .5);
        return image;
    }
};
} // namespace

void DesktopPagesTest::sidebarGroupStatePersistsAndRailDoesNotHideEntries()
{
    QTemporaryDir directory;
    SettingsStore preferences(directory.filePath("sidebar.ini"));
    SidebarLayoutModel layout(preferences, nullptr);
    QAbstractItemModelTester tester(layout.navigationModel(),
                                    QAbstractItemModelTester::FailureReportingMode::QtTest);
    const int expandedCount = layout.navigationModel()->rowCount();
    QVERIFY(expandedCount > 1);
    for (const auto &key : {QString("shortcuts"), QString("library"), QString("playlists-owned"),
                            QString("playlists-collected")}) {
        QVERIFY(!layout.groupCollapsed(key));
        layout.toggleCollapsed(key);
        QVERIFY(layout.groupCollapsed(key));
    }
    QVERIFY(layout.menuVisible());
    QVERIFY(layout.playlistAreaVisible());
    QCOMPARE(layout.navigationModel()->rowCount(), 1);
    const auto home = layout.homeRoute();
    layout.setRailMode(true);
    QCOMPARE(layout.navigationModel()->rowCount(), expandedCount);
    QCOMPARE(layout.homeRoute(), home);
    QVERIFY(layout.groupCollapsed("library"));
    preferences.sync();
    SettingsStore reloaded(directory.filePath("sidebar.ini"));
    SidebarLayoutModel restored(reloaded, nullptr);
    QVERIFY(!restored.railMode());
    for (const auto &key : {QString("shortcuts"), QString("library"), QString("playlists-owned"),
                            QString("playlists-collected")})
        QVERIFY(restored.groupCollapsed(key));
    QCOMPARE(restored.homeRoute(), home);
    restored.toggleCollapsed("library");
    QCOMPARE(restored.navigationModel()->rowCount(), expandedCount);
}

void DesktopPagesTest::sidebarGroupsOwnOrderAndPluginEditors()
{
    Session session;
    auto *layout = session.shell.sidebarLayout();
    layout->setLibraryController(&session.accounts.library);
    auto *view = layout->sidebarModel();
    QAbstractItemModelTester viewTester(view,
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
    QTRY_VERIFY(view->rowCount() > 0);
    const auto rowFor = [&](const QString &key) {
        for (int row = 0; row < view->rowCount(); ++row)
            if (view->data(view->index(row, 0), Qt::UserRole + 1).toMap().value("key").toString() ==
                key)
                return row;
        return -1;
    };
    QTRY_VERIFY(rowFor("favorites") >= 0);
    const auto anchor = layout->sidebarAnchor(rowFor("favorites"));
    layout->moveGroupBefore("library", "shortcuts");
    layout->moveShortcutBefore("explore", "home");
    layout->toggleHidden("history");
    QTRY_COMPARE(layout->sidebarAnchorRow(anchor), rowFor("favorites"));
    QCOMPARE(layout->groups().first().toMap().value("key").toString(), QString("library"));
    QCOMPARE(layout->groupLayoutModel()->rowCount(), 4);
    layout->moveGroupBefore("playlists-owned", "library");
    QCOMPARE(layout->groups().first().toMap().value("key").toString(), QString("playlists-owned"));
    layout->moveGroupBefore("playlists-collected", "playlists-owned");
    QCOMPARE(layout->groups().first().toMap().value("key").toString(),
             QString("playlists-collected"));
    layout->restoreGroups();
    layout->moveGroupBefore("library", "shortcuts");
    layout->toggleGroup("library");
    session.preferences.sync();
    SettingsStore saved(session.directory.filePath("preferences.ini"));
    SidebarLayoutModel restored(saved, nullptr);
    QCOMPARE(restored.groups().first().toMap().value("key").toString(), QString("library"));
    QVERIFY(restored.groups().first().toMap().value("hidden").toBool());
    QCOMPARE(restored.homeRoute(), QString("explore"));
    layout->restoreGroups();
    QCOMPARE(layout->homeRoute(), QString("explore"));
    QCOMPARE(layout->groupItems("library", true)->rowCount(), 1);
    layout->restoreGroup("library");
    QCOMPARE(layout->groupItems("library", true)->rowCount(), 0);

    auto owner = std::make_unique<QObject>();
    bool providerVisible = true;
    int calls = 0;
    SidebarLayoutModel::PluginEntry first;
    first.key = "plugin:sidebar-system:first";
    first.owner = owner.get();
    first.values = {{"title", "First tool"},
                    {"icon", "puzzle"},
                    {"section", "plugin:sidebar-system:tools"},
                    {"sectionTitle", "Tools"},
                    {"collapsible", false}};
    first.visible = [&] { return providerVisible; };
    first.invoke = [&] { ++calls; };
    QVERIFY(layout->registerPluginEntry(first));
    auto second = first;
    second.key = "plugin:sidebar-system:second";
    second.values["title"] = "Second tool";
    QVERIFY(layout->registerPluginEntry(second));
    const QString groupKey("plugin:sidebar-system:tools");
    QPointer<QAbstractItemModel> selected;
    QTRY_VERIFY((selected = layout->groupItems(groupKey)));
    QTRY_COMPARE(selected->rowCount(), 2);
    QPointer<QAbstractItemModel> available = layout->groupItems(groupKey, true);
    QAbstractItemModelTester editorTester(selected,
                                          QAbstractItemModelTester::FailureReportingMode::QtTest);
    layout->moveBefore(second.key, first.key);
    QCOMPARE(
        selected->data(selected->index(0, 0), Qt::UserRole + 1).toMap().value("key").toString(),
        second.key);
    layout->toggleHidden(first.key);
    QCOMPARE(selected->rowCount(), 1);
    QCOMPARE(available->rowCount(), 1);
    layout->toggleHidden(first.key);
    QVERIFY(layout->activate(first.key));
    QCOMPARE(calls, 1);
    providerVisible = false;
    layout->refreshPlugins();
    QTRY_COMPARE(selected->rowCount(), 0);
    QCOMPARE(available->rowCount(), 0);
    providerVisible = true;
    layout->refreshPlugins();
    QTRY_COMPARE(selected->rowCount(), 2);
    layout->moveGroupBefore(groupKey, "shortcuts");
    owner.reset();
    QTRY_VERIFY(!layout->isPlugin(first.key));
    QTRY_VERIFY(selected.isNull());
    QTRY_VERIFY(available.isNull());

    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 1000);
    QTRY_COMPARE(session.accounts.library.playlists()->rowCount(), 1000);
    const auto sourceCount = session.accounts.playlists.rowCount();
    const auto defaults = session.accounts.library.pinnedLayoutEntries();
    QCOMPARE(defaults.size(), 2);
    QSignalSpy orderChanges(session.accounts.library.order(), &PlaylistOrderModel::changed);
    const auto requests = ApiClientTestAccess::pendingCount(session.api);
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(session.accounts.library.playlists()->rowCount(), 999);
    layout->toggleGroup("playlists-owned");
    layout->toggleGroup("playlists-collected");
    QVERIFY(!layout->playlistAreaVisible());
    layout->toggleGroup("playlists-owned");
    layout->toggleGroup("playlists-collected");
    QVERIFY(layout->playlistAreaVisible());
    QCOMPARE(session.accounts.library.playlists()->rowCount(), 999);
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(session.accounts.library.playlists()->rowCount(), 1000);
    QCOMPARE(session.accounts.playlists.rowCount(), sourceCount);
    QCOMPARE(session.accounts.library.pinnedLayoutEntries(), defaults);
    QCOMPARE(orderChanges.size(), 0);
    QCOMPARE(ApiClientTestAccess::pendingCount(session.api), requests);
    UserPlaylistModelTestAccess::collectSecond(session.accounts.playlists);
    QTRY_COMPARE(session.accounts.library.ownedPlaylists()->rowCount(), 999);
    QTRY_COMPARE(session.accounts.library.collectedPlaylists()->rowCount(), 1);
    const auto counts = [&](int tab) {
        int count = 0;
        for (int row = 0; row < view->rowCount(); ++row) {
            const auto data = view->data(view->index(row, 0), Qt::UserRole + 1).toMap();
            count +=
                data.value("rowType") == "playlist" && data.value("playlistTab").toInt() == tab;
        }
        return count;
    };
    QTRY_COMPARE(counts(0), 999);
    QCOMPARE(counts(1), 1);
    session.accounts.library.setTab(1);
    QCOMPARE(session.accounts.library.playlists(), session.accounts.library.collectedPlaylists());
    QCOMPARE(session.accounts.library.ownedPlaylists()->rowCount(), 999);
    layout->toggleCollapsed("playlists-owned");
    QTRY_COMPARE(counts(0), 0);
    QCOMPARE(counts(1), 1);
    QVERIFY(!layout->groupCollapsed("playlists-collected"));
    layout->toggleCollapsed("playlists-collected");
    QTRY_COMPARE(counts(1), 0);
    QCOMPARE(session.accounts.playlists.rowCount(), 1000);
    QCOMPARE(orderChanges.size(), 0);
    QCOMPARE(ApiClientTestAccess::pendingCount(session.api), requests);
}

void DesktopPagesTest::designLayoutAndSurfaces_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("zoom");
    QTest::newRow("light-100") << false << false;
    QTest::newRow("dark-100") << true << false;
    QTest::newRow("light-125") << false << true;
    QTest::newRow("dark-125") << true << true;
}

void DesktopPagesTest::designLayoutAndSurfaces()
{
    QFETCH(bool, dark);
    QFETCH(bool, zoom);
    Session session;
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.shell.acceptUserAgreement();
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    session.theme.setAccent(QColor(dark ? "#d6aa75" : "#48695b"));
    session.theme.setCoverColor(QColor(dark ? "#ba7f56" : "#689fbc"));
    session.theme.setCoverAtmosphere(true);
    session.theme.setAtmosphereStrength(100);
    if (zoom)
        for (int step = 0; step < 5; ++step)
            session.shell.zoomIn();
    PlaybackService playback(session.api, session.preferences);
    DiscoveryService discovery(session.api, playback, session.accounts.account);
    DiscoveryRouteCoordinator discoveryRoutes(discovery, session.router, false);
    session.initialRoute = "home";
    session.engine.addImageProvider("design", new DesignArtwork);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto retire = qScopeGuard([&] {
        session.router.shutdown();
        session.root.reset();
        session.auxiliary.reset();
        session.window = nullptr;
    });
    QJsonArray songs;
    PlaybackTracks tracks;
    const QStringList titles{
        QStringLiteral("风经过的地方"),       QStringLiteral("Blue in Green"),
        QStringLiteral("晚风与星河"),         QStringLiteral("A Quiet Morning"),
        QStringLiteral("漫步 · Walk Slowly"), QStringLiteral("远山来信")};
    for (int index = 0; index < 120; ++index) {
        PlaybackTrack track;
        track.id = QString::number(index + 1);
        track.localPath = QString("/ui-test/design-%1.wav").arg(index);
        track.title = titles[index % titles.size()];
        track.artist = index % 2 ? "Echo Ensemble" : QStringLiteral("回声乐团");
        track.album = QStringLiteral("日常的诗意");
        track.cover = QString("image://design/%1").arg(index % 6);
        track.durationMs = 243000;
        tracks.append(track);
        songs.append(track.toCatalog());
    }
    playback.appendTracks(tracks);
    while (session.commands.toasts()->visible())
        session.commands.toasts()->dismiss(session.commands.toasts()->noticeId());
    PlaybackServiceTestAccess::lyricMetadata(playback, tracks.first());
    for (int index = 0; index < discovery.recommendationCards()->count(); ++index) {
        auto *card = discovery.recommendationCards()->at(index);
        card->collection()->replaceSongs(songs);
        card->setState(2);
    }
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 3);
    UserPlaylistModelTestAccess::collectSecond(session.accounts.playlists);
    const auto item = [&](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    const auto capture = [&](const QString &name) {
        const auto directory = qEnvironmentVariable("ECHO_DESIGN_CAPTURE_DIR");
        if (directory.isEmpty())
            return true;
        QDir().mkpath(directory);
        const auto image = session.window->grabWindow();
        return !image.isNull() &&
               image.save(directory + "/" + QTest::currentDataTag() + "-" + name + ".png");
    };
    for (const int width : {1440, 760}) {
        session.window->resize(width, 900);
        QVERIFY(session.settleScene());
        QTRY_VERIFY(item("homePage"));
        if (session.shell.sidebarCollapsed()) {
            session.shell.toggleSidebar();
            QVERIFY(session.settleScene());
        }
        auto *main = item("mainPanelSurface");
        auto *player = item("playerPanelSurface");
        QVERIFY(main && player);
        const auto mainRect = main->mapRectToScene(main->boundingRect());
        const auto playerRect = player->mapRectToScene(player->boundingRect());
        const auto scale = session.shell.uiScale();
        QVERIFY(qAbs(playerRect.left() - mainRect.left() - 6 * scale) < .01);
        QVERIFY(qAbs(session.window->width() - mainRect.right()) < .01);
        QVERIFY(qAbs(mainRect.top()) < .01);
        QVERIFY(qAbs(session.window->width() - playerRect.right() - 6 * scale) < .01);
        QVERIFY(qAbs(session.window->height() - playerRect.bottom() - 6 * scale) < .01);
        QCOMPARE(player->property("radius").toReal(), 10.);
        auto *addRecommendation = item("recommendationAddCard");
        QVERIFY(addRecommendation);
        const auto addRect = addRecommendation->mapRectToScene(addRecommendation->boundingRect());
        QVERIFY(qAbs(mainRect.right() - addRect.right() - 24 * scale) < .01);
        QVERIFY(playerRect.left() > 0);
        QVERIFY(!session.root->findChild<QObject *>("themeMainPanelMaterial"));
        auto *material = item("themePlayerPanelMaterial");
        QVERIFY(material);
        // The background Loader sizes its root to the window. Inspect the
        // painted material, not only the transparent player layout slot.
        QCOMPARE(material->size(), player->size());
        QCOMPARE(material->mapRectToScene(material->boundingRect()), playerRect);
        QCOMPARE(material->property("radius").toReal(), player->property("radius").toReal());
        QVERIFY(playerRect.top() >= mainRect.bottom());
        QVERIFY(playerRect.right() <= session.window->width());
        auto *label = item("sidebarShortcutLabel");
        QVERIFY(label && label->isVisible() && label->opacity() == 1);
        auto *group = item("sidebarGroup-shortcuts");
        auto *groupEdit = item("sidebarGroupEdit-shortcuts");
        QVERIFY(group && groupEdit);
        QCOMPARE(groupEdit->property("glyph").toString(), QString("plus"));
        QVERIFY(groupEdit->property("hoverBackground").toBool());
        QVERIFY(!group->property("background").value<QQuickItem *>());
        QCOMPARE(group->property("text").toString(), QString("常用功能"));
        QTest::mouseMove(session.window, QPoint(session.window->width() - 10, 40));
        group->forceActiveFocus(Qt::MouseFocusReason);
        QTRY_COMPARE(groupEdit->opacity(), 1.);
        groupEdit->forceActiveFocus(Qt::TabFocusReason);
        QTRY_COMPARE(groupEdit->opacity(), 1.);
        group->forceActiveFocus(Qt::MouseFocusReason);
        const auto idleHeader = session.window->grabWindow();
        const auto groupRect = group->mapRectToScene(group->boundingRect());
        QTest::mouseMove(session.window, groupRect.center().toPoint());
        QTRY_VERIFY(group->property("rowHovered").toBool());
        QTRY_COMPARE(groupEdit->opacity(), 1.);
        const auto titleHover = session.window->grabWindow();
        const qreal hoverRatio = titleHover.width() / qreal(session.window->width());
        const auto hoverPixel = [&](const QImage &frame, QPointF position) {
            return frame.pixelColor(qFloor(position.x() * hoverRatio),
                                    qFloor(position.y() * hoverRatio));
        };
        const QPointF rowLeft(groupRect.left() + 2 * scale, groupRect.center().y());
        const QPointF rowRight(groupRect.right() - 2 * scale, groupRect.center().y());
        QCOMPARE(hoverPixel(titleHover, rowLeft), hoverPixel(idleHeader, rowLeft));
        QCOMPARE(hoverPixel(titleHover, rowRight), hoverPixel(idleHeader, rowRight));
        const auto editRect = groupEdit->mapRectToScene(groupEdit->boundingRect());
        QTest::mouseMove(session.window, editRect.center().toPoint());
        QTRY_VERIFY(groupEdit->property("hovered").toBool());
        const auto editHover = session.window->grabWindow();
        QCOMPARE(hoverPixel(editHover, rowLeft), hoverPixel(idleHeader, rowLeft));
        QCOMPARE(hoverPixel(editHover, rowRight), hoverPixel(idleHeader, rowRight));
        const QPointF actionEdge(editRect.left() + 2 * scale, editRect.center().y());
        QVERIFY(hoverPixel(editHover, actionEdge) != hoverPixel(titleHover, actionEdge));
        QVERIFY(capture(QString("group-hover-%1").arg(width)));
        const auto captureDirectory = qEnvironmentVariable("ECHO_DESIGN_CAPTURE_DIR");
        if (!captureDirectory.isEmpty()) {
            const auto strip = groupRect.adjusted(-6 * scale, -6 * scale, 6 * scale, 6 * scale);
            const QRect pixels(qFloor(strip.x() * hoverRatio), qFloor(strip.y() * hoverRatio),
                               qCeil(strip.width() * hoverRatio),
                               qCeil(strip.height() * hoverRatio));
            QVERIFY(editHover.copy(pixels).save(captureDirectory + "/" + QTest::currentDataTag() +
                                                QString("-group-hover-%1-detail.png").arg(width)));
        }
        QTest::mouseMove(session.window, QPoint(session.window->width() - 10, 40));
        QTest::qWait(160);
        QVERIFY(capture(QString("home-%1").arg(width)));
        const auto image = session.window->grabWindow();
        const qreal ratio = image.width() / qreal(session.window->width());
        const auto pixel = [&](QPointF position) {
            return image.pixelColor(qFloor(position.x() * ratio), qFloor(position.y() * ratio));
        };
        // Sample the material above the foreground controls. The deliberately
        // forced expanded sidebar at narrow widths can exceed player capacity.
        const auto gutterY = playerRect.top() + 4 * scale;
        const auto gutterColor = pixel({mainRect.left() + 3 * scale, gutterY});
        QCOMPARE(pixel({session.window->width() - 3 * scale, gutterY}), gutterColor);
        QCOMPARE(pixel({playerRect.center().x(), session.window->height() - 3 * scale}),
                 gutterColor);
        // Preserve rounded corners while keeping all three outer gutters clear.
        QCOMPARE(pixel(playerRect.topLeft() + QPointF(1.5 * scale, 1.5 * scale)), gutterColor);
        QCOMPARE(pixel(playerRect.bottomRight() - QPointF(1.5 * scale, 1.5 * scale)), gutterColor);
        QVERIFY(pixel(playerRect.topLeft() + QPointF(12 * scale, 12 * scale)) != gutterColor);
        const int boundary = qRound(mainRect.left() * ratio);
        // Sample clear of the separator itself and its 14px collapse target.
        const int seamInset = qCeil(10 * session.shell.uiScale() * ratio);
        // Background color must be continuous across the navigation/content seam.
        for (const int logicalY : {24, 165, 350}) {
            const int y = qRound(logicalY * ratio);
            QCOMPARE(image.pixelColor(boundary - seamInset, y),
                     image.pixelColor(boundary + seamInset, y));
        }

        auto *layout = session.shell.sidebarLayout();
        const auto editorContent = [&](const QString &key, bool groupRow = false) {
            auto *root = item((groupRow ? "sidebarEditorGroup-" : "sidebarEditorItem-") + key);
            return root ? visual(root, "sidebarEditorEntryContent") : nullptr;
        };
        auto *groupLabel = visual(group, "sidebarGroupLabel");
        auto *chevron = visual(group, "buttonGlyph");
        QVERIFY(groupLabel && chevron);
        QVERIFY(chevron->mapToScene(QPointF()).x() >=
                groupLabel->mapToScene(QPointF(groupLabel->width(), 0)).x());
        auto *homeRoot = item("sidebarShortcut-home");
        auto *favoritesRoot = item("sidebarMenu-favorites");
        QVERIFY(homeRoot && favoritesRoot);
        QCOMPARE(homeRoot->height(), favoritesRoot->height());
        QCOMPARE(item("sidebarShortcut-explore")->mapToScene(QPointF()).y() -
                     homeRoot->mapToScene(QPointF()).y(),
                 item("sidebarMenu-cloud")->mapToScene(QPointF()).y() -
                     favoritesRoot->mapToScene(QPointF()).y());
        QVERIFY(!item("sidebarGroup-playlists"));
        QVERIFY(!item("sidebarGroupEdit-library") ||
                !item("sidebarGroupEdit-library")->isVisible());
        QTRY_VERIFY(item("sidebarGroup-playlists-owned"));
        QTRY_VERIFY(item("sidebarGroup-playlists-collected"));
        QCOMPARE(item("sidebarGroup-library")->property("text").toString(), QString("我的音乐"));
        auto *collectedToolbar = item("sidebarCollectedPlaylistHeader");
        QVERIFY(collectedToolbar && !visual(collectedToolbar, "sidebarPlaylistAdd"));
        QVERIFY(item("sidebarPlaylistOrder") && item("sidebarCollectedPlaylistOrder"));
        QVERIFY(item("sidebarPlaylistRefresh") && item("sidebarCollectedPlaylistRefresh"));
        QVERIFY(session.clickItem("sidebarGroup-shortcuts"));
        QTRY_VERIFY(!item("sidebarShortcut-home"));
        QVERIFY(session.clickItem("sidebarGroup-shortcuts"));
        QTRY_VERIFY(item("sidebarShortcut-home"));
        QVERIFY(session.clickItem("sidebarGroup-playlists-owned"));
        QTRY_VERIFY(layout->groupCollapsed("playlists-owned"));
        QVERIFY(!layout->groupCollapsed("playlists-collected"));
        QVERIFY(item("sidebarGroup-playlists-collected"));
        QVERIFY(session.clickItem("sidebarGroup-playlists-owned"));
        QVERIFY(session.clickItem("sidebarGroupEdit-shortcuts"));
        QPointer<QObject> editor = session.root->findChild<QObject *>("sidebarLayoutPopup");
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("opened").toBool());
        QCOMPARE(editor->property("initialSection").toString(), QString("shortcuts"));
        QCOMPARE(editor->property("placementX").toReal(), mainRect.left() + 12 * scale);
        QVERIFY(editor->property("placementX").toReal() +
                    editor->property("width").toReal() * scale <=
                session.window->width() - 12 * scale + .01);
        QVERIFY(!item("sidebarEditorGroups"));
        QVERIFY(!item("sidebarEditorBack"));
        QVERIFY(!item("sidebarEditorAdd-shortcuts"));
        QTRY_VERIFY(item("sidebarEditorItems-shortcuts"));
        auto *commonPanel = item("sidebarGroupPanel");
        auto *selectedView = item("sidebarEditorItems-shortcuts");
        QVERIFY(commonPanel && selectedView);
        if (commonPanel->property("columns").toInt() == 2) {
            QTRY_VERIFY(selectedView->height() > 240.);
            const auto bottom = commonPanel->mapToScene(QPointF(0, commonPanel->height())).y();
            QTRY_VERIFY(qAbs(selectedView->mapToScene(QPointF(0, selectedView->height())).y() -
                             bottom) < 1.);
        }
        QPointer<QQuickItem> picker = item("shortcutPickerView");
        QVERIFY(picker);
        QTRY_VERIFY(editorContent("home"));
        auto *editableHome = editorContent("home");
        auto *editableCover = visual(editableHome, "sidebarEditorEntryCover");
        auto *removeHome = item("sidebarVisibility-home");
        QVERIFY(editableCover && removeHome);
        QCOMPARE(editableCover->parentItem()->mapToItem(editableHome, QPointF()).x(), 10.);
        QCOMPARE(editableHome->width() -
                     removeHome->mapToItem(editableHome, QPointF(removeHome->width(), 0)).x(),
                 10.);
        editorContent("home")->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(layout->homeRoute(), QString("explore"));
        QTRY_VERIFY(item("sidebarShortcut-explore") && item("sidebarShortcut-home") &&
                    item("sidebarShortcut-explore")->mapToScene(QPointF()).y() <
                        item("sidebarShortcut-home")->mapToScene(QPointF()).y());
        QVERIFY(session.clickItem("sidebarVisibility-home"));
        QTRY_COMPARE(layout->shortcuts().size(), 1);
        QVERIFY(!item("sidebarVisibility-explore")->isEnabled());
        QTRY_VERIFY(item("shortcutCandidateToggle-home"));
        QVERIFY(session.clickItem("shortcutCandidateToggle-home"));
        QTRY_COMPARE(layout->shortcuts().size(), 2);
        QCOMPARE(session.router.current()->name(), QString("home"));
        QVERIFY(!item("sidebarEditorItems-library"));
        QVERIFY(capture(QString("common-editor-%1").arg(width)));
        layout->restoreGroup("shortcuts");
        QVERIFY(QMetaObject::invokeMethod(editor, "close"));
        QTRY_VERIFY(editor.isNull());
        QTRY_VERIFY(picker.isNull());
        QVERIFY(session.clickItem("sidebarLayoutTrigger"));
        editor = session.root->findChild<QObject *>("sidebarLayoutPopup");
        QTRY_VERIFY(editor && editor->property("opened").toBool());
        QVERIFY(session.settleScene());
        const auto editorGeometry = [&editor] {
            return QRectF(editor->property("placementX").toReal(),
                          editor->property("placementY").toReal(),
                          editor->property("width").toReal(), editor->property("height").toReal());
        };
        const auto stableEditorGeometry = editorGeometry();
        QCOMPARE(stableEditorGeometry.height(), 360.);
        auto *footerTrigger = item("sidebarLayoutTrigger");
        const auto footerRect = footerTrigger->mapRectToScene(footerTrigger->boundingRect());
        QCOMPARE(editor->property("anchorRect").toRectF(), footerRect);
        QCOMPARE(editor->property("placementX").toReal(), mainRect.left() + 12 * scale);
        const auto popupBottom =
            editor->property("placementY").toReal() + editor->property("height").toReal() * scale;
        QVERIFY(popupBottom <= footerRect.bottom() + .01 && popupBottom >= footerRect.top() - .01);
        auto *popupContent = editor->property("contentItem").value<QQuickItem *>();
        QVERIFY(popupContent);
        QVERIFY(session.clickItem(visual(popupContent, "tab-1")));
        QTRY_COMPARE(editor->property("editorSection").toString(), QString("library"));
        QVERIFY(!item("shortcutPickerView"));
        QTRY_VERIFY(editorContent("favorites"));
        QCOMPARE(editorGeometry(), stableEditorGeometry);
        editorContent("favorites")->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(layout->data(layout->index(0), SidebarLayoutModel::Key).toString(),
                     QString("cloud"));
        QVERIFY(session.clickItem("sidebarVisibility-favorites"));
        QTRY_VERIFY(!item("sidebarMenu-favorites"));
        QTRY_COMPARE(item("sidebarAvailableItems-library")->property("count").toInt(), 1);
        QTRY_VERIFY(item("sidebarVisibility-favorites"));
        QVERIFY(session.clickItem("sidebarVisibility-favorites"));
        QTRY_VERIFY(item("sidebarMenu-favorites"));
        QVERIFY(capture(QString("library-editor-%1").arg(width)));
        layout->restoreGroup("library");
        QVERIFY(session.clickItem(visual(popupContent, "tab-2")));
        QTRY_COMPARE(editor->property("editorSection").toString(), QString("defaults"));
        QTRY_VERIFY(item("sidebarDefaultPlaylist-playlist:created:default"));
        QCOMPARE(editorGeometry(), stableEditorGeometry);
        QCOMPARE(item("sidebarDefaultPlaylist-playlist:created:default")->height(), 40.);
        QTRY_COMPARE(item("sidebarDefaultPlaylist-playlist:created:default")->width(),
                     popupContent->width());
        QVERIFY(!item("sidebarMenuReorder-playlists-owned"));
        QVERIFY(capture(QString("default-settings-%1").arg(width)));
        QVERIFY(session.clickItem(visual(popupContent, "tab-0")));
        QTRY_VERIFY(item("sidebarEditorGroups"));
        QCOMPARE(editorGeometry(), stableEditorGeometry);
        auto *groupsView = item("sidebarEditorGroups");
        auto *groupRow = item("sidebarEditorGroup-shortcuts");
        QVERIFY(groupsView && groupRow);
        auto *groupContent = visual(groupRow, "sidebarEditorEntryContent");
        auto *groupCover = visual(groupContent, "sidebarEditorEntryCover");
        auto *groupEye = item("sidebarVisibility-shortcuts");
        QVERIFY(groupContent && groupCover && groupEye);
        QTRY_COMPARE(groupContent->width(), groupsView->width());
        QCOMPARE(groupCover->parentItem()->mapToItem(groupContent, QPointF()).x(), 10.);
        QCOMPARE(groupContent->width() -
                     groupEye->mapToItem(groupContent, QPointF(groupEye->width(), 0)).x(),
                 10.);
        const auto actionColumn = [&](const QString &key) {
            auto *button = item("sidebarVisibility-" + key);
            return button ? button->mapToScene(button->boundingRect().center()).x() : -1.;
        };
        QVERIFY(actionColumn("shortcuts") > 0);
        QTRY_VERIFY(actionColumn("library") > 0);
        QCOMPARE(actionColumn("library"), actionColumn("shortcuts"));
        QCOMPARE(actionColumn("playlists-owned"), actionColumn("shortcuts"));
        QCOMPARE(actionColumn("playlists-collected"), actionColumn("shortcuts"));
        QTRY_VERIFY(editorContent("library", true));
        editorContent("library", true)->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Up, Qt::AltModifier);
        QTRY_COMPARE(layout->groups().first().toMap().value("key").toString(), QString("library"));
        QTRY_COMPARE(layout->sidebarModel()
                         ->data(layout->sidebarModel()->index(0, 0), Qt::UserRole + 1)
                         .toMap()
                         .value("section")
                         .toString(),
                     QString("library"));
        QTRY_VERIFY(editorContent("playlists-owned", true));
        editorContent("playlists-owned", true)->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Up, Qt::AltModifier);
        QTRY_COMPARE(layout->groups()[1].toMap().value("key").toString(),
                     QString("playlists-owned"));
        QTRY_VERIFY(editorContent("playlists-collected", true));
        editorContent("playlists-collected", true)->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(session.window, Qt::Key_Up, Qt::AltModifier);
        QTRY_COMPARE(layout->groups()[2].toMap().value("key").toString(),
                     QString("playlists-collected"));
        QVERIFY(session.clickItem("sidebarVisibility-library"));
        QTRY_VERIFY(!item("sidebarGroup-library"));
        QVERIFY(session.clickItem("sidebarVisibility-library"));
        QTRY_VERIFY(item("sidebarGroup-library"));
        QVERIFY(capture(QString("group-layout-%1").arg(width)));
        layout->restoreGroups();
        session.window->resize(width, 450);
        QVERIFY(session.settleScene());
        const auto shortScale = session.shell.uiScale();
        QCOMPARE(shortScale, qMin(scale, session.window->height() / 400.));
        const auto shortWindowGeometry = editorGeometry();
        QVERIFY(shortWindowGeometry.height() * shortScale <=
                session.window->height() - 24 * shortScale);
        QVERIFY(shortWindowGeometry.top() >= 12 * shortScale);
        QVERIFY(shortWindowGeometry.top() + shortWindowGeometry.height() * shortScale <=
                session.window->height() - 12 * shortScale);
        for (const auto *tab : {"tab-2", "tab-1", "tab-0"}) {
            QVERIFY(session.clickItem(visual(popupContent, tab)));
            QVERIFY(session.settleScene());
            QCOMPARE(editorGeometry(), shortWindowGeometry);
        }
        session.window->resize(width, 900);
        QTRY_COMPARE(session.shell.uiScale(), scale);
        QVERIFY(QMetaObject::invokeMethod(editor, "close"));
        QTRY_VERIFY(editor.isNull());
        auto *boundaryItem = item("sidebarBoundary");
        auto *toggle = item("sidebarCollapseTrigger");
        QVERIFY(boundaryItem && toggle);
        QCOMPARE(visualCount(session.window->contentItem(), "sidebarCollapseTrigger"), 1);
        QVERIFY(!visual(boundaryItem, "sidebarCollapseTrigger"));
        QVERIFY(toggle->mapToScene(QPointF()).y() > session.window->height() - 60 * scale);
        QVERIFY(session.clickItem(toggle));
        QTRY_VERIFY(session.shell.sidebarCollapsed());
        QVERIFY(session.settleScene());
        QVERIFY(!item("sidebarShortcutLabel")->isVisible());
        for (const auto *name :
             {"sidebarLayoutTrigger", "sidebarSettingsTrigger", "sidebarThemeTrigger"}) {
            QVERIFY(!item(name)->isVisible());
            QVERIFY(!item(name)->isEnabled());
        }
        QCOMPARE(toggle->mapToScene(toggle->boundingRect().center()).x(),
                 item("sidebarContent")
                     ->mapRectToScene(item("sidebarContent")->boundingRect())
                     .center()
                     .x());
        QVERIFY(capture(QString("collapsed-%1").arg(width)));
        // In a narrow window, playback uses the existing automatic icon-rail layout.
        QPointer<QObject> queue = session.openPlayerPopup("queue", "playbackQueueDrawer");
        QVERIFY(queue);
        QTRY_VERIFY(queue->property("opened").toBool());
        QVERIFY(session.settleScene());
        QVERIFY(capture(QString("queue-%1").arg(width)));
        QVERIFY(QMetaObject::invokeMethod(queue, "close"));
        QTRY_VERIFY(queue.isNull());
        QVERIFY(session.clickItem("sidebarCollapseTrigger"));
        QTRY_VERIFY(!session.shell.sidebarCollapsed());
        QVERIFY(session.settleScene());
        QVERIFY(item("sidebarShortcutLabel")->isVisible());
    }
    for (const auto &row : warnings)
        for (const auto &warning : row.first().value<QList<QQmlError>>())
            qWarning().noquote() << warning.toString();
    QVERIFY2(warnings.isEmpty(), "Production design surfaces must load without QML warnings");
}

void DesktopPagesTest::compactWindowLayout()
{
    Session session;
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    session.shell.acceptUserAgreement();
    PlaybackService playback(session.api, session.preferences);
    NetworkPreferences network(session.preferences, session.api);
    AboutService about(session.preferences, network);
    DiscoveryService discovery(session.api, playback, session.accounts.account);
    DiscoveryRouteCoordinator routes(discovery, session.router, false);
    session.initialRoute = "home";
    QVERIFY(session.create(&playback, &network));
    QVERIFY(session.root->setProperty("aboutService", QVariant::fromValue(&about)));
    const auto retire = qScopeGuard([&] {
        session.router.shutdown();
        session.root.reset();
        session.auxiliary.reset();
        session.window = nullptr;
    });
    auto *window = session.window;
    const auto item = [&](const QString &name) { return visual(window->contentItem(), name); };
    const auto inside = [&](QQuickItem *control) {
        return control && control->isVisible() && control->width() > 0 && control->height() > 0 &&
               window->contentItem()
                   ->boundingRect()
                   .adjusted(-1, -1, 1, 1)
                   .contains(control->mapRectToScene(QRectF(QPointF(), control->size())));
    };
    const auto capture = [&](QString name) {
        if (!session.settleScene())
            return false;
        const auto image = window->grabWindow();
        const auto dir = qEnvironmentVariable("ECHO_DESIGN_CAPTURE_DIR");
        return !image.isNull() && (dir.isEmpty() || image.save(dir + "/" + name + ".png"));
    };
    QCOMPARE(window->minimumSize(), QSize(500, 500).boundedTo(window->screen()->availableSize()));
    QTRY_VERIFY(item("homePage"));
    for (auto size : {QSize(1150, 750), QSize(864, 1400), QSize(700, 500), QSize(500, 500),
                      QSize(500, 640), QSize(500, 500)}) {
        if (size == QSize(500, 640)) {
            QVERIFY(Test::registerGlassTheme(session.theme.extensions(), session.directory));
            QVERIFY(session.theme.extensions()->chooseTheme(Test::glassThemeKey));
            session.theme.setMode(ThemeStore::Dark);
            for (int i = 0; i < 5; ++i)
                session.shell.zoomIn();
        }
        const auto suffix =
            QString::number(size.height()) + (session.shell.uiScale() > 1 ? "-125" : "");
        window->resize(size);
        QVERIFY(session.settleScene());
        QTRY_COMPARE(session.shell.sidebarCollapsed(), size.width() < 1000);
        QTRY_VERIFY(inside(item("playerbarMoreAction")));
        QVERIFY(capture(QString("home-%1-%2").arg(size.width()).arg(suffix)));
        for (auto name :
             {"titlebarBackAction", "titlebarForwardAction", "titlebarMoreAction", "searchInput",
              "sidebarCollapseTrigger", "playerbar-action-previous", "playerbar-action-play-toggle",
              "playerbar-action-next", "mainPanelSurface", "playerPanelSurface"})
            QTRY_VERIFY2(inside(item(name)), name);
        auto *center = item("playerbarCenterActions");
        auto *left = item("playerbarLeftArea");
        auto *right = item("playerbarRightArea");
        QVERIFY(center && left && right);
        QTRY_VERIFY(center->mapToItem(left, QPointF()).x() >= left->width() - 1);
        QTRY_VERIFY(center->mapToItem(right, QPointF(center->width(), 0)).x() <= 1);
        if (size.width() != 500)
            continue;
        QVERIFY(session.clickItem("sidebarCollapseTrigger"));
        QTRY_VERIFY(inside(item("sidebarDismissArea")));
        QVERIFY(capture("nav-" + suffix));
        QVERIFY(session.clickItem("sidebarLayoutTrigger"));
        QTRY_VERIFY(inside(item("sidebarEditorGroups")));
        QVERIFY(capture("editor-" + suffix));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!item("sidebarEditorGroups"));
        QVERIFY(session.clickItem("sidebarDismissArea"));
        QTRY_VERIFY(session.shell.sidebarCollapsed());
        QVERIFY(session.clickItem("searchInput"));
        QTRY_VERIFY(item("searchInput")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(session.clickItem("playerbarMoreAction"));
        QTRY_VERIFY(inside(item("playerbarOverflowList")));
        QVERIFY(capture("more-" + suffix));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!item("playerbarOverflowList"));
        session.router.navigate("settings");
        QVERIFY(session.settingsSectionReady());
        QVERIFY(inside(item("settingsClose")));
        QVERIFY(session.clickItem("settingsNextCategories"));
        QTRY_VERIFY(item("settingsCategories")->property("contentX").toReal() > 0);
        QVERIFY(session.clickItem("settingsPreviousCategories"));
        QTRY_COMPARE(item("settingsCategories")->property("contentX").toReal(), 0.);
        session.router.navigate("settings", {{"section", "about"}});
        QVERIFY(session.settingsSectionReady());
        auto *categories = item("settingsCategories");
        QVERIFY(categories);
        QTRY_VERIFY(categories->property("contentX").toReal() > 0);
        QTRY_COMPARE(categories->property("currentIndex").toInt(),
                     categories->property("count").toInt() - 1);
        QVERIFY(capture("settings-" + suffix));
        QVERIFY(session.clickItem("settingsClose"));
        QTRY_VERIFY(!item("settingsClose"));
        auto page = session.openOwnedPopup("playbackPageOwner");
        QVERIFY(page);
        auto *collapse = item("playbackCollapseAction");
        QVERIFY(collapse);
        const auto native = session.windows.nativeCaptionBounds();
        if (native.isEmpty()) {
            QTRY_VERIFY(inside(collapse));
        } else {
            // At high zoom a 34px target centered on AppKit can extend above
            // the window. Check the actual artwork and retain the native center.
            QTRY_VERIFY(inside(visual(collapse, "iconImage")));
            const auto target = collapse->mapRectToScene(collapse->boundingRect());
            QVERIFY(qAbs(target.center().y() - native.center().y()) < .5);
            QVERIFY(qAbs(target.height() - 34 * session.shell.uiScale()) < .5);
            QVERIFY(target.left() >= native.right() && target.right() <= window->width());
            if (session.theme.liquidGlass())
                QTRY_VERIFY(inside(visual(collapse, "glassButtonSurface")));
        }
        QTRY_VERIFY(inside(item("playbackLyricViewport")));
        QVERIFY(capture("playback-" + suffix));
        QVERIFY(session.clickItem("playbackCollapseAction"));
        QTRY_VERIFY(page.isNull());
    }
    // Exercise the non-native caption budget even on a Cocoa build.
    auto *windowActions = item("titlebarWindowActions");
    QVERIFY(windowActions && windowActions->setProperty("nativeCaption", false));
    QTRY_VERIFY(inside(item("windowCloseAction")));
    QTRY_VERIFY(inside(item("windowMaximizeAction")));
    QTRY_VERIFY(inside(item("windowMinimizeAction")));
    QVERIFY(capture("caption-500-125"));
    session.accounts.controller.openLogin();
    QTRY_VERIFY(inside(item("loginBackButton")));
    auto *login = item("loginViewport");
    QVERIFY(login);
    QTRY_VERIFY(login->property("contentHeight").toReal() > login->height());
    login->setProperty("contentY", login->property("contentHeight").toReal() - login->height());
    QTRY_VERIFY(inside(item("loginMethodsTitle")));
    QVERIFY(capture("login-500-125"));
    QVERIFY(session.clickItem("loginBackButton"));
    QTRY_VERIFY(!session.accounts.controller.loginOpen());
    session.shell.resetZoom();
    window->resize(1150, 750);
    QTRY_VERIFY(!session.shell.sidebarCollapsed());
}
