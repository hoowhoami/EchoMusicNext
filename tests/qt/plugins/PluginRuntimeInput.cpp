#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "EchoPluginInput.h"
#include "EchoPluginTouchpad.h"
#include "PrecisionTouchpad.h"
#include "TouchpadGesture.h"
#include <QQmlComponent>
#include <QQuickWindow>
using namespace EchoMusic::PluginTest;
namespace
{
QJSValue errorCollector(QQmlEngine &engine)
{
    auto global = engine.globalObject();
    global.setProperty("touchpadErrorCount", 0);
    global.setProperty("touchpadErrorMessage", QString());
    return engine.evaluate("({ onError: function(message) { touchpadErrorCount++; "
                           "touchpadErrorMessage = String(message); } })");
}
} // namespace
void PluginRuntimeTest::nativeTouchpadAccessAndPlatformStatus()
{
#ifndef Q_OS_WIN
    PrecisionTouchpad service;
    QVERIFY(!service.status().supported);
    QString reason;
    QVERIFY(!service.start(&reason));
    QVERIFY(!reason.isEmpty());
    QCOMPARE(service.subscriptions(), 0);
#endif
    {
        Host host;
        const auto source =
            package(host.temporary.path(), "export function activate(c) {}", {"lifecycle"});
        host.runtime.importDirectory(source);
        QTRY_COMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
        auto *scope = host.runtime.context(host.installation());
        QVERIFY(scope);
        const auto status = scope->input()->touchpad()->getStatus();
        QCOMPARE(status.value("declared").toBool(), false);
        QCOMPARE(status.value("available").toBool(), false);
        const auto options = errorCollector(host.engine);
        QVERIFY(!scope->input()->touchpad()->subscribe(host.engine.evaluate("(function(){})"),
                                                       options));
        auto global = host.engine.globalObject();
        QCOMPARE(global.property("touchpadErrorCount").toInt(), 1);
        QVERIFY(global.property("touchpadErrorMessage").toString().contains("CapabilityDenied"));
    }
    {
        Host host;
        const auto source = package(host.temporary.path(), "export function activate(c) {}",
                                    {"lifecycle", "input.touchpad"}, {"nativeTouchpad"});
        host.runtime.importDirectory(source);
        QTRY_COMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
        auto *scope = host.runtime.context(host.installation());
        QVERIFY(scope);
        const auto status = scope->input()->touchpad()->getStatus();
        QCOMPARE(status.value("declared").toBool(), true);
        QCOMPARE(status.value("supported").toBool(), false);
        QCOMPARE(status.value("available").toBool(), false);
        const auto options = errorCollector(host.engine);
        QVERIFY(!scope->input()->touchpad()->subscribe(host.engine.evaluate("(function(){})"),
                                                       options));
        auto global = host.engine.globalObject();
        QCOMPARE(global.property("touchpadErrorCount").toInt(), 1);
        QVERIFY(global.property("touchpadErrorMessage").toString().contains("Unavailable"));
    }
}

namespace
{
class TestPad final : public PrecisionTouchpad
{
public:
    using PrecisionTouchpad::PrecisionTouchpad;
    int readers = 0;
    QString error;
    TouchpadStatus status() const override
    {
        return {true, true, readers > 0 && error.isEmpty(), error};
    }
    bool start(QString *) override
    {
        ++readers;
        return true;
    }
    void stop() override
    {
        --readers;
    }
};
TouchpadFrame pairFrame(double x = 0, double y = 0, double spread = .1)
{
    return {{{0, .5 + x - spread, .5 + y, true, true}, {3, .5 + x + spread, .5 + y, true, true}},
            100,
            60};
}
} // namespace

