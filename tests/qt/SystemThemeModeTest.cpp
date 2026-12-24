#include "ThemeStore.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace EchoMusic;
class SystemThemeModeTest final : public QObject
{
    Q_OBJECT
private slots:
    void systemSchemePreservesUserModeAndPreferences()
    {
        QTemporaryDir temp;
        EchoMusic::SettingsStore settings(temp.filePath("theme.ini"));
        ThemeStore theme(settings);
        theme.selectEcho();
        QCOMPARE(theme.mode(), ThemeStore::System);
        const auto saved = settings.value("appearance/preferences");
        theme.adoptSystemScheme(Qt::ColorScheme::Dark);
        QVERIFY(theme.dark());
        theme.adoptSystemScheme(Qt::ColorScheme::Unknown);
        QVERIFY(theme.dark());
        theme.adoptSystemScheme(Qt::ColorScheme::Light);
        QVERIFY(!theme.dark());
        QCOMPARE(theme.mode(), ThemeStore::System);
        QCOMPARE(settings.value("appearance/preferences"), saved);
        theme.setMode(ThemeStore::Dark);
        theme.adoptSystemScheme(Qt::ColorScheme::Light);
        QVERIFY(theme.dark());
        theme.setMode(ThemeStore::Light);
        theme.adoptSystemScheme(Qt::ColorScheme::Dark);
        QVERIFY(!theme.dark());
        theme.setMode(ThemeStore::System);
        QVERIFY(theme.dark());
        theme.setMode(ThemeStore::Dark);
        QVERIFY(theme.patchBuiltinProfile("echo", {{"colorMode", "default"}}));
        QVERIFY(theme.colorModeOverridden());
        QCOMPARE(theme.effectiveColorMode(), "system");
        const auto profile = settings.value("appearance/preferences");
        theme.adoptSystemScheme(Qt::ColorScheme::Light);
        QVERIFY(!theme.dark());
        QCOMPARE(theme.mode(), ThemeStore::Dark);
        QCOMPARE(settings.value("appearance/preferences"), profile);
        ThemeStore restored(settings);
        restored.adoptSystemScheme(Qt::ColorScheme::Light);
        QCOMPARE(restored.builtinProfile("echo").value("colorMode").toString(), "default");
        QCOMPARE(restored.mode(), ThemeStore::Dark);
        QVERIFY(!restored.dark());
        QVERIFY(restored.selectBuiltinTheme("solid"));
        QVERIFY(restored.dark() && !restored.colorModeOverridden());
        restored.selectEcho();
        QVERIFY(!restored.dark());
        restored.resetBuiltinProfile("echo");
        QVERIFY(restored.dark() && !restored.colorModeOverridden());
    }
};
QTEST_MAIN(SystemThemeModeTest)
#include "SystemThemeModeTest.moc"
