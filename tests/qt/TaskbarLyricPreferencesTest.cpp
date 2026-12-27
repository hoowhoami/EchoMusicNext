#include "TaskbarLyricPreferences.h"
#include "SettingsStore.h"
#include <QTemporaryDir>
#include <QtTest>

// The taskbar lyric position is stored as a string (an older build may have
// written "auto", and a hand-edited settings file can hold anything) and the
// numeric preferences are the storage-side guard for values the picker range
// would not produce. Both are contracts the QML side and existing settings
// files rely on, so they are pinned here - including the literal storage keys,
// because renaming one silently orphans what users already have on disk.
using EchoMusic::TaskbarLyricPreferences;
using Position = EchoMusic::TaskbarLyricPreferences::Position;

namespace
{
// Literal on purpose: this is the on-disk shape, not a name to keep in sync.
QString taskbarKey(const char *field)
{
    return QStringLiteral("taskbar/") + QLatin1String(field);
}
} // namespace

class TaskbarLyricPreferencesTest : public QObject
{
    Q_OBJECT
private slots:
    void defaultsMatchTheShippedStrip();
    void singleLineKeepsPreferredSizeAndTranslation();
    void pausedLyricsPersistIndependently();
    void positionOrderIsThePickerOrder();
    void positionRoundTripsThroughItsStorageKey();
    void unknownPositionFallsBackToAutoRight();
    void numericValuesAreClamped();
    void textColorsFollowCoverAndReset();
    void valuesPersistUnderTheTaskbarKeys();
};

void TaskbarLyricPreferencesTest::defaultsMatchTheShippedStrip()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));
    TaskbarLyricPreferences preferences(settings);

    QVERIFY(preferences.position() == Position::AutoRight);
    QCOMPARE(preferences.maxWidth(), 400);
    QCOMPARE(preferences.infoOffset(), 6);
    QCOMPARE(preferences.infoOffsetMax(), 6);
    QCOMPARE(preferences.fontSize(), 14);
    QCOMPARE(preferences.showTranslation(), true);
    QCOMPARE(preferences.wordByWord(), true);
    QCOMPARE(preferences.dragOffsetX(), 0);
    QCOMPARE(preferences.playingDisplay(), 2);
    QCOMPARE(preferences.pausedDisplay(), 2);
    // Empty inks mean "use the strip's derived default" until the user picks
    // a colour in the settings row.
    QCOMPARE(preferences.playedColor(), QString());
    QCOMPARE(preferences.unplayedColor(), QString());
    QCOMPARE(preferences.followCoverColor(), false);
    QCOMPARE(preferences.unplayedFollowCoverColor(), false);
    preferences.setPlayingDisplay(1);
    preferences.setPausedDisplay(0);
    TaskbarLyricPreferences restored(settings);
    QCOMPARE(restored.playingDisplay(), 1);
    QCOMPARE(restored.pausedDisplay(), 0);
}

void TaskbarLyricPreferencesTest::singleLineKeepsPreferredSizeAndTranslation()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));
    TaskbarLyricPreferences style(settings);
    QVERIFY(!style.singleLine());
    QCOMPARE(style.fontSizeMax(), 22);
    style.setSingleLine(true);
    QVERIFY(style.singleLineEffective());
    QCOMPARE(style.fontSizeMax(), 48);
    style.setFontSize(52);
    QCOMPARE(style.fontSize(), 48);
    style.setFontSize(44);
    style.setSingleLine(false);
    QCOMPARE(style.fontSize(), 22);
    QCOMPARE(settings.value(taskbarKey("fontSize")).toInt(), 44);
    style.setSingleLine(true);
    style.setPlayingDisplay(TaskbarLyricPreferences::CoverOnly);
    QVERIFY(!style.singleLineEffective());
    QCOMPARE(style.fontSize(), 22);
    TaskbarLyricPreferences restored(settings);
    QVERIFY(restored.singleLine());
    QVERIFY(!restored.singleLineEffective());
    restored.setPlayingDisplay(TaskbarLyricPreferences::TextOnly);
    QCOMPARE(restored.fontSize(), 44);
    QVERIFY(restored.showTranslation());
}

