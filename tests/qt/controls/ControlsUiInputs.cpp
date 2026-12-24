#include "ControlsUiTest.h"
#include "ControlsUiTestFixture.h"
#include <QClipboard>
#include <QContextMenuEvent>
#include <QQuickImageProvider>

void ControlsUiTest::textEditingMenusShareStyleActionsAndLifetime()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: host; visible: true; width: 760; height: 680; color: Theme.main
 property real zoom: 1
 Item {
  width: parent.width / scale; height: parent.height / scale
  scale: host.zoom; transformOrigin: Item.TopLeft
  EchoTextField { objectName: "field"; x: 24; y: 24; width: 260; text: "中文 input" }
  EchoTextArea { objectName: "area"; x: 24; y: 80; width: 260; height: 100; text: "第一行\nsecond" }
  EchoTextField { objectName: "password"; x: 24; y: 200; width: 260; text: "secret"; echoMode: TextInput.Password }
  EchoTextField { objectName: "readonly"; x: 24; y: 250; width: 260; text: "只读"; readOnly: true }
  EchoSpinBox { objectName: "spin"; x: 24; y: 300; value: 25; to: 100 }
  EchoSelect { objectName: "select"; x: 24; y: 360; width: 260; filterable: true; model: ["one", "two"] }
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    QVERIFY(!session.root->findChild<QObject *>("textEditingMenu"));
    const auto clipboard = QGuiApplication::clipboard()->text();
    const auto restoreClipboard =
        qScopeGuard([&] { QGuiApplication::clipboard()->setText(clipboard); });
    auto request = [&](QQuickItem *editor,
                       QContextMenuEvent::Reason reason = QContextMenuEvent::Mouse) {
        editor->forceActiveFocus();
        const auto point = editor->mapToScene({16, 16}).toPoint();
        QContextMenuEvent event(reason, point, session.window->mapToGlobal(point));
        QCoreApplication::sendEvent(session.window, &event);
    };
    auto trigger = [&](QObject *menu, const char *name) {
        auto *action = menu->findChild<QObject *>(QString::fromLatin1(name));
        return action && action->property("enabled").toBool() &&
               QMetaObject::invokeMethod(action, "trigger");
    };
    auto close = [&](QPointer<QObject> menu) {
        if (menu)
            QMetaObject::invokeMethod(menu, "close");
        return QTest::qWaitFor([&] { return menu.isNull(); });
    };
    auto *field = session.item("field");
    QVERIFY(field);
    const auto captures = qEnvironmentVariable("ECHO_EDIT_MENU_CAPTURES");
    for (const auto &mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
        session.theme.setMode(mode == "dark" ? ThemeStore::Dark : ThemeStore::Light);
        for (const auto zoom : {1., 1.25}) {
            session.root->setProperty("zoom", zoom);
            request(field);
            QPointer<QObject> menu;
            QTRY_VERIFY((menu = session.root->findChild<QObject *>("textEditingMenu")));
            QTRY_VERIFY(menu->property("opened").toBool());
            QCOMPARE(menu->property("popupType").toInt(), 0);
            auto *menuContent = menu->property("contentItem").value<QQuickItem *>();
            QVERIFY(menuContent);
            QCOMPARE(menuContent->window(), session.window);
            QCOMPARE(menu->property("uiScale").toReal(), zoom);
            QCOMPARE(menu->property("count").toInt(), 9);
            auto *background = menu->property("background").value<QQuickItem *>();
            QVERIFY(background);
            QVERIFY(background->property("radius").toReal() > 0);
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                auto *content = menu->property("contentItem").value<QQuickItem *>();
                QVERIFY(content && content->window() == session.window);
                QTest::qWait(100);
                QVERIFY(content->window()->grabWindow().save(captures + "/" + mode + "-" +
                                                             QString::number(zoom) + ".png"));
            }
            QVERIFY(trigger(menu, "textMenuSelectAll"));
            QCOMPARE(field->property("selectedText").toString(), QStringLiteral("中文 input"));
            QVERIFY(trigger(menu, "textMenuCopy"));
            QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("中文 input"));
            QVERIFY(close(menu));
        }
    }
    for (const auto &name :
         {QStringLiteral("field"), QStringLiteral("area"), QStringLiteral("numberInputField"),
          QStringLiteral("selectSearchInput")}) {
        auto *editor = session.item(name);
        QVERIFY(editor);
        request(editor, QContextMenuEvent::Keyboard);
        QPointer<QObject> menu;
        QTRY_VERIFY((menu = session.root->findChild<QObject *>("textEditingMenu")));
        const auto original = editor->property("text").toString();
        QVERIFY(trigger(menu, "textMenuSelectAll"));
        QGuiApplication::clipboard()->setText(name == "numberInputField" ? "42" : "替换 paste");
        QVERIFY(trigger(menu, "textMenuPaste"));
        QCOMPARE(editor->property("text").toString(), QGuiApplication::clipboard()->text());
        QVERIFY(trigger(menu, "textMenuUndo"));
        QCOMPARE(editor->property("text").toString(), original);
        QVERIFY(trigger(menu, "textMenuRedo"));
        QCOMPARE(editor->property("text").toString(), QGuiApplication::clipboard()->text());
        QVERIFY(trigger(menu, "textMenuSelectAll"));
        QVERIFY(trigger(menu, "textMenuDelete"));
        QCOMPARE(editor->property("text").toString(), QString());
        QVERIFY(close(menu));
    }
    if (auto *options = session.item("select")->property("popup").value<QObject *>())
        QMetaObject::invokeMethod(options, "close");
    for (const auto &name : {QStringLiteral("readonly"), QStringLiteral("password")}) {
        auto *editor = session.item(name);
        QVERIFY(editor);
        request(editor);
        QPointer<QObject> menu;
        QTRY_VERIFY((menu = session.root->findChild<QObject *>("textEditingMenu")));
        QVERIFY(trigger(menu, "textMenuSelectAll"));
        if (name == "readonly") {
            QVERIFY(!menu->findChild<QObject *>("textMenuCut")->property("enabled").toBool());
            QVERIFY(!menu->findChild<QObject *>("textMenuPaste")->property("enabled").toBool());
            QVERIFY(!menu->findChild<QObject *>("textMenuDelete")->property("enabled").toBool());
        } else {
            QGuiApplication::clipboard()->setText("sentinel");
            auto *copy = menu->findChild<QObject *>("textMenuCopy");
            QVERIFY(copy);
            QMetaObject::invokeMethod(copy, "trigger");
            QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("sentinel"));
        }
        QVERIFY(close(menu));
    }
    // Exercise a real menu-row press: a numeric draft must
    // not be committed by the editor's outside-press observer before Paste.
    auto *number = session.item("numberInputField");
    QVERIFY(number);
    number->forceActiveFocus();
    number->setProperty("text", "35");
    request(number);
    QPointer<QObject> itemMenu;
    QTRY_VERIFY((itemMenu = session.root->findChild<QObject *>("textEditingMenu")));
    QTRY_VERIFY(itemMenu->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(number, "selectAll"));
    QGuiApplication::clipboard()->setText("42");
    auto *paste = itemMenu->findChild<QObject *>("textMenuPaste");
    auto *content = itemMenu->property("contentItem").value<QQuickItem *>();
    QVERIFY(content && paste);
    std::function<QQuickItem *(QQuickItem *)> findAction = [&](QQuickItem *item) -> QQuickItem * {
        if (item->property("action").value<QObject *>() == paste)
            return item;
        for (auto *child : item->childItems())
            if (auto *match = findAction(child))
                return match;
        return nullptr;
    };
    QPointer<QQuickItem> pasteRow;
    QTRY_VERIFY(itemMenu && (pasteRow = findAction(content)) && pasteRow->window());
    QTest::mouseClick(pasteRow->window(), Qt::LeftButton, Qt::NoModifier,
                      pasteRow->mapToScene(pasteRow->boundingRect().center()).toPoint());
    QTRY_COMPARE(number->property("text").toString(), QStringLiteral("42"));
    QTRY_VERIFY(itemMenu.isNull());
    QVERIFY(number->hasActiveFocus());
    request(field);
    QPointer<QObject> menu;
    QTRY_VERIFY((menu = session.root->findChild<QObject *>("textEditingMenu")));
    field->setVisible(false);
    QTRY_VERIFY(menu.isNull());
    field->setVisible(true);
    request(field);
    QTRY_VERIFY((menu = session.root->findChild<QObject *>("textEditingMenu")));
    session.window->hide();
    QTRY_VERIFY(menu.isNull());
    QCOMPARE(warnings.count(), 0);
}

