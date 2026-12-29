#include "ControlsUiTest.h"
#include "../../../services/platform/WindowCaption.h"
#include "ControlsUiTestFixture.h"
#include "EchoUiContentFactory.h"
#include "EchoActionCursor.h"
#include <QOperatingSystemVersion>
#include <QMetaProperty>
#include <memory>
#include <vector>
#include <private/qquickpixmap_p.h>

void ControlsUiTest::actionCursorsFollowAvailabilityAndPreserveEditing()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls.Basic
        import EchoMusic.Controls
        Item {
            width: 720; height: 290
            property int activations: 0
            // Isolate this matrix from the harness controls underneath it.
            MouseArea { anchors.fill: parent; cursorShape: Qt.ArrowCursor; acceptedButtons: Qt.NoButton }
            EchoButton { objectName: "action"; x: 20; y: 20; text: "Action"; onClicked: parent.activations++ }
            EchoSoftButton { objectName: "soft"; x: 150; y: 20; text: "Soft" }
            EchoIconButton { objectName: "icon"; x: 280; y: 20; glyph: "play"; text: "Play" }
            EchoSwitch { objectName: "switch"; x: 360; y: 20 }
            EchoCheckBox { objectName: "check"; x: 440; y: 20 }
            EchoTabBar { objectName: "tabs"; x: 20; y: 80; width: 200; labels: ["One", "Two", "Three"]; onPicked: index => currentIndex = index }
            EchoSelect { objectName: "select"; x: 250; y: 80; width: 180; model: ["One", "Two"] }
            EchoSelectOption { objectName: "option"; x: 460; y: 80; width: 150; text: "Option" }
            EchoTextField { objectName: "text"; x: 20; y: 160; width: 160; text: "Editable" }
            EchoIconButton { objectName: "caption"; x: 230; y: 160; glyph: "x"; text: "Close"; cursorShape: Qt.ArrowCursor }
            Button {
                objectName: "card"; x: 330; y: 150; width: 320; height: 80
                property bool visualHovered: cardHover.hovered
                property bool blockDisabled: false
                HoverHandler { id: cardHover }
                onClicked: parent.activations++
                EchoActionCursor {}
                EchoSoftButton { objectName: "nestedEnabled"; x: 165; y: 20; text: "Available" }
                EchoSoftButton { id: nestedDisabled; objectName: "nestedDisabled"; x: 40; y: 20; text: "Unavailable"; enabled: false }
                // Production sidebar covers block a disabled play action from
                // falling through to navigation; the cursor follows that region.
                MouseArea {
                    x: nestedDisabled.x; y: nestedDisabled.y
                    width: nestedDisabled.width; height: nestedDisabled.height
                    enabled: parent.blockDisabled
                    cursorShape: Qt.ArrowCursor
                }
            }
        }
    )",
                      QUrl());
    QScopedPointer<QObject> owner(component.create());
    QVERIFY2(owner, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(owner.data());
    QVERIFY(host);
    host->setParentItem(session.window->contentItem());
    host->setZ(1000);
    auto *tabs = findVisual(host, "tabs");
    auto *firstTab = findVisual(host, "tab-0");
    QVERIFY(tabs && firstTab);
    firstTab->forceActiveFocus();
    QTest::keyClick(session.window, Qt::Key_Right);
    QTRY_COMPARE(tabs->property("currentIndex").toInt(), 1);
    QTest::keyClick(session.window, Qt::Key_End);
    QTRY_COMPARE(tabs->property("currentIndex").toInt(), 2);
    QTest::keyClick(session.window, Qt::Key_Left);
    QTRY_COMPARE(tabs->property("currentIndex").toInt(), 1);
    QTest::keyClick(session.window, Qt::Key_Home);
    QTRY_COMPARE(tabs->property("currentIndex").toInt(), 0);
    const auto pointAt = [&](QQuickItem *item) {
        Test::moveNativePointer(session.window,
                                item->mapToScene(item->boundingRect().center()).toPoint());
    };
    for (const auto &name :
         {"action", "soft", "icon", "switch", "check", "tab-0", "select", "option"}) {
        auto *item = findVisual(host, QString::fromLatin1(name));
        QVERIFY2(item, name);
        qInfo() << "Checking action cursor" << name << item->size();
        pointAt(item);
        QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
        item->setEnabled(false);
        pointAt(item);
        QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
        item->setEnabled(true);
        pointAt(item);
        QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    }
    auto *action = findVisual(host, "action");
    pointAt(action);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      action->mapToScene(action->boundingRect().center()).toPoint());
    QCOMPARE(host->property("activations").toInt(), 1);
    // The fixture's original controls must not become cursor targets behind
    // a disabled matrix: real modal/overlay surfaces supply this isolation.
    for (auto *underlying : session.window->contentItem()->childItems())
        if (underlying != host)
            underlying->setVisible(false);
    host->setEnabled(false);
    pointAt(action);
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
    host->setEnabled(true);
    qInfo() << "Checking caption arrow";
    pointAt(findVisual(host, "caption"));
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
    pointAt(findVisual(host, "text"));
    QTRY_COMPARE(session.window->cursor().shape(), Qt::IBeamCursor);
    qInfo() << "Checking nested disabled arrow";
    pointAt(findVisual(host, "nestedEnabled"));
    QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    auto *card = findVisual(host, "card");
    QTRY_VERIFY(card->property("visualHovered").toBool());
    pointAt(findVisual(host, "nestedDisabled"));
    // The disabled action itself owns no hand; Qt resolves any ancestor hit.
    QCOMPARE(findVisual(host, "nestedDisabled")->cursor().shape(), Qt::ArrowCursor);
    card->setProperty("blockDisabled", true);
    pointAt(findVisual(host, "nestedDisabled"));
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      findVisual(host, "nestedDisabled")->mapToScene({10, 10}).toPoint());
    QCOMPARE(host->property("activations").toInt(), 1);
    Test::moveNativePointer(session.window, card->mapToScene({10, 10}).toPoint());
    QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    qInfo() << "Checking hidden card arrow";
    card->setVisible(false);
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
    // Releasing or retargeting cursor ownership must not leave an old hand.
    auto *cursor = card->findChild<EchoActionCursor *>(QString(), Qt::FindDirectChildrenOnly);
    QVERIFY(cursor);
    card->setVisible(true);
    cursor->setEnabled(false);
    Test::moveNativePointer(session.window, card->mapToScene({10, 10}).toPoint());
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
    cursor->setEnabled(true);
    QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    {
        QQuickItem replacement(host);
        replacement.setPosition({570, 240});
        replacement.setSize({100, 40});
        cursor->setTarget(&replacement);
        QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
        Test::moveNativePointer(session.window, replacement.mapToScene({10, 10}).toPoint());
        QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    }
    QVERIFY(!cursor->target());
    QTRY_COMPARE(session.window->cursor().shape(), Qt::ArrowCursor);
}