void PluginRuntimeTest::touchpadHybridFramesAndGestures()
{
    TouchpadScan scan;
    const auto pair = pairFrame();
    const TouchpadFrame first{{pair.contacts[0]}, 100, 60};
    const TouchpadFrame last{{pair.contacts[1]}, 100, 60};
    QVERIFY(!scan.append(2, 10, first));
    QVERIFY(!scan.append(2, 11, first)); // truncated scan
    const auto joined = scan.append(0, 11, last);
    QVERIFY(joined);
    QCOMPARE(joined->contacts.size(), 2);
    QCOMPARE(joined->contacts[0].id, 0);
    QCOMPARE(joined->contacts[1].id, 3);
    QCOMPARE(joined->widthMm, 100.);
    QCOMPARE(scan.append(1, 12, pair)->contacts.size(), 1);
    QVERIFY(scan.append(0, 13, pair)->contacts.isEmpty());
    QVERIFY(!scan.append(2, 14, first));
    QVERIFY(scan.append(0, 15, last)->contacts.isEmpty());
    TouchpadGestureTracker tracker;
    QVERIFY(!tracker.update(first));
    QCOMPARE(tracker.update(*joined)->phase, TouchpadGesture::Begin);
    auto moved = pairFrame(.0001, -.1, .125);
    moved.contacts.swapItemsAt(0, 1);
    const auto change = tracker.update(moved);
    QVERIFY(change);
    QCOMPARE(change->phase, TouchpadGesture::Update);
    QCOMPARE(change->delta.x(), .0001);
    QCOMPARE(change->delta.y(), -.1);
    QCOMPARE(change->scale, 1.25);
    moved.contacts[0].id++;
    QCOMPARE(tracker.update(moved)->phase, TouchpadGesture::Cancel);
    QCOMPARE(tracker.update(moved)->phase, TouchpadGesture::Begin);
    moved.contacts[0].confident = false;
    QCOMPARE(tracker.update(moved)->phase, TouchpadGesture::Cancel);
    QVERIFY(!tracker.update(moved));
    QCOMPARE(tracker.update(pair)->phase, TouchpadGesture::Begin);
    QCOMPARE(tracker.update(last)->phase, TouchpadGesture::End);
    QVERIFY(!tracker.update({}));
    auto triple = pair;
    triple.contacts.append({2, .3, .7, true, true});
    QVERIFY(!tracker.update(triple));
    QCOMPARE(tracker.update(pair)->phase, TouchpadGesture::Begin);
    auto vertical = pair;
    vertical.contacts[0].x = vertical.contacts[1].x = .5;
    vertical.contacts[0].y = .25;
    vertical.contacts[1].y = .75;
    QCOMPARE(tracker.update(vertical)->scale, 1.5);
}

void PluginRuntimeTest::touchpadSubscriptionsAndRetirement()
{
    TestPad pad;
    Host host({}, false, &pad);
    QQuickWindow window;
    host.mainWindow = &window;
    window.show();
    window.requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), &window);
    for (const auto &key : {"samples", "gestures", "faults"})
        host.engine.globalObject().setProperty(key, host.engine.newArray());
    host.runtime.importDirectory(package(host.temporary.path(), R"(
        export function activate(ctx) {
            const pad = ctx.input.touchpad;
            pad.subscribe(f => samples.push(Array.isArray(f.contacts) ? f.contacts.length : -1));
            pad.subscribeGesture(g => gestures.push(g), { onError: e => faults.push(e) });
        })",
                                         {"lifecycle", "input.touchpad"}, {"nativeTouchpad"}));
    QTRY_COMPARE(host.runtime.state(host.installation()), PluginRuntime::Active);
    auto *scope = host.runtime.context(host.installation());
    QVERIFY(scope);
    auto *api = scope->input()->touchpad();
    auto &engine = scope->engine();
    const auto evaluate = [&engine](const QString &code) { return engine.evaluate(code); };
    QCOMPARE(pad.readers, 2);
    emit pad.frame(pairFrame());
    emit pad.frame(pairFrame(.0001, -.1, .125));
    QCOMPARE(evaluate("samples.join()").toString(), "2,2");
    QCOMPARE(evaluate("gestures[1].phase").toString(), "update");
    QCOMPARE(evaluate("gestures[1].dx").toNumber(), .0001);
    QCOMPARE(evaluate("gestures[1].dy").toNumber(), -.1);
    QCOMPARE(evaluate("gestures[1].scale").toNumber(), 1.25);
    window.hide();
    QTRY_COMPARE(evaluate("gestures[2].phase").toString(), "cancel");
    emit pad.frame(pairFrame());
    QCOMPARE(evaluate("samples.join()").toString(), "2,2,0");
    window.show();
    window.requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), &window);
    emit pad.frame(pairFrame());
    emit pad.frame({});
    QCOMPARE(evaluate("gestures[4].phase").toString(), "end");
    emit pad.frame(pairFrame());
    emit pad.interrupted();
    emit pad.inputError("device removed");
    QCOMPARE(evaluate("faults[0]").toString(), "device removed");
    QCOMPARE(evaluate("gestures[6].phase").toString(), "cancel");
    pad.error = "bad descriptor";
    QCOMPARE(api->getStatus().value("reason").toString(), pad.error);
    QVERIFY(!api->getStatus().value("available").toBool());
    QVERIFY(!api->subscribeGesture(evaluate("g => {}"), errorCollector(engine)));
    QCOMPARE(pad.readers, 2);
    pad.error.clear();
    auto *manual = api->subscribeGesture(evaluate("g => {}"));
    QVERIFY(manual);
    QCOMPARE(pad.readers, 3);
    manual->dispose();
    manual->dispose();
    QCOMPARE(pad.readers, 2);
    emit pad.frame(pairFrame());
    scope->beginRetire();
    QCOMPARE(pad.readers, 0);
    QCOMPARE(evaluate("gestures[8].phase").toString(), "cancel");
    QCOMPARE(evaluate("samples[samples.length-1]").toInt(), 0);
    emit pad.frame(pairFrame());
    QCOMPARE(evaluate("gestures.length").toInt(), 9);
}

