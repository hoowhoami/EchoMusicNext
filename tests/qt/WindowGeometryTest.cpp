#include "SettingsKeys.h"
#include "WindowController.h"
#include "MainWindowHost.h"
#include "ShortcutService.h"
#include <QQmlEngine>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QtTest>
#include <cstdio>

using namespace EchoMusic;
#ifdef Q_OS_MACOS
void zoomNativeWindow(QQuickWindow *window);
int runMacBackdropRetirementProbe(bool throughController);
#endif
namespace
{
QJsonArray rectangle(const QRect &rect)
{
    return {rect.x(), rect.y(), rect.width(), rect.height()};
}
QRect testBounds(QQuickWindow &window, bool changed = false)
{
    const auto area = window.screen()->availableGeometry();
    const QSize size(qMin(changed ? 1240 : 1200, area.width()),
                     qMin(changed ? 720 : 700, area.height()));
    return {area.topLeft() + QPoint(qMin(20, area.width() - size.width()),
                                    qMin(30, area.height() - size.height())),
            size};
}
int child(const QString &file, const QString &phase)
{
#ifdef Q_OS_MACOS
    if (phase.startsWith("backdrop-retirement"))
        return runMacBackdropRetirementProbe(phase.endsWith("controller"));
#endif
    SettingsStore settings(file);
    WindowController windows(settings, true);
    QQuickWindow window;
    // Match Main.qml's flags and Cocoa initial visibility before attach.
    window.setFlags(windows.mainWindowFlags());
    window.resize(1150, 750);
    window.show();
    windows.attach(&window);
    const auto initial = window.geometry();
    windows.showWindow();
    QTest::qWait(100);
    QJsonObject result{{"initial", rectangle(initial)}, {"remember", windows.rememberSize()}};
    if (phase != "read") {
        if (phase == "disable")
            windows.setRememberSize(false);
        window.setGeometry(testBounds(window, phase == "disable"));
        result["normal"] = rectangle(window.geometry());
        if (phase != "immediate" && phase != "maximize-immediate")
            QTest::qWait(350); // Allow the real debounced save to complete.
        if (phase.startsWith("maximize") || phase == "roundtrip" || phase == "native-zoom") {
            result["beforeZoom"] = result.value("normal");
#ifdef Q_OS_MACOS
            if (phase == "native-zoom")
                zoomNativeWindow(&window);
            else
#endif
                windows.toggleMaximized();
            if (!QTest::qWaitFor([&] { return windows.maximized(); }, 2000))
                return 2;
            if (phase != "maximize-immediate")
                QTest::qWait(350);
            result["zoomed"] = rectangle(window.geometry());
            result["maximized"] = windows.maximized();
            if (phase == "roundtrip") {
                windows.toggleMaximized();
                if (!QTest::qWaitFor([&] { return !windows.maximized(); }, 2000))
                    return 3;
                QTest::qWait(100);
                result["restored"] = rectangle(window.geometry());
                window.setGeometry(testBounds(window, true));
                QTest::qWait(350);
                result["normal"] = rectangle(window.geometry());
            }
        }
    }
    result["actual"] = rectangle(window.geometry());
    result["beforeShutdown"] =
        rectangle(settings.value(SettingsKeys::Window::NormalGeometry).toRect());
    windows.shutdown();
    settings.sync();
    result["saved"] = rectangle(settings.value(SettingsKeys::Window::NormalGeometry).toRect());
    result["settingsOk"] = settings.status() == SettingsStore::NoError;
    const auto json = QJsonDocument(result).toJson(QJsonDocument::Compact);
    std::printf("%s\n", json.constData());
    return settings.status() == SettingsStore::NoError ? 0 : 4;
}
} // namespace
class WindowGeometryTest final : public QObject
{
    Q_OBJECT
    QJsonObject run(const QString &file, const QString &phase)
    {
        QProcess process;
        process.start(QCoreApplication::applicationFilePath(), {"--geometry-child", file, phase});
        if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit ||
            process.exitCode() != 0) {
            const auto error = process.readAllStandardError();
            QTest::qFail(
                qPrintable(
                    QString("Geometry child %1 failed: %2").arg(phase, QString::fromUtf8(error))),
                __FILE__, __LINE__);
            return {};
        }
        const auto output = process.readAllStandardOutput().trimmed();
        const auto result = QJsonDocument::fromJson(output).object();
        if (!result.value("settingsOk").toBool())
            QTest::qFail(qPrintable(QString::fromUtf8(output)), __FILE__, __LINE__);
        return result;
    }
private slots:
    void workAreaChangeRecoversOrdinaryFrame()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        QQuickWindow window;
        WindowController windows(settings, false);
        window.setFlags(windows.mainWindowFlags() | Qt::FramelessWindowHint);
        windows.attach(&window);
        windows.showWindow();
        const auto area = window.screen()->availableGeometry();
        QCOMPARE(window.minimumSize(), QSize(500, 500).boundedTo(area.size()));
        window.setGeometry(area.adjusted(-80, -90, 140, 50));
        QVERIFY(QMetaObject::invokeMethod(window.screen(), "availableGeometryChanged",
                                          Q_ARG(QRect, area)));
        QTRY_VERIFY(area.contains(window.geometry()));
        windows.shutdown();
    }
    void backgroundRetirementReleasesNativeMaterialViews_data()
    {
        QTest::addColumn<QString>("phase");
        QTest::newRow("material") << QStringLiteral("backdrop-retirement");
        QTest::newRow("window-controller") << QStringLiteral("backdrop-retirement-controller");
    }
    void backgroundRetirementReleasesNativeMaterialViews()
    {
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() != "cocoa")
            QSKIP("Native material retirement requires Cocoa");
        QFETCH(QString, phase);
        QTemporaryDir directory;
        const auto result = run(directory.filePath("settings.ini"), phase);
        QCOMPARE(result.value("qtWindowAlive").toBool(), false);
        QCOMPARE(result.value("nativeObjectsRemaining").toInt(-1), 0);