void ControlsUiTest::customActionButtonPreservesQtContentAndInput()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls.Basic
        import EchoMusic.Controls
        import EchoMusic.Theme
        Rectangle {
            width: 720; height: 290; color: "#123456"
            component CardContent: EchoButtonContent {
                text: "定制内容 Custom"
                glyph: "music"
                glyphSize: 22
                font: Theme.font(13, Theme.semiboldWeight)
                spacing: 11
            }
            Button {
                objectName: "nativeRecipe"; x: 20; y: 30
                padding: 9; hoverEnabled: true
                contentItem: CardContent {}
                background: Rectangle { implicitWidth: 120; implicitHeight: 60; color: "#345678"; radius: 12 }
            }
            EchoActionButton {
                objectName: "sharedRecipe"; x: 320; y: 30
                padding: 9
                contentItem: CardContent {}
                background: Rectangle { implicitWidth: 120; implicitHeight: 60; color: "#345678"; radius: 12 }
            }
        }
    )",
                      QUrl());
    QScopedPointer<QObject> owner(component.create());
    QVERIFY2(owner, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(owner.data());
    QVERIFY(host);
    host->setParentItem(session.window->contentItem());
    host->setZ(1000);
    auto *native = findVisual(host, "nativeRecipe");
    auto *shared = findVisual(host, "sharedRecipe");
    QVERIFY(native && shared);
    for (const auto &property : {"implicitWidth", "implicitHeight", "leftPadding", "rightPadding",
                                 "topPadding", "bottomPadding", "font", "focusPolicy"})
        QCOMPARE(shared->property(property), native->property(property));
    auto *nativeContent = native->property("contentItem").value<QQuickItem *>();
    auto *sharedContent = shared->property("contentItem").value<QQuickItem *>();
    QVERIFY(nativeContent && sharedContent);
    QCOMPARE(sharedContent->size(), nativeContent->size());
    QCOMPARE(sharedContent->position(), nativeContent->position());
    QQuickItem *nativeIcon = nullptr, *sharedIcon = nullptr;
    QTRY_VERIFY((nativeIcon = findVisual(nativeContent, "iconImage")) &&
                nativeIcon->property("status").toInt() == 1);
    QTRY_VERIFY((sharedIcon = findVisual(sharedContent, "iconImage")) &&
                sharedIcon->property("status").toInt() == 1);
    Test::FrameSpy committed(session.window);
    session.window->update();
    QVERIFY(!committed.isEmpty() || committed.wait(2000));
    const auto frame = session.window->grabWindow();
    QVERIFY(!frame.isNull());
    const auto pixels = [&](QQuickItem *item) {
        const auto area = item->mapRectToScene(item->boundingRect());
        const auto dpr = frame.devicePixelRatio();
        return frame.copy(QRectF(area.topLeft() * dpr, area.size() * dpr).toAlignedRect());
    };
    const auto nativePixels = pixels(native), sharedPixels = pixels(shared);
    const auto captures = qEnvironmentVariable("ECHO_ACTION_BUTTON_CAPTURE_DIR");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(nativePixels.save(captures + "/native.png"));
        QVERIFY(sharedPixels.save(captures + "/shared.png"));
    }
    qint64 difference = 0;
    int maximumChannelDifference = 0;
    QCOMPARE(sharedPixels.size(), nativePixels.size());
    for (int y = 0; y < nativePixels.height(); ++y)
        for (int x = 0; x < nativePixels.width(); ++x) {
            const auto a = nativePixels.pixelColor(x, y), b = sharedPixels.pixelColor(x, y);
            const int red = qAbs(a.red() - b.red()), green = qAbs(a.green() - b.green()),
                      blue = qAbs(a.blue() - b.blue());
            difference += red + green + blue;
            maximumChannelDifference = qMax(maximumChannelDifference, qMax(red, qMax(green, blue)));
        }
    qInfo() << "Custom button mean channel difference"
            << difference / qreal(nativePixels.width() * nativePixels.height() * 3);
    // Rounded-edge quantization at different scene positions may differ by
    // one RGB step; geometry/text/content differences must still fail.
    QVERIFY(maximumChannelDifference <= 1);
    QVERIFY(difference <= 3);
    QSignalSpy clicks(shared, SIGNAL(clicked()));
    const auto point = shared->mapToScene(shared->boundingRect().center()).toPoint();
    Test::moveNativePointer(session.window, point);
    QTRY_COMPARE(session.window->cursor().shape(), Qt::PointingHandCursor);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(clicks.size(), 1);
    shared->forceActiveFocus(Qt::OtherFocusReason);
    QTest::keyClick(session.window, Qt::Key_Space);
    QCOMPARE(clicks.size(), 2);
    shared->setEnabled(false);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(clicks.size(), 2);
}

void ControlsUiTest::windowCaptionSeparatesDoubleClickFromDrag()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
        import QtQuick
        import EchoMusic.Controls
        EchoWindowDragArea {
            width: 300; height: 60; scale: 1.25
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            excludedItems: [disabledControl, actionGroup]
            Item { id: disabledControl; x: 90; width: 34; height: 60; enabled: false }
            Item { id: actionGroup; x: 140; width: 80; height: 60 }
        }
    )",
                      QUrl());
    QScopedPointer<QObject> owner(component.create());
    QVERIFY2(owner, qPrintable(component.errorString()));
    auto *area = qobject_cast<QQuickItem *>(owner.data());
    QVERIFY(area);
    area->setParentItem(session.window->contentItem());
    area->setZ(1000);
    QSignalSpy move(area, SIGNAL(moveRequested()));
    QSignalSpy doubleClick(area, SIGNAL(doubleClickRequested()));
    QSignalSpy menus(area, SIGNAL(menuRequested(QPointF)));
    QVERIFY(menus.isValid());
    // Exercise the actual weak registry and scene mapping through a scaled header.
    {
        QQuickItem button(area);
        button.setPosition({90, 0});
        button.setSize({34, 34});
        EchoMusic::WindowCaption::registerMaximize(&button);
        const auto hit = [&] {
            return EchoMusic::WindowCaption::hitsMaximize(session.window,
                                                          area->mapToScene({100, 15}));
        };
        QVERIFY(hit());
        button.setEnabled(false);
        QVERIFY(!hit());
        button.setEnabled(true);
        button.setVisible(false);
        QVERIFY(!hit());
        button.setVisible(true);
        button.setProperty("captionBlocked", true);
        QVERIFY(!hit());
        button.setProperty("captionBlocked", false);
        QQuickItem overlay(area);
        overlay.setSize(area->size());
        button.setProperty("captionOverlay", QVariant::fromValue(&overlay));
        QVERIFY(hit());
        QQuickItem toast(&overlay);
        toast.setSize({150, 30});
        toast.setVisible(false);
        QVERIFY(hit());
        toast.setY(30);
        toast.setVisible(true);
        QVERIFY(hit());
        toast.setY(0);
        QVERIFY(!hit());
        toast.setVisible(false);
        QVERIFY(hit());
        QQuickItem popup(&overlay);
        popup.setSize(area->size());
        QVERIFY(!hit());
        button.setParentItem(&popup);
        QVERIFY(hit());
        popup.setWidth(80);
        QVERIFY(!hit());
        popup.setWidth(area->width());
        QQuickItem blocker(&overlay);
        blocker.setSize(area->size());
        QVERIFY(!hit());
        blocker.setVisible(false);
        QVERIFY(hit());
        button.setX(160);
        QVERIFY(!hit());
        button.setX(90);
        QVERIFY(hit());
    }
    QVERIFY(!EchoMusic::WindowCaption::hitsMaximize(session.window, area->mapToScene({100, 15})));
    const QPoint start(50, 25);
    for (const QPointF localPoint : {QPointF(100, 25), QPointF(180, 25)}) {
        const auto clientPoint = area->mapToScene(localPoint).toPoint();
        QTest::mouseClick(session.window, Qt::RightButton, Qt::NoModifier, clientPoint);
        QCOMPARE(menus.count(), 0);
        QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, clientPoint);
        QTest::mouseMove(session.window, clientPoint + QPoint(20, 0));
        QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier,
                            clientPoint + QPoint(20, 0));
        QCOMPARE(move.count(), 0);
        QTest::mouseDClick(session.window, Qt::LeftButton, Qt::NoModifier, clientPoint);
        QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, clientPoint);
        QCOMPARE(doubleClick.count(), 0);
    }
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        QTest::mousePress(session.window, Qt::RightButton, Qt::NoModifier, start);
        QTest::mouseMove(session.window, start + QPoint(20, 0));
        QTest::mouseRelease(session.window, Qt::RightButton, Qt::NoModifier, start);
        QCOMPARE(menus.count(), 1);
        QCOMPARE(move.count(), 0);
        QCOMPARE(doubleClick.count(), 0);
        menus.clear();
    }
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QCOMPARE(move.count(), 0);
    QTest::mouseDClick(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QCOMPARE(doubleClick.count(), 1);
    move.clear();
    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 10);
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(session.window, start + QPoint(1, 0));
    QCOMPARE(move.count(), 0);
    const auto dragged = start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 5, 0);
    QTest::mouseMove(session.window, dragged);
    QCOMPARE(move.count(), 1);
    QTest::mouseMove(session.window, dragged + QPoint(10, 0));
    QCOMPARE(move.count(), 1);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, dragged);
    QCOMPARE(doubleClick.count(), 1);
    move.clear();
    doubleClick.clear();
    session.window->showFullScreen();
    QTRY_COMPARE(session.window->visibility(), QWindow::FullScreen);
    // MouseArea's event enable property is distinct from QQuickItem::isEnabled.
    QTRY_VERIFY(!area->property("enabled").toBool());
    QTest::mouseClick(session.window, Qt::RightButton, Qt::NoModifier, start);
    QCOMPARE(menus.count(), 0);
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(session.window, dragged);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, dragged);
    QTest::mouseDClick(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QCOMPARE(move.count(), 0);
    QCOMPARE(doubleClick.count(), 0);
    session.window->showNormal();
    QTRY_VERIFY(area->property("enabled").toBool());
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(session.window, dragged);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, dragged);
    QCOMPARE(move.count(), 1);
}