void TaskbarLyricPreferencesTest::pausedLyricsPersistIndependently()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));
    TaskbarLyricPreferences preferences(settings);
    preferences.setPausedDisplay(3);
    preferences.setPlayingDisplay(3);
    preferences.setPausedDisplay(4);
    QCOMPARE(settings.value(taskbarKey("pausedDisplay")).toInt(), 3);
    TaskbarLyricPreferences restored(settings);
    QCOMPARE(restored.pausedDisplay(), 3);
    QCOMPARE(restored.playingDisplay(), 2);
}

void TaskbarLyricPreferencesTest::positionOrderIsThePickerOrder()
{
    // The settings picker binds its combo index straight to the preference, so
    // the declaration order is the displayed order: reordering the enum
    // silently relabels every mode.
    QCOMPARE(int(Position::AutoLeft), 0);
    QCOMPARE(int(Position::AutoRight), 1);
    QCOMPARE(int(Position::FixedLeft), 2);
    QCOMPARE(int(Position::FixedRight), 3);
    QCOMPARE(int(Position::Drag), 4);
    QCOMPARE(int(Position::Center), 5);
}

void TaskbarLyricPreferencesTest::positionRoundTripsThroughItsStorageKey()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));

    const QList<QPair<Position, QString>> accepted{
        {Position::AutoLeft, QStringLiteral("left")},
        {Position::AutoRight, QStringLiteral("right")},
        {Position::FixedLeft, QStringLiteral("fixedLeft")},
        {Position::FixedRight, QStringLiteral("fixedRight")},
        {Position::Drag, QStringLiteral("drag")},
        {Position::Center, QStringLiteral("center")},
    };
    for (const auto &entry : accepted) {
        TaskbarLyricPreferences preferences(settings);
        preferences.setPosition(entry.first);
        QCOMPARE(preferences.position(), entry.first);
        QCOMPARE(TaskbarLyricPreferences::positionKey(entry.first), entry.second);
        QCOMPARE(settings.value(taskbarKey("position")).toString(), entry.second);
    }
}

void TaskbarLyricPreferencesTest::unknownPositionFallsBackToAutoRight()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));

    // "auto" is what older builds wrote; anything unparseable lands on the
    // shipped default as well.
    for (const auto &legacy : {QStringLiteral("auto"), QStringLiteral("nonsense"), QString()}) {
        settings.setValue(taskbarKey("position"), legacy);
        TaskbarLyricPreferences preferences(settings);
        QVERIFY(preferences.position() == Position::AutoRight);
    }
}

void TaskbarLyricPreferencesTest::numericValuesAreClamped()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));
    TaskbarLyricPreferences preferences(settings);

    preferences.setMaxWidth(159);
    QCOMPARE(preferences.maxWidth(), 160);
    preferences.setMaxWidth(801);
    QCOMPARE(preferences.maxWidth(), 800);
    preferences.setMaxWidth(512);
    QCOMPARE(preferences.maxWidth(), 512);

    // 0 keeps the song info vertically centered; 6 is half the seek area's
    // height, the shift the strip shipped with before the preference existed.
    preferences.setInfoOffset(-1);
    QCOMPARE(preferences.infoOffset(), 0);
    preferences.setInfoOffset(7);
    QCOMPARE(preferences.infoOffset(), 6);
    preferences.setInfoOffset(3);
    QCOMPARE(preferences.infoOffset(), 3);

    preferences.setFontSize(10);
    QCOMPARE(preferences.fontSize(), 11);
    preferences.setFontSize(23);
    QCOMPARE(preferences.fontSize(), 22);
    preferences.setFontSize(18);
    QCOMPARE(preferences.fontSize(), 18);

    // A negative drop point would place the strip outside the taskbar; the
    // geometry clamps it again, but the stored value must not stay negative.
    preferences.setDragOffsetX(-40);
    QCOMPARE(preferences.dragOffsetX(), 0);
    preferences.setDragOffsetX(300);
    QCOMPARE(preferences.dragOffsetX(), 300);
}