#else
        QSKIP("macOS native material lifetime");
#endif
    }
    void backgroundRetirementPreservesGeometry_data()
    {
        QTest::addColumn<QString>("mode");
        for (const auto *mode : {"normal", "left-edge", "oversized", "hidden-change", "minimized",
                                 "maximized", "maximized-minimized"})
            QTest::newRow(mode) << QString::fromLatin1(mode);
    }
    void backgroundRetirementPreservesGeometry()
    {
        QFETCH(QString, mode);
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        QQmlEngine engine;
        WindowController windows(settings, false);
        ShortcutService shortcuts(settings, false);
        MainWindowHost host(engine, windows, shortcuts, [&] {
            auto *window = new QQuickWindow;
            auto flags = windows.mainWindowFlags();
            // Offscreen adds a synthetic 2px frame repeatedly to negative
            // positions. Isolate geometry from that emulation; Cocoa uses the
            // production expanded titlebar and its real native frame below.
            if (QGuiApplication::platformName() == "offscreen")
                flags |= Qt::FramelessWindowHint;
            window->setFlags(flags);
            window->resize(1150, 750);
            return window;
        });
        host.show();
        auto *window = host.window();
        QVERIFY(window);
        const auto area = window->screen()->availableGeometry();
        auto requested = testBounds(*window, true);
        if (mode == "left-edge")
            requested.moveLeft(area.left() - 80);
        if (mode == "oversized")
            requested.setWidth(area.width() + 80);
        window->setGeometry(requested);
        QTest::qWait(50);
        const auto normal = window->geometry();
        for (int iteration = 0; iteration < 10; ++iteration) {
            const bool maximized = mode.startsWith("maximized");
            if (maximized) {
                windows.toggleMaximized();
                QTRY_VERIFY(windows.maximized());
            }
            if (mode.endsWith("minimized")) {
                windows.minimize();
                QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMinimized));
                windows.floating()->showMini(); // Retire during native minimize.
            } else {
                windows.toggleVisibility();
            }
            QPointer<QQuickWindow> retired = window;
            if (mode == "hidden-change")
                window->setGeometry(normal.adjusted(15, 15, 45, 45));
            QTRY_VERIFY(retired.isNull());
            windows.showWindow();
            window = host.window();
            QVERIFY(window);
            if (maximized) {
                QTRY_VERIFY(windows.maximized());
                windows.toggleMaximized();
                QTRY_VERIFY(!windows.maximized());
            }
            QTRY_COMPARE_WITH_TIMEOUT(window->geometry(), normal, 3000);
        }
        host.shutdown();
    }
    void restartPreservesNormalGeometry_data()
    {
        QTest::addColumn<QString>("phase");
        for (const auto &phase :
             {"save", "immediate", "maximize", "maximize-immediate", "roundtrip"})
            QTest::newRow(phase) << QString::fromLatin1(phase);
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == "cocoa")
            QTest::newRow("native-zoom") << QStringLiteral("native-zoom");
#endif
    }
    void restartPreservesNormalGeometry()
    {
        QFETCH(QString, phase);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto file = directory.filePath("settings.ini");
        const auto saved = run(file, phase);
        QVERIFY(!saved.isEmpty());
        if (phase.startsWith("maximize") || phase == "native-zoom") {
            QVERIFY(saved.value("maximized").toBool());
            QVERIFY(saved.value("zoomed") != saved.value("normal"));
        }
        QCOMPARE(saved.value("saved"), saved.value("normal"));
        if (phase == "roundtrip") {
            QCOMPARE(saved.value("restored"), saved.value("beforeZoom"));
            QVERIFY(saved.value("normal") != saved.value("restored"));
        }
        const auto restored = run(file, "read");
        QCOMPARE(restored.value("initial"), saved.value("normal"));
        QCOMPARE(restored.value("actual"), saved.value("normal"));
        QCOMPARE(restored.value("saved"), saved.value("normal"));
    }
    void disabledMemoryUsesDefaultOnRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto file = directory.filePath("settings.ini");
        const auto saved = run(file, "save");
        const auto disabled = run(file, "disable");
        QCOMPARE(disabled.value("saved"), saved.value("saved"));
        QVERIFY(disabled.value("actual") != saved.value("saved"));
        const auto restored = run(file, "read");
        QVERIFY(!restored.value("remember").toBool());
        QVERIFY(restored.value("initial") != saved.value("saved"));
    }
};
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc == 4 && QString::fromLocal8Bit(argv[1]) == "--geometry-child")
        return child(QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]));
    WindowGeometryTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "WindowGeometryTest.moc"