void ControlsUiTest::listLocationPreservesVisibleRowsAndChecksOcclusion()
{
    ControlsSession session;
    QVERIFY(session.create());
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
    width: 400; height: 340
    property bool pageMode: true
    property int positioningMode: ListView.Center
    function locate(index: int): void {
        EchoListPositioning.positionIfNeeded(list, index, positioningMode, pageMode ? page : null);
    }
    function rowAvailable(index: int): bool { return list.itemAtIndex(index) !== null; }
    EchoPageScrollContainer {
        id: page
        anchors.fill: parent
        scrollView: list
        stickyHeaders: [header]
        hideBackToTop: true
        EchoPageStickyHeader { id: header; container: page; height: 80 }
        ListView {
            id: list
            objectName: "locationList"
            y: 20; width: 400; height: 300
            topMargin: 200
            model: 1000
            reuseItems: true
            cacheBuffer: 600
            clip: true
            delegate: Item { required property int index; width: 400; height: 60 }
        }
    }
})",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    host->setParentItem(session.window->contentItem());
    auto *list = findVisual(host, "locationList");
    QVERIFY(list);
    QTRY_COMPARE(list->property("count").toInt(), 1000);
    QVERIFY(QMetaObject::invokeMethod(list, "forceLayout"));
    for (qreal scale : {1., 1.25}) {
        host->setScale(scale);
        const auto locate = [&](int index) {
            return QMetaObject::invokeMethod(host, "locate", Q_ARG(int, index));
        };
        const auto setPosition = [&](qreal y) {
            list->setProperty("contentY", y);
            return QMetaObject::invokeMethod(list, "forceLayout");
        };
        const auto rowAvailable = [&](int index) {
            bool available = false;
            return QMetaObject::invokeMethod(host, "rowAvailable", Q_RETURN_ARG(bool, available),
                                             Q_ARG(int, index)) &&
                   available;
        };
        host->setProperty("pageMode", true);
        QVERIFY(setPosition(600));
        QTRY_VERIFY(rowAvailable(11) && rowAvailable(14));
        // Visible boundaries are y=60..300 in the list's coordinates.
        QSignalSpy changes(list, SIGNAL(contentYChanged()));
        for (int index : {11, 12, 14, -1, 1000}) {
            QVERIFY(locate(index));
            QCOMPARE(list->property("contentY").toReal(), 600.);
        }
        QCOMPARE(changes.count(), 0);
        // These rows are cached but hidden by the sticky header or below
        // the viewport. Partially clipped rows must still be located.
        for (const auto &[index, y] :
             {std::pair{10, 600.}, {15, 600.}, {11, 601.}, {14, 599.}, {900, 600.}}) {
            QVERIFY(setPosition(y));
            QVERIFY(locate(index));
            QVERIFY(list->property("contentY").toReal() != y);
        }
        // Queue and Mini have no page header. Keep their original Center
        // and Contain modes, including rows exactly on either boundary.
        host->setProperty("pageMode", false);
        for (int mode : {1, 4}) { // ListView.Center / ListView.Contain
            host->setProperty("positioningMode", mode);
            QVERIFY(setPosition(600));
            // A distant jump refills virtual delegates on the next polish.
            // Wait for painted rows before asserting that they are visible.
            QTRY_VERIFY(rowAvailable(10) && rowAvailable(14));
            changes.clear();
            for (int index : {10, 12, 14})
                QVERIFY(locate(index));
            QCOMPARE(changes.count(), 0);
            QVERIFY(locate(900));
            QVERIFY(list->property("contentY").toReal() > 50000);
        }
        host->setProperty("positioningMode", 1);
    }
    QCOMPARE(warnings.count(), 0);
}

void ControlsUiTest::themeTintKeepsIconsReady_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<qreal>("zoom");
    QTest::addColumn<bool>("evict");
    for (const bool dark : {false, true})
        for (const qreal zoom : {1., 1.25})
            for (const bool evict : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2-%3")
                                             .arg(dark ? "dark" : "light")
                                             .arg(zoom)
                                             .arg(evict ? "pressure" : "warm")))
                    << dark << zoom << evict;
}