void TaskbarLyricPreferencesTest::textColorsFollowCoverAndReset()
{
    QTemporaryDir directory;
    EchoMusic::SettingsStore settings(directory.filePath("taskbar.ini"));
    TaskbarLyricPreferences preferences(settings);

    // The pickers emit QColor hexes; anything unparseable must not overwrite a
    // good value or reach the settings file.
    preferences.setPlayedColor("#FFD166");
    QCOMPARE(preferences.playedColor(), QString("#ffd166"));
    preferences.setPlayedColor("not a colour");
    QCOMPARE(preferences.playedColor(), QString("#ffd166"));
    preferences.setUnplayedColor("#118ab2");
    QCOMPARE(preferences.unplayedColor(), QString("#118ab2"));
    preferences.setFollowCoverColor(true);
    preferences.setUnplayedFollowCoverColor(true);

    TaskbarLyricPreferences restored(settings);
    QCOMPARE(restored.playedColor(), QString("#ffd166"));
    QCOMPARE(restored.unplayedColor(), QString("#118ab2"));
    QVERIFY(restored.followCoverColor());
    QVERIFY(restored.unplayedFollowCoverColor());
    QCOMPARE(settings.value(taskbarKey("playedColor")).toString(), QString("#ffd166"));
    QCOMPARE(settings.value(taskbarKey("unplayedFollowCoverColor")).toBool(), true);

    // Reset drops both explicit inks and both follow-cover switches, which is
    // what the settings row's 重置 button asks for, and leaves the 副行颜色
    // pair alone (that row owns its own reset).
    restored.setSecondaryColor("#3dbb74");
    restored.setSecondaryFollowCoverColor(true);
    restored.resetColors();
    QCOMPARE(restored.playedColor(), QString());
    QCOMPARE(restored.unplayedColor(), QString());
    QCOMPARE(restored.followCoverColor(), false);
    QCOMPARE(restored.unplayedFollowCoverColor(), false);
    QCOMPARE(restored.secondaryColor(), QString("#3dbb74"));
    QCOMPARE(restored.secondaryFollowCoverColor(), true);
    QCOMPARE(settings.value(taskbarKey("playedColor")).toString(), QString());
}

void TaskbarLyricPreferencesTest::valuesPersistUnderTheTaskbarKeys()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("taskbar.ini");
    {
        EchoMusic::SettingsStore settings(path);
        TaskbarLyricPreferences preferences(settings);
        preferences.setPosition(Position::FixedLeft);
        preferences.setMaxWidth(300);
        preferences.setInfoOffset(4);
        preferences.setFontSize(20);
        preferences.setShowTranslation(false);
        preferences.setWordByWord(false);
        preferences.setDragOffsetX(240);
        preferences.setSecondaryColor("#26a4ff");
        preferences.setSecondaryColor("invalid");
        preferences.setSecondaryFollowCoverColor(true);
        settings.sync();
    }

    EchoMusic::SettingsStore stored(path);
    QCOMPARE(stored.value(taskbarKey("position")).toString(), QStringLiteral("fixedLeft"));
    QCOMPARE(stored.value(taskbarKey("maxWidth")).toInt(), 300);
    QCOMPARE(stored.value(taskbarKey("infoOffset")).toInt(), 4);
    QCOMPARE(stored.value(taskbarKey("fontSize")).toInt(), 20);
    QCOMPARE(stored.value(taskbarKey("showTranslation")).toBool(), false);
    QCOMPARE(stored.value(taskbarKey("wordByWord")).toBool(), false);
    QCOMPARE(stored.value(taskbarKey("dragOffsetX")).toInt(), 240);

    // A fresh instance reads the same state back: that is what survives a
    // restart, including the manual drag mode's drop point.
    EchoMusic::SettingsStore reopened(path);
    TaskbarLyricPreferences preferences(reopened);
    QVERIFY(preferences.position() == Position::FixedLeft);
    QCOMPARE(preferences.maxWidth(), 300);
    QCOMPARE(preferences.infoOffset(), 4);
    QCOMPARE(preferences.fontSize(), 20);
    QCOMPARE(preferences.showTranslation(), false);
    QCOMPARE(preferences.wordByWord(), false);
    QCOMPARE(preferences.dragOffsetX(), 240);
    QCOMPARE(preferences.secondaryColor(), QString("#26a4ff"));
    QVERIFY(preferences.secondaryFollowCoverColor());
}

QTEST_GUILESS_MAIN(TaskbarLyricPreferencesTest)
#include "TaskbarLyricPreferencesTest.moc"
