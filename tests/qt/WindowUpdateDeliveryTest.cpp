#include "SceneGraphConfiguration.h"
#include "NativeWindow.h"
#include <QByteArrayView>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickWindow>
#include <QTimer>
#include <QtTest>
#include <cstdio>
#include <memory>

using namespace EchoMusic;

namespace
{
class UpdateWindow final : public QQuickWindow
{
public:
    int updates = 0;

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::UpdateRequest)
            ++updates;
        return QQuickWindow::event(event);
    }
};
void waitNative(int milliseconds)
{
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
} // namespace

class WindowUpdateDeliveryTest final : public QObject
{
    Q_OBJECT
private slots:
    void startupEnvironment_data()
    {
        QTest::addColumn<bool>("explicitValue");
        QTest::addColumn<QString>("value");
        QTest::newRow("default") << false << QString();
        QTest::newRow("opt-out") << true << QStringLiteral("0");
        QTest::newRow("explicit-fallback") << true << QStringLiteral("1");
    }
    void startupEnvironment()
    {
        QFETCH(bool, explicitValue);
        QFETCH(QString, value);
        auto env = QProcessEnvironment::systemEnvironment();
        env.remove("QT_D3D_NO_VBLANK_THREAD");
        if (explicitValue)
            env.insert("QT_D3D_NO_VBLANK_THREAD", value);
        QProcess child;
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(), {"--configuration-probe"});
        QVERIFY(child.waitForFinished(10000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        const auto result = QJsonDocument::fromJson(child.readAllStandardOutput()).object();
        QVERIFY(!result.isEmpty());
        QCOMPARE(result.value("set").toBool(), explicitValue);
        QCOMPARE(result.value("value").toString(), explicitValue ? value : QString());
    }
    void survivingWindowReceivesUpdates()
    {
        UpdateWindow survivor;
        survivor.resize(160, 80);
        survivor.show();
        QVERIFY(Test::prepareNativeInput(&survivor));
        // Exercise actual native update delivery rather than synthesizing
        // UpdateRequest/Expose events or advancing the animation driver.
        for (int round = 0; round < 3; ++round) {
            auto other = std::make_unique<UpdateWindow>();
            other->resize(160, 80);
            other->show();
            QVERIFY(Test::prepareNativeInput(other.get()));
            waitNative(100);
            other.reset();
            QVERIFY(Test::prepareNativeInput(&survivor));
            waitNative(100);
            for (int i = 0; i < 8; ++i) {
                const int before = survivor.updates;
                survivor.requestUpdate();
                waitNative(50);
                QVERIFY2(survivor.updates > before, "Surviving window lost UpdateRequest delivery");
            }
        }
        // Native VBlank delivery must not create a continuously running repaint pump.
        waitNative(100);
        const int idle = survivor.updates;
        waitNative(200);
        QCOMPARE(survivor.updates, idle);
        QVERIFY(survivor.format().swapInterval() != 0);
    }
};

int main(int argc, char **argv)
{
    configureSceneGraph();
    if (argc == 2 && QByteArrayView(argv[1]) == "--configuration-probe") {
        const auto result =
            QJsonDocument(QJsonObject{{"set", qEnvironmentVariableIsSet("QT_D3D_NO_VBLANK_THREAD")},
                                      {"value", qEnvironmentVariable("QT_D3D_NO_VBLANK_THREAD")}})
                .toJson(QJsonDocument::Compact);
        std::fwrite(result.constData(), 1, size_t(result.size()), stdout);
        return 0;
    }
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    WindowUpdateDeliveryTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "WindowUpdateDeliveryTest.moc"