void ControlsUiTest::themeTintKeepsIconsReady()
{
    QFETCH(bool, dark);
    QFETCH(qreal, zoom);
    QFETCH(bool, evict);
    ControlsSession session;
    session.theme.setMotionEnabled(false);
    session.theme.setMode(dark ? ThemeStore::Dark : ThemeStore::Light);
    session.theme.useCoverAccent();
    session.theme.setCoverColor(QColor("#bd3650"));
    QVERIFY(session.create());
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
Item {
    required property real zoom
    readonly property color playFill: playAction.background.color
    readonly property color buttonFill: ordinaryAction.background.color
    width: 540; height: 180; z: 10000
    scale: zoom; transformOrigin: Item.TopLeft
    Rectangle { anchors.fill: parent; color: Theme.main }
    EchoSoftButton { id: playAction; objectName: "tintPlay"; x: 16; y: 16; text: "播放"; glyph: "play"; accent: true }
    EchoButton { id: ordinaryAction; objectName: "tintButton"; x: 160; y: 16; text: "设置"; glyph: "settings" }
    EchoIconButton { objectName: "tintFavorite"; x: 320; y: 16; glyph: "heart-filled"; foreground: Theme.accentText; hoverBackground: false }
    EchoPlayPauseIcon { objectName: "tintTransport"; x: 16; y: 100; width: 24; height: 24; color: Theme.accentText }
    EchoIcon { objectName: "tintFloating"; x: 100; y: 100; width: 24; height: 24; name: "settings"; color: Theme.floating.accentText }
    EchoIcon { objectName: "tintHalf"; x: 180; y: 100; width: 24; height: 24; name: "heart-filled"; color: Qt.rgba(Theme.accentText.r, Theme.accentText.g, Theme.accentText.b, .5) }
    EchoIcon { objectName: "tintZero"; x: 260; y: 100; width: 24; height: 24; name: "play"; color: "transparent" }
})",
                      QUrl("qrc:/theme-icon-transition.qml"));
    QScopedPointer<QObject> object(component.createWithInitialProperties({{"zoom", zoom}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(host);
    host->setParentItem(session.window->contentItem());
    Test::moveNativePointer(session.window,
                            {session.window->width() - 4, session.window->height() - 4});
    QList<QQuickItem *> images;
    QList<QPointer<QQuickItem>> lifetimes;
    QList<QPointer<QQuickItem>> silhouettes;
    const auto collect = [&](const auto &self, QQuickItem *item) -> void {
        if (item->objectName() == "iconSilhouette")
            silhouettes.append(item);
        if (item->objectName() == "iconImage") {
            images.append(item);
            lifetimes.append(item);
        }
        for (auto *child : item->childItems())
            self(self, child);
    };
    QTRY_VERIFY(findVisual(host, "buttonGlyph"));
    QVERIFY(Test::settleNativeItem(host));
    collect(collect, host);
    QCOMPARE(images.size(), 8);
    QCOMPARE(silhouettes.size(), images.size());
    for (auto *image : images) {
        QVERIFY2(!image->property("source").toUrl().isEmpty(),
                 qPrintable(image->parentItem()->parentItem()->objectName()));
        QTRY_COMPARE(image->property("status").toInt(), 1);
    }
    auto *transport = findVisual(host, "tintTransport");
    auto *playAction = findVisual(host, "tintPlay");
    auto *ordinaryAction = findVisual(host, "tintButton");
    QVERIFY(transport && playAction && ordinaryAction);
    QTRY_VERIFY(transport->property("ready").toBool());
    QList<QUrl> sources;
    QList<QSize> sizes;
    std::vector<std::unique_ptr<QSignalSpy>> sourceChanges, statusChanges;
    for (auto *image : images) {
        sources.append(image->property("source").toUrl());
        sizes.append(image->property("sourceSize").toSize());
        const auto meta = image->metaObject();
        sourceChanges.push_back(std::make_unique<QSignalSpy>(
            image, meta->property(meta->indexOfProperty("source")).notifySignal()));
        statusChanges.push_back(std::make_unique<QSignalSpy>(
            image, meta->property(meta->indexOfProperty("status")).notifySignal()));
        QVERIFY(sourceChanges.back()->isValid() && statusChanges.back()->isValid());
    }
    session.theme.setMotionEnabled(true);
    if (evict)
        QQuickPixmap::purgeCache();
    const auto start = session.theme.accent();
    session.theme.setCoverColor(QColor("#30a865"));
    QVERIFY(session.theme.colorTransitionActive());
    int middleFrames = 0;
    const auto output = qEnvironmentVariable("ECHO_ICON_MOTION_ARTIFACTS");
    if (!output.isEmpty())
        QVERIFY(QDir().mkpath(output));
    while (session.theme.colorTransitionActive()) {
        Test::FrameSpy rendered(session.window);
        session.window->update();
        QVERIFY(rendered.wait());
        const auto frame = session.window->grabWindow();
        QVERIFY(!frame.isNull());
        QVERIFY(transport->property("ready").toBool());
        QVERIFY(!transport->property("transitioning").toBool());
        QCOMPARE(transport->property("phase").toReal(), 0.);
        const auto density = frame.width() / qreal(session.window->width());
        for (qsizetype i = 0; i < images.size(); ++i) {
            QVERIFY(lifetimes[i]);
            auto *image = images[i];
            QVERIFY(silhouettes[i]);
            QCOMPARE(silhouettes[i]->property("source").toUrl(), sources[i]);
            QCOMPARE(silhouettes[i]->property("sourceSize").toSize(), sizes[i]);
            QCOMPARE(silhouettes[i]->property("status").toInt(), 1);
            QCOMPARE(image->property("source").toUrl(), sources[i]);
            QCOMPARE(image->property("sourceSize").toSize(), sizes[i]);
            QCOMPARE(image->property("status").toInt(), 1);
            QVERIFY(sourceChanges[i]->isEmpty());
            // ColorImage can republish Ready while synchronously tinting its
            // cached bitmap. No notification may retire it or enter Loading.
            for (const auto &notification : *statusChanges[i])
                QCOMPARE(notification.first().toInt(), 1);
            auto *glyph = image->parentItem()->parentItem();
            const auto color = glyph->property("color").value<QColor>();
            qreal alpha = color.alphaF();
            for (auto *ancestor = glyph; ancestor; ancestor = ancestor->parentItem())
                alpha *= ancestor->opacity();
            const auto bounds = image->mapRectToScene(image->boundingRect());
            const QRect pixels(qCeil(bounds.left() * density), qCeil(bounds.top() * density),
                               qFloor(bounds.width() * density), qFloor(bounds.height() * density));
            auto background = session.theme.main();
            QColor fill;
            if (playAction->isAncestorOf(glyph))
                fill = host->property("playFill").value<QColor>();
            else if (ordinaryAction->isAncestorOf(glyph))
                fill = host->property("buttonFill").value<QColor>();
            if (fill.isValid()) {
                background = QColor(
                    qRound(fill.red() * fill.alphaF() + background.red() * (1 - fill.alphaF())),
                    qRound(fill.green() * fill.alphaF() + background.green() * (1 - fill.alphaF())),
                    qRound(fill.blue() * fill.alphaF() + background.blue() * (1 - fill.alphaF())));
            }
            const QColor expected(qRound(color.red() * alpha + background.red() * (1 - alpha)),
                                  qRound(color.green() * alpha + background.green() * (1 - alpha)),
                                  qRound(color.blue() * alpha + background.blue() * (1 - alpha)));
            // The inactive pause glyph overlaps the visible play glyph. The
            // standalone transparent glyph still has to leave no visible ink.
            if (alpha == 0 && glyph->objectName() != "tintZero")
                continue;
            bool foundInk = false;
            for (int y = pixels.top(); y < pixels.top() + pixels.height(); ++y)
                for (int x = pixels.left(); x < pixels.left() + pixels.width(); ++x) {
                    const auto pixel = frame.pixelColor(x, y);
                    const auto distance = qAbs(pixel.red() - expected.red()) +
                                          qAbs(pixel.green() - expected.green()) +
                                          qAbs(pixel.blue() - expected.blue());
                    if (alpha > 0)
                        foundInk = foundInk || distance < 12;
                    else
                        QVERIFY(distance < 6);
                }
            if (alpha > 0)
                QVERIFY2(foundInk, qPrintable(glyph->objectName()));
        }
        if (session.theme.accent() != start) {
            ++middleFrames;
            if (!output.isEmpty() && middleFrames == 5)
                QVERIFY(frame.save(output + "/icons-" +
                                   QString::fromLatin1(QTest::currentDataTag()) + ".png"));
        }
        if (evict && (middleFrames == 5 || middleFrames == 12)) {
            const auto presented = session.theme.accent();
            session.theme.setCoverColor(QColor(middleFrames == 5 ? "#4362d8" : "#d09a40"));
            QCOMPARE(session.theme.accent(), presented);
        }
        if (evict)
            QQuickPixmap::purgeCache();
    }
    QVERIFY(middleFrames > 2);
    host->setVisible(false);
    for (const auto &image : lifetimes)
        QTRY_VERIFY(!image || image->property("source").toUrl().isEmpty());
    for (const auto &image : silhouettes)
        QTRY_VERIFY(!image || image->property("source").toUrl().isEmpty());
    host->setVisible(true);
    QTRY_VERIFY(findVisual(host, "buttonGlyph"));
    QVERIFY(Test::settleNativeItem(host));
    images.clear();
    lifetimes.clear();
    silhouettes.clear();
    collect(collect, host);
    QCOMPARE(images.size(), 8);
    QCOMPARE(silhouettes.size(), images.size());
    for (auto *image : images)
        QTRY_COMPARE(image->property("status").toInt(), 1);
    QCOMPARE(warnings.size(), 0);
    qInfo() << "Continuous icon tint frames" << middleFrames;
}

void ControlsUiTest::iconRasterTracksZoomAndReleasesWhenHidden()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
 width: 100; height: 100
 property real zoom: 1
 scale: zoom; transformOrigin: Item.TopLeft
 EchoIcon { objectName: "zoomIcon"; x: 20; y: 20; width: 20; height: 20; name: "settings" }
})",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    host->setParentItem(session.window->contentItem());
    auto *icon = findVisual(host, "zoomIcon");
    auto *image = findVisual(icon, "iconImage");
    QVERIFY(icon && image);
    for (const qreal zoom : {1., 1.25, 1.5, 2.}) {
        host->setProperty("zoom", zoom);
        QTRY_COMPARE(image->property("status").toInt(), 1);
        const auto required = qCeil(20 * zoom * session.window->effectiveDevicePixelRatio());
        QTRY_VERIFY(image->property("sourceSize").toSize().width() >= required);
        if (supportsFloatingEffects(session.window)) {
            // Image.Ready precedes the native texture upload. Observe the
            // actual render resource, not just its CPU-side decoded status.
            QSize actual;
            QTRY_VERIFY2((actual = renderedTextureSize(session.window, image)).width() >= required,
                         qPrintable(QString::number(actual.width())));
        }
    }
    host->setVisible(false);
    QTRY_VERIFY(image->property("source").toUrl().isEmpty());
    host->setProperty("zoom", 1.);
    host->setVisible(true);
    QTRY_COMPARE(image->property("status").toInt(), 1);
    const auto reset = image->property("sourceSize").toSize().width();
    QVERIFY(reset >= 20 * session.window->effectiveDevicePixelRatio());
    QVERIFY(reset < 40 * session.window->effectiveDevicePixelRatio());
}

void ControlsUiTest::coverKeepsNativeResolutionUnderAncestorZoom()
{
    ControlsSession session;
    QVERIFY(session.create());
    if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
        QSKIP("Artwork sampling needs native RHI");
    QImage pattern(1024, 1024, QImage::Format_RGB32);
    for (int y = 0; y < pattern.height(); ++y)
        for (int x = 0; x < pattern.width(); ++x)
            pattern.setPixelColor(x, y,
                                  QColor((x / 8 % 2) * 255, (y / 8 % 2) * 255, (x / 12 % 2) * 255));
    const auto path = session.directory.filePath("cover-resolution.png");
    QVERIFY(pattern.save(path));
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
 width: 520; height: 200
 property real zoom: 1
 scale: zoom; transformOrigin: Item.TopLeft
 EchoCover { objectName: "zoomCover"; x: 32; y: 32; width: 100; height: 100 }
 // The reference shares EchoCover's device-grid alignment policy. EchoCover
 // parks its artwork surface on whole device pixels (round(100 x 1.25 x 1.25)
 // = 156, not 156.25), so an unsnapped Image would render the same content at
 // a 0.16% different scale and a high-frequency pattern reports that phase
 // drift as a large mean difference even though neither render is wrong.
 Item {
  objectName: "directHost"; x: 288; y: 32; width: 100; height: 100
  readonly property bool snapEnabled: EchoPixelSnap.enabled
  readonly property point snapScene: EchoPixelSnap.scenePosition
  readonly property real snapDpr: EchoPixelSnap.devicePixelRatio
  readonly property real snapDensityX: EchoPixelSnap.densityX
  readonly property real snapDensityY: EchoPixelSnap.densityY
  Image {
   objectName: "directCover"
   x: parent.snapEnabled ? (Math.round(parent.snapScene.x * parent.snapDpr) - parent.snapScene.x * parent.snapDpr) / parent.snapDensityX : 0
   y: parent.snapEnabled ? (Math.round(parent.snapScene.y * parent.snapDpr) - parent.snapScene.y * parent.snapDpr) / parent.snapDensityY : 0
   width: parent.snapEnabled ? Math.round(parent.width * parent.snapDensityX) / parent.snapDensityX : parent.width
   height: parent.snapEnabled ? Math.round(parent.height * parent.snapDensityY) / parent.snapDensityY : parent.height
   fillMode: Image.PreserveAspectCrop
  }
 }
})",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    host->setParentItem(session.window->contentItem());
    auto *cover = findVisual(host, "zoomCover");
    auto *direct = findVisual(host, "directCover");
    QVERIFY(cover && direct);
    cover->setProperty("source", QUrl::fromLocalFile(path));
    direct->setProperty("source", QUrl::fromLocalFile(path));
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    auto *image = findVisual(cover, "coverImage");
    QVERIFY(image);
    for (const qreal zoom : {1., 1.25, 1.5}) {
        host->setProperty("zoom", zoom);
        const auto needed = qCeil(100 * zoom * session.window->devicePixelRatio());
        QTRY_VERIFY(image->property("sourceSize").toSize().width() >= needed);
        direct->setProperty("sourceSize", image->property("sourceSize"));
        QTRY_COMPARE(direct->property("status").toInt(), 1);
        QQuickItem *effect = nullptr;
        QTRY_VERIFY((effect = findVisual(cover, "coverMaskEffect")));
        QCOMPARE(effect->property("image").value<QObject *>(), image);
        QVERIFY(!findVisual(cover, "coverCapture"));
        QSize texture;
        QTRY_VERIFY((texture = renderedTextureSize(session.window, image)).width() >= needed &&
                    texture.height() >= needed);
        // Compare sampling after the production artwork reveal reaches its
        // endpoint; an in-progress fade is not a resolution difference.
        QTRY_COMPARE(cover->property("revealOpacity").toReal(), 1.);
        const auto frame = session.window->grabWindow();
        const auto crop = [&](QQuickItem *item) {
            const auto r = item->mapRectToScene({10, 10, 80, 80});
            return frame.copy(QRect(qRound(r.x() * frame.devicePixelRatio()),
                                    qRound(r.y() * frame.devicePixelRatio()),
                                    qRound(r.width() * frame.devicePixelRatio()),
                                    qRound(r.height() * frame.devicePixelRatio())));
        };
        const auto masked = crop(cover), reference = crop(direct);
        QCOMPARE(masked.size(), reference.size());
        double error = 0;
        for (int y = 0; y < masked.height(); ++y)
            for (int x = 0; x < masked.width(); ++x)
                error += qAbs(qGray(masked.pixel(x, y)) - qGray(reference.pixel(x, y)));
        error /= masked.width() * masked.height();
        qInfo() << "Artwork DPR" << frame.devicePixelRatio() << "zoom" << zoom << "texture"
                << texture << "mean difference" << error;
        // Save before asserting: a failing zoom must still leave its pair on
        // disk for pixel-level diagnosis.
        const auto artifacts = qEnvironmentVariable("ECHO_COVER_CAPTURE_DIR");
        if (!artifacts.isEmpty()) {
            QDir().mkpath(artifacts);
            QVERIFY(masked.save(artifacts + QString("/masked-%1.png").arg(zoom)));
            QVERIFY(reference.save(artifacts + QString("/direct-%1.png").arg(zoom)));
        }
        QVERIFY2(error < 2., qPrintable(QString::number(error)));
    }
}