void ControlsUiTest::colorFeedbackDoesNotReenterThemeTransition()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    session.theme.setMode(ThemeStore::Light);
    session.theme.setMotionEnabled(true);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: host; visible: true; width: 400; height: 220; color: Theme.main
 property bool feedback: false
 EchoInputBackground {
  objectName: "inputSurface"; width: 150; height: 40; x: 20; y: 20
  focused: host.feedback
  property color expectedColor: Theme.mix(baseColor, colors.tone, focused ? .07 : .05)
 }
 EchoActionBackground {
  objectName: "actionSurface"; width: 150; height: 40; x: 20; y: 80
  highlighted: host.feedback
  property color expectedColor: highlighted ? colors.hover : colors.mutedSurface
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    auto *input = session.item("inputSurface");
    auto *action = session.item("actionSurface");
    QVERIFY(input && action);
    auto *feedback = action->findChild<QObject *>("actionColorFeedback");
    QVERIFY(feedback);
    QSignalSpy localRuns(feedback, SIGNAL(runningChanged(bool)));
    QVERIFY(localRuns.isValid());
    for (int i = 0; i < 8; ++i) {
        session.theme.setMode(i % 2 ? ThemeStore::Light : ThemeStore::Dark);
        QVERIFY2(session.theme.colorTransitionActive(),
                 qPrintable(QString("round=%1 mode=%2 dark=%3 motion=%4 visible=%5")
                                .arg(i)
                                .arg(session.theme.mode())
                                .arg(session.theme.dark())
                                .arg(session.theme.motionEnabled())
                                .arg(session.window->isVisible())));
        QTest::qWait(40);
        // Leave a theme tick due without dispatching it. Starting a local
        // Behavior here must not flush that tick inside its color binding.
        QTest::qSleep(25);
        session.root->setProperty("feedback", i % 2 == 0);
        QCOMPARE(input->property("color"), input->property("expectedColor"));
        QCOMPARE(action->property("color"), action->property("expectedColor"));
        QCOMPARE(localRuns.count(), 0);
        QTRY_VERIFY(!session.theme.colorTransitionActive());
        QCOMPARE(localRuns.count(), 0);
    }
    QTRY_VERIFY(!session.theme.colorTransitionActive());
    session.root->setProperty("feedback", false);
    QTRY_COMPARE(action->property("color"), action->property("expectedColor"));
    session.root->setProperty("feedback", true);
    // Ordinary feedback must still interpolate, rather than snap globally.
    QVERIFY(action->property("color") != action->property("expectedColor"));
    QTest::qWait(40);
    const auto middle = action->property("color").value<QColor>();
    QVERIFY(middle.alphaF() > .05 && middle.alphaF() < .10);
    const auto frame = session.window->grabWindow();
    QVERIFY(!frame.isNull());
    const auto pixel =
        frame.pixelColor(qRound(95 * frame.width() / 400.), qRound(100 * frame.height() / 220.));
    const auto background = qGray(session.window->color().rgb());
    QVERIFY(qGray(pixel.rgb()) > qRound(background * .90));
    QVERIFY(qGray(pixel.rgb()) < qRound(background * .95));
    const auto capture = qEnvironmentVariable("ECHO_COLOR_FEEDBACK_CAPTURE");
    if (!capture.isEmpty()) {
        QVERIFY(frame.save(capture));
    }
    session.window->hide();
    QTRY_COMPARE(action->property("color"), action->property("expectedColor"));
    session.window->show();
    session.root->setProperty("feedback", false);
    session.theme.setMotionEnabled(false);
    QTRY_COMPARE(action->property("color"), action->property("expectedColor"));
    session.root->setProperty("feedback", true);
    QCOMPARE(action->property("color"), action->property("expectedColor"));
    QCOMPARE(warnings.count(), 0);
}

void ControlsUiTest::continuousAngleWheelPreservesDistanceAndPixelInput()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
Window {
 visible: true; width: 600; height: 450
 Flickable {
  objectName: "wheelView"; anchors.fill: parent
  contentHeight: 30000; contentWidth: width; boundsBehavior: Flickable.StopAtBounds
  ScrollBar.vertical: EchoScrollBar {}
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    auto *view = session.root->findChild<QQuickItem *>("wheelView");
    QVERIFY(view);
    auto *wheel = qobject_cast<EchoWheelScrollAttached *>(
        qmlAttachedPropertiesObject<EchoWheelScroll>(view, false));
    QVERIFY(wheel);
    const auto originalPreference =
        QGuiApplication::styleHints()->accessibility()->motionPreference();
    const auto restoreMotion = qScopeGuard([&] { notifyMotionPreference(originalPreference); });
    QVERIFY(notifyMotionPreference(Qt::MotionPreference::NoPreference));
    QTest::qWait(150); // Finish initial window/attached-scrollbar polish.
    auto send = [&](QPoint pixel, int angle, Qt::ScrollPhase phase = Qt::NoScrollPhase,
                    Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        const QPointF point(200, 200);
        QWheelEvent event(point, session.window->mapToGlobal(point.toPoint()), pixel,
                          QPoint(0, angle), Qt::NoButton, modifiers, phase, false,
                          pixel.isNull() ? Qt::MouseEventNotSynthesized
                                         : Qt::MouseEventSynthesizedBySystem);
        static ulong timestamp = 1000;
        event.setTimestamp(timestamp += 16);
        QCoreApplication::sendEvent(session.window, &event);
    };
    const qreal step = QGuiApplication::styleHints()->wheelScrollLines() * 24;
    for (int interval : {0, 16, 33, 100}) {
        view->setProperty("contentY", 1000.);
        for (int i = 0; i < 20; ++i) {
            send({}, -120);
            if (i == 10)
                view->setProperty("contentHeight", interval == 16 ? 31000. : 30000.);
            if (interval)
                QTest::qWait(interval);
        }
        QTRY_VERIFY(!wheel->running());
        QVERIFY2(qAbs(view->property("contentY").toReal() - (1000 + 20 * step)) < 0.1,
                 qPrintable(QString::number(view->property("contentY").toReal())));
        qInfo() << "wheel interval" << interval << "distance"
                << view->property("contentY").toReal() - 1000;
    }
    view->setProperty("contentY", 1000.);
    for (int i = 0; i < 8; ++i)
        send({}, -15);
    QTRY_VERIFY(!wheel->running());
    QVERIFY(qAbs(view->property("contentY").toReal() - 1000 - step) < 0.1);
    auto *hints = QGuiApplication::styleHints();
    const int originalLines = hints->wheelScrollLines();
    const auto restoreLines =
        qScopeGuard([hints, originalLines] { hints->setWheelScrollLines(originalLines); });
    hints->setWheelScrollLines(5);
    view->setProperty("contentY", 1000.);
    send({}, -120);
    QTRY_VERIFY(!wheel->running());
    QVERIFY(qAbs(view->property("contentY").toReal() - 1120) < 0.1);
    hints->setWheelScrollLines(originalLines);
    send({}, -120);
    QTest::qWait(25);
    const auto beforeReverse = view->property("contentY").toReal();
    send({}, 120);
    QTRY_VERIFY(!wheel->running());
    QVERIFY(qAbs(view->property("contentY").toReal() - beforeReverse + step) < 0.1);
    const auto beforeCtrl = view->property("contentY").toReal();
    send({}, -120, Qt::NoScrollPhase, Qt::ControlModifier);
    QTest::qWait(150);
    QCOMPARE(view->property("contentY").toReal(), beforeCtrl);
    view->setProperty("contentY", 10.);
    send({}, 120);
    QTRY_VERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 0.);
    view->setProperty("contentY", 1000.);
    QSignalSpy movement(view, SIGNAL(movementStarted()));
    send({}, 0, Qt::ScrollBegin);
    for (int i = 0; i < 3; ++i)
        send(QPoint(0, -40), -80, Qt::ScrollUpdate);
    QTRY_VERIFY(view->property("contentY").toReal() > 1000);
    QVERIFY(movement.count() > 0);
    QVERIFY(!wheel->running());
    send({}, 0, Qt::ScrollEnd);
    send({}, -120);
    QVERIFY(wheel->running());
    view->setVisible(false);
    QVERIFY(!wheel->running());
    view->setVisible(true);
    send({}, -120);
    QVERIFY(wheel->running());
    session.window->hide();
    QVERIFY(!wheel->running());
}

