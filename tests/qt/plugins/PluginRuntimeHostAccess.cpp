#include "PluginRuntimeTest.h"
#include "PluginRuntimeEcosystemFixture.h"
#include "EchoCoverRegistry.h"
#include "EchoPluginHost.h"
#include "PlaybackPreferences.h"
#include "LyricAppearance.h"
#include "WindowController.h"
namespace
{
EchoPluginContext *hostAccess(Host &host, bool approve = true, const QString &id = "host-access")
{
    if (approve)
        QObject::connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
                         host.runtime.permissions(),
                         [&host](const QString &request, const QVariantMap &) {
                             host.runtime.permissions()->decide(request, true);
                         });
    const auto source = pluginPackage(
        host.temporary.path(), id, "export function activate(c){}",
        {{"capabilities", QJsonArray{"navigation", "hostSettings", "cover"}},
         {"requires",
          QJsonObject{{"hostVersion", ">=0.1.0"},
                      {"sdkVersion", ">=1.0.0 <2.0.0"},
                      {"features",
                       QJsonArray{"ui.navigation", "settings.host", "ui.actions", "cover.themed",
                                  "ui.cover", "settings.lyricControls", "settings.lyricSpacing",
                                  "settings.lyricTypography", "playback.lyrics.snap"}}}}});
    host.runtime.importDirectory(source);
    if (!QTest::qWaitFor(
            [&] {
                return host.runtime.state(host.runtime.installationForId(id)) ==
                       PluginRuntime::Active;
            },
            5000))
        return nullptr;
    auto *scope = host.runtime.context(host.runtime.installationForId(id));
    host.engine.globalObject().setProperty("probe", host.engine.newObject());
    host.engine.globalObject().setProperty("c", host.engine.newQObject(scope));
    return scope;
}
EchoPluginRegistration *registration(Host &host, EchoPluginOperation *op)
{
    auto keep = host.engine.newQObject(op);
    if (!QTest::qWaitFor([op] { return op->finished(); }, 5000) ||
        op->state() != EchoPluginOperation::Succeeded) {
        qWarning() << op->errorCode() << op->errorMessage();
        return nullptr;
    }
    return qobject_cast<EchoPluginRegistration *>(op->result().value<QObject *>());
}
int actionRow(ShellActionModel *model, const QString &key)
{
    for (int i = 0; i < model->rowCount(); ++i)
        if (model->data(model->index(i), ShellActionModel::KeyRole).toString() == key)
            return i;
    return -1;
}
} // namespace
void PluginRuntimeTest::hostNavigationRoutesHistoryCancellationAndAccount()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *nav = scope->ui()->navigation();
    host.router.registerPage(
        {"album-detail", "/album/:id", QUrl("qrc:/album.qml"), {}, false, true, false, {}});
    QSignalSpy activated(&host.router, &RouteController::pageActivated);
    auto *open = nav->navigate({{"name", "album-detail"},
                                {"resourceId", "123"},
                                {"query", QVariantMap{{"tab", "songs"}}}});
    auto keep = host.engine.newQObject(open);
    QTRY_COMPARE(open->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.router.current()->resourceId(), "123");
    QCOMPARE(host.router.current()->query().value("tab").toString(), "songs");
    QVERIFY(!activated.isEmpty());
    const auto count = activated.size();
    auto *again = nav->navigate({{"name", "album-detail"},
                                 {"resourceId", "123"},
                                 {"query", QVariantMap{{"tab", "songs"}}}});
    auto keepAgain = host.engine.newQObject(again);
    QTRY_COMPARE(again->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(again->result(), open->result());
    QCOMPARE(activated.size(), count);
    QSignalSpy settings(&host.router, &RouteController::settingsRequested);
    const QVariantMap section{{"section", "playback"}};
    auto *dialog = nav->navigate({{"name", "settings"}, {"query", section}, {"replace", true}});
    auto keepDialog = host.engine.newQObject(dialog);
    QTRY_COMPARE(dialog->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(settings.size(), 1);
    QCOMPARE(settings.first().first().toString(), "playback");
    const QVariantMap expected{{"name", "settings"},
                               {"resourceId", QString()},
                               {"query", section},
                               {"canGoBack", true},
                               {"canGoForward", false}};
    QCOMPARE(dialog->result().toMap(), expected);
    auto *read = nav->read();
    auto keepRead = host.engine.newQObject(read);
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(read->result(), open->result());
    auto *back = nav->history("back");
    auto keepBack = host.engine.newQObject(back);
    QTRY_COMPARE(back->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.router.current()->name(), "search");
    auto *forward = nav->history("forward");
    auto keepForward = host.engine.newQObject(forward);
    QTRY_COMPARE(forward->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.router.current()->name(), "album-detail");
    auto *cancel = nav->navigate({{"name", "search"}, {"query", QVariantMap{{"q", "canceled"}}}});
    cancel->cancel();
    QCoreApplication::processEvents();
    QCOMPARE(host.router.current()->name(), "album-detail");
    QCOMPARE(nav->navigate({{"name", "private-login"}})->errorCode(), "InvalidArgument");
    QCOMPARE(nav->navigate({{"name", "search"}, {"query", QVariantMap{{"q", 7}}}})->errorCode(),
             "InvalidArgument");
    auto *missing = nav->navigate({{"name", "album-detail"}});
    auto keepMissing = host.engine.newQObject(missing);
    QTRY_COMPARE(missing->state(), EchoPluginOperation::Failed);
    host.settings.setValue("sidebar/shortcuts", QStringList{"explore", "home"});
    SidebarLayoutModel layout(host.settings, nullptr);
    host.router.setHomeLayout(&layout);
    QVERIFY(host.router.registerPage({"explore", "/explore", QUrl("qrc:/explore.qml")}));
    auto *home = nav->navigate({{"name", "home"}});
    auto keepHome = host.engine.newQObject(home);
    QTRY_COMPARE(home->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(home->result().toMap().value("name").toString(), "explore");
    QCOMPARE(host.router.current()->name(), "explore");
    QVERIFY(!nav->available().contains("song-comments"));
    QVERIFY(host.router.registerPage({"song-comments",
                                      "/main/comments/:id",
                                      QUrl("qrc:/qt/qml/EchoMusic/Details/SongDetailPage.qml"),
                                      {"commentTab"},
                                      false,
                                      true,
                                      false,
                                      {}}));
    QVERIFY(nav->available().contains("song-comments"));
    const QVariantMap query{{"type", "music"}, {"hash", QString(32, 'a')}, {"mixSongId", "123"}};
    auto *comments =
        nav->navigate({{"name", "song-comments"}, {"resourceId", "123"}, {"query", query}});
    auto keepComments = host.engine.newQObject(comments);
    QTRY_COMPARE(comments->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.router.current()->name(), "song-comments");
    QCOMPARE(host.router.current()->resourceId(), "123");
    QCOMPARE(host.router.current()->query(), query);
    auto *observer =
        registration(host, nav->observe("route", js(host, "(function(v){probe.lastRoute=v;})")));
    QVERIFY(observer);
    auto observerRoot = host.engine.newQObject(observer);
    auto *late =
        nav->navigate({{"name", "search"}, {"query", QVariantMap{{"q", "previous account"}}}});
    auto keepLate = host.engine.newQObject(late);
    host.api.advanceSession();
    QTRY_COMPARE(late->state(), EchoPluginOperation::Canceled);
    QVERIFY(!observer->active());
    host.router.navigate("search", {{"q", "new account"}});
    QVERIFY(js(host, "probe.lastRoute").isUndefined());
}
void PluginRuntimeTest::hostSettingsPersistenceSubscriptionsAndRevocation()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *settings = scope->settings();
    QCOMPARE(settings->catalog().size(), 12);
    QCOMPARE(settings->read("network")->errorCode(), "Unavailable");
    for (const auto &entry : settings->catalog()) {
        const auto domain = entry.toMap().value("domain").toString();
        auto *read = settings->read(domain);
        auto readRoot = host.engine.newQObject(read);
        QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
        QCOMPARE(read->result().toMap().size(), entry.toMap().value("properties").toList().size());
    }
    auto *mini =
        settings->update("mini", {{"alwaysOnTop", true}, {"fontSize", 20}, {"fontWeight", 780}});
    auto miniRoot = host.engine.newQObject(mini);
    QTRY_COMPARE(mini->state(), EchoPluginOperation::Succeeded);
    QVERIFY(host.floating.mini()->alwaysOnTop());
    QCOMPARE(host.floating.mini()->fontSize(), 20);
    auto *lyrics = settings->update("lyrics", {{"fontScale", 1.2},
                                               {"enableSpring", false},
                                               {"backgroundStyle", "galaxy"},
                                               {"backgroundFps", 0}});
    auto lyricsRoot = host.engine.newQObject(lyrics);
    QTRY_COMPARE(lyrics->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(settings->update("lyrics", {{"backgroundStyle", "invalid"}})->errorCode(),
             "InvalidArgument");
    QCOMPARE(host.playback.lyricAppearance()->backgroundStyle(), QString("galaxy"));
    QCOMPARE(settings->update("lyrics", {{"backgroundFps", 45}})->errorCode(), "InvalidArgument");
    QCOMPARE(host.playback.lyricAppearance()->backgroundFps(), 0);
    QCOMPARE(host.playback.lyricAppearance()->fontScale(), 1.2);
    QVERIFY(!host.playback.lyricAppearance()->enableSpring());
    auto *appearance = settings->update(
        "appearance",
        {{"mode", 2}, {"panelOpacity", 68}, {"transparency", 27}, {"windowFrosted", true}});
    auto appearanceRoot = host.engine.newQObject(appearance);
    QTRY_COMPARE(appearance->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(settings->update("appearance", {{"mode", 3}})->errorCode(), "InvalidArgument");
    QCOMPARE(host.theme.mode(), ThemeStore::Dark);
    QCOMPARE(host.theme.panelOpacity(), 68);
    QCOMPARE(host.theme.transparency(), 27);
    QVERIFY(host.theme.windowFrosted());
    auto *desktop =
        settings->update("desktop", {{"playedColor", "#334466"}, {"alignment", "both"}});
    auto desktopRoot = host.engine.newQObject(desktop);
    QTRY_COMPARE(desktop->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.floating.desktop()->playedColor(), "#334466");
    QCOMPARE(host.floating.desktop()->alignment(), "both");

    auto *write = settings->update("playback", {{"autoNext", true},
                                                {"autoNextDelaySeconds", 8},
                                                {"volumeFadeMs", 1800},
                                                {"defaultMvQuality", "hd"}});
    auto root = host.engine.newQObject(write);
    QTRY_COMPARE(write->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(settings->update("playback", {{"defaultMvQuality", "auto"}})->errorCode(),
             "InvalidArgument");
    QCOMPARE(host.playback.preferences()->defaultMvQuality(), QString("hd"));
    QVERIFY(host.playback.preferences()->autoNext());
    QVERIFY(host.playback.preferences()->compatibilityMode());
    QCOMPARE(settings->update("playback", {{"compatibilityMode", false}, {"autoNext", false}})
                 ->errorCode(),
             "InvalidArgument");
    QVERIFY(host.playback.preferences()->autoNext());
    bool foundCompatibility = false;
    for (const auto &domain : settings->catalog()) {
        if (domain.toMap().value("domain") != "playback")
            continue;
        for (const auto &property : domain.toMap().value("properties").toList())
            if (property.toMap().value("key") == "compatibilityMode") {
                foundCompatibility = true;
                QCOMPARE(property.toMap().value("writable").toBool(), false);
            }
    }
    QVERIFY(foundCompatibility);
    PlaybackPreferences restored(host.settings);
    QCOMPARE(restored.autoNextDelaySeconds(), 8);
    QCOMPARE(restored.volumeFadeMs(), 1800);
    QCOMPARE(restored.defaultMvQuality(), QString("hd"));
    QCOMPARE(
        settings->update("playback", {{"autoNext", false}, {"volumeFadeMs", 3001}})->errorCode(),
        "InvalidArgument");
    QVERIFY(host.playback.preferences()->autoNext());
    QCOMPARE(settings->update("shell", {{"userAgreementAccepted", true}})->errorCode(),
             "InvalidArgument");
    QCOMPARE(
        settings->update("appearance", {{"globalFont", "unknown nonexistent font"}})->errorCode(),
        "InvalidArgument");
    auto *shell = settings->update("shell", {{"motionEnabled", false}, {"keepAliveMax", 12}});
    auto shellRoot = host.engine.newQObject(shell);
    QTRY_COMPARE(shell->state(), EchoPluginOperation::Succeeded);
    QVERIFY(!host.shellSettings.motionEnabled());
    ShellSettings restoredShell(host.settings);
    QCOMPARE(restoredShell.keepAliveMax(), 12);
    auto *watch = registration(
        host, settings->observe("prefs", "playback",
                                js(host, "(function(v){probe.prefCalls=(probe.prefCalls||"
                                         "0)+1; probe.savedPrefs=v;})")));
    QVERIFY(watch);
    auto watchRoot = host.engine.newQObject(watch);
    QTRY_COMPARE(js(host, "probe.prefCalls").toInt(), 1);
    host.playback.preferences()->setAutoNextDelaySeconds(9);
    host.playback.preferences()->setVolumeFadeMs(1900);
    QTRY_COMPARE(js(host, "probe.prefCalls").toInt(), 2);
    QCOMPARE(js(host, "probe.savedPrefs.autoNextDelaySeconds").toInt(), 9);
    for (const auto &row : host.runtime.permissions()->records())
        if (row.toMap().value("capability") == "hostSettings")
            QVERIFY(host.runtime.permissions()->revoke(row.toMap().value("id").toString()));
    QVERIFY(!watch->active());
    QSignalSpy revokedNotifications(settings, &EchoPluginSettings::sourceChanged);
    host.playback.preferences()->setAutoNextDelaySeconds(10);
    QCOMPARE(revokedNotifications.count(), 0);
    QCoreApplication::processEvents();
    QCOMPARE(js(host, "probe.prefCalls").toInt(), 2);
    auto *regrant = settings->read("playback");
    auto keepRegrant = host.engine.newQObject(regrant);
    QTRY_COMPARE(regrant->state(), EchoPluginOperation::Succeeded);
    auto *accountWatch =
        registration(host, settings->observe("new-account", "mini",
                                             js(host, "(function(v){probe.miniPreference=v;})")));
    QVERIFY(accountWatch);
    auto accountWatchRoot = host.engine.newQObject(accountWatch);
    auto *pending = settings->update("playback", {{"autoNext", false}});
    auto pendingRoot = host.engine.newQObject(pending);
    host.api.advanceSession();
    QVERIFY(!accountWatch->active());
    QTRY_COMPARE(pending->state(), EchoPluginOperation::Canceled);
    QVERIFY(host.playback.preferences()->autoNext());
}
void PluginRuntimeTest::lyricSpacingPerSkin()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *settings = scope->settings();
    auto *appearance = host.playback.lyricAppearance();
    const QMap<QString, LyricSkinStyle *> owners{{"lyrics.cover", appearance},
                                                 {"lyrics.fullCover", appearance->fullCoverStyle()},
                                                 {"lyrics.simple", appearance->simple()},
                                                 {"lyrics.portrait", appearance->portrait()},
                                                 {"lyrics.photoWall", appearance->wallStyle()},
                                                 {"lyrics.ktv", appearance->ktv()}};
    QSet<QString> found;
    for (const auto &entry : settings->catalog()) {
        const auto domain = entry.toMap().value("domain").toString();
        if (!owners.contains(domain))
            continue;
        found.insert(domain);
        const auto properties = entry.toMap().value("properties").toList();
        QCOMPARE(properties.size(), domain == "lyrics.ktv" ? 12 : 17);
        for (const auto &p : properties) {
            const auto desc = p.toMap();
            const auto key = desc.value("key").toString();
            QVERIFY(desc.value("writable").toBool());
            if (desc.value("type") != "number") {
                QCOMPARE(desc.value("type").toString(),
                         key.endsWith("extColor") ? QString("string") : QString("boolean"));
                continue;
            }
            QCOMPARE(desc.value("integer"), QVariant(key == "fontWeight"));
            if (key == "wordFadeWidth" || key == "alignPosition") {
                QCOMPARE(desc.value("minimum"), QVariant(key == "wordFadeWidth" ? .05 : 0.));
                QCOMPARE(desc.value("maximum"), QVariant(1.));
                continue;
            }
            if (key == "fontWeight") {
                QCOMPARE(desc.value("choices").toList(),
                         QVariantList({100, 200, 300, 400, 500, 600, 700, 800, 900}));
                continue;
            }
            QCOMPARE(desc.value("minimum"), QVariant(key == "fontScale"          ? .7
                                                     : key == "lineSpacingScale" ? .5
                                                                                 : 0.));
            QCOMPARE(desc.value("maximum"), QVariant(key == "fontScale" ? 1.4 : 2.));
        }
    }
    QCOMPARE(found.size(), owners.size());
    auto *watch = registration(
        host, settings->observe(
                  "spacing", "lyrics.fullCover",
                  js(host, "(function(v){probe.spacing=v;probe.calls=(probe.calls||0)+1;})")));
    QVERIFY(watch);
    auto watchRoot = host.engine.newQObject(watch);
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 1);
    int weight = 100;
    for (const auto &[domain, owner] : owners.asKeyValueRange()) {
        QVERIFY(!owner->typographyCustomized());
        for (const auto &invalid :
             {QVariantMap{{"lineSpacingScale", .5}, {"secondarySpacingScale", 2.01}},
              QVariantMap{{"lineSpacingScale", .49}},
              QVariantMap{{"fontScale", 1.2}, {"fontWeight", 550}},
              QVariantMap{{"fontScale", 1.41}},
              QVariantMap{{"highRefreshRate", true}, {"textColor", "not-a-color"}},
              QVariantMap{{"wordFadeWidth", .04}}, QVariantMap{{"enableScale", 1}}}) {
            QCOMPARE(settings->update(domain, invalid)->errorCode(), "InvalidArgument");
            QVERIFY(!owner->customized());
        }
        QVariantMap patch{{"lineSpacingScale", .5},
                          {"textColor", "#abcdef"},
                          {"useCoverColor", false},
                          {"unplayedTextColor", ""},
                          {"unplayedUseCoverColor", true},
                          {"secondaryTextColor", "#aa6633"},
                          {"secondaryUseCoverColor", false},
                          {"highRefreshRate", true},
                          {"wordFadeWidth", .25},
                          {"secondarySpacingScale", 0.},
                          {"fontScale", 1.2},
                          {"fontWeight", weight}};
        if (domain == "lyrics.ktv") {
            QCOMPARE(settings->update(domain, {{"enableSpring", false}})->errorCode(),
                     "InvalidArgument");
        } else {
            patch.insert(QVariantMap{{"enableSpring", false},
                                     {"enableBlur", false},
                                     {"enableScale", false},
                                     {"alignPosition", .4},
                                     {"hidePassedLines", true}});
        }
        auto *write = settings->update(domain, patch);
        auto writeRoot = host.engine.newQObject(write);
        QTRY_COMPARE(write->state(), EchoPluginOperation::Succeeded);
        QCOMPARE(write->result().toMap(), patch);
        auto *read = settings->read(domain);
        auto readRoot = host.engine.newQObject(read);
        QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
        QCOMPARE(read->result().toMap(), patch);
        QCOMPARE(owner->textColor(), QString("#abcdef"));
        QVERIFY(owner->highRefreshRate());
        QCOMPARE(owner->wordFadeWidth(), .25);
        QCOMPARE(owner->fontWeight(), weight);
        QCOMPARE(owner->fontScale(), 1.2);
        QCOMPARE(owner->lineSpacingScale(), .5);
        QCOMPARE(owner->secondarySpacingScale(), 0.);
        weight += 100;
    }
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 2);
    QVERIFY(js(host,
               "probe.spacing.lineSpacingScale===0.5 && probe.spacing.secondarySpacingScale===0 "
               "&& probe.spacing.fontScale===1.2 && probe.spacing.fontWeight===200 && "
               "probe.spacing.textColor==='#abcdef' && !probe.spacing.enableBlur")
                .toBool());
    // The existing generic lyrics domain still addresses only the ordinary cover.
    auto *legacy = settings->update("lyrics", {{"fontScale", .8}, {"fontWeight", 700}});
    auto legacyRoot = host.engine.newQObject(legacy);
    QTRY_COMPARE(legacy->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(appearance->fontScale(), .8);
    QCOMPARE(appearance->fullCoverStyle()->fontScale(), 1.2);
    appearance->resetFullCover();
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 3);
    QVERIFY(js(host,
               "probe.spacing.lineSpacingScale===1 && probe.spacing.secondarySpacingScale===1 && "
               "probe.spacing.fontScale===1 && probe.spacing.fontWeight===900 && "
               "probe.spacing.textColor==='' && probe.spacing.enableBlur")
                .toBool());
    QCOMPARE(appearance->textColor(), QString("#abcdef"));
    QVERIFY(!appearance->enableBlur());
    QVERIFY(appearance->highRefreshRate());
    QCOMPARE(appearance->fontWeight(), 700);
    QCOMPARE(appearance->lineSpacingScale(), .5);
    QCOMPARE(appearance->portrait()->secondarySpacingScale(), 0.);
    for (const auto &row : host.runtime.permissions()->records())
        if (row.toMap().value("capability") == "hostSettings")
            QVERIFY(host.runtime.permissions()->revoke(row.toMap().value("id").toString()));
    QVERIFY(!watch->active());
    appearance->fullCoverStyle()->setLineSpacingScale(2.);
    QCoreApplication::processEvents();
    QCOMPARE(js(host, "probe.calls").toInt(), 3);
}
void PluginRuntimeTest::lyricControlsAndProgressSnapping()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *settings = scope->settings();
    auto *text = host.playback.lyricText();
    const QStringList keys{"snapToLyric", "playerBarLyrics"};
    QSet<QString> found;
    for (const auto &entry : settings->catalog()) {
        if (entry.toMap().value("domain") != "lyrics")
            continue;
        for (const auto &item : entry.toMap().value("properties").toList()) {
            const auto property = item.toMap();
            const auto key = property.value("key").toString();
            if (!keys.contains(key))
                continue;
            QCOMPARE(property.value("type"), "boolean");
            QCOMPARE(property.value("writable"), QVariant(false));
            found.insert(key);
        }
    }
    QCOMPARE(found.size(), 2);
    auto *read = settings->read("lyrics");
    auto readRoot = host.engine.newQObject(read);
    QTRY_COMPARE(read->state(), EchoPluginOperation::Succeeded);
    const auto initial = read->result().toMap();
    for (const auto &key : keys) {
        QCOMPARE(initial.value(key), QVariant(false));
        QCOMPARE(settings->update("lyrics", {{key, true}, {"fontScale", 1.2}})->errorCode(),
                 "InvalidArgument");
    }
    QCOMPARE(host.playback.lyricAppearance()->fontScale(), initial.value("fontScale").toDouble());
    auto *watch = registration(
        host, settings->observe(
                  "controls", "lyrics",
                  js(host, "(function(v){probe.values=v;probe.calls=(probe.calls||0)+1;})")));
    QVERIFY(watch);
    auto watchRoot = host.engine.newQObject(watch);
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 1);
    QVERIFY(js(host, "probe.values.snapToLyric===false && probe.values.playerBarLyrics===false")
                .toBool());
    text->setSnapToLyric(true);
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 2);
    QVERIFY(js(host, "probe.values.snapToLyric===true && probe.values.playerBarLyrics===false")
                .toBool());
    text->setPlayerBarLyrics(true);
    text->setSnapToLyric(false);
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 3);
    QVERIFY(js(host, "probe.values.snapToLyric===false && probe.values.playerBarLyrics===true")
                .toBool());
    auto *updated = settings->update("lyrics", {{"fontScale", 1.2}});
    auto updatedRoot = host.engine.newQObject(updated);
    QTRY_COMPARE(updated->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(updated->result().toMap().value("playerBarLyrics"), QVariant(true));
    QTRY_COMPARE(js(host, "probe.calls").toInt(), 4);
    text->setSnapToLyric(true);
    for (const auto &row : host.runtime.permissions()->records())
        if (row.toMap().value("capability") == "hostSettings")
            QVERIFY(host.runtime.permissions()->revoke(row.toMap().value("id").toString()));
    QVERIFY(!watch->active());
    QSignalSpy revoked(settings, &EchoPluginSettings::sourceChanged);
    text->setPlayerBarLyrics(false);
    QCoreApplication::processEvents();
    QCOMPARE(revoked.count(), 0);
    QCOMPARE(js(host, "probe.calls").toInt(), 4);

    // The read-only model exposes timing without disclosing either setting.
    auto *model = host.playback.lyrics();
    const QJsonArray lines{
        QJsonObject{{"text", "first"},
                    {"start_ms", 1000},
                    {"duration_ms", 2000},
                    {"words", QJsonArray{QJsonObject{
                                  {"text", "first"}, {"start_ms", 1700}, {"duration_ms", 300}}}}},
        QJsonObject{{"text", "second"},
                    {"start_ms", 5000},
                    {"duration_ms", 1000},
                    {"words", QJsonArray{}}}};
    QVERIFY(model->replace({{"lines", lines}, {"offset_ms", 500}}));
    model->setPosition(2000);
    QSignalSpy moved(model, &LyricModel::currentChanged);
    auto view = ecosystemWindow(host, R"(
import QtQml
import EchoMusic.PluginSdk
QtObject {
    required property EchoPluginPlayer player
    readonly property int row: player.lyrics.snapIndexAt(2500, 20000)
    readonly property real target: player.lyrics.singingStartAt(row)
    readonly property int count: player.lyrics.count
})",
                                {{"player", QVariant::fromValue(scope->player())}});
    QVERIFY(view);
    QCOMPARE(view->property("count").toInt(), 2);
    QCOMPARE(view->property("row").toInt(), 1);
    QCOMPARE(view->property("target").toDouble(), 5000.);
    QVERIFY(js(host,
               "c.lyrics.model === c.player.lyrics && c.player.lyrics.row(0).lineText === 'first'")
                .toBool());
    QVERIFY(js(host, "typeof c.player.queue.snapIndexAt === 'undefined' && typeof "
                     "c.player.climax.snapIndexAt === 'undefined'")
                .toBool());
    auto *lyrics = scope->player()->lyrics();
    QCOMPARE(lyrics->snapIndexAt(0, 20000), -1);
    QCOMPARE(lyrics->snapIndexAt(20000, 20000), -1);
    QCOMPARE(lyrics->snapIndexAt(2499, 20000), 0);
    QCOMPARE(lyrics->singingStartAt(0), 1700);
    QCOMPARE(lyrics->singingStartAt(-1), -1);
    QCOMPARE(lyrics->snapIndexAt(15000, 20000), 1);
    QCOMPARE(lyrics->snapIndexAt(15001, 20000), -1);
    QCOMPARE(moved.count(), 0);
    model->setFilter(true, "^second$");
    QCOMPARE(lyrics->snapIndexAt(2500, 20000), 0);
    model->clear();
    QCOMPARE(view->property("count").toInt(), 0);
    QCOMPARE(lyrics->snapIndexAt(2500, 20000), -1);
    QVERIFY(model->replace({{"lines", lines}, {"scrollable", false}}));
    QCOMPARE(lyrics->snapIndexAt(2500, 20000), -1);
    QVERIFY(model->replace({{"lines", lines}}));
    QCOMPARE(lyrics->snapIndexAt(1700, 20000), 0);
    scope->beginRetire();
    QCOMPARE(lyrics->snapIndexAt(1700, 20000), -1);
    QCOMPARE(lyrics->singingStartAt(0), -1);
}
void PluginRuntimeTest::hostNetworkSettingsPersistencePermissionsAndRetirement()
{
    Host host({}, true);
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *settings = scope->settings();
    QCOMPARE(settings->catalog().size(), 13);
    auto *write = settings->update("network", {{"githubProxyUrl", "https://mirror.example"},
                                               {"apiTimeoutSeconds", 12.5},
                                               {"playerTimeoutSeconds", 45.0},
                                               {"playerUserAgent", QString(512, 'a')}});
    auto writeRoot = host.engine.newQObject(write);
    QTRY_COMPARE(write->state(), EchoPluginOperation::Succeeded);
    const auto values = write->result().toMap();
    QCOMPARE(values.size(), 4);
    QCOMPARE(values.value("githubProxyUrl").toString(), "https://mirror.example");
    QCOMPARE(host.network->apiTimeoutSeconds(), 12.5);
    QCOMPARE(host.network->playerTimeoutSeconds(), 45.0);
    QCOMPARE(host.network->playerUserAgent(), QString(512, 'a'));
    QCOMPARE(host.network->acceleratedGithubUrl(QUrl("https://raw.githubusercontent.com/a/b")),
             QUrl("https://mirror.example/https://raw.githubusercontent.com/a/b"));
    SettingsStore disk(host.settings.fileName());
    NetworkPreferences restored(disk, host.api);
    QCOMPARE(restored.githubProxyUrl(), "https://mirror.example");
    QCOMPARE(restored.apiTimeoutSeconds(), 12.5);
    QCOMPARE(restored.playerTimeoutSeconds(), 45.0);
    QCOMPARE(restored.playerUserAgent(), QString(512, 'a'));
    const QVariantList invalid{
        QVariantMap{{"playerTimeoutSeconds", 0}},
        QVariantMap{{"apiTimeoutSeconds", 301}},
        QVariantMap{{"playerUserAgent", "bad\nagent"}},
        QVariantMap{{"playerUserAgent", QString(513, 'a')}},
        QVariantMap{{"githubProxyUrl", "file:///tmp/mirror"}},
        QVariantMap{{"githubProxyUrl", "https://user:secret@mirror.example"}},
        QVariantMap{{"proxyPassword", "not exposed"}}};
    for (const auto &patch : invalid) {
        auto bad = patch.toMap();
        bad.insert("githubProxyUrl", bad.value("githubProxyUrl", "https://must-not-save.example"));
        QCOMPARE(settings->update("network", bad)->errorCode(), "InvalidArgument");
        QCOMPARE(host.network->githubProxyUrl(), "https://mirror.example");
    }
    auto *watch = registration(
        host,
        settings->observe(
            "network", "network",
            js(host,
               "(function(v){probe.networkCalls=(probe.networkCalls||0)+1;probe.network=v;})")));
    QVERIFY(watch);
    auto watchRoot = host.engine.newQObject(watch);
    QTRY_COMPARE(js(host, "probe.networkCalls").toInt(), 1);
    host.network->setGithubProxyUrl("https://changed.example");
    QVERIFY(host.network->applyPlayerUserAgent("changed"));
    QTRY_COMPARE(js(host, "probe.networkCalls").toInt(), 2);
    QCOMPARE(js(host, "probe.network.githubProxyUrl").toString(), "https://changed.example");
    for (const auto &row : host.runtime.permissions()->records())
        if (row.toMap().value("capability") == "hostSettings")
            QVERIFY(host.runtime.permissions()->revoke(row.toMap().value("id").toString()));
    QVERIFY(!watch->active());
    QSignalSpy revoked(settings, &EchoPluginSettings::sourceChanged);
    host.network->setGithubProxyUrl("https://retained.example");
    QCOMPARE(revoked.count(), 0);
    auto *pending = settings->update("network", {{"githubProxyUrl", "https://stale.example"}});
    auto pendingRoot = host.engine.newQObject(pending);
    host.api.advanceSession();
    QTRY_COMPARE(pending->state(), EchoPluginOperation::Canceled);
    QCOMPARE(host.network->githubProxyUrl(), "https://retained.example");
    auto *clear = settings->update("network", {{"githubProxyUrl", ""}, {"playerUserAgent", ""}});
    auto clearRoot = host.engine.newQObject(clear);
    QTRY_COMPARE(clear->state(), EchoPluginOperation::Succeeded);
    QVERIFY(host.network->githubProxyUrl().isEmpty());
    QVERIFY(host.network->playerUserAgent().isEmpty());
    auto *late = settings->update("network", {{"githubProxyUrl", "https://late.example"}});
    auto lateRoot = host.engine.newQObject(late);
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("host-access"), false));
    QTRY_COMPARE(late->state(), EchoPluginOperation::Canceled);
    QVERIFY(host.network->githubProxyUrl().isEmpty());

    Host denied({}, true);
    auto *unapproved = hostAccess(denied, false);
    QVERIFY(unapproved);
    QObject::connect(denied.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
                     denied.runtime.permissions(),
                     [&denied](const QString &request, const QVariantMap &) {
                         denied.runtime.permissions()->decide(request, false);
                     });
    auto *blocked =
        unapproved->settings()->update("network", {{"githubProxyUrl", "https://blocked.example"}});
    auto blockedRoot = denied.engine.newQObject(blocked);
    QTRY_COMPARE(blocked->state(), EchoPluginOperation::Failed);
    QVERIFY(denied.network->githubProxyUrl().isEmpty());
}
void PluginRuntimeTest::builtGithubAccelerateStartupAndTakeover()
{
    const auto archive = qEnvironmentVariable("ECHO_GITHUB_ACCELERATE_PACKAGE");
    if (archive.isEmpty())
        QSKIP("Set ECHO_GITHUB_ACCELERATE_PACKAGE to the built GitHub accelerator package");
    Host host({}, true);
    QObject::connect(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested,
                     host.runtime.permissions(),
                     [&host](const QString &request, const QVariantMap &) {
                         host.runtime.permissions()->decide(request, true);
                     });
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int requests = 0;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            socket->readAll();
            ++requests;
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}");
            socket->disconnectFromHost();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    });
    const auto mirror = "http://127.0.0.1:" + QString::number(server.serverPort());
    const auto source = host.temporary.path() + "/github-source";
    QVERIFY(PluginPackage::extractArchive(archive, source).isEmpty());
    QFile file(source + "/entry.mjs");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto entry = file.readAll();
    file.close();
    // Seed public mirror data through the real private KV owner, then reload
    // the unmodified package entry. No production network/user data is touched.
    write(source + "/entry.mjs", "export function activate(c){}\n");
    host.runtime.importDirectory(source);
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("github-accelerate")),
                 PluginRuntime::Active);
    const auto installation = host.runtime.installationForId("github-accelerate");
    auto *seed = host.runtime.context(installation);
    auto *data = seed->io()->writeValue(
        "data",
        QVariantMap{
            {"version", "1.0.0"},
            {"update", ""},
            {"test", QVariantMap{{"url", mirror + "/probe"}, {"random", false}, {"timeout", 1000}}},
            {"mirrors", QVariantList{mirror}}});
    auto dataRoot = host.engine.newQObject(data);
    QTRY_COMPARE(data->state(), EchoPluginOperation::Succeeded);
    auto *date = seed->io()->writeValue("lastUpdateDate",
                                        QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd"));
    auto dateRoot = host.engine.newQObject(date);
    QTRY_COMPARE(date->state(), EchoPluginOperation::Succeeded);
    write(source + "/entry.mjs", entry);
    QVERIFY(host.runtime.reload(installation));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
    QTRY_COMPARE_WITH_TIMEOUT(host.network->githubProxyUrl(), mirror, 10000);
    QCOMPARE(requests, 1);
    auto *scope = host.runtime.context(installation);
    QTRY_VERIFY(scope->ui()->state().value("controlled").toBool());
    QVERIFY(!scope->ui()->settingsComponent().isEmpty());
    WindowController windows(host.settings, false);
    auto window = ecosystemWindow(host, R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Settings
import EchoMusic.Shell
import EchoMusic.Theme
ApplicationWindow {
    id: win
    required property ShellSettings settings
    required property WindowController windowService
    required property NetworkPreferences network
    width: 1000; height: 850; visible: true; color: Theme.main
    NetworkSettingsSection {
        width: parent.width - 48; x: 24; y: 24
        settings: win.settings; windowService: win.windowService; network: win.network
    }
})",
                                  {{"settings", QVariant::fromValue(&host.shellSettings)},
                                   {"windowService", QVariant::fromValue(&windows)},
                                   {"network", QVariant::fromValue(host.network.get())}});
    QVERIFY(window);
    QCOMPARE(window->property("network").value<NetworkPreferences *>(), host.network.get());
    auto *quick = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(quick);
    QTRY_VERIFY(visual(quick->contentItem(), "githubAccelerateTakeover"));
    auto *input = visual(quick->contentItem(), "settingsGithubProxyUrl");
    QVERIFY(input);
    QCOMPARE(input->property("text").toString(), mirror);
    QTRY_VERIFY(!input->isVisible());
    auto *hint = visual(quick->contentItem(), "githubAccelerateTakeover");
    QTRY_VERIFY(hint->isVisible());
    QVERIFY(hint->width() > 0 && hint->height() > 0);
    const auto screenshots = qEnvironmentVariable("ECHO_PLUGIN_NETWORK_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshots));
        for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
            host.theme.setMode(mode);
            QTest::qWait(80);
            QVERIFY(quick->grabWindow().save(screenshots + (mode == ThemeStore::Light
                                                                ? "/takeover-light.png"
                                                                : "/takeover-dark.png")));
        }
    }
    for (const auto &record : host.runtime.permissions()->records())
        if (record.toMap().value("capability") == "hostSettings")
            QVERIFY(host.runtime.permissions()->revoke(record.toMap().value("id").toString()));
    QTRY_VERIFY(input->isVisible());
    QTRY_VERIFY(!visual(quick->contentItem(), "githubAccelerateTakeover"));
    QCOMPARE(host.network->githubProxyUrl(), mirror);
    QCOMPARE(requests, 1);
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QCOMPARE(host.network->githubProxyUrl(), mirror);
}
void PluginRuntimeTest::hostActionsDynamicAsyncAndLifecycle()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *model = host.shell.playerbarActions();
    model->setCapacity(ShellActionModel::Right, 4);
    auto definition = js(
        host,
        R"(({title:'动态操作', icon:'music',tooltip:'实际提示',defaultPlacement:'right',order:3,active:function(){probe.volumeReads=(probe.volumeReads||0)+1;return c.player.volume>50;},badge:function(){probe.countReads=(probe.countReads||0)+1;return c.ui.state.count||0;},badgeTitle:'计数',visible:function(){return !c.ui.state.hidden;},disabled:function(){return !!c.ui.state.disabled;},onClick:function(){probe.runs=(probe.runs||0)+1;return new Promise(function(resolve){probe.finishAction=resolve;});}}))");
    auto *action = scope->ui()->registerPlayerbarActionDefinition("dynamic", definition);
    QVERIFY(action);
    auto actionRoot = host.engine.newQObject(action);
    const auto key = action->key();
    QTRY_COMPARE(action->state().value("badge").toString(), "0");
    const int initialReads = js(host, "probe.volumeReads").toInt();
    QVERIFY(initialReads > 0);
    emit host.playback.positionChanged();
    emit host.playback.clockChanged();
    emit host.playback.changed();
    QCoreApplication::processEvents();
    QCOMPARE(js(host, "probe.volumeReads").toInt(), initialReads);
    host.playback.setVolume(host.playback.volume() == 40 ? 60 : 40);
    QTRY_COMPARE(js(host, "probe.volumeReads").toInt(), initialReads + 1);
    QCOMPARE(js(host, "probe.countReads").toInt(), 1);
    QVERIFY(model->activate(key));
    QVERIFY(action->busy());
    QVERIFY(!model->activate(key));
    QTRY_COMPARE(js(host, "probe.runs").toInt(), 1);
    scope->ui()->setState({{"count", 12}});
    QTRY_COMPARE(action->state().value("badge").toString(), "12");
    js(host, "probe.finishAction('done')");
    QTRY_VERIFY(!action->busy());
    const int row = actionRow(model, key);
    QVERIFY(row >= 0);
    QCOMPARE(model->data(model->index(row), ShellActionModel::TooltipRole).toString(), "实际提示");
    QVERIFY(model->setPlacement(key, ShellActionModel::Left));
    QVERIFY(action->update(js(host, "({title:'更新',badge:'new',onClick:function(){return "
                                    "Promise.reject(new Error('async action failure'));}})")));
    QTRY_COMPARE(action->state().value("title").toString(), "更新");
    QCOMPARE(
        model->data(model->index(actionRow(model, key)), ShellActionModel::PreferredRole).toInt(),
        int(ShellActionModel::Left));
    QSignalSpy failed(scope, &EchoPluginContext::callbackFailed);
    QVERIFY(model->activate(key));
    QTRY_COMPARE(failed.count(), 1);
    QTRY_VERIFY(!action->busy());
    scope->ui()->setState({{"hidden", true}});
    QTRY_VERIFY(!action->state().value("visible").toBool());
    QVERIFY(!model->activate(key));
    auto *replacement = scope->ui()->registerPlayerbarActionDefinition(
        "dynamic", js(host, "({title:'替换',icon:'music',onClick:function(){return new "
                            "Promise(function(resolve){probe.lateAction=resolve;});}})"));
    QVERIFY(replacement);
    auto keepReplacement = host.engine.newQObject(replacement);
    QVERIFY(!action->active());
    action->dispose();
    QVERIFY(replacement->active());
    auto *pending = replacement->invoke();
    auto keepPending = host.engine.newQObject(pending);
    QTRY_VERIFY(js(host, "probe.lateAction").isCallable());
    host.api.advanceSession();
    QVERIFY(!replacement->active());
    QTRY_COMPARE(pending->state(), EchoPluginOperation::Canceled);
    QCOMPARE(actionRow(model, key), -1);
    js(host, "probe.lateAction('late')");
    QCoreApplication::processEvents();
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
}
void PluginRuntimeTest::hostActionsProductionHoverBadgeAndBusy()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *model = host.shell.playerbarActions();
    model->setCapacity(ShellActionModel::Right, 32);
    auto *action = scope->ui()->registerPlayerbarActionDefinition(
        "hover", js(host, "({title:'悬停操作',icon:'music',tooltip:'悬停提示',trigger:'hover',"
                          "defaultPlacement:'right',badge:7,badgeTitle:'数字',onClick:function(){"
                          "probe.hovers=(probe.hovers||0)+1;return new "
                          "Promise(function(resolve){probe.finishHover=resolve;});}})"));
    QVERIFY(action);
    auto keepAction = host.engine.newQObject(action);
    auto *namedLikeHost = scope->ui()->registerPlayerbarActionDefinition(
        "play-toggle", js(host, "({title:'自定义操作',icon:'star',defaultPlacement:'right',"
                                "disabled:true,onClick:function(){}})"));
    QVERIFY(namedLikeHost);
    auto keepNamed = host.engine.newQObject(namedLikeHost);

    auto *titleAction = scope->ui()->registerTitlebarActionDefinition(
        "menu",
        js(host, "({title:'标题栏插件',icon:'music',tooltip:'更多提示',badge:2,onClick:function(){"
                 "probe.titleClicks=(probe.titleClicks||0)+1;return Promise.resolve();}})"));
    QVERIFY(titleAction);
    auto keepTitle = host.engine.newQObject(titleAction);
    auto window =
        ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Shell