void ControlsUiTest::coverCropAndRoundedPixels()
{
    ControlsSession session;
    QVERIFY(session.create());
    if (session.window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
        QSKIP("Cover pixels require native RHI");
    QImage art(240, 120, QImage::Format_RGB32);
    art.fill(Qt::green);
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 240; ++x)
            if (x < 60 || x >= 180)
                art.setPixelColor(x, y, x < 60 ? Qt::red : Qt::blue);
    const auto path = session.directory.filePath("wide-cover.png");
    QVERIFY(art.save(path));
    QQmlComponent component(&session.engine);
    component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            Item {
                width: 720; height: 290
                property real zoom: 1
                Rectangle { anchors.fill: parent; color: "black" }
                EchoCover {
                    objectName: "coverProbe"
                    x: 400; y: 60; width: 100; height: 100
                    cornerRadius: circular ? width / 2 : 20; placeholderColor: "transparent"
                    scale: parent.zoom; transformOrigin: Item.TopLeft
                }
            }
        )",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    host->setParentItem(session.window->contentItem());
    auto *cover = findVisual(host, "coverProbe");
    QVERIFY(cover);
    cover->setProperty("source", QUrl::fromLocalFile(path));
    QTRY_COMPARE(cover->property("status").toInt(), int(1));
    for (const qreal scale : {1., 1.25}) {
        host->setProperty("zoom", scale);
        QTest::qWait(80);
        QTRY_COMPARE(cover->property("revealOpacity").toReal(), 1.);
        const auto frame = session.window->grabWindow();
        const qreal ratio = frame.devicePixelRatio();
        const auto pixel = [&](qreal x, qreal y) {
            const auto p = cover->mapToScene({x, y}) * ratio;
            return frame.pixelColor(qRound(p.x()), qRound(p.y()));
        };
        QCOMPARE(pixel(1, 1), QColor(Qt::black));
        QVERIFY2(pixel(5, 50).green() > 240 && pixel(5, 50).red() < 10,
                 "Rounded covers must preserve aspect crop without stretching the source texture");
        int partial = 0;
        const auto origin = cover->mapToScene({0, 0}) * ratio;
        for (int y = 0; y < qCeil(20 * scale * ratio); ++y)
            for (int x = 0; x < qCeil(20 * scale * ratio); ++x) {
                const auto p = frame.pixelColor(qRound(origin.x()) + x, qRound(origin.y()) + y);
                partial += p.green() > 20 && p.green() < 235;
            }
        qInfo() << "Cover partial edge pixels" << scale << partial;
        QVERIFY2(partial > 12, "Cover corners must retain antialias coverage");
        const auto captures = qEnvironmentVariable("ECHO_COVER_CAPTURE_DIR");
        if (!captures.isEmpty())
            QVERIFY(frame.save(captures + QString("/cover-%1.png").arg(scale)));
    }
    QPointer<QQuickItem> mask = findVisual(cover, "coverMaskEffect");
    QVERIFY(mask);
    cover->setProperty("circular", true);
    QTest::qWait(80);
    auto frame = session.window->grabWindow();
    const auto origin = cover->mapToScene({5, 5}) * frame.devicePixelRatio();
    QCOMPARE(frame.pixelColor(qRound(origin.x()), qRound(origin.y())), QColor(Qt::black));
    cover->setProperty("resourceActive", false);
    QTRY_VERIFY(mask.isNull());
    QTRY_COMPARE(cover->property("status").toInt(), int(0));
    cover->setProperty("resourceActive", true);
    QTRY_COMPARE(cover->property("status").toInt(), int(1));
    QTRY_VERIFY(findVisual(cover, "coverMaskEffect"));
}

void ControlsUiTest::clearActionIsOneUserEditButProgrammaticClearIsNot()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            Item {
                width: 320; height: 100
                EchoTextField {
                    objectName: "clearInputUnderTest"
                    x: 20; y: 20; width: 260
                    clearable: true
                    property string draft: ""
                    onTextEdited: draft = text
                }
            }
        )",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(host);
    host->setParentItem(session.window->contentItem());
    auto *field = findVisual(host, "clearInputUnderTest");
    QVERIFY(field);
    auto *clear = findVisual(field, "clearTextAction");
    QVERIFY(clear);
    QSignalSpy edited(field, SIGNAL(textEdited()));
    QSignalSpy cleared(field, SIGNAL(cleared()));
    for (const int echoMode : {0, 2}) {
        field->setProperty("echoMode", echoMode);
        field->setProperty("text", QStringLiteral("中文🙂Alpha"));
        QCOMPARE(edited.size(), 0);
        QCOMPARE(cleared.size(), 0);
        field->setProperty("readOnly", true);
        QVERIFY(!clear->isVisible());
        field->setProperty("readOnly", false);
        field->setEnabled(false);
        QVERIFY(!clear->isVisible());
        field->setEnabled(true);
        QTRY_VERIFY(clear->isVisible());
        QVERIFY(Test::prepareNativeInput(session.window));
        const auto point = clear->mapToScene({clear->width() / 2, clear->height() / 2}).toPoint();
        Test::moveNativePointer(session.window, point);
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(field->property("text").toString(), QString());
        QCOMPARE(field->property("draft").toString(), QString());
        QCOMPARE(edited.size(), 1);
        QCOMPARE(cleared.size(), 1);
        QVERIFY(field->hasActiveFocus());
        QVERIFY(!clear->isVisible());
        for (const auto key : QByteArray("AB"))
            QTest::keyClick(session.window, key);
        QTest::keyClick(session.window, Qt::Key_Backspace);
        QCOMPARE(field->property("text").toString(), QString("A"));
        QCOMPARE(field->property("draft").toString(), QString("A"));
        QCOMPARE(edited.size(), 4);
        edited.clear();
        cleared.clear();
        // Code-driven resets retain Qt's native, non-user-edit semantics.
        QVERIFY(QMetaObject::invokeMethod(field, "clear"));
        QCOMPARE(field->property("text").toString(), QString());
        QCOMPARE(field->property("draft").toString(), QString("A"));
        QCOMPARE(edited.size(), 0);
        QCOMPARE(cleared.size(), 0);
    }
}

