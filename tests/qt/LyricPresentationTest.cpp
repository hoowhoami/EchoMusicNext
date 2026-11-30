#include "LyricModel.h"
#include <QAbstractItemModelTester>
#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

using EchoMusic::LyricModel;
namespace
{
QJsonObject document()
{
    const QJsonObject harmony{{"text", "和声👩🏽‍🚀"},
                              {"start_ms", 1100},
                              {"duration_ms", 500},
                              {"words", QJsonArray{QJsonObject{{"text", "和声👩🏽‍🚀"},
                                                               {"start_ms", 1100},
                                                               {"duration_ms", 500}}}},
                              {"agent_id", "harmony"}};
    return {
        {"offset_ms", -120},
        {"scrollable", true},
        {"source_format", "ttml"},
        {"timing_profile", "ttml-media"},
        {"lines", QJsonArray{QJsonObject{{"text", "主唱"},
                                         {"start_ms", 1000},
                                         {"duration_ms", 5000},
                                         {"words", QJsonArray{QJsonObject{{"text", "主唱"},
                                                                          {"start_ms", 1000},
                                                                          {"duration_ms", 5000}}}},
                                         {"translation", "Lead"},
                                         {"romanization", "zhǔ chàng"},
                                         {"id", "lead-1"},
                                         {"agent_id", "lead"},
                                         {"song_part", "Chorus"},
                                         {"background_vocals", QJsonArray{harmony}}},
                             QJsonObject{{"text", "作词：示例"},
                                         {"start_ms", 2000},
                                         {"duration_ms", 500},
                                         {"words", QJsonArray{}}}}}};
}
} // namespace
class LyricPresentationTest final : public QObject
{
    Q_OBJECT
private slots:
    void romanizationInheritsBaseWordTiming()
    {
        LyricModel model(this);
        QVERIFY(model.replace(document()));
        const auto line = model.lineAt(0);
        QCOMPARE(line.value("startMs").toLongLong(), 880);
        const auto groups = line.value("romanizationWords").toList();
        QCOMPARE(groups.size(), 1);
        QCOMPARE(groups[0].toMap().value("text").toString(), QString("zhǔ chàng"));
        QCOMPARE(groups[0].toMap().value("start_ms").toLongLong(), 1000);
        QCOMPARE(groups[0].toMap().value("duration_ms").toLongLong(), 5000);
        QVERIFY(!line.contains("translationWords"));
        QVERIFY(model.lineAt(1).value("romanizationWords").toList().isEmpty());
        auto plain = document();
        auto lines = plain.value("lines").toArray();
        auto first = lines[0].toObject();
        first["words"] = QJsonArray{};
        lines[0] = first;
        plain["lines"] = lines;
        QVERIFY(model.replace(plain));
        QVERIFY(model.lineAt(0).value("romanizationWords").toList().isEmpty());
        // A zero-duration placeholder must not become a fabricated 1 ms syllable.
        first["words"] =
            QJsonArray{QJsonObject{{"text", "主"}, {"start_ms", 1000}, {"duration_ms", 0}},
                       QJsonObject{{"text", "唱"}, {"start_ms", 1000}, {"duration_ms", 5000}}};
        lines[0] = first;
        plain["lines"] = lines;
        QVERIFY(model.replace(plain));
        const auto timed = model.lineAt(0).value("romanizationWords").toList();
        QCOMPARE(timed.size(), 1);
        QCOMPARE(timed[0].toMap().value("text").toString(), QString("chàng"));
    }
    void retainedRowsSurviveSourceClearAndReplacement()
    {
        LyricModel current(this), retained(this);
        QAbstractItemModelTester checker(&retained,
                                         QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(current.replace(document()));
        current.setFilter(true, "^作词");
        current.setPosition(1500);
        const auto first = current.lineAt(0), second = current.lineAt(1);
        const auto metadata = current.metadata();
        retained.copyPresentationFrom(current);
        QCOMPARE(retained.rowCount(), 2);
        QCOMPARE(retained.lineAt(0), first);
        QCOMPARE(retained.lineAt(1), second);
        QCOMPARE(retained.metadata(), metadata);
        QCOMPARE(retained.offsetMs(), -120);
        QCOMPARE(retained.currentIndex(), current.currentIndex());
        QCOMPARE(retained.endThrough(1), current.endThrough(1));
        QVERIFY(retained.hasTranslation());
        QVERIFY(retained.hasRomanization());
        current.clear();
        QCOMPARE(current.rowCount(), 0);
        QCOMPARE(retained.lineAt(0), first);
        auto replacement = document();
        replacement.insert("offset_ms", 800);
        QVERIFY(current.replace(replacement));
        current.setFilter(false, {});
        QCOMPARE(retained.offsetMs(), -120);
        QCOMPARE(retained.lineAt(1), second);
        retained.setPosition(2200);
        QCOMPARE(retained.visibleIndex(1), 0);
        QCOMPARE(retained.lineAt(0), first);
    }
    void emptyAndSelfCopiesKeepModelNotificationsBalanced()
    {
        LyricModel source(this), retained(this);
        QAbstractItemModelTester checker(&retained,
                                         QAbstractItemModelTester::FailureReportingMode::QtTest);
        QVERIFY(retained.replace(document()));
        QSignalSpy resets(&retained, &QAbstractItemModel::modelReset);
        retained.copyPresentationFrom(retained);
        QCOMPARE(resets.size(), 0);
        retained.copyPresentationFrom(source);
        QCOMPARE(resets.size(), 1);
        QCOMPARE(retained.rowCount(), 0);
        QCOMPARE(retained.currentIndex(), -1);
        QCOMPARE(retained.offsetMs(), 0);
        QVERIFY(retained.metadata().isEmpty());
    }
};
QTEST_MAIN(LyricPresentationTest)
#include "LyricPresentationTest.moc"