ApplicationWindow {
 id: root; required property ShellActionModel actions; required property ShellActionModel titleActions
 width:500;height:420;visible:true
 PlayerActionStrip {objectName:'realPluginStrip';x:30;y:50;actions:root.actions;zone:ShellActionModel.Right;playbackLoading:true}
 Item {id:anchor;x:330;y:30;width:30;height:30}
 function openTitleMenu(){titleMenu.open();}
 function closeTitleMenu(){titleMenu.close();}
 EchoPopupLoader {id:titleMenu;hostItem:root.contentItem;sourceComponent:Component {TitleBarMorePopup {actions:root.titleActions;anchorItem:anchor}}}
})",
                        {{"actions", QVariant::fromValue(model)},
                         {"titleActions", QVariant::fromValue(host.shell.titlebarActions())}});
    QVERIFY(window);
    auto *win = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(Test::prepareNativeInput(win));
    QQuickItem *button = nullptr;
    QTRY_VERIFY(button = visual(win->contentItem(), "playerbar-action-hover"));
    auto *badge = visual(button, "actionBadge");
    QVERIFY(badge);
    QVERIFY(badge->isVisible());
    QQuickItem *customButton = nullptr;
    QTRY_VERIFY(customButton = visual(win->contentItem(), "playerbar-action-play-toggle"));
    QVERIFY(!customButton->isEnabled());
    QVERIFY(!customButton->property("animatePlayPause").toBool());
    QCOMPARE(customButton->width(), 36.);

    QCOMPARE(button->property("tooltipText").toString(), "悬停提示 · 数字: 7");
    const auto center =
        button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
    QTest::mouseMove(win, center);
    QTRY_COMPARE(js(host, "probe.hovers").toInt(), 1);
    QTRY_VERIFY(action->busy());
    QPointer<QQuickItem> spinner;
    QTRY_VERIFY(spinner = visual(button, "actionBusyIndicator"));
    QTRY_VERIFY(spinner->isVisible());
    js(host, "probe.finishHover()");
    QTRY_VERIFY(!action->busy());
    QTRY_VERIFY(!spinner || !spinner->isVisible());
    QTest::qWait(80);
    QCOMPARE(js(host, "probe.hovers").toInt(), 1);
    QTest::mouseMove(win, QPoint(450, 220));
    QVERIFY(QMetaObject::invokeMethod(window.get(), "openTitleMenu"));
    QQuickItem *menuButton = nullptr;
    QTRY_VERIFY(menuButton =
                    visual(win->contentItem(), "titlebarMenuAction-" + titleAction->key()));
    const auto menuCenter =
        menuButton->mapToScene(QPointF(menuButton->width() / 2, menuButton->height() / 2))
            .toPoint();
    QTest::mouseClick(win, Qt::LeftButton, Qt::NoModifier, menuCenter);
    QTRY_COMPARE(js(host, "probe.titleClicks").toInt(), 1);
    QVERIFY(QMetaObject::invokeMethod(window.get(), "closeTitleMenu"));
    host.runtime.setEnabled(host.runtime.installationForId("host-access"), false);
    QTRY_VERIFY(!visual(win->contentItem(), "playerbar-action-hover"));
}
void PluginRuntimeTest::hostCoverFallbackPriorityErrorsThemeAndRetirement()
{
    Host host;
    auto *scope = hostAccess(host);
    QVERIFY(scope);
    auto *registry = EchoCoverRegistry::forEngine(host.engine);
    QVERIFY(registry);
    auto *base = registration(
        host, scope->cover()->setFallback(
                  "base",
                  js(host, "(function(v){probe.coverContext=v; return "
                           "c.cover.createThemedIconCoverUrl('music',v.accentColor);})"),
                  1));
    QVERIFY(base);
    auto keepBase = host.engine.newQObject(base);
    const auto lowUrl = scope->cover()->createThemedIconCoverUrl("music", "#123456");
    QVERIFY(lowUrl.startsWith("data:image/svg+xml;base64,"));
    QVERIFY(scope->cover()->createThemedIconCoverUrl("nonexistent-icon").isEmpty());
    const QVariantMap custom{
        {"icon", QVariantMap{{"body", "<path fill='currentColor' d='M1 1h20v20H1z'/>"},
                             {"width", 24},
                             {"height", 24}}},
        {"color", "#336699"}};
    const auto customUrl = scope->cover()->createThemedIconCoverUrl(custom);
    QVERIFY(customUrl.startsWith("data:image/svg+xml;base64,"));
    const auto svg = QByteArray::fromBase64(customUrl.section(',', 1).toLatin1());
    QVERIFY(svg.contains("#336699"));
    QVERIFY(svg.contains("M1 1h20v20H1z"));
    QVERIFY(scope->cover()
                ->createThemedIconCoverUrl(
                    QVariantMap{{"icon", QVariantMap{{"body", "<script>alert(1)</script>"}}}})
                .isEmpty());
    QVERIFY(scope->cover()
                ->createThemedIconCoverUrl(QVariantMap{
                    {"icon", QVariantMap{{"body", "<use href='file:///private/secret'/>"}}}})
                .isEmpty());
    QVERIFY(scope->cover()
                ->createThemedIconCoverUrl(
                    QVariantMap{{"icon", QVariantMap{{"body", "<path onload='alert(1)'/>"}}}})
                .isEmpty());
    auto window = ecosystemWindow(host, R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
ApplicationWindow {width:300;height:240;visible:true; EchoCover {objectName:'realFallbackCover';x:30;y:30;width:100;height:100;coverScope:'mini';coverAlt:'当前歌曲'} })");
    QVERIFY(window);
    auto *win = qobject_cast<QQuickWindow *>(window.get());
    auto *cover = visual(win->contentItem(), "realFallbackCover");
    QVERIFY(cover);
    auto *source = cover->findChild<EchoCoverSource *>();
    QVERIFY(source);
    QTRY_VERIFY(!source->resolvedSource().isEmpty());
    QTRY_COMPARE(cover->property("status").toInt(), 1); // real Image.Ready
    QCOMPARE(js(host, "probe.coverContext.reason").toString(), "empty");
    QCOMPARE(js(host, "probe.coverContext.scope").toString(), "mini");
    cover->setProperty("source", QUrl(customUrl));
    QTRY_COMPARE(source->resolvedSource(), QUrl(customUrl));
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    const auto normalCalls = js(host, "probe.coverCalls").toInt();
    host.theme.setAccent(QColor("#992266"));
    QTest::qWait(50);
    QCOMPARE(js(host, "probe.coverCalls").toInt(), normalCalls);
    cover->setProperty("source", QUrl{});
    QTRY_COMPARE(js(host, "probe.coverContext.reason").toString(), "empty");
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    const auto oldUrl = source->resolvedSource();
    host.theme.setAccent(QColor("#135799"));
    QTRY_VERIFY(source->resolvedSource() != oldUrl);
    auto *top = registration(
        host,
        scope->cover()->setFallback(
            "top",
            js(host, "(function(){return c.cover.createThemedIconCoverUrl('star','#aa3344');})"),
            10));
    QVERIFY(top);
    auto keepTop = host.engine.newQObject(top);
    const QUrl topUrl(scope->cover()->createThemedIconCoverUrl("star", "#aa3344"));
    QTRY_COMPARE(source->resolvedSource(), topUrl);
    top->dispose();
    QTRY_VERIFY(source->resolvedSource() != topUrl);
    // A bad high-priority candidate must fall through after an actual decoder error.
    auto *broken = registration(
        host, scope->cover()->setFallback(
                  "broken", js(host, "(function(){return 'data:image/png;base64,YmFk';})"), 20));
    QVERIFY(broken);
    auto keepBroken = host.engine.newQObject(broken);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    QTRY_VERIFY(source->resolvedSource().toString().startsWith("data:image/svg+xml"));
    cover->setProperty("source", QUrl("http://127.0.0.1:1/absent.png"));
    QTRY_COMPARE(js(host, "probe.coverContext.reason").toString(), "error");
    QCOMPARE(js(host, "probe.coverContext.failedUrl").toString(), "http://127.0.0.1:1/absent.png");
    cover->setProperty("resourceActive", false);
    QTRY_VERIFY(source->resolvedSource().isEmpty());
    cover->setProperty("resourceActive", true);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    const auto secondPackage =
        pluginPackage(host.temporary.path(), "host-cover-b", "export function activate(c){}",
                      {{"capabilities", QJsonArray{"cover"}}});
    host.runtime.importDirectory(secondPackage);
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("host-cover-b")),
                 PluginRuntime::Active);
    auto *second = host.runtime.context(host.runtime.installationForId("host-cover-b"));
    QVERIFY(second);
    const auto secondUrl = second->cover()->createThemedIconCoverUrl("star", "#1166aa");
    auto secondCallback = js(host, "(function(){return '" + secondUrl + "';})");
    auto *secondLease =
        registration(host, second->cover()->setFallback("shared", secondCallback, 5));
    QVERIFY(secondLease);
    auto secondRoot = host.engine.newQObject(secondLease);
    QTRY_COMPARE(source->resolvedSource(), QUrl(secondUrl));
    host.runtime.setEnabled(host.runtime.installationForId("host-cover-b"), false);
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("host-cover-b")),
                 PluginRuntime::Disabled);
    QTRY_VERIFY(source->resolvedSource() != QUrl(secondUrl));
    QVERIFY(!secondLease->active());
    for (const auto &record : host.runtime.permissions()->records())
        if (record.toMap().value("capability") == "cover")
            QVERIFY(host.runtime.permissions()->revoke(record.toMap().value("id").toString()));
    QTRY_COMPARE(registry->count(), 0);
    QTRY_VERIFY(source->resolvedSource().isEmpty());
    auto *restored = registration(
        host,
        scope->cover()->setFallback(
            "restored",
            js(host,
               "(function(v){return c.cover.createThemedIconCoverUrl('music',v.accentColor);})")));
    QVERIFY(restored);
    auto keepRestored = host.engine.newQObject(restored);
    QTRY_COMPARE(cover->property("status").toInt(), 1);
    host.api.advanceSession();
    QCOMPARE(registry->count(), 0);
    QTRY_VERIFY(source->resolvedSource().isEmpty());
    QVERIFY(!base->active());
    QVERIFY(!broken->active());
}
void PluginRuntimeTest::hostAccessAuthorizationCancellationAndDisable()
{
    Host host;
    auto *scope = hostAccess(host, false);
    QVERIFY(scope);
    QSignalSpy questions(host.runtime.permissions(), &PluginPermissionStore::confirmationRequested);
    auto *read = scope->settings()->read("playback");
    auto keep = host.engine.newQObject(read);
    QTRY_COMPARE(questions.count(), 1);
    host.runtime.permissions()->decide(questions.at(0).at(0).toString(), false);
    QTRY_COMPARE(read->errorCode(), "PermissionDenied");
    auto *pending = scope->ui()->navigation()->navigate(
        {{"name", "search"}, {"query", QVariantMap{{"q", "forbidden"}}}});
    auto keepPending = host.engine.newQObject(pending);
    QTRY_COMPARE(questions.count(), 2);
    pending->cancel();
    host.runtime.permissions()->decide(questions.at(1).at(0).toString(), true);
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
    QVERIFY(host.router.current()->query().isEmpty());
    auto *fallback = scope->cover()->setFallback(
        "waiting", js(host, "(function(){return c.cover.createThemedIconCoverUrl();})"));
    auto keepFallback = host.engine.newQObject(fallback);
    QTRY_COMPARE(questions.count(), 3);
    host.runtime.setEnabled(host.runtime.installationForId("host-access"), false);
    QTRY_COMPARE(fallback->state(), EchoPluginOperation::Canceled);
    QTRY_COMPARE(host.runtime.state(host.runtime.installationForId("host-access")),
                 PluginRuntime::Disabled);
    QVERIFY(!host.runtime.permissions()->waiting(host.runtime.installationForId("host-access")));
    QCOMPARE(EchoCoverRegistry::forEngine(host.engine)->count(), 0);
}