void ControlsUiTest::boundedListAutoHeightSurvivesReopenAndVariableRows()
{
    ControlsSession session;
    QVERIFY(session.create());
    session.window->resize(900, 800);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Theme
            Item {
                id: host
                property var rows: [42, 87, 53]
                property string rowText: "中文 Latin fallback"
                property real footerHeight: 0
                property alias popup: dialog
                EchoDialog {
                    id: dialog
                    heading: "变高列表"
                    preferredWidth: 420
                    body: EchoBoundedListView {
                        id: list
                        objectName: "boundedTestList"
                        maximumViewportHeight: 280
                        model: dialog.visible ? host.rows : null
                        clip: true
                        reuseItems: true
                        cacheBuffer: 0
                        spacing: 7
                        topMargin: 2
                        bottomMargin: 2
                        footer: Rectangle {
                            width: list.width
                            height: host.footerHeight
                            color: Theme.floating.mutedSurface
                        }
                        delegate: Rectangle {
                            required property var modelData
                            objectName: "boundedRow"
                            width: list.width
                            height: Math.max(modelData, label.implicitHeight + 16)
                            color: Theme.floating.mutedSurface
                            Text {
                                id: label
                                x: 8; y: 8; width: parent.width - 16
                                text: host.rowText
                                font: Theme.font(12, Theme.regularWeight)
                                color: Theme.floating.text
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        )",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *host = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(host);
    host->setParentItem(session.window->contentItem());
    auto *popup = host->property("popup").value<QObject *>();
    QQuickItem *view = nullptr;
    QVERIFY(popup);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const auto scale : {1., 1.25}) {
            popup->setProperty("uiScale", scale);
            qreal height = 0;
            for (int cycle = 0; cycle < 4; ++cycle) {
                QVERIFY(QMetaObject::invokeMethod(popup, "open"));
                QTRY_VERIFY(popup->property("opened").toBool());
                QTRY_VERIFY((view = findVisual(session.window->contentItem(), "boundedTestList")));
                QTRY_COMPARE(view->property("count").toInt(), 3);
                QTRY_COMPARE(view->implicitHeight(), 200.);
                QTRY_COMPARE(view->height(), 200.);
                if (!cycle)
                    height = popup->property("height").toReal();
                QCOMPARE(popup->property("height").toReal(), height);
                QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                QTRY_VERIFY(!popup->property("visible").toBool());
            }
        }
    }
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY(popup->property("opened").toBool());
    // Same row count with different geometry must invalidate the previous extent.
    host->setProperty("rows", QVariantList{42, 120, 60});
    QTRY_COMPARE(view->implicitHeight(), 240.);
    host->setProperty("rows", QVariantList{42, 87, 53, 50});
    QTRY_COMPARE(view->implicitHeight(), 257.);
    host->setProperty("rows", QVariantList{});
    QTRY_COMPARE(view->implicitHeight(), 0.);
    host->setProperty("footerHeight", 44.);
    QTRY_COMPARE(view->implicitHeight(), 44.);
    host->setProperty("rows", QVariantList{42, 87, 53});
    QTRY_COMPARE(view->implicitHeight(), 244.);
    host->setProperty("footerHeight", 100.);
    QTRY_COMPARE(view->implicitHeight(), 280.);
    host->setProperty("footerHeight", 0.);
    QTRY_COMPARE(view->implicitHeight(), 200.);
    // A real Text reflows at narrow width and later returns to its original size.
    host->setProperty("rowText", QStringLiteral("中文 Latin 字体回退 ").repeated(25));
    popup->setProperty("preferredWidth", 240.);
    QTRY_COMPARE(view->implicitHeight(), 280.);
    popup->setProperty("preferredWidth", 420.);
    host->setProperty("rowText", QStringLiteral("中文 Latin fallback"));
    QTRY_COMPARE(view->implicitHeight(), 200.);
    QVariantList many;
    for (int i = 0; i < 1000; ++i)
        many.push_back(35 + (i % 5) * 14);
    host->setProperty("rows", many);
    QTRY_COMPARE(view->property("count").toInt(), 1000);
    QTRY_COMPARE(view->implicitHeight(), 280.);
    auto mounted = [&] {
        int count = 0;
        const auto items = view->property("contentItem").value<QQuickItem *>()->childItems();
        for (auto *item : items)
            count += item->objectName() == "boundedRow";
        return count;
    };
    QVERIFY(mounted() > 0 && mounted() < 30);
    view->setProperty("contentY", view->property("contentHeight").toReal() - view->height());
    QTest::qWait(100);
    QCOMPARE(view->implicitHeight(), 280.);
    QVERIFY(mounted() < 30);
    QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    QTRY_VERIFY(!popup->property("visible").toBool());
    host->setProperty("rows", QVariantList{42, 87, 53});
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_COMPARE(view->height(), 200.);
    QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    QTRY_VERIFY(!popup->property("visible").toBool());
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::progressClimaxTicksAndWaitPreview()
{
    ControlsSession session;
    QVERIFY(session.create("ProgressHarness.qml"));
    Test::moveNativePointer(session.window, {700, 140});
    auto *slider = session.item("previewProgress");
    QVERIFY(slider);
    QStandardItemModel marks;
    marks.setItemRoleNames({{Qt::UserRole + 1, "start"}, {Qt::UserRole + 2, "end"}});
    auto *row = new QStandardItem;
    row->setData(.25, Qt::UserRole + 1);
    row->setData(.75, Qt::UserRole + 2);
    marks.appendRow(row); // Rendering model, independent of upstream fixtures.
    session.root->setProperty("markerModel", QVariant::fromValue<QObject *>(&marks));
    session.root->setProperty("waiting", false);
    const auto capture = qEnvironmentVariable("ECHO_PROGRESS_PREVIEW_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1., 1.25}) {
            session.root->setProperty("uiScale", scale);
            QQuickItem *start = nullptr, *end = nullptr;
            QTRY_VERIFY((start = findVisual(slider, "progressClimaxStart-0")));
            QTRY_VERIFY((end = findVisual(slider, "progressClimaxEnd-0")));
            QCOMPARE(start->size(), QSizeF(2, 6));
            QCOMPARE(end->size(), QSizeF(2, 6));
            const auto track = slider->property("background").value<QQuickItem *>();
            QVERIFY(track);
            // Model fractions own logical marker centers; presentation can
            // move the rendered origin by at most half a device pixel.
            QVERIFY(qAbs(start->x() + 1 - .25 * track->width()) < .01);
            QVERIFY(qAbs(end->x() + 1 - .75 * track->width()) < .01);
            Test::FrameSpy committed(session.window);
            session.window->update();
            QTRY_VERIFY(!committed.isEmpty());
            const auto image = session.window->grabWindow();
            const auto ratio = image.width() / qreal(session.window->width());
            const auto inside = end->mapToScene({1, .5}) * ratio;
            const auto outside = end->mapToScene({8, .5}) * ratio;
            QVERIFY(image.pixelColor(inside.toPoint()) != image.pixelColor(outside.toPoint()));
            if (!capture.isEmpty())
                QVERIFY(
                    image.save(capture + QString("/ticks-%1-%2.png").arg(int(theme)).arg(scale)));
        }
    }
    row->setData(.25, Qt::UserRole + 2);
    QTRY_VERIFY(!findVisual(slider, "progressClimaxEnd-0")->isVisible());
    marks.clear();
    QTRY_VERIFY(!findVisual(slider, "progressClimaxStart-0"));
    session.root->setProperty("markerModel", QVariant::fromValue<QObject *>(nullptr));
    session.theme.setMode(ThemeStore::Light);
    session.root->setProperty("uiScale", 1.);
    session.root->setProperty("waiting", true);
    QTRY_VERIFY(findVisual(slider, "progressBusyOverlay"));
    if (!capture.isEmpty()) {
        // Export actual native frames. The preview is a test-only waiting
        // state, not evidence of a real network underrun.
        QElapsedTimer clock;
        clock.start();
        for (int frame = 0; frame < 120; ++frame) {
            if (frame == 90)
                session.root->setProperty("waiting", false);
            const auto wait = frame * 33 - clock.elapsed();
            if (wait > 0)
                QTest::qWait(int(wait));
            QVERIFY(session.window->grabWindow().save(
                capture + QString("/frame-%1.png").arg(frame, 3, 10, QChar('0'))));
        }
        QVERIFY(!findVisual(slider, "progressBusyOverlay"));
    }
    session.root->setProperty("markerModel", QVariant::fromValue<QObject *>(nullptr));
}

void ControlsUiTest::playPauseTransitionKeepsEndpointsAndInterrupts()
{
    ControlsSession session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            EchoIconButton {
                width: 38; height: 38; padding: 9
                animatePlayPause: true; glyph: "play"; text: "播放"
            }
        )",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *button = qobject_cast<QQuickItem *>(object.data());
    button->setParentItem(session.window->contentItem());
    button->setPosition({610, 170});
    auto *icon = findVisual(button, "playPauseIcon");
    QVERIFY(icon);
    auto *play = findVisual(icon, "playPausePlayIcon");
    auto *pause = findVisual(icon, "playPausePauseIcon");
    QVERIFY(play && pause);
    QTRY_VERIFY(icon->property("ready").toBool());
    QCOMPARE(icon->property("phase").toReal(), 0.);
    const auto capture = qEnvironmentVariable("ECHO_PLAY_PAUSE_ANIMATION_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1., 1.25}) {
            button->setScale(scale);
            QTRY_VERIFY(icon->property("ready").toBool());
            const auto frame = [&] {
                const auto image = session.window->grabWindow();
                const auto ratio = image.width() / qreal(session.window->width());
                const auto rect = button->mapRectToScene(button->boundingRect());
                return image.copy(
                    QRectF(rect.topLeft() * ratio, rect.size() * ratio).toAlignedRect());
            };
            const auto idle = frame();
            QSignalSpy phases(icon, SIGNAL(phaseChanged()));
            button->setProperty("glyph", "pause");
            QTRY_VERIFY(icon->property("transitioning").toBool());
            QVERIFY(phases.wait(1000));
            const auto phase = icon->property("phase").toReal();
            QVERIFY(phase > 0 && phase < 1);
            const auto middle = frame();
            QVERIFY(middle != idle);
            QTRY_VERIFY(!icon->property("transitioning").toBool());
            QCOMPARE(icon->property("phase").toReal(), 1.);
            QCOMPARE(pause->opacity(), 1.);
            QCOMPARE(pause->property("visualScale").toReal(), 1.);
            QCOMPARE(play->opacity(), 0.);
            const auto active = frame();
            QVERIFY(active != idle && active != middle);
            if (!capture.isEmpty()) {
                const auto name =
                    QString("/%1-%2").arg(theme == ThemeStore::Dark ? "dark" : "light").arg(scale);
                QVERIFY(idle.save(capture + name + "-play.png"));
                QVERIFY(middle.save(capture + name + "-transition.png"));
                QVERIFY(active.save(capture + name + "-pause.png"));
            }
            button->setProperty("glyph", "play");
            QTest::qWait(40);
            const auto reverse = icon->property("phase").toReal();
            button->setProperty("glyph", "pause");
            QVERIFY(qAbs(icon->property("phase").toReal() - reverse) < .05);
            QTRY_COMPARE(icon->property("phase").toReal(), 1.);
            button->setProperty("glyph", "play");
            session.theme.setMotionEnabled(false);
            QCOMPARE(icon->property("phase").toReal(), 0.);
            QVERIFY(!icon->property("transitioning").toBool());
            button->setProperty("glyph", "pause");
            QCOMPARE(icon->property("phase").toReal(), 1.);
            session.theme.setMotionEnabled(true);
            button->setProperty("glyph", "play");
            button->setVisible(false);
            QCOMPARE(icon->property("phase").toReal(), 0.);
            QVERIFY(!icon->property("transitioning").toBool());
            button->setVisible(true);
            QTRY_VERIFY(icon->property("ready").toBool());
            button->setProperty("glyph", "pause");
            session.window->showMinimized();
            QTRY_VERIFY(!icon->property("transitioning").toBool());
            QCOMPARE(icon->property("phase").toReal(), 1.);
            session.window->showNormal();
            QVERIFY(Test::prepareNativeInput(session.window));
            button->setProperty("glyph", "play");
            QTRY_COMPARE(icon->property("phase").toReal(), 0.);
        }
    }
    for (const bool playingBeforeUncover : {false, true}) {
        button->setProperty("iconCovered", true);
        QVERIFY(!icon->isVisible());
        button->setProperty("glyph", "play");
        QCOMPARE(icon->property("phase").toReal(), 0.);
        if (playingBeforeUncover)
            button->setProperty("glyph", "pause");
        button->setProperty("iconCovered", false);
        if (!playingBeforeUncover)
            button->setProperty("glyph", "pause");
        QCOMPARE(icon->property("phase").toReal(), 1.);
        QVERIFY(!icon->property("transitioning").toBool());
        button->setProperty("glyph", "play");
        QVERIFY(icon->property("transitioning").toBool());
        QTRY_COMPARE(icon->property("phase").toReal(), 0.);
    }
    QScopedPointer<QObject> initiallyPlaying(
        component.createWithInitialProperties({{"glyph", "pause"}}));
    QVERIFY(initiallyPlaying);
    auto *initialIcon =
        findVisual(qobject_cast<QQuickItem *>(initiallyPlaying.data()), "playPauseIcon");
    QVERIFY(initialIcon);
    QCOMPARE(initialIcon->property("phase").toReal(), 1.);
    QVERIFY(!initialIcon->property("transitioning").toBool());
    QVERIFY(warnings.isEmpty());
}