void ControlsUiTest::wheelCancellationAndMotionPreferences()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
Window { visible: true; width: 600; height: 450
 Flickable { objectName: "wheelView"; anchors.fill: parent; contentWidth: width; contentHeight: 30000
  boundsBehavior: Flickable.StopAtBounds
  ScrollBar.vertical: EchoScrollBar {}
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    auto *view = session.item("wheelView");
    QVERIFY(view);
    auto *wheel = qobject_cast<EchoWheelScrollAttached *>(
        qmlAttachedPropertiesObject<EchoWheelScroll>(view, false));
    QVERIFY(wheel);
    const auto originalPreference =
        QGuiApplication::styleHints()->accessibility()->motionPreference();
    const auto restore = qScopeGuard([&] { notifyMotionPreference(originalPreference); });
    QVERIFY(notifyMotionPreference(Qt::MotionPreference::NoPreference));
    QTest::qWait(100);
    ulong timestamp = 1000;
    const auto send = [&] {
        const QPointF point(200, 200);
        QWheelEvent event(point, session.window->mapToGlobal(point.toPoint()), {}, {0, -120},
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        event.setTimestamp(timestamp += 20);
        QCoreApplication::sendEvent(session.window, &event);
    };
    const auto step = QGuiApplication::styleHints()->wheelScrollLines() * 24;
    view->setProperty("contentY", 1000.);
    send();
    QVERIFY(wheel->running());
    QTest::qWait(25);
    view->setProperty("interactive", false);
    const auto stopped = view->property("contentY").toReal();
    QVERIFY(!wheel->running());
    QTest::qWait(180);
    QCOMPARE(view->property("contentY").toReal(), stopped);
    view->setProperty("interactive", true);
    QVERIFY(!wheel->running());
    view->setProperty("contentY", 1000.);
    send();
    QVERIFY(wheel->running());
    QTest::qWait(25);
    session.theme.setMotionEnabled(false);
    QVERIFY(!wheel->motionEnabled());
    QVERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + step);
    send();
    QVERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + 2 * step);
    session.theme.setMotionEnabled(true);
    send();
    QVERIFY(wheel->running());
    QVERIFY(notifyMotionPreference(Qt::MotionPreference::ReducedMotion));
    QVERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + 3 * step);
    send();
    QVERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + 4 * step);
    QSignalSpy handled(wheel, &EchoWheelScrollAttached::discreteWheelHandled);
    QVERIFY(wheel->scrollBy(-step));
    QCOMPARE(handled.size(), 0);
    send();
    QCOMPARE(handled.size(), 1);
    view->setProperty("contentY", view->property("contentHeight").toReal() - view->height());
    send();
    QCOMPARE(handled.size(), 1);
    view->setProperty("contentY", 1000. + 4 * step);
    QVERIFY(notifyMotionPreference(Qt::MotionPreference::NoPreference));
    send();
    QVERIFY(wheel->running());
    QTRY_VERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + 5 * step);
}

