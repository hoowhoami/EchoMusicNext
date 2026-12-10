#include "EchoTextInkMetrics.h"
#include <QPainterPath>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QtTest>

using namespace EchoMusic;
class CountedInkMetrics : public EchoTextInkMetrics
{
    Q_OBJECT
public:
    CountedInkMetrics()
    {
        connect(this, &EchoTextInkMetrics::metricsChanged, this, [this] { ++measurements; });
    }
    int measurements = 0;
};
class EagerInkMetrics : public CountedInkMetrics
{
    Q_OBJECT
public:
    // Negative control: retain the previous per-setter construction behavior.
    void classBegin() override {}
    void componentComplete() override {}
};
class TextInkMetricsTest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qmlRegisterType<CountedInkMetrics>("Test.Ink", 1, 0, "CountedInkMetrics");
        qmlRegisterType<EagerInkMetrics>("Test.Ink", 1, 0, "EagerInkMetrics");
    }
    void qmlConstructionMeasuresFinalPropertiesOnce_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("wrap");
        QTest::newRow("single") << QString("中文 Artist Ag") << false;
        QTest::newRow("wrapped") << QString("中文 Artist Ag wrapped text ").repeated(4) << true;
        QTest::newRow("fallback") << QString("한글 日本語 emoji 🎵 Ag") << true;
    }
    void qmlConstructionMeasuresFinalPropertiesOnce()
    {
        QFETCH(QString, text);
        QFETCH(bool, wrap);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        const QByteArray definition = R"(
import QtQuick
import Test.Ink
CountedInkMetrics {
 font.pixelSize: 15
 font.weight: 600
 layoutWidth: 120
 lineHeight: 22
 maximumLineCount: 2
 elide: true
}
)";
        component.setData(definition, QUrl("qrc:/ink-initialization.qml"));
        QScopedPointer<QObject> object(
            component.createWithInitialProperties({{"text", text}, {"wrap", wrap}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *actual = qobject_cast<CountedInkMetrics *>(object.data());
        QVERIFY(actual);
        QCOMPARE(actual->measurements, 1);
        QQmlComponent eagerComponent(&engine);
        auto eagerDefinition = definition;
        eagerDefinition.replace("CountedInkMetrics {", "EagerInkMetrics {");
        eagerComponent.setData(eagerDefinition, QUrl("qrc:/eager-ink-initialization.qml"));
        QScopedPointer<QObject> eagerObject(
            eagerComponent.createWithInitialProperties({{"text", text}, {"wrap", wrap}}));
        QVERIFY2(eagerObject, qPrintable(eagerComponent.errorString()));
        auto *eager = qobject_cast<EagerInkMetrics *>(eagerObject.data());
        QVERIFY(eager && eager->measurements > 1);
        qInfo() << "initial_text_measurements" << "eager" << eager->measurements << "coalesced"
                << actual->measurements;
        QCOMPARE(actual->naturalWidth(), eager->naturalWidth());
        QCOMPARE(actual->displayText(), eager->displayText());
        QCOMPARE(actual->inkCenterFromBaseline(), eager->inkCenterFromBaseline());
        EchoTextInkMetrics reference;
        reference.setFont(actual->font());
        reference.setText(text);
        reference.setLayoutWidth(120);
        reference.setLineHeight(22);
        reference.setMaximumLineCount(2);
        reference.setElide(true);
        reference.setWrap(wrap);
        QCOMPARE(actual->displayText(), reference.displayText());
        QCOMPARE(actual->naturalWidth(), reference.naturalWidth());
        QCOMPARE(actual->inkCenterFromBaseline(), reference.inkCenterFromBaseline());
        QCOMPARE(actual->firstLineInkCenterFromBaseline(),
                 reference.firstLineInkCenterFromBaseline());
        QCOMPARE(actual->hasInk(), reference.hasInk());
        actual->setText("Updated 中文");
        QCOMPARE(actual->measurements, 2);
        auto font = actual->font();
        font.setPixelSize(23);
        actual->setFont(font);
        QPainterPath expected;
        expected.addText(QPointF(0, 0), font, "H");
        QCOMPARE(actual->fontCapCenterFromBaseline(), expected.boundingRect().center().y());
        QCOMPARE(actual->fontCapCenterFromBaseline(), expected.boundingRect().center().y());
    }
};
QTEST_MAIN(TextInkMetricsTest)
#include "TextInkMetricsTest.moc"