void ControlsUiTest::progressBusyRendersAndRetiresNativeAnimation()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQmlComponent component(&session.engine);
    component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            EchoSlider {
                width: 500; height: 24; padding: 0; from: 0; to: 100; value: 60
                progress: true; busy: true
            }
        )",
                      QUrl());
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *slider = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(slider);
    slider->setParentItem(session.window->contentItem());
    slider->setX(20);
    slider->setY(240);
    QVERIFY(!findVisual(slider, "sliderValueText"));
    QVERIFY(slider->setProperty("showValue", true));
    QPointer<QQuickItem> label = findVisual(slider, "sliderValueText");
    QVERIFY(label);
    QCOMPARE(label->property("text").toString(), QString("60"));
    QVERIFY(slider->setProperty("valueSuffix", "%"));
    QCOMPARE(label->property("text").toString(), QString("60%"));
    QVERIFY(slider->setProperty("orientation", Qt::Vertical));
    QTRY_VERIFY(label.isNull());
    QVERIFY(slider->setProperty("orientation", Qt::Horizontal));
    label = findVisual(slider, "sliderValueText");
    QVERIFY(label);
    QCOMPARE(label->property("text").toString(), QString("60%"));
    QVERIFY(slider->setProperty("showValue", false));
    QTRY_VERIFY(label.isNull());
    const auto capture = qEnvironmentVariable("ECHO_PROGRESS_BUSY_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1., 1.25}) {
            slider->setScale(scale);
            QTRY_VERIFY(findVisual(slider, "progressBusyOverlay"));
            auto *overlay = findVisual(slider, "progressBusyOverlay");
            auto *wave = findVisual(slider, "progressBusyWave");
            QVERIFY(overlay && wave);
            QCOMPARE(overlay->width(), 300.);
            QTRY_VERIFY(overlay->property("animating").toBool());
            const auto frame = [&] {
                const auto image = session.window->grabWindow();
                const auto dpr = image.width() / qreal(session.window->width());
                auto rect = overlay->mapRectToScene(overlay->boundingRect());
                return image.copy(QRectF(rect.topLeft() * dpr, rect.size() * dpr).toAlignedRect());
            };
            QImage first, second;
            bool changed = false;
            for (int attempt = 0; attempt < 6 && !changed; ++attempt) {
                first = frame();
                QTest::qWait(130);
                second = frame();
                changed = first != second;
            }
            QVERIFY2(changed, "Native rendered progress pixels must change over time");
            if (!capture.isEmpty()) {
                const auto name =
                    QString("/%1-%2").arg(theme == ThemeStore::Dark ? "dark" : "light").arg(scale);
                QVERIFY(first.save(capture + name + "-sweep-a.png"));
                QVERIFY(second.save(capture + name + "-sweep-b.png"));
            }
            session.theme.setMotionEnabled(false);
            QTRY_COMPARE(wave->width(), overlay->width());
            QCOMPARE(wave->x(), 0.);
            const auto initialOpacity = wave->opacity();
            QTest::qWait(350);
            QVERIFY(qAbs(wave->opacity() - initialOpacity) > .01);
            slider->setVisible(false);
            QTRY_VERIFY(!overlay->property("animating").toBool());
            const auto stoppedPhase = overlay->property("phase").toReal();
            const auto stoppedPulse = overlay->property("pulse").toReal();
            QTest::qWait(80);
            QCOMPARE(overlay->property("phase").toReal(), stoppedPhase);
            QCOMPARE(overlay->property("pulse").toReal(), stoppedPulse);
            slider->setVisible(true);
            session.window->showMinimized();
            QTRY_VERIFY(!overlay->property("animating").toBool());
            session.window->showNormal();
            QVERIFY(Test::prepareNativeInput(session.window));
            QTRY_VERIFY(overlay->property("animating").toBool());
            session.theme.setMotionEnabled(true);
            slider->setProperty("busy", false);
            QTRY_VERIFY(!findVisual(slider, "progressBusyOverlay"));
            // The range returns to its static accent and frees the animation.
            slider->setProperty("busy", true);
        }
    }
    slider->setProperty("progress", false);
    QTRY_VERIFY(!findVisual(slider, "progressBusyOverlay"));
}