void ControlsUiTest::pageWheelRegionsPreserveNativeEvents()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
Window { id: host; visible: true; width: 600; height: 450
 property int childWheels: 0
 EchoPageScrollContainer {
  id: page; anchors.fill: parent; scrollView: flick; stickyHeaders: [header]
  Flickable {
   id: flick; objectName: "wheelView"; x: 40; width: parent.width - 80; height: parent.height
   contentWidth: width; contentHeight: 30000; topMargin: 60; boundsBehavior: Flickable.StopAtBounds
   ScrollBar.vertical: EchoPageScrollBar { view: flick; container: page }
  }
  EchoPageStickyHeader { id: header; container: page; height: 60
   MouseArea { width: 80; height: parent.height; onWheel: event => { host.childWheels++; event.accepted = true; } }
  }
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    auto *view = session.item("wheelView");
    QVERIFY(view);
    auto *wheel = qobject_cast<EchoWheelScrollAttached *>(
        qmlAttachedPropertiesObject<EchoWheelScroll>(view, false));
    QVERIFY(wheel);
    WheelRecorder recorder;
    view->installEventFilter(&recorder);
    ulong timestamp = 5000;
    const auto send = [&](QPointF position, QPoint pixel, QPoint angle, Qt::ScrollPhase phase,
                          Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWheelEvent event(position, session.window->mapToGlobal(position.toPoint()), pixel, angle,
                          Qt::NoButton, modifiers, phase, true, Qt::MouseEventSynthesizedBySystem);
        event.setTimestamp(timestamp += 20);
        QCoreApplication::sendEvent(session.window, &event);
    };
    QTest::qWait(100);
    const auto step = QGuiApplication::styleHints()->wheelScrollLines() * 24;
    for (const auto &position :
         {QPointF(200, 180), QPointF(200, 20), QPointF(15, 180), QPointF(585, 180)}) {
        QMetaObject::invokeMethod(view, "cancelFlick");
        view->setProperty("contentY", 1000.);
        recorder.records.clear();
        send(position, {}, {0, -120}, Qt::NoScrollPhase);
        QCOMPARE(recorder.records.size(), 1);
        QTRY_VERIFY(!wheel->running());
        QCOMPARE(view->property("contentY").toReal(), 1000. + step);
        view->setProperty("contentY", 1000.);
        recorder.records.clear();
        QSignalSpy movement(view, SIGNAL(movementStarted()));
        send(position, {}, {}, Qt::ScrollBegin);
        for (int i = 0; i < 3; ++i)
            send(position, {0, -40}, {0, -80}, Qt::ScrollUpdate);
        send(position, {0, -20}, {0, -40}, Qt::ScrollMomentum);
        send(position, {}, {}, Qt::ScrollEnd);
        QCOMPARE(recorder.records.size(), 6);
        QCOMPARE(recorder.records.first().phase, Qt::ScrollBegin);
        QCOMPARE(recorder.records.at(1).pixel, QPoint(0, -40));
        QCOMPARE(recorder.records.at(1).angle, QPoint(0, -80));
        QCOMPARE(recorder.records.at(1).phase, Qt::ScrollUpdate);
        QCOMPARE(recorder.records.at(1).timestamp, quint64(timestamp - 80));
        QCOMPARE(recorder.records.at(1).inverted, true);
        QCOMPARE(recorder.records.at(1).source, Qt::MouseEventSynthesizedBySystem);
        QCOMPARE(recorder.records.at(1).device, QPointingDevice::primaryPointingDevice());
        QCOMPARE(recorder.records.at(4).phase, Qt::ScrollMomentum);
        QCOMPARE(recorder.records.last().phase, Qt::ScrollEnd);
        QVERIFY(!wheel->running());
        QVERIFY(!movement.isEmpty());
        QVERIFY(view->property("contentY").toReal() > 1000.);
        QMetaObject::invokeMethod(view, "cancelFlick");
        view->setProperty("contentY", 1000.);
        recorder.records.clear();
        // Angle-only events with a phase must also follow native Flickable.
        send(position, {}, {}, Qt::ScrollBegin);
        send(position, {}, {0, -120}, Qt::ScrollUpdate);
        QCOMPARE(recorder.records.size(), 2);
        QCOMPARE(recorder.records.last().phase, Qt::ScrollUpdate);
        QVERIFY(!wheel->running());
        send(position, {}, {}, Qt::ScrollEnd);
        QMetaObject::invokeMethod(view, "cancelFlick");
    }
    recorder.records.clear();
    view->setProperty("contentY", 1000.);
    send({30, 20}, {}, {0, -120}, Qt::NoScrollPhase);
    QCOMPARE(session.root->property("childWheels").toInt(), 1);
    QVERIFY(recorder.records.isEmpty());
    QCOMPARE(view->property("contentY").toReal(), 1000.);
    send({200, 20}, {}, {0, -120}, Qt::NoScrollPhase, Qt::ControlModifier);
    send({200, 20}, {-40, 0}, {-120, 0}, Qt::ScrollUpdate);
    QVERIFY(recorder.records.isEmpty());
    // Page and scrollbar bindings must agree when the app disables motion.
    session.theme.setMotionEnabled(false);
    QVERIFY(!wheel->motionEnabled());
    send({200, 20}, {}, {0, -120}, Qt::NoScrollPhase);
    QVERIFY(!wheel->running());
    QCOMPARE(view->property("contentY").toReal(), 1000. + step);
}

void ControlsUiTest::imageDensityTracksScaleWithoutTrackingScroll()
{
    QQuickWindow window;
    QQuickItem parent(window.contentItem());
    QQuickItem item(&parent);
    item.setSize({178, 178});
    EchoImageMetrics metrics;
    metrics.setItem(&item);
    metrics.setSource(QUrl("https://imgessl.kugou.com/custom/240/20210507/art.jpg"));
    parent.setScale(2);
    item.setScale(1.25);
    const auto required = qCeil(178 * 2 * 1.25 * window.effectiveDevicePixelRatio());
    QVERIFY(metrics.pixelSize().width() >= required);
    QVERIFY(metrics.resolvedSource().path().contains("/800/") ||
            metrics.resolvedSource().path().contains("/1600/"));
    const auto full = metrics.pixelSize();
    QSignalSpy density(&metrics, &EchoImageMetrics::metricsChanged);
    parent.setPosition({120, -4000});
    item.setPosition({40, 80});
    QCOMPARE(density.size(), 0); // Scrolling does not drive artwork resolution work.
    item.setScale(.1);
    QCOMPARE(metrics.pixelSize(), full); // Collapsing keeps the loaded high-water copy.
    const QUrl signedArtwork("https://imgessl.kugou.com/custom/240/date/art.jpg?sig=keep");
    metrics.setSource(signedArtwork);
    QCOMPARE(metrics.resolvedSource(), signedArtwork);
    const QUrl foreign("https://images.example/custom/240/date/a%2Fb.jpg?size=240&sig=keep");
    metrics.setSource(foreign);
    QCOMPARE(metrics.resolvedSource(), foreign);
    const auto file = QUrl::fromLocalFile("/tmp/a-{size}.png");
    metrics.setSource(file);
    QCOMPARE(metrics.resolvedSource(), file);
    QQuickItem thumbnail(window.contentItem());
    thumbnail.setSize({48, 48});
    EchoImageMetrics small;
    small.setItem(&thumbnail);
    small.setSource(QUrl("https://imge.kugou.com/stdmusic/1600/date/art.jpg"));
    QCOMPARE(small.resolvedSource(), QUrl("https://imge.kugou.com/stdmusic/100/date/art.jpg"));
    small.setSource(QUrl("http://c1.kgimg.com/custom/1600/date/art.png"));
    QCOMPARE(small.resolvedSource(), QUrl("http://c1.kgimg.com/custom/100/date/art.png"));
    small.setSource(QUrl("https://singerimg.kugou.com/uploadpic/softhead/1600/date/art.jpg"));
    QCOMPARE(small.resolvedSource(),
             QUrl("https://singerimg.kugou.com/uploadpic/softhead/100/date/art.jpg"));
    const QUrl signedAvatar(
        "https://singerimg.kugou.com/uploadpic/softhead/1600/date/art.jpg?sig=keep");
    small.setSource(signedAvatar);
    QCOMPARE(small.resolvedSource(), signedAvatar);
    const QUrl signedLarge("https://imge.kugou.com/stdmusic/1600/date/art.jpg?sig=keep");
    small.setSource(signedLarge);
    QCOMPARE(small.resolvedSource(), signedLarge);
    const QUrl unknownLarge("https://images.example/stdmusic/1600/date/art.jpg");
    small.setSource(unknownLarge);
    QCOMPARE(small.resolvedSource(), unknownLarge);
    small.setSource(QUrl("https://imge.kugou.com/stdmusic/1600/date/art.jpg"));
    small.setMinimumSize({380, 380});
    QVERIFY(!small.resolvedSource().path().contains(
        "/240/")); // Playback still reserves its full destination density.
    metrics.setActive(false);
    QVERIFY(metrics.resolvedSource().isEmpty());
    QVERIFY(metrics.pixelSize().isEmpty());
    parent.setScale(4);
    metrics.setActive(true);
    QVERIFY(metrics.pixelSize().width() < full.width()); // Fresh active cycle resets the peak.
    parent.setScale(1.25);
    item.setScale(1);
    item.setSize({56, 56});
    EchoImageMetrics transition;
    transition.setItem(&item);
    transition.setMinimumSize({380, 380});
    QVERIFY(transition.decodeSize().width() >= 380 * 1.25 * window.effectiveDevicePixelRatio());
    QVERIFY(transition.pixelSize().width() < transition.decodeSize().width());
    transition.setActive(false);
    QVERIFY(transition.pixelSize().isEmpty());
    QVERIFY(transition.decodeSize().isEmpty());
}

void ControlsUiTest::imageRequestsCoalesceLayoutAndRetireSynchronously()
{
    QQuickItem item;
    EchoImageMetrics metrics;
    metrics.setDeferRequests(true);
    metrics.setItem(&item);
    const QUrl first("https://imge.kugou.com/stdmusic/1600/date/first.jpg");
    const QUrl second("https://imge.kugou.com/stdmusic/1600/date/second.jpg");
    metrics.setSource(first);
    QSignalSpy requests(&metrics, &EchoImageMetrics::requestChanged);
    item.setSize({1500, 1500});
    item.setSize({48, 48});
    metrics.setSource(second);
    QVERIFY(metrics.resolvedSource().isEmpty());
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(metrics.decodeSize(), QSize(64, 64));
    QCOMPARE(metrics.requestSource(), second);
    QVERIFY(metrics.resolvedSource().path().contains("/100/"));
    item.setSize({600, 600});
    QTRY_COMPARE(requests.size(), 2);
    item.setSize({40, 40});
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), 2); // Retain a published copy through a collapsing header.
    metrics.setSource(first);
    QCOMPARE(metrics.requestSource(), second); // Old decoder errors retain their own identity.
    QTRY_COMPARE(requests.size(), 3);
    QCOMPARE(metrics.requestSource(), first);
    QCOMPARE(metrics.decodeSize(), QSize(64, 64));
    metrics.setMaximumDecodeSize(32);
    QTRY_COMPARE(metrics.decodeSize(), QSize(32, 32));
    item.setSize({1200, 1200});
    metrics.setSource(second);
    metrics.setActive(false);
    QVERIFY(metrics.resolvedSource().isEmpty());
    QVERIFY(metrics.decodeSize().isEmpty());
    const auto retired = requests.size();
    QCoreApplication::processEvents();
    QCOMPARE(requests.size(), retired); // No queued request can resurrect a pooled cover.
    metrics.setActive(true);
    QTRY_COMPARE(metrics.requestSource(), second);
    QCOMPARE(metrics.decodeSize(), QSize(32, 32));
    // The CDN bucket and physical decode key must agree even when the
    // display size crosses both thresholds or an ancestor changes its zoom.
    EchoImageMetrics artwork;
    artwork.setDeferRequests(true);
    artwork.setFixedDecodeSize(800);
    item.setSize({56, 56});
    artwork.setItem(&item);
    artwork.setSource(first);
    QTRY_COMPARE(artwork.requestSource(), first);
    for (int pixels : {800, 1600, 800}) {
        artwork.setFixedDecodeSize(pixels);
        QTRY_COMPARE(artwork.decodeSize(), QSize(pixels, pixels));
        QCOMPARE(artwork.resolvedSource().path(),
                 QString("/stdmusic/%1/date/first.jpg").arg(pixels));
        QSignalSpy changes(&artwork, &EchoImageMetrics::requestChanged);
        for (int edge : {410, 815, 1700, 56}) {
            item.setSize(QSizeF(edge, edge));
            item.setScale(edge > 800 ? 1.25 : .75);
            QCoreApplication::processEvents();
            QCOMPARE(changes.size(), 0);
        }
    }
    artwork.setSource(second);
    QTRY_COMPARE(artwork.requestSource(), second);
    QCOMPARE(artwork.resolvedSource().path(), QString("/stdmusic/800/date/second.jpg"));
    artwork.setActive(false);
    QVERIFY(artwork.resolvedSource().isEmpty());
    QVERIFY(artwork.decodeSize().isEmpty());
    artwork.setActive(true);
    QTRY_COMPARE(artwork.decodeSize(), QSize(800, 800));
    artwork.setFixedDecodeSize(0);
    QTRY_COMPARE(artwork.decodeSize(), QSize(64, 64));

    auto pending = std::make_unique<EchoImageMetrics>();
    pending->setDeferRequests(true);
    pending->setItem(&item);
    pending->setSource(first);
    pending.reset();
    QCoreApplication::processEvents(); // The coalescer is owned by the deleted metrics object.
}