void PluginRuntimeTest::photoWallNativeTouchpad()
{
    Host host;
    TestPad pad(&host.engine);
    QQmlComponent component(&host.engine);
    component.setData(R"(
        import QtQuick
        import EchoMusic.Playback
        Window {
            width: 800; height: 600; visible: true
            PhotoWallCanvas {
                id: canvas; objectName: "camera"; anchors.fill: parent
                topInset: 40; controlsInset: 60; interactive: true
                scene: PhotoWallLayout { viewport: Qt.size(800, 600); songs: 12; pageSize: 48 }
            }
        })",
                      QUrl("qrc:/native-wall-test.qml"));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    auto *camera = root->findChild<QQuickItem *>("camera");
    QVERIFY(camera);
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window);
    QTRY_VERIFY(window->isExposed());
    const QPoint center(400, 300);
    QTest::mouseMove(window, center);
    QTRY_COMPARE(pad.readers, 1);
    emit pad.frame(pairFrame());
    emit pad.frame(pairFrame(.0001, .1));
    const auto x = camera->property("panX").toDouble();
    const auto y = camera->property("panY").toDouble();
    QVERIFY(x < 0 && y < 0);
    QCOMPARE(camera->property("zoom").toDouble(), 1.);
    int timestamp = 0;
    const auto scroll = [&] {
        QWheelEvent event(center, window->mapToGlobal(center), {6, 9}, {12, 18}, Qt::NoButton,
                          Qt::NoModifier, Qt::ScrollUpdate, false);
        event.setTimestamp(++timestamp);
        QCoreApplication::sendEvent(window, &event);
        QVERIFY(event.isAccepted());
    };
    scroll();
    QCOMPARE(camera->property("panX").toDouble(), x);
    QCOMPARE(camera->property("panY").toDouble(), y);
    emit pad.frame(pairFrame(.0001, .1, .125));
    QCOMPARE(camera->property("zoom").toDouble(), 1.25);
    emit pad.frame({});
    const double before = camera->property("panX").toDouble();
    scroll();
    QVERIFY(camera->property("panX").toDouble() != before);
    QTest::mouseMove(window, {400, 20});
    QTRY_COMPARE(pad.readers, 0);
    QTest::mouseMove(window, center);
    QTRY_COMPARE(pad.readers, 1);
    camera->setProperty("interactive", false);
    QTRY_COMPARE(pad.readers, 0);
    // QTest mouse events do not update the platform cursor. Keep the real
    // desktop pointer untouched when running outside the offscreen suite.
    if (QGuiApplication::platformName() == "offscreen")
        QCursor::setPos(window->mapToGlobal(center));
    camera->setProperty("interactive", true);
    if (QGuiApplication::platformName() != "offscreen")
        QTest::mouseMove(window, center + QPoint(1, 1));
    QTRY_COMPARE(pad.readers, 1);
    root.reset();
    QCOMPARE(pad.readers, 0);
}