void ControlsUiTest::sourcePauseKeepsComparableInkToPlay()
{
    ControlsSession session;
    QVERIFY(session.create());
    EchoIconImageProvider provider;
    const auto bounds = [](const QImage &image) {
        QRect ink;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(image.pixel(x, y)) >= 128)
                    ink |= QRect(x, y, 1, 1);
        return ink;
    };
    for (const int pixels : {40, 50}) {
        const auto play = provider.requestImage("play/ff000000", nullptr, {pixels, pixels});
        const auto pause = provider.requestImage("pause/ff000000", nullptr, {pixels, pixels});
        const auto oldPause =
            provider.requestImage("player-pause/ff000000", nullptr, {pixels, pixels});
        QVERIFY(!play.isNull() && !pause.isNull() && !oldPause.isNull());
        const auto a = bounds(play), b = bounds(pause), old = bounds(oldPause);
        qInfo() << "Play/pause/queue ink at" << pixels << a << b << old;
        QVERIFY(b.height() >= a.height() * .85);
        QVERIFY(b.width() >= a.width() * .9);
        QVERIFY(b.height() > old.height() && b.width() > old.width());
        QVERIFY(qAbs(b.center().y() - a.center().y()) <= 1);
    }
}

void ControlsUiTest::disabledIconHoverIsOptInAndNeverActivates()
{
    ControlsSession session;
    QVERIFY(session.create());
    auto *button = session.item("iconButton");
    QVERIFY(button);
    auto *background = button->property("background").value<QQuickItem *>();
    auto *icon = button->property("contentItem").value<QQuickItem *>();
    QVERIFY(background && icon);
    const auto backgroundAlpha = [&] {
        auto *paint = background->property("item").value<QObject *>();
        return paint ? paint->property("color").value<QColor>().alpha() : 0;
    };
    QSignalSpy clicks(button, SIGNAL(clicked()));
    const auto capture = qEnvironmentVariable("ECHO_DISABLED_HOVER_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const double zoom : {1., 1.25}) {
            button->setScale(zoom);
            button->setEnabled(false);
            button->setProperty("hoverWhenDisabled", false);
            Test::moveNativePointer(session.window, button->mapToScene({20, 18}).toPoint());
            QTRY_VERIFY(button->property("hovered").toBool());
            QCOMPARE(backgroundAlpha(), 0);
            const auto before = session.window->grabWindow();
            button->setProperty("hoverWhenDisabled", true);
            QTRY_VERIFY(button->property("hoverHighlighted").toBool());
            QTRY_VERIFY(backgroundAlpha() > 0);
            const auto after = session.window->grabWindow();
            const auto point = button->mapToScene({3, 18}) * after.devicePixelRatio();
            QVERIFY(before.pixelColor(point.toPoint()) != after.pixelColor(point.toPoint()));
            QCOMPARE(icon->opacity(), button->property("disabledOpacity").toReal());
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene({20, 18}).toPoint());
            QCOMPARE(clicks.size(), 0);
            if (!capture.isEmpty())
                QVERIFY(
                    after.save(capture + QString("/disabled-%1-%2.png").arg(int(mode)).arg(zoom)));
            // A login/modal shield disables an ancestor, not just this action.
            button->parentItem()->setEnabled(false);
            QTRY_VERIFY(!button->property("hoverHighlighted").toBool());
            QCOMPARE(backgroundAlpha(), 0);
            button->parentItem()->setEnabled(true);
        }
    }
}

void ControlsUiTest::shadowsReleaseTheirNativeMaterials()
{
    ControlsSession session;
    QVERIFY(session.create());
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
    id: testSurface
    width: 120
    height: 120
    EchoSurfaceShadow {
        objectName: "memoryShadow"
        anchors.fill: parent
        surface: testSurface
        blur: 24
        radius: 10
    }
})",
                      QUrl("memory-shadow.qml"));
    for (const bool attachToWindow : {false, true}) {
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(root.data());
        QVERIFY(item);
        if (attachToWindow)
            item->setParentItem(session.window->contentItem());
        auto *shadow = findVisual(item, "memoryShadow");
        QVERIFY(shadow);
        QTest::qWait(150);
        QList<QPointer<QQuickItem>> materials;
        for (auto *child :
             shadow->findChildren<QQuickItem *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (child->inherits("QQuickShaderEffect")) {
                materials.append(child);
                QVERIFY(child->parent() == shadow);
            }
        }
        QVERIFY(materials.size() >= 2); // Native default and the shared custom material.
        root.reset();
        QTRY_VERIFY(std::all_of(materials.cbegin(), materials.cend(),
                                [](const auto &material) { return material.isNull(); }));
    }
    QVERIFY(warnings.isEmpty());
}

void ControlsUiTest::sourceControlRolesKeepOrdinaryActionsAndLargeFormsDistinct()
{
    ControlsSession session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(QStringLiteral("ControlSizeHarness.qml")));
    const auto capture = qEnvironmentVariable("ECHO_CONTROL_SIZE_CAPTURE_DIR");
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const auto scale : {1.0, 1.25}) {
            session.root->setProperty("surfaceScale", scale);
            // Shared size roles: Small, Compact, Standard and Large.
            for (int role = 0; role < 4; ++role) {
                session.root->setProperty("role", role);
                const int height = QList<int>{28, 32, 36, 56}[role];
                for (const auto &name : {"sizedAction", "sizedSoftAction", "sizedField",
                                         "sizedSelect", "sizedNumber", "sizedDate"}) {
                    auto *control = session.item(name);
                    QVERIFY(control);
                    QTRY_COMPARE(control->height(), qreal(height));
                    const auto font = control->property("font").value<QFont>();
                    if (QString(name).contains("Action")) {
                        QCOMPARE(font.pixelSize(), role == 3 ? 15 : 12);
                        QCOMPARE(int(font.weight()), role == 3 ? 900 : 600);
                    } else {
                        QCOMPARE(font.pixelSize(), role == 3 ? 15 : role == 2 ? 13 : 12);
                        QCOMPARE(int(font.weight()), 500);
                    }
                }
                auto *header = session.item("sizedDrawerHeader");
                auto *close = findVisual(header, "drawerCloseButton");
                QVERIFY(close);
                QCOMPARE(close->size(), QSizeF(32, 32));
                QTRY_VERIFY(qAbs(close->mapToItem(header, {32, 0}).x() - (header->width() - 24)) <
                            0.5);
                if (!capture.isEmpty()) {
                    QVERIFY(QDir().mkpath(capture));
                    session.window->update();
                    QTest::qWait(60);
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/roles-%1-%2-%3.png")
                                      .arg(mode == ThemeStore::Light ? "light" : "dark")
                                      .arg(scale)
                                      .arg(role)));
                }
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::viewPoolResetIsCanceledWithOwner()
{
    ControlsSession session;
    QVERIFY(session.create());
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
 property var rows: ["before"]
 width: 200; height: 100
 ListView {
  id: view
  anchors.fill: parent
  model: parent.rows
  reuseItems: true
  EchoViewPoolGuard { targetView: view }
  delegate: Text { required property string modelData; text: modelData }
 }
})",
                      QUrl());
    QScopedPointer<QObject> owner(component.create());
    QVERIFY2(owner, qPrintable(component.errorString()));
    qobject_cast<QQuickItem *>(owner.data())->setParentItem(session.window->contentItem());
    owner->setProperty("rows", QStringList{"after"});
    // Retire before the deferred model-reset turn; work must share the owner lifetime.
    owner.reset();
    QTest::qWait(20);
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::contentHostKeepsItemAcrossTransientFactoryFlap()
{
    ControlsSession session;
    QVERIFY(session.create());
    QQuickItem native, swapped, other, coalesced;
    EchoMusic::EchoUiRetainedContentFactory factory;
    factory.setContent(&native);
    EchoMusic::EchoUiRetainedContentFactory replacement;
    replacement.setContent(&other);
    EchoMusic::EchoUiContentHost host;
    host.setParentItem(session.window->contentItem());
    host.setSize(QSizeF(120, 40));
    host.finishCreation();
    host.setFactory(&factory);
    QTRY_VERIFY(host.item());
    QQuickItem *const first = host.item();
    // refresh() detaches a registration (factory -> nullptr) and reattaches
    // the same cached factory before the queued reconcile runs; the soft
    // request in between must keep the live item instead of rebuilding it.
    host.setFactory(nullptr);
    host.setFactory(&factory);
    QTest::qWait(1);
    QCOMPARE(host.item(), first);
    // The queued reconcile OR-merges rebuild flags: a soft request that
    // joins a pending hard one must not downgrade it back to a keep, even
    // though the last writer is soft and the factory built the live item.
    factory.setContent(&coalesced);
    host.setFactory(nullptr);
    host.setFactory(&factory);
    QTest::qWait(1);
    QVERIFY(host.item() && host.item() != first);
    // Content changes on the same factory still request a hard rebuild.
    factory.setContent(&swapped);
    QTRY_VERIFY(host.item() && host.item() != first);
    QQuickItem *const second = host.item();
    // A genuinely different factory rebuilds even on a soft request.
    host.setFactory(&replacement);
    QTRY_VERIFY(host.item() && host.item() != second);
    QVERIFY(host.errorMessage().isEmpty());
}