void ControlsUiTest::coverRequestsUseSettledBoundedDimensions()
{
    class Provider final : public QQuickImageProvider
    {
    public:
        Provider() : QQuickImageProvider(Image) {}
        std::atomic_int calls{0}, unbounded{0}, largest{0};
        QImage requestImage(const QString &, QSize *size, const QSize &requested) override
        {
            ++calls;
            if (requested.width() <= 0 || requested.height() <= 0)
                ++unbounded;
            const int side = std::max(requested.width(), requested.height());
            int previous = largest;
            while (side > previous && !largest.compare_exchange_weak(previous, side)) {
            }
            *size = QSize(64, 64);
            QImage image(64, 64, QImage::Format_RGB32);
            image.fill(Qt::blue);
            return image;
        }
    };
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    auto *provider = new Provider;
    session.engine.addImageProvider("request-budget", provider);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Item {
 property real edge: 1500
 EchoCover {
  objectName: "probe"; width: parent.edge; height: width
  source: "image://request-budget/first"; placeholderGlyph: ""
 }
})",
                      QUrl());
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *cover = root->findChild<QObject *>("probe");
    QVERIFY(cover);
    root->setProperty("edge", 48);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    QCOMPARE(provider->unbounded.load(), 0);
    // This fixture has no window: the attached Screen uses the application
    // DPR. Bound the settled 48-DIP request without assuming a 1x display or
    // duplicating the image decoder's resolution-bucket algorithm.
    const qreal density = qApp->devicePixelRatio();
    QVERIFY(provider->largest.load() >= qCeil(48 * density));
    QVERIFY(provider->largest.load() <= qCeil(96 * density));
    QCOMPARE(provider->calls.load(), 1);
    root->setProperty("edge", 1400);
    root->setProperty("edge", 48);
    QCoreApplication::processEvents();
    QCOMPARE(provider->calls.load(), 1);
    // Switch consumers only after the old one has released its source.
    cover->setProperty("resourceActive", false);
    QVERIFY(cover->setProperty("fixedDecodeSize", 800));
    cover->setProperty("source", QUrl("image://request-budget/second"));
    cover->setProperty("resourceActive", true);
    QTRY_COMPARE(provider->calls.load(), 2);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    // Unlike file/HTTP images, Qt scales image:// provider arguments by
    // the screen DPR. Check the actual decode key independently.
    auto *image = cover->findChild<QObject *>("coverImage");
    QVERIFY(image);
    QCOMPARE(image->property("sourceSize").toSize(), QSize(800, 800));
    QCOMPARE(provider->largest.load(), qRound(800 * density));
    QTRY_COMPARE(cover->property("revealOpacity").toReal(), 1.);
    QSignalSpy artwork(cover, SIGNAL(hasArtworkChanged()));
    QSignalSpy reveal(cover, SIGNAL(revealOpacityChanged()));
    for (int edge : {128, 840, 1600, 420}) {
        root->setProperty("edge", edge);
        QCoreApplication::processEvents();
    }
    QTest::qWait(160);
    QCOMPARE(provider->calls.load(), 2);
    QCOMPARE(artwork.size(), 0);
    QCOMPARE(reveal.size(), 0);
    QVERIFY(cover->setProperty("fixedDecodeSize", 1600));
    QTRY_COMPARE(provider->calls.load(), 3);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    QCOMPARE(image->property("sourceSize").toSize(), QSize(1600, 1600));
    QCOMPARE(provider->largest.load(), qRound(1600 * density));
    cover->setProperty("source", QUrl("image://request-budget/third"));
    QTRY_COMPARE(provider->calls.load(), 4);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    cover->setProperty("resourceActive", false);
    QCoreApplication::processEvents();
    QCOMPARE(provider->unbounded.load(), 0);
    QCOMPARE(provider->calls.load(), 4);
    QVERIFY(!cover->property("hasArtwork").toBool());
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::imageDensitySharesAncestorsAndReleasesInactiveObservers()
{
    class ScaleItem : public QQuickItem
    {
    public:
        using QQuickItem::QQuickItem;
        int scaleListeners() const
        {
            return receivers(SIGNAL(scaleChanged()));
        }
    };
    QQuickWindow window;
    ScaleItem ancestor(window.contentItem());
    ScaleItem alternative(window.contentItem());
    QQuickItem branch(&ancestor);
    const int baseline = ancestor.scaleListeners();
    std::vector<std::unique_ptr<QQuickItem>> items;
    std::vector<std::unique_ptr<EchoImageMetrics>> metrics;
    for (int n = 0; n < 64; ++n) {
        auto item = std::make_unique<QQuickItem>(&branch);
        item->setSize({40, 40});
        auto metric = std::make_unique<EchoImageMetrics>();
        metric->setItem(item.get());
        items.push_back(std::move(item));
        metrics.push_back(std::move(metric));
    }
    QCOMPARE(ancestor.scaleListeners(), baseline + 1);
    ancestor.setScale(2);
    for (const auto &metric : metrics)
        QVERIFY(metric->pixelSize().width() >= 80 * window.effectiveDevicePixelRatio());
    branch.setParentItem(&alternative);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(ancestor.scaleListeners(), baseline);
    alternative.setScale(4);
    for (const auto &metric : metrics)
        QVERIFY(metric->pixelSize().width() >= 160 * window.effectiveDevicePixelRatio());
    for (const auto &metric : metrics)
        metric->setActive(false);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(alternative.scaleListeners(), baseline);
    for (const auto &metric : metrics) {
        QVERIFY(metric->pixelSize().isEmpty());
        metric->setActive(true);
    }
    QCOMPARE(alternative.scaleListeners(), baseline + 1);
    items.clear();
    for (const auto &metric : metrics)
        QVERIFY(metric->pixelSize().isEmpty());
    metrics.clear();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(alternative.scaleListeners(), baseline);
    qInfo() << "Image density: 64 subscribers share one ancestor scale connection";
}

void ControlsUiTest::selectProjectionKeepsTypedValuesAndTracksModelChanges()
{
    EchoSelectModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.setSource(
        QVariantList{QVariantMap{{"label", "Alpha"}, {"value", 1}},
                     QVariantMap{{"label", "Blocked"}, {"value", "disabled"}, {"disabled", true}},
                     QVariantMap{{"label", "Beta"}, {"value", "1"}}});
    QCOMPARE(model.optionForValue(1).value("label").toString(), QString("Alpha"));
    QCOMPARE(model.optionForValue(QString("1")).value("label").toString(), QString("Beta"));
    QCOMPARE(model.nextEnabled(0, 1), 2);
    model.setQuery("bETA");
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.totalCount(), 3);
    QCOMPARE(model.option(0).value("sourceIndex").toInt(), 2);
    QStringListModel live({"One", "Two"});
    model.setQuery({});
    model.setSource(QVariant::fromValue(static_cast<QObject *>(&live)));
    QCOMPARE(model.count(), 2);
    live.setStringList({"Three"});
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.totalCount(), 1);
    QCOMPARE(model.option(0).value("label").toString(), QString("Three"));
}

void ControlsUiTest::selectSearchMultiKeyboardPlacementAndVirtualization()
{
    ControlsSession session;
    session.theme.setMode(ThemeStore::Light);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create("SelectHarness.qml"));
    auto *selector = session.item("featureSelect");
    QVERIFY(selector);
    QPointer<QObject> popup;
    QVERIFY(!selector->property("popup").value<QObject *>());
    auto *projection = selector->property("optionModel").value<EchoSelectModel *>();
    QVERIFY(projection);
    QTRY_COMPARE(projection->count(), 3);
    auto *bound = session.item("indexBoundSelect");
    QVERIFY(bound);
    QSignalSpy activated(bound, SIGNAL(activated(int)));
    bound->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(session.window, Qt::Key_Down);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(bound->property("currentIndex").toInt(), 2);
    QCOMPARE(activated.count(), 1);
    QTRY_VERIFY(!bound->property("popup").value<QObject *>());
    // Native presentation setters must preserve an application's binding.
    session.root->setProperty("indexSelection", 1);
    QTRY_COMPARE(bound->property("currentIndex").toInt(), 1);
    session.root->setProperty("indexSelection", 0);
    QTRY_COMPARE(bound->property("currentIndex").toInt(), 0);
    session.root->setProperty("selected", 1);
    QTRY_COMPARE(selector->property("currentIndex").toInt(), 0);
    auto *input = findVisual(selector, "selectSearchInput");
    QVERIFY(input);
    input->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(input->hasActiveFocus());
    for (const auto key : QByteArray("Beta"))
        QTest::keyClick(session.window, key);
    QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_COMPARE(selector->property("searchTerm").toString(), QString("Beta"));
    QTRY_COMPARE(projection->count(), 1);
    selector->setProperty("searchTerm", "missing");
    QTRY_COMPARE(projection->count(), 0);
    QTRY_VERIFY(session.item("selectEmptyText"));
    QCOMPARE(session.item("selectEmptyText")->property("text").toString(), QString("无匹配项"));
    const auto originalOptions = session.root->property("items");
    session.root->setProperty("items", QVariantList{});
    QTRY_COMPARE(projection->totalCount(), 0);
    QCOMPARE(session.item("selectEmptyText")->property("text").toString(), QString("暂无可选项"));
    session.root->setProperty("items", originalOptions);
    selector->setProperty("searchTerm", "Beta");
    QTRY_COMPARE(projection->count(), 1);
    const auto searchPoint =
        input->mapToScene(QPointF(input->width() / 2, input->height() / 2)).toPoint();
    Test::moveNativePointer(session.window, searchPoint);
    QTRY_VERIFY(selector->property("hovered").toBool());
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, searchPoint);
    QTRY_VERIFY(input->hasActiveFocus());
    // Clicking the search trigger must not consume the underlying input.
    QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
    QTRY_VERIFY(popup->property("opened").toBool());
    QCOMPARE(selector->property("searchTerm").toString(), QString("Beta"));
    const auto captures = qEnvironmentVariable("ECHO_SELECT_COLOR_CAPTURES");
    const auto capture = [&](const QString &name) {
        if (captures.isEmpty())
            return true;
        QDir().mkpath(captures);
        return session.window->grabWindow().save(captures + "/" + name + ".png");
    };
    QVERIFY(capture("select-search"));
    const auto selectImage = session.window->grabWindow();
    if (!selectImage.isNull() &&
        session.window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        auto *surface = popup->property("background").value<QQuickItem *>();
        QVERIFY(surface);
        const auto below =
            surface->mapToScene(QPointF(surface->width() / 2, surface->height() + 3));
        const auto ratio = selectImage.devicePixelRatio();
        const auto shadow =
            selectImage.pixelColor(qRound(below.x() * ratio), qRound(below.y() * ratio));
        QVERIFY2(shadow.red() < 250, "Popover shadow must extend beyond its rounded surface body");
    }
    QTest::keyClick(session.window, Qt::Key_Down);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(selector->property("currentIndex").toInt(), 2);
    QCOMPARE(session.root->property("selected").toString(), QString("1"));
    QTRY_VERIFY(popup.isNull());
    session.root->setProperty("multi", true);
    session.root->setProperty("selected", QVariantList{1});
    QVERIFY(QMetaObject::invokeMethod(selector, "openPopup"));
    QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
    QTRY_VERIFY(popup->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(selector, "choose", Q_ARG(int, 1)));
    QCOMPARE(session.root->property("selected").toList().size(), 1);
    QVERIFY(QMetaObject::invokeMethod(selector, "choose", Q_ARG(int, 2)));
    QTRY_COMPARE(session.root->property("selected").toList().size(), 2);
    QCOMPARE(selector->property("overflowCount").toInt(), 1);
    QVERIFY(capture("select-multi"));
    QVERIFY(popup->property("visible").toBool());
    auto *removeTag = findVisual(selector, "selectTagRemoveAction");
    QVERIFY(removeTag);
    QCOMPARE(removeTag->size(), QSizeF(14, 14));
    QCOMPARE(removeTag->property("availableWidth").toReal(), 6.);
    QCOMPARE(removeTag->property("availableHeight").toReal(), 10.);
    const auto removePoint =
        removeTag->mapToScene(QPointF(removeTag->width() / 2, removeTag->height() / 2)).toPoint();
    Test::moveNativePointer(session.window, removePoint);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, removePoint);
    QTRY_COMPARE(session.root->property("selected").toList().size(), 1);
    QCOMPARE(session.root->property("selected").toList().first().toString(), QString("1"));
    QCOMPARE(selector->property("overflowCount").toInt(), 0);
    QVERIFY(popup->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(selector, "choose", Q_ARG(int, 0)));
    auto *clearAction = findVisual(selector, "selectIndicatorAction");
    QVERIFY(clearAction);
    const auto clearPoint =
        clearAction->mapToScene(QPointF(clearAction->width() / 2, clearAction->height() / 2))
            .toPoint();
    Test::moveNativePointer(session.window, clearPoint);
    QTRY_VERIFY(selector->property("showClear").toBool());
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, clearPoint);
    QTRY_VERIFY(session.root->property("selected").toList().isEmpty());
    QVERIFY(popup->property("visible").toBool());
    QMetaObject::invokeMethod(popup, "close");
    QTRY_VERIFY(popup.isNull());
    session.root->setProperty("multi", false);
    session.root->setProperty("selected", QString());
    QTRY_VERIFY(!selector->property("showClear").toBool());
    // Unknown nonempty values still expose clear; an empty value does not.
    session.root->setProperty("selected", 0);
    // Popup teardown resets native hover. Re-enter before checking a
    // hover-only affordance, rather than relying on a stale cursor state.
    Test::moveNativePointer(session.window, QPoint(740, 20));
    QTRY_VERIFY(!selector->property("hovered").toBool());
    Test::moveNativePointer(session.window, clearPoint);
    QTRY_VERIFY(selector->property("hovered").toBool());
    QTRY_VERIFY(selector->property("showClear").toBool());
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, clearPoint);
    QTRY_COMPARE(session.root->property("selected").toString(), QString());
    session.root->setProperty("multi", true);
    QVariantList large;
    for (int i = 0; i < 50000; ++i)
        large.append(QVariantMap{{"label", QString("Option %1 中文").arg(i)}, {"value", i}});
    session.root->setProperty("items", large);
    session.root->setProperty("zoom", 1.25);
    selector->setPosition({540, 450});
    QVERIFY(QMetaObject::invokeMethod(selector, "openPopup"));
    QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_COMPARE(projection->count(), 50000);
    // Popup coordinates are relative to the trigger. Check the actual rendered
    // surface against the window, including ancestor scale and Qt placement.
    auto *content = popup->property("contentItem").value<QQuickItem *>();
    QVERIFY(content && content->parentItem());
    auto *surface = content->parentItem();
    const auto bounds = surface->mapRectToScene(surface->boundingRect());
    QVERIFY(bounds.left() >= 12 && bounds.top() >= 12);
    QVERIFY(bounds.right() <= session.window->width() - 12);
    QVERIFY(bounds.bottom() <= session.window->height() - 12);
    int delegates = 0;
    const auto count = [&](auto &&self, QQuickItem *item) -> void {
        if (item->objectName().startsWith("selectOption-"))
            ++delegates;
        for (auto *child : item->childItems())
            self(self, child);
    };
    count(count, session.window->contentItem());
    QVERIFY(delegates > 0 && delegates < 30);
    auto *list = popup->property("contentItem").value<QQuickItem *>();
    QVERIFY(list);
    list->setProperty("contentY", 1000000.);
    QTest::qWait(60);
    delegates = 0;
    count(count, session.window->contentItem());
    QVERIFY(delegates < 40);
    selector->setProperty("searchTerm", "no matching option");
    QTRY_COMPARE(projection->count(), 0);
    QMetaObject::invokeMethod(popup, "close");
    QTRY_VERIFY(popup.isNull());
    session.root->setProperty(
        "items", QVariantList{QVariantMap{{"label", QString(160, QChar(u'长'))}, {"value", 9}}});
    session.root->setProperty("wrapped", true);
    QVERIFY(QMetaObject::invokeMethod(selector, "openPopup"));
    QTRY_VERIFY((popup = selector->property("popup").value<QObject *>()));
    QTRY_VERIFY(popup->property("opened").toBool());
    QQuickItem *wrapped = nullptr;
    QTRY_VERIFY((wrapped = session.item("selectOption-0")));
    QTRY_VERIFY(wrapped->height() > 36);
    QVERIFY(capture("select-wrap"));
    selector->setEnabled(false);
    QTRY_VERIFY(popup.isNull());
    QCOMPARE(warnings.count(), 0);
}

void ControlsUiTest::numberInputCommitsAndClampsAcrossAllInputPaths()
{
    QTest::failOnWarning(QRegularExpression(".*process of being created.*"));
    ControlsSession session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    auto *number = session.item("numberInput");
    QVERIFY(number);
    const auto point = [&](qreal x, qreal y) {
        return number->mapToScene(QPointF(x, y)).toPoint();
    };
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      point(number->width() - 14, number->height() / 4));
    QTRY_COMPARE(number->property("value").toInt(), 8);
    QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier,
                      point(number->width() - 14, number->height() / 4));
    QTest::qWait(550);
    QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier,
                        point(number->width() - 14, number->height() / 4));
    QTRY_COMPARE(number->property("value").toInt(), 9);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      point(number->width() - 14, number->height() * .75));
    QTRY_COMPARE(number->property("value").toInt(), 8);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point(30, 20));
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(session.window, Qt::Key_Backspace);
    QTest::keyClick(session.window, Qt::Key_3);
    QTest::keyClick(session.window, Qt::Key_Return);
    QTRY_COMPARE(number->property("value").toInt(), 3);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point(30, 20));
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(session.window, Qt::Key_4);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      point(number->width() - 14, number->height() / 4));
    QTRY_COMPARE(number->property("value").toInt(), 5);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point(30, 20));
    QTest::keyClick(session.window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(session.window, Qt::Key_3);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, QPoint(710, 280));
    QTRY_COMPARE(number->property("value").toInt(), 3);
    number->setEnabled(false);
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                      point(number->width() - 14, number->height() / 4));
    QCOMPARE(number->property("value").toInt(), 3);
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::textEditorsShareFocusCaretAndSurfaces()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: testWindow
 visible: true; width: 700; height: 540; color: Theme.main
 property real zoom: 1
 property int clicks: 0
 Item {
  width: parent.width / scale; height: parent.height / scale; scale: testWindow.zoom
  transformOrigin: Item.TopLeft
  EchoTextField {
   objectName: "first"; x: 20; y: 20; width: 240; height: 36
   text: "中文 input"; clearable: true
  }
  EchoTextField { objectName: "second"; x: 20; y: 80; width: 240; height: 36 }
  EchoTextArea { objectName: "area"; x: 20; y: 140; width: 240; height: 100 }
  EchoSoftButton {
   objectName: "action"; x: 300; y: 20; text: "action"; focusPolicy: Qt.NoFocus
   onClicked: testWindow.clicks++
  }
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    auto *first = session.item("first");
    auto *second = session.item("second");
    auto *area = session.item("area");
    QVERIFY(first && second && area);
    auto click = [&](QQuickItem *item) {
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene(QPointF(12, item->height() / 2)).toPoint());
    };
    auto *surface = first->property("background").value<QQuickItem *>();
    QVERIFY(surface);
    const auto captures = qEnvironmentVariable("ECHO_INPUT_CAPTURES");
    for (const auto &mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
        session.theme.setMode(mode == "dark" ? ThemeStore::Dark : ThemeStore::Light);
        // This checks focus against a stable palette. The concurrent theme /
        // feedback path has its own regression; do not snapshot an interim tone.
        QTRY_VERIFY(!session.theme.colorTransitionActive());
        for (const auto zoom : {1., 1.25}) {
            session.root->setProperty("zoom", zoom);
            QTRY_COMPARE(first->mapToScene(QPointF(first->width(), 0)).x() -
                             first->mapToScene(QPointF(0, 0)).x(),
                         first->width() * zoom);
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, {640, 460});
            auto expectedIdle = session.theme.tone();
            expectedIdle.setAlphaF(.05);
            QTRY_COMPARE(surface->property("color").value<QColor>(), expectedIdle);
            const auto idle = surface->property("color").value<QColor>();
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                QTest::qWait(60);
                QVERIFY(session.window->grabWindow().save(captures + "/" + mode + "-" +
                                                          QString::number(zoom) + "-idle.png"));
            }
            click(first);
            QTRY_VERIFY(first->hasActiveFocus());
            QTRY_VERIFY(surface->property("color").value<QColor>().alphaF() > idle.alphaF());
            QCOMPARE(QQmlProperty(surface, "border.width").read().toReal(), 0.);
            auto *cursor = findVisual(first, "textCursor");
            QTRY_VERIFY((cursor = findVisual(first, "textCursor")));
            QCOMPARE(cursor->width(), 1.);
            QTRY_VERIFY(cursor->isVisible());
            QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier,
                              first->mapToScene({40, 18}).toPoint());
            QTest::mouseMove(session.window, first->mapToScene({90, 18}).toPoint());
            QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier,
                                first->mapToScene({90, 18}).toPoint());
            QVERIFY(first->hasActiveFocus());
            QMetaObject::invokeMethod(first, "selectAll");
            QTRY_VERIFY(!first->property("selectedText").toString().isEmpty());
            QMetaObject::invokeMethod(first, "deselect");
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                QTest::qWait(60);
                QVERIFY(session.window->grabWindow().save(captures + "/" + mode + "-" +
                                                          QString::number(zoom) + ".png"));
            }
            click(second);
            QTRY_VERIFY(second->hasActiveFocus());
            QVERIFY(!first->hasActiveFocus());
            QTRY_COMPARE(surface->property("color").value<QColor>(), idle);
            click(area);
            QTRY_VERIFY(area->hasActiveFocus());
            QTRY_VERIFY((cursor = findVisual(area, "textCursor")));
            QCOMPARE(cursor->width(), 1.);
            click(session.item("action"));
            QTRY_VERIFY(!area->hasActiveFocus());
        }
    }
    QCOMPARE(session.root->property("clicks").toInt(), 4);
    first->setProperty("text", "draft");
    click(first);
    auto *clear = findVisual(first, "clearTextAction");
    QVERIFY(clear);
    click(clear);
    QTRY_VERIFY(first->property("text").toString().isEmpty());
    QTRY_VERIFY(first->hasActiveFocus());
    QTest::keyClick(session.window, Qt::Key_Tab);
    QTRY_VERIFY(second->hasActiveFocus());
    first->forceActiveFocus(Qt::BacktabFocusReason);
    QInputMethodEvent preedit(QStringLiteral("拼"), {});
    QCoreApplication::sendEvent(session.window, &preedit);
    QTRY_VERIFY(first->property("inputMethodComposing").toBool());
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("拼音"));
    QCoreApplication::sendEvent(session.window, &commit);
    QTRY_COMPARE(first->property("text").toString(), QStringLiteral("拼音"));
    QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, {640, 460});
    QTRY_VERIFY(!first->hasActiveFocus());
    QCOMPARE(first->property("text").toString(), QStringLiteral("拼音"));
    QCOMPARE(warnings.size(), 0);
}

void ControlsUiTest::caretsStayOnTheWindowDevicePixelGrid()
{
    ControlsSession session;
    session.theme.attachToEngine(session.engine);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QQmlComponent component(&session.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
Window {
 id: host; visible: true; width: 740; height: 440; color: "white"
 property real zoom: 1
 property real phase: 0
 Item {
  id: content; x: 20 + host.phase; y: 20 + host.phase
  scale: host.zoom; transformOrigin: Item.TopLeft
  EchoTextField { objectName: "plain"; x: .1; width: 240; height: 36; text: "150" }
  EchoSpinBox {
   objectName: "front"; x: .3; y: 60; width: 240
   from: 0; to: 4096; decimals: 12; suffix: "MB"; value: 150
  }
  EchoSpinBox {
   objectName: "back"; x: .6; y: 120; width: 240
   from: 0; to: 4096; decimals: 12; suffix: "MB"; value: 50
  }
  EchoTextArea { objectName: "multiline"; x: .8; y: 180; width: 240; height: 60; text: "50" }
 }
})",
                      QUrl());
    session.root.reset(component.create());
    QVERIFY2(session.root, qPrintable(component.errorString()));
    session.window = qobject_cast<QQuickWindow *>(session.root.data());
    QVERIFY(session.window && Test::prepareNativeInput(session.window));
    const auto previousFlash = QGuiApplication::styleHints()->cursorFlashTime();
    const auto restoreFlash =
        qScopeGuard([&] { QGuiApplication::styleHints()->setCursorFlashTime(previousFlash); });
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    const auto captures = qEnvironmentVariable("ECHO_CARET_PIXEL_CAPTURES");
    if (!captures.isEmpty())
        QDir().mkpath(captures);
    const auto foreground = QColor("#d02060");
    for (const auto zoom : {1., 1.25}) {
        session.root->setProperty("zoom", zoom);
        for (const auto phase : {0., .17, .43, .79}) {
            session.root->setProperty("phase", phase);
            for (const auto name : {"plain", "front", "back", "multiline"}) {
                auto *owner = session.item(name);
                QVERIFY(owner);
                auto *editor = findVisual(owner, "numberInputField");
                if (!editor)
                    editor = owner;
                editor->forceActiveFocus();
                editor->setProperty("cursorVisible", true);
                for (const auto position : {0, int(editor->property("text").toString().size())}) {
                    editor->setProperty("cursorPosition", position);
                    QQuickItem *glyph = nullptr;
                    QTRY_VERIFY((glyph = findVisual(editor, "textCursorGlyph")));
                    QTRY_VERIFY(glyph->isVisible());
                    glyph->setProperty("color", foreground);
                    QTest::qWait(10);
                    const auto frame = session.window->grabWindow();
                    QVERIFY(!frame.isNull());
                    const qreal ratio = frame.devicePixelRatio();
                    // The image extent rounds to whole pixels, so width/window
                    // width is not an exact DPR at fractional scale factors.
                    QCOMPARE(ratio, session.window->devicePixelRatio());
                    QVERIFY(qAbs(frame.width() - session.window->width() * ratio) <= 1);
                    const auto scene =
                        glyph->mapRectToScene(QRectF(0, 0, glyph->width(), glyph->height()));
                    const QRectF pixels(scene.topLeft() * ratio, scene.size() * ratio);
                    for (const auto edge :
                         {pixels.left(), pixels.right(), pixels.top(), pixels.bottom()})
                        QVERIFY2(qAbs(edge - qRound(edge)) < .001,
                                 qPrintable(QString("%1 zoom %2 phase %3 edge %4 DPR %5")
                                                .arg(name)
                                                .arg(zoom)
                                                .arg(phase)
                                                .arg(edge, 0, 'f', 6)
                                                .arg(ratio)));
                    const int expectedWidth = qMax(1, qRound(zoom * ratio));
                    QCOMPARE(qRound(pixels.width()), expectedWidth);
                    const auto context = QString("%1 zoom %2 phase %3 position %4 DPR %5")
                                             .arg(name)
                                             .arg(zoom)
                                             .arg(phase)
                                             .arg(position)
                                             .arg(ratio);
                    // The caret paints an opaque rectangle on whole device pixels,
                    // so its own columns must show the pure foreground: a partial
                    // edge or a one-column paint shift would blend with the content
                    // beneath and read as a different color there. Surrounding
                    // margin columns are not scanned - background, text and focus
                    // inks around the caret are arbitrary blends that no tint
                    // heuristic can separate from a real fringe.
                    const int center = qRound(pixels.center().y());
                    for (int x = qRound(pixels.left()); x < qRound(pixels.right()); ++x) {
                        const auto color = frame.pixelColor(x, center);
                        QVERIFY2(color == foreground, qPrintable(QString("%1 x %2 y %3 color %4")
                                                                     .arg(context)
                                                                     .arg(x)
                                                                     .arg(center)
                                                                     .arg(color.name())));
                    }
                    if (!captures.isEmpty() && phase == .43 && position > 0)
                        QVERIFY(frame.save(
                            captures +
                            QString("/dpr%1-zoom%2-%3.png").arg(ratio).arg(zoom).arg(name)));
                }
                editor->setFocus(false);
            }
        }
    }
    qInfo() << "caret rendered device ratio" << session.window->devicePixelRatio();
    QCOMPARE(warnings.size(), 0);
}
