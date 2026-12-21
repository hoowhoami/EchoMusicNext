#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "EchoPluginPermissions.h"
#include "EchoPluginUiParts.h"
#include "EchoPluginUiStyles.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiPartRegistration.h"
#include "EchoUiPartMount.h"
#include "EchoUiStructure.h"
#include "EchoUiScope.h"
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QStandardItemModel>
#include <QQmlContext>
namespace
{
QByteArray partWindow = R"(
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
ApplicationWindow {
 id: win; width: 600; height: 320; visible: true
 property color baseColor: "#112233"
 property string resourceKey: "song-a"
 property int activationCount: 0
 property real sampleScale: 1
 property real clippedOffset: 0
 color: Theme.main
 Item { width: win.width / win.sampleScale; height: win.height / win.sampleScale; scale: win.sampleScale; transformOrigin: Item.TopLeft
 RowLayout {
  id: layout; x: 24; y: 24; spacing: 8
  EchoButton { objectName: "partButton"; text: "播放 Play"; foreground: win.baseColor; accent: false; onClicked: win.activationCount++ }
  EchoButton { objectName: "partOtherButton"; text: "其它"; accent: false }
 }
 Item {
  x: 440; y: 120; width: 140; height: 50; clip: true
  EchoUiPartHost { objectName: "clippedPublicHost"; partRole: "page.clip"; partKey: "clip"; width: 140; height: 50; y: win.clippedOffset }
 }
 Row {
  x: 24; y: 270; spacing: 8
  EchoSwitch { objectName: "partSwitch"; checked: true }
  EchoCheckBox { objectName: "partCheck"; checked: true }
  EchoSelect { objectName: "partSelect"; options: [{label:"选项",value:"one"}]; value: "one" }
 }
 EchoIconButton { objectName: "partIcon"; glyph: "star"; text: "Style"; enabled: false; x: 500; y: 24 }
 EchoUiPartHost {
  id: host; objectName: "publicHost"; x: 24; y: 100; width: 400; height: 150
  partRole: "page.test"; partKey: win.resourceKey
  Rectangle { objectName: "originalPartBody"; anchors.fill: parent; color: win.baseColor }
 }
 }
})";
std::unique_ptr<QObject> createPartWindow(Host &host)
{
    QQmlComponent component(&host.engine);
    component.setData(partWindow, QUrl("qrc:/ui-parts-production-controls.qml"));
    auto *root = component.create();
    if (!root)
        qWarning().noquote() << component.errorString();
    return std::unique_ptr<QObject>(root);
}
QString activatePartPlugin(Host &host, const QString &id, const QByteArray &body,
                           const QByteArray &component = {})
{
    const auto source =
        pluginPackage(host.temporary.path(), id, "export function activate(c) { " + body + " }");
    if (!component.isEmpty())
        write(source + "/Mount.qml", component);
    host.runtime.importDirectory(source);
    QElapsedTimer elapsed;
    elapsed.start();
    QString installation;
    while (elapsed.elapsed() < 5000) {
        installation = host.runtime.installationForId(id);
        if (!host.runtime.loading() &&
            (installation.isEmpty() || host.runtime.state(installation) == PluginRuntime::Active ||
             host.runtime.state(installation) == PluginRuntime::Failed))
            break;
        QTest::qWait(1);
    }
    return installation;
}
QByteArray mountComponent = R"(
import QtQuick
import QtQuick.Layouts
import EchoMusic.PluginSdk 1.0
Rectangle {
 required property EchoPluginContext plugin
 required property EchoUiPartRef part
 objectName: "publicPartMountedVisual"
 implicitWidth: 32; implicitHeight: 24
 color: "#ff0066"
})";
} // namespace
void PluginRuntimeTest::uiStyleLayersRestoreLiveBindings()
{
    Host host;
    host.theme.setMotionEnabled(false);
    auto root = createPartWindow(host);
    QVERIFY(root);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(Test::prepareNativeInput(window));
    auto *button = visual(window->contentItem(), "partButton");
    QVERIFY(button);
    auto *label = visual(button, "buttonLabel");
    QVERIFY(label);
    auto *background = button->property("background").value<QQuickItem *>();
    QVERIFY(background);
    const auto baseRadius = background->property("radius").toDouble();
    const auto a = activatePartPlugin(host, "test.style-a", R"(
 const rule = c.ui.styles.registerRule('paint', {role:'control.button',key:'partButton'}, {foreground:'#006633',radius:18}, 5);
 if (!rule) throw new Error(c.ui.styles.errorMessage);
 c.registerCommand('patch', function() { return rule.update({foreground:'#005599',radius:20}); });
)");
    QCOMPARE(host.runtime.state(a), PluginRuntime::Active);
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#006633"));
    QTRY_COMPARE(background->property("radius").toDouble(), 18.);
    const auto b = activatePartPlugin(host, "test.style-b", R"(
 const rule = c.ui.styles.registerRule('paint', {role:'control.button',key:'partButton'}, {foreground:'#990055'}, 10);
 if (!rule) throw new Error(c.ui.styles.errorMessage);
)");
    QCOMPARE(host.runtime.state(b), PluginRuntime::Active);
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#990055"));
    QCOMPARE(background->property("radius").toDouble(), 18.); // per-property, not whole-rule winner
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    registry->setEnabled(false);
    QTRY_COMPARE(background->property("radius").toDouble(), baseRadius);
    registry->setEnabled(true);
    QTRY_COMPARE(background->property("radius").toDouble(), 18.);
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#990055"));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const qreal scale : {1., 1.25}) {
            host.theme.setMode(mode);
            root->setProperty("sampleScale", scale);
            QTest::qWait(80);
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            const qreal ratio = image.width() / qreal(window->width());
            const auto area = label->mapRectToScene(label->boundingRect());
            const auto pixels = QRectF(area.topLeft() * ratio, area.size() * ratio)
                                    .toAlignedRect()
                                    .intersected(image.rect());
            int ink = 0;
            for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                for (int x = pixels.left(); x <= pixels.right(); ++x) {
                    const auto color = image.pixelColor(x, y);
                    if (qAbs(color.red() - 153) + color.green() + qAbs(color.blue() - 85) < 45)
                        ++ink;
                }
            QVERIFY2(ink > 10, "The real shared control must paint the winning plugin color");
            const auto directory = qEnvironmentVariable("ECHO_UI_PARTS_CAPTURE_DIR");
            if (!directory.isEmpty()) {
                QDir().mkpath(directory);
                QVERIFY(
                    image.save(directory + QString("/layers-%1-%2.png").arg(int(mode)).arg(scale)));
            }
        }
    root->setProperty("sampleScale", 1.);
    auto *scopeB = host.runtime.context(b);
    auto *oldRule = scopeB->findChild<EchoUiStyleRule *>();
    QVERIFY(oldRule);
    auto keepOldRule = host.engine.newQObject(oldRule);
    auto *replacementRule = scopeB->ui()->styles()->registerRule(
        "paint", {{"role", "control.button"}, {"key", "partButton"}}, {{"foreground", "#990055"}},
        5);
    QVERIFY(replacementRule);
    QVERIFY(!oldRule->active());
    oldRule->dispose();
    // Equal priority is independent of completion time: owner test.style-b wins.
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#990055"));
    QCOMPARE(EchoUiPartRegistry::forEngine(host.engine)->styleCount(), 2);
    auto *other = visual(window->contentItem(), "partOtherButton");
    QVERIFY(other);
    auto *otherLabel = visual(other, "buttonLabel");
    QVERIFY(otherLabel);
    auto *themeRule = scopeB->ui()->styles()->registerRule(
        "theme-font", {{"key", "partOtherButton"}},
        {{"foreground", "#c05a00"}, {"fontSize", 24}, {"fontWeight", 700}, {"letterSpacing", 1.5}});
    QVERIFY(themeRule);
    QTRY_COMPARE(otherLabel->property("font").value<QFont>().pixelSize(), 24);
    host.theme.setMode(ThemeStore::Light);
    host.theme.setMode(ThemeStore::Dark);
    QTRY_COMPARE(other->property("foreground").value<QColor>(), host.theme.text());
    QCOMPARE(otherLabel->property("font").value<QFont>().families(),
             other->property("font").value<QFont>().families());
    themeRule->dispose();
    QTRY_COMPARE(otherLabel->property("color").value<QColor>(), host.theme.text());
    QTRY_COMPARE(otherLabel->property("font").value<QFont>(),
                 other->property("font").value<QFont>());

    auto *icon = visual(window->contentItem(), "partIcon");
    QVERIFY(icon);
    auto *iconBackground = icon->property("background").value<QQuickItem *>();
    QVERIFY(iconBackground);
    QVERIFY(!iconBackground->property("item").value<QObject *>());
    auto *iconStyle = scopeB->ui()->styles()->registerRule("icon-paint", {{"key", "partIcon"}},
                                                           {{"foreground", "#ff0000"}});
    QVERIFY(iconStyle);
    QTest::qWait(20);
    QVERIFY2(!iconBackground->property("item").value<QObject *>(),
             "Foreground-only styles must not instantiate transparent backgrounds");
    QVERIFY(iconStyle->update({{"background", "#ff0066"}}));
    QTRY_VERIFY(iconBackground->property("item").value<QObject *>());
    window->hide();
    QTRY_VERIFY(!iconBackground->property("item").value<QObject *>());
    window->show();
    QTRY_VERIFY(iconBackground->property("item").value<QObject *>());
    iconStyle->dispose();
    QTRY_VERIFY(!iconBackground->property("item").value<QObject *>());
    auto *toggle = visual(window->contentItem(), "partSwitch");
    auto *check = visual(window->contentItem(), "partCheck");
    auto *select = visual(window->contentItem(), "partSelect");
    QVERIFY(toggle && check && select);
    auto *toggleIndicator = toggle->property("indicator").value<QQuickItem *>();
    auto *checkIndicator = check->property("indicator").value<QQuickItem *>();
    auto *selectBackground = select->property("background").value<QQuickItem *>();
    QVERIFY(toggleIndicator && checkIndicator && selectBackground);
    const auto originalToggle = toggleIndicator->property("color").value<QColor>();
    const auto originalCheck = checkIndicator->property("color").value<QColor>();
    const auto originalSelect = selectBackground->property("color").value<QColor>();
    auto *toggleRule = scopeB->ui()->styles()->registerRule("toggle", {{"key", "partSwitch"}},
                                                            {{"accent", "#123456"}});
    auto *checkRule = scopeB->ui()->styles()->registerRule("check", {{"key", "partCheck"}},
                                                           {{"accent", "#ab1234"}});
    auto *selectRule = scopeB->ui()->styles()->registerRule(
        "select", {{"key", "partSelect"}},
        {{"background", "#345678"}, {"foreground", "#fedcba"}, {"radius", 17}, {"fontSize", 19}});
    QVERIFY(toggleRule && checkRule && selectRule);
    QTRY_COMPARE(toggleIndicator->property("color").value<QColor>(), QColor("#123456"));
    QTRY_COMPARE(checkIndicator->property("color").value<QColor>().red(), 171);
    QTRY_COMPARE(selectBackground->property("color").value<QColor>(), QColor("#345678"));
    QTRY_COMPARE(selectBackground->property("radius").toDouble(), 17.);
    auto *selectContent = select->property("contentItem").value<QQuickItem *>();
    QVERIFY(selectContent);
    bool selectedTextStyled = false;
    for (auto *child : selectContent->childItems())
        if (child->property("text").toString() == QString::fromUtf8("选项") && child->isVisible()) {
            QCOMPARE(child->property("color").value<QColor>(), QColor("#fedcba"));
            QCOMPARE(child->property("font").value<QFont>().pixelSize(), 19);
            selectedTextStyled = true;
        }
    QVERIFY(selectedTextStyled);
    toggleRule->dispose();
    checkRule->dispose();
    selectRule->dispose();
    QTRY_COMPARE(toggleIndicator->property("color").value<QColor>(), originalToggle);
    QTRY_COMPARE(checkIndicator->property("color").value<QColor>(), originalCheck);
    QTRY_COMPARE(selectBackground->property("color").value<QColor>(), originalSelect);
    root->setProperty("baseColor", QColor("#667788"));
    QCOMPARE(button->property("foreground").value<QColor>(), QColor("#667788"));
    host.theme.setMode(ThemeStore::Dark);
    auto *scopeA = host.runtime.context(a);
    auto *op = scopeA->executeCommand("patch");
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QTRY_COMPARE(background->property("radius").toDouble(), 20.);
    auto *styles = scopeA->ui()->styles();
    QVERIFY(!styles->registerRule("invalid", {{"role", "control.button"}}, {{"width", 300}}, 0));
    QVERIFY(!styles->registerRule("invalid", {}, {{"foreground", "not a color"}}, 0));
    QVERIFY(!styles->registerRule("invalid", {{"bogus", "x"}}, {}, 0));
    QCOMPARE(label->property("color").value<QColor>(), QColor("#990055"));
    QVERIFY(host.runtime.setEnabled(b, false));
    QTRY_COMPARE(host.runtime.state(b), PluginRuntime::Disabled);
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#005599"));
    QVERIFY(host.runtime.setEnabled(a, false));
    QTRY_COMPARE(host.runtime.state(a), PluginRuntime::Disabled);
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#667788"));
    QTRY_COMPARE(background->property("radius").toDouble(), baseRadius);
    QCOMPARE(EchoUiPartRegistry::forEngine(host.engine)->styleCount(), 0);
    // The original binding remains live, rather than restoring an activation snapshot.
    root->setProperty("baseColor", QColor("#334455"));
    QTRY_COMPARE(label->property("color").value<QColor>(), QColor("#334455"));
    // Late instances pick up rules; a failed activation never leaves a style behind.
    QSignalSpy failures(&host.runtime, &PluginRuntime::pluginFailed);
    const auto failed = activatePartPlugin(host, "test.style-failed", R"(
 c.ui.styles.registerRule('paint', {}, {foreground:'#ff0000'});
 throw new Error('style activation must roll back');
)");
    QVERIFY(failed.isEmpty());
    QVERIFY(!failures.isEmpty());
    QVERIFY(failures.last()[1].toString().contains("style activation must roll back"));
    QCOMPARE(EchoUiPartRegistry::forEngine(host.engine)->styleCount(), 0);
}
void PluginRuntimeTest::uiPartsIdentityObservationAndPublicActions()
{
    Host host;
    const auto installation = activatePartPlugin(host, "test.parts", R"(
 c.ui.setState({added:0,removed:0,events:0});
 if (!c.ui.parts.observeChanges('rows',{role:'song.row'},['modelContext'],function(e) {
    if (e.type === 'changed') c.ui.setState(Object.assign({},c.ui.state,{row:e.part.key, updates:(c.ui.state.updates || 0)+1}));
 })) throw new Error(c.ui.parts.errorMessage);
 if (c.ui.parts.observeChanges('bad',{role:'control.button'},['misspelled'],()=>{}))
    throw new Error('unknown change accepted');
 c.ui.parts.observeChanges('watch',{role:'control.button'},['event'],function(e) {
  if (e.part.key !== 'partButton' && e.part.key !== 'partOtherButton') return;
  var s=c.ui.state;
  c.ui.setState(Object.assign({},s,{added:s.added+(e.type==='added'?1:0), removed:s.removed+(e.type==='removed'?1:0), events:s.events+(e.type==='event'?1:0)}));
 });
)");
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    auto root = createPartWindow(host);
    QVERIFY(root);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(Test::prepareNativeInput(window));
    QTRY_COMPARE(scope->ui()->state().value("added").toInt(), 2);
    auto *parts = scope->ui()->parts();
    auto *button = parts->query({{"role", "control.button"}, {"key", "partButton"}});
    QVERIFY(button);
    auto keep = host.engine.newQObject(button);
    QVERIFY(button->valid());
    QVERIFY(button->visible());
    QVERIFY(!button->window().isEmpty());
    QCOMPARE(button->geometry().size(),
             QSizeF(visual(window->contentItem(), "partButton")->width(), 36));
    auto *op = button->invoke("activate");
    QVERIFY(op);
    QCOMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(root->property("activationCount").toInt(), 1);
    QTRY_COMPARE(scope->ui()->state().value("events").toInt(), 1);
    QQmlComponent rows(&host.engine);
    rows.setData(R"(
import QtQuick
import EchoMusic.Music
Column {
 width: 560
 component RowItem: SongRow {
    width: parent.width; height: 60; geometry: SongListGeometry {}
    resourceId: "song-" + index; title: "Title " + index; artistText: "Artist"
    albumText: "Album"; coverUrl: ""; durationText: "03:00"; extraText: ""
    artistLinks: []; albumId: ""
 }
 RowItem { id: first; index: 1 }
 RowItem { index: 2 }
 function edit() { first.title = "Changed"; first.favorite = true }
})",
                 QUrl("qrc:/part-song-rows.qml"));
    std::unique_ptr<QObject> list(rows.create());
    QVERIFY2(list, qPrintable(rows.errorString()));
    auto *column = qobject_cast<QQuickItem *>(list.get());
    QVERIFY(column);
    column->setParentItem(window->contentItem());
    QTRY_COMPARE(parts->queryAll({{"role", "song.row"}}).size(), 2);
    auto *first = parts->queryUnique({{"role", "song.row"}, {"key", "song-1"}});
    auto *other = parts->queryUnique({{"role", "song.row"}, {"key", "song-2"}});
    QVERIFY(first && other);
    const auto pinFirst = host.engine.newQObject(first);
    const auto pinOther = host.engine.newQObject(other);
    QCoreApplication::processEvents();
    QCOMPARE(scope->ui()->state().value("updates").toInt(), 0);
    QSignalSpy otherChanges(other, &EchoUiPartRef::modelContextChanged);
    column->setWidth(520);
    QCoreApplication::processEvents();
    QCOMPARE(scope->ui()->state().value("updates").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(column, "edit"));
    QTRY_COMPARE(scope->ui()->state().value("updates").toInt(), 1);
    QCOMPARE(scope->ui()->state().value("row").toString(), "song-1");
    const auto song = first->modelContext().value("values").toMap().value("song").toMap();
    QCOMPARE(song.value("title").toString(), "Changed");
    QVERIFY(song.value("favorite").toBool());
    QCOMPARE(otherChanges.size(), 0);
    list.reset();
    QVERIFY(!first->valid() && !other->valid());
    auto *page = parts->query({{"role", "page.test"}});
    QVERIFY(page);
    auto keepPage = host.engine.newQObject(page);
    const auto oldId = page->id();
    QSignalSpy invalidated(page, &EchoUiPartRef::invalidated);
    root->setProperty("resourceKey", "song-b");
    QTRY_VERIFY(!page->valid());
    QCOMPARE(invalidated.count(), 1);
    auto *next = parts->query({{"role", "page.test"}});
    QVERIFY(next);
    QVERIFY(next->id() != oldId);
    QCOMPARE(next->key(), "song-b");
    QVERIFY(!parts->query({{"id", oldId}}));
    const auto startCount = EchoUiPartRegistry::forEngine(host.engine)->partCount();
    QVERIFY(startCount >= 3);
    // Session changes reject old commands immediately and republish identities.
    const auto previousId = button->id();
    QVERIFY(QMetaObject::invokeMethod(&host.api, "sessionChanged", Q_ARG(qulonglong, 1)));
    QVERIFY(!button->valid());
    QTRY_VERIFY(parts->query({{"role", "control.button"}, {"key", "partButton"}})->id() !=
                previousId);
    QTRY_COMPARE(scope->ui()->state().value("removed").toInt(), 2);
    const int removedBeforeClose = scope->ui()->state().value("removed").toInt();
    root.reset();
    QTRY_VERIFY(!button->valid());
    QTRY_COMPARE(scope->ui()->state().value("removed").toInt(), removedBeforeClose + 2);
    QCOMPARE(EchoUiPartRegistry::forEngine(host.engine)->partCount(), 0);
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    QVERIFY(!button->valid());
}
void PluginRuntimeTest::uiPartMountsReplaceAndRetire()
{
    Host host;
    auto root = createPartWindow(host);
    QVERIFY(root);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(Test::prepareNativeInput(window));
    const auto a = activatePartPlugin(host, "test.mount-a", "", mountComponent);
    QCOMPARE(host.runtime.state(a), PluginRuntime::Active);
    auto *scope = host.runtime.context(a);
    auto *parts = scope->ui()->parts();
    auto *part = parts->query({{"role", "page.test"}});
    QVERIFY(part);
    auto keep = host.engine.newQObject(part);
    auto *mount = parts->mount("replacement", part, "replace", "Mount.qml", 0);
    QVERIFY(mount);
    auto keepMount = host.engine.newQObject(mount);
    QTRY_VERIFY(mount->loaded());
    auto *original = visual(window->contentItem(), "originalPartBody");
    QVERIFY(original);
    QTRY_VERIFY(!original->isVisible());
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    registry->setEnabled(false);
    QTRY_VERIFY(original->isVisible() && !mount->loaded());
    registry->setEnabled(true);
    QTRY_VERIFY(!original->isVisible() && mount->loaded());
    QPointer<QQuickItem> first = visual(window->contentItem(), "publicPartMountedVisual");
    QVERIFY(first);
    QCOMPARE(first->size(), QSizeF(400, 150));
    const auto b = activatePartPlugin(host, "test.mount-b", R"(
 var p=c.ui.parts.query({role:'page.test'});
 if (!p || !c.ui.parts.mount('replacement',p,'replace','Mount.qml',10)) throw new Error('mount unavailable');
)",
                                      mountComponent);
    QCOMPARE(host.runtime.state(b), PluginRuntime::Active);
    QTRY_VERIFY(first.isNull());
    QTRY_VERIFY(!original->isVisible());
    auto *topMount = host.runtime.context(b)->findChild<EchoUiPartMount *>();
    QVERIFY(topMount);
    topMount->dispose();
    QVERIFY2(mount->loaded() || original->isVisible(),
             "A withdrawn replacement must not hide native contents while its fallback reloads");
    QVERIFY(host.runtime.setEnabled(b, false));
    QTRY_COMPARE(host.runtime.state(b), PluginRuntime::Disabled);
    QTRY_VERIFY(mount->loaded());
    QPointer<QQuickItem> restored = visual(window->contentItem(), "publicPartMountedVisual");
    QVERIFY(restored);
    window->hide();
    QTRY_VERIFY(restored.isNull());
    QTRY_VERIFY(!mount->loaded());
    window->show();
    QTRY_VERIFY(mount->loaded());
    // All insertion modes create real package QML, and disposal releases it.
    for (const auto &position :
         {"append", "prepend", "before", "after", "background", "foreground"}) {
        auto *handle = parts->mount(QString("mount-") + position, part, position, "Mount.qml");
        QVERIFY(handle);
        QTRY_VERIFY(handle->loaded());
        handle->dispose();
        QTRY_VERIFY(!handle->loaded());
    }
    auto *clippedRef = parts->query({{"role", "page.clip"}});
    QVERIFY(clippedRef);
    auto keepClippedRef = host.engine.newQObject(clippedRef);
    auto *clippedMount = parts->mount("clipped-layer", clippedRef, "foreground", "Mount.qml");
    QVERIFY(clippedMount);
    auto keepClippedMount = host.engine.newQObject(clippedMount);
    QTRY_VERIFY(clippedMount->loaded());
    root->setProperty("clippedOffset", 100);
    QTRY_VERIFY(!clippedRef->visible());
    QTRY_VERIFY(!clippedMount->loaded());
    QVERIFY(clippedRef->valid()); // culling is not delegate identity reuse
    root->setProperty("clippedOffset", 0);
    QTRY_VERIFY(clippedMount->loaded());
    clippedMount->dispose();
    auto *buttonRef = parts->query({{"role", "control.button"}, {"key", "partButton"}});
    QVERIFY(buttonRef);
    auto *button = visual(window->contentItem(), "partButton");
    auto *before = parts->mount("layout-before", buttonRef, "before", "Mount.qml");
    QVERIFY(before);
    QTRY_VERIFY(before->loaded());
    QQuickItem *inserted = nullptr;
    for (auto *child : button->parentItem()->childItems())
        if (child->objectName() == "publicPartMountedVisual")
            inserted = child;
    QVERIFY(inserted);
    QTRY_VERIFY(inserted->x() + inserted->width() <= button->x());
    QPointer<QQuickItem> insertedGuard = inserted;
    before->dispose();
    QTRY_VERIFY(insertedGuard.isNull());
    const auto buttonWidth = button->width();
    auto *replaceButton = parts->mount("replace-button", buttonRef, "replace", "Mount.qml");
    QVERIFY(replaceButton);
    QTRY_VERIFY(replaceButton->loaded());
    QTRY_COMPARE(button->width(), buttonWidth);
    auto *activation = buttonRef->invoke("activate");
    QVERIFY(activation);
    QCOMPARE(root->property("activationCount").toInt(), 1);
    replaceButton->dispose();
    QTRY_VERIFY(!replaceButton->loaded());
    QTRY_COMPARE(button->width(), buttonWidth);
    root->setProperty("resourceKey", "song-next");
    QTRY_VERIFY(!part->valid());
    QTRY_VERIFY(!mount->loaded());
    auto *current = parts->query({{"role", "page.test"}});
    QVERIFY(current);
    QVERIFY(current->id() != part->id());
    QVERIFY(original->isVisible());
    QVERIFY(!parts->mount("stale", part, "replace", "Mount.qml"));
    QVERIFY(host.runtime.setEnabled(a, false));
    QTRY_COMPARE(host.runtime.state(a), PluginRuntime::Disabled);
    QVERIFY(!visual(window->contentItem(), "publicPartMountedVisual"));
}
void PluginRuntimeTest::nativeShareButtonReplacementTakesInput()
{
    Host host;
    host.theme.setMotionEnabled(false);
    const auto installation = activatePartPlugin(host, "test.share-takeover", R"(
 c.ui.setState({clicks:0});
 c.registerCommand('share-entry', function() {
  c.ui.setState({clicks:Number(c.ui.state.clicks)+1});
 });
)",
                                                 R"(
import QtQuick
import EchoMusic.Controls
import EchoMusic.PluginSdk
Item {
 id: root
 required property EchoPluginContext plugin
 required property EchoUiPartRef part
 objectName: "shareReplacement-" + part.key
 function transferFocus() {
  if (visible && enabled && part.valid && part.state.activeFocus)
   action.forceActiveFocus(Qt.OtherFocusReason);
 }
 Connections { target: root.part; function onStateChanged() { root.transferFocus(); } }
 EchoSoftButton {
  id: action
  objectName: "shareReplacementAction-" + root.part.key
  anchors.fill: parent
  text: root.part.visuals.text || "分享"
  glyph: "share"
  enabled: root.part.valid && root.part.state.enabled
  focusPolicy: Qt.StrongFocus
  onClicked: root.plugin.executeCommand("share-entry", {partId:root.part.id})
 }
}
)");
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property ShellActionModel actions
 width: 440; height: 180; visible: true
 property bool showEntries: true
 property bool entriesEnabled: true
 property int hostClicks: 0
 Loader {
  x:24; y:40; width:360; height:80; active:win.showEntries
  sourceComponent: Item {
   objectName: "songPageHeader"
   ShellActionButton {
    objectName: "playerbar-action-share"
    actions:win.actions; actionKey:"host/share"; actionId:"share"
    actionTitle:"分享"; actionIcon:"share"; actionEnabled:win.entriesEnabled
    actionActive:false; actionBadge:""; actionBusy:false; actionHover:false
    actionTooltip:"分享"; badgeTitle:""; badgeVisible:false; player:true
    onAboutToActivate: win.hostClicks++
   }
   EchoSoftButton {
    objectName:"detailShare"; x:100; text:"分享"; glyph:"share"
    enabled:win.entriesEnabled
    onClicked:win.hostClicks++
   }
  }
 }
})",
                      QUrl("qrc:/share-replacement-input.qml"));
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{"actions", QVariant::fromValue(host.shell.playerbarActions())}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    auto *parts = scope->ui()->parts();
    const auto click = [window](QQuickItem *item) {
        const auto point = item->mapToScene(item->boundingRect().center()).toPoint();
        Test::moveNativePointer(window, point);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point);
    };
    int hostClicks = 0, pluginClicks = 0;
    for (const auto &key : {QString("playerbar-action-share"), QString("detailShare")}) {
        auto *button = visual(window->contentItem(), key);
        QVERIFY(button);
        QVERIFY(Test::settleNativeItem(button));
        click(button);
        ++hostClicks;
        QTRY_COMPARE(root->property("hostClicks").toInt(), hostClicks);
        auto *part = parts->queryUnique({{"owner", "@host"}, {"key", key}});
        QVERIFY(part && part->replaceable() && part->composable());
        auto keep = host.engine.newQObject(part);
        const auto parent = button->parentItem();
        const auto bounds = button->mapRectToScene(button->boundingRect());
        const auto siblings = parent->childItems().size();
        auto *rule = parts->contribute("replace-" + key, {{"owner", "@host"}, {"key", key}},
                                       {{"operation", "replace"}, {"component", "Mount.qml"}});
        QVERIFY(rule);
        auto replacement = [&] {
            return visual(window->contentItem(), "shareReplacementAction-" + key);
        };
        QTRY_VERIFY(replacement());
        QVERIFY(Test::settleNativeItem(replacement()));
        QCOMPARE(button->parentItem(), parent);
        QCOMPARE(parent->childItems().size(), siblings);
        QCOMPARE(button->mapRectToScene(button->boundingRect()), bounds);
        QVERIFY(button->isVisible());
        click(button);
        ++pluginClicks;
        QTRY_COMPARE(scope->ui()->state().value("clicks").toInt(), pluginClicks);
        QCOMPARE(root->property("hostClicks").toInt(), hostClicks);
        // The installed ShareAction uses this same public state/focus bridge.
        // Replacing content does not rewrite the host's command implementation.
        button->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(replacement()->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space);
        ++pluginClicks;
        QTRY_COMPARE(scope->ui()->state().value("clicks").toInt(), pluginClicks);
        QCOMPARE(root->property("hostClicks").toInt(), hostClicks);
        QVERIFY(part->invoke("activate"));
        ++hostClicks;
        QTRY_COMPARE(root->property("hostClicks").toInt(), hostClicks);
        root->setProperty("entriesEnabled", false);
        QTRY_VERIFY(!replacement()->isEnabled());
        click(button);
        QCOMPARE(scope->ui()->state().value("clicks").toInt(), pluginClicks);
        QCOMPARE(root->property("hostClicks").toInt(), hostClicks);
        root->setProperty("entriesEnabled", true);
        QTRY_VERIFY(replacement()->isEnabled());
        const auto oldId = part->id();
        root->setProperty("showEntries", false);
        QTRY_VERIFY(!part->valid());
        QTRY_VERIFY(!replacement());
        root->setProperty("showEntries", true);
        QTRY_VERIFY(replacement());
        QVERIFY(Test::settleNativeItem(replacement()));
        auto *next = parts->queryUnique({{"owner", "@host"}, {"key", key}});
        QVERIFY(next && next->id() != oldId);
        click(replacement());
        ++pluginClicks;
        QTRY_COMPARE(scope->ui()->state().value("clicks").toInt(), pluginClicks);
        QCOMPARE(root->property("hostClicks").toInt(), hostClicks);
        rule->dispose();
        QTRY_VERIFY(!replacement());
        button = visual(window->contentItem(), key);
        QVERIFY(button && Test::settleNativeItem(button));
        click(button);
        ++hostClicks;
        QTRY_COMPARE(root->property("hostClicks").toInt(), hostClicks);
        QCOMPARE(scope->ui()->state().value("clicks").toInt(), pluginClicks);
    }
}
void PluginRuntimeTest::uiPartsProductionPlaybackAndMini()
{
    Host host;
    host.theme.setMotionEnabled(false);
    FloatingPlayerController floating(host.settings, false);
    floating.showMini();
    const auto installation = activatePartPlugin(host, "test.player-ui", "", mountComponent);
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback
import EchoMusic.Shell
ApplicationWindow {
 id: win
 required property PlaybackService playback
 required property FloatingPlayerController floating
 width: 1000; height: 760; visible: true
 readonly property color expectedMiniColor: Theme.floating.elevated
 PlaybackPage { id: page; playback: win.playback; width: win.width; height: win.height; Component.onCompleted: open() }
 MiniPlayerWindow { objectName: "productionMini"; playback: win.playback; service: win.floating }
})",
                      QUrl("qrc:/parts-real-playback-mini.qml"));
    std::unique_ptr<QObject> root(
        component.createWithInitialProperties({{"playback", QVariant::fromValue(&host.playback)},
                                               {"floating", QVariant::fromValue(&floating)}}));
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window && Test::prepareNativeInput(window));
    auto *parts = scope->ui()->parts();
    QTRY_VERIFY(parts->query({{"role", "playback.page"}}));
    auto *pageRef = parts->query({{"role", "playback.page"}});
    auto *miniRef = parts->query({{"role", "mini.panel"}});
    QVERIFY(miniRef);
    QVERIFY(pageRef->replaceable());
    QVERIFY(miniRef->replaceable());
    QVERIFY(pageRef->window() != miniRef->window());
    auto keepPage = host.engine.newQObject(pageRef), keepMini = host.engine.newQObject(miniRef);
    auto *page = root->findChild<QObject *>("playbackPage");
    QVERIFY(page);
    auto *mini = root->findChild<QQuickWindow *>("productionMini");
    QVERIFY(mini);
    auto *card = visual(mini->contentItem(), "miniPlayerCard");
    QVERIFY(card);
    auto *rule = scope->ui()->styles()->registerRule("mini-paint", {{"role", "mini.panel"}},
                                                     {{"background", "#102030"}});
    QVERIFY(rule);
    QTRY_COMPARE(card->property("color").value<QColor>(), QColor("#102030"));
    auto *fullPage = parts->mount("full-page", pageRef, "replace", "Mount.qml");
    auto *fullMini = parts->mount("full-mini", miniRef, "replace", "Mount.qml");
    QVERIFY(fullPage && fullMini);
    QTRY_VERIFY(fullPage->loaded());
    QTRY_VERIFY(fullMini->loaded());
    QTRY_VERIFY(!page->property("resourceActive").toBool());
    auto *body = visual(window->contentItem(), "nativePlaybackContents");
    auto *background = page->property("backgroundSurface").value<QQuickItem *>();
    QVERIFY(body && background);
    QVERIFY(!body->isVisible());
    QVERIFY(!background->isVisible());
    QVERIFY(!background->property("resourceActive").toBool());
    QPointer<QQuickItem> pageItem = visual(window->contentItem(), "publicPartMountedVisual");
    QPointer<QQuickItem> miniItem = visual(mini->contentItem(), "publicPartMountedVisual");
    QVERIFY(pageItem && miniItem);
    QVERIFY(pageItem->width() >= 900 && pageItem->height() >= 700);
    QCOMPARE(miniItem->width(), card->width());
    // The replacement is the full visual content; no host playerbar is imposed.
    QVERIFY(!visual(pageItem, "playerbar"));
    mini->hide();
    QTRY_VERIFY(miniItem.isNull());
    QVERIFY(pageItem); // another window's lifecycle is independent
    mini->show();
    QTRY_VERIFY(fullMini->loaded());
    host.theme.setMode(ThemeStore::Dark);
    fullMini->dispose();
    QTRY_VERIFY(!fullMini->loaded());
    QTRY_COMPARE(card->property("color").value<QColor>(), QColor("#102030"));
    rule->dispose();
    QTRY_COMPARE(card->property("color").value<QColor>(),
                 root->property("expectedMiniColor").value<QColor>());
    fullPage->dispose();
    QTRY_VERIFY(pageItem.isNull());
    QTRY_VERIFY(body->isVisible());
    QTRY_VERIFY(page->property("resourceActive").toBool());
    QVERIFY(background->isVisible() && background->property("resourceActive").toBool());
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
}
void PluginRuntimeTest::uiPartInstanceStylesAndLeasesStayBounded()
{
    Host host;
    auto root = createPartWindow(host);
    QVERIFY(root);
    const auto installation = activatePartPlugin(host, "test.part-reuse", "", mountComponent);
    QCOMPARE(host.runtime.state(installation), PluginRuntime::Active);
    auto *scope = host.runtime.context(installation);
    auto *parts = scope->ui()->parts();
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    const auto inactiveParts = registry->partCount();
    QObject discovery;
    registry->acquireStructure(&discovery);
    const auto liveParts = registry->partCount();
    QPointer<EchoUiStyleRule> firstDiscarded;
    QElapsedTimer elapsed;
    elapsed.start();
    for (int index = 0; index < 100; ++index) {
        auto *ref = parts->query({{"role", "page.test"}});
        QVERIFY(ref);
        auto keepRef = host.engine.newQObject(ref);
        auto *rule = scope->ui()->styles()->registerRule("instance-paint", {{"id", ref->id()}},
                                                         {{"background", "#113355"}});
        QVERIFY(rule);
        auto keepRule = host.engine.newQObject(rule);
        if (!index)
            firstDiscarded = rule;
        QCOMPARE(registry->styleCount(), 1);
        root->setProperty("resourceKey", QString("resource-%1").arg(index));
        QVERIFY(!ref->valid());
        QVERIFY(!rule->active());
        QCOMPARE(registry->styleCount(), 0);
        QVERIFY(!scope->ui()->styles()->registerRule("stale", {{"id", ref->id()}},
                                                     {{"background", "#ffffff"}}));
        QCOMPARE(registry->partCount(), liveParts);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    host.engine.collectGarbage();
    host.engine.collectGarbage();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(firstDiscarded.isNull());
    QCOMPARE(scope->findChildren<EchoPluginRegistration *>().size(), 0);
    QCOMPARE(registry->styleCount(), 0);
    QCOMPARE(registry->partCount(), liveParts);
    qInfo() << "100 public-instance reuse/style cycles" << elapsed.elapsed() << "ms; live parts"
            << liveParts;
    // Cancel asynchronous construction before it can create an Item.
    auto *ref = parts->query({{"role", "page.test"}});
    QVERIFY(ref);
    auto keepRef = host.engine.newQObject(ref);
    auto *mount = parts->mount("cancel-loading", ref, "foreground", "Mount.qml");
    QVERIFY(mount);
    auto keepMount = host.engine.newQObject(mount);
    mount->dispose();
    QTest::qWait(80);
    QVERIFY(!mount->loaded());
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(!visual(window->contentItem(), "publicPartMountedVisual"));
    QCOMPARE(scope->findChildren<EchoUiPartMount *>().size(), 0);
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Disabled);
    registry->releaseStructure(&discovery);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    QTRY_COMPARE(registry->partCount(), inactiveParts);
}

void PluginRuntimeTest::uiIndexBucketsPreserveSetValues()
{
    EchoUiIndexSet<QString> actual;
    QSet<QString> expected;
    QRandomGenerator random(0xead011);
    for (int step = 0; step < 12000; ++step) {
        const auto value = QString::number(random.bounded(2048));
        if (random.bounded(3)) {
            actual.insert(value);
            expected.insert(value);
        } else {
            QCOMPARE(actual.remove(value), expected.remove(value));
        }
        QCOMPARE(actual.size(), expected.size());
        QCOMPARE(actual.contains(value), expected.contains(value));
        if (step % 113 == 0) {
            QCOMPARE(QSet<QString>(actual.begin(), actual.end()), expected);
            auto copy = actual;
            copy.insert("copy-only");
            QVERIFY(!actual.contains("copy-only"));
        }
    }
    for (const auto &value : expected)
        QVERIFY(actual.remove(value));
    QVERIFY(actual.isEmpty());
    actual.insert("single");
    actual.insert("single");
    QCOMPARE(actual.size(), 1);
    auto copy = actual;
    copy.insert("other");
    QVERIFY(copy.remove("single"));
    QCOMPARE(*copy.begin(), QString("other"));
    QCOMPARE(*actual.begin(), QString("single"));
    EchoUiIndexSet<QObject *> pointers;
    pointers.insert(nullptr);
    QCOMPARE(pointers.size(), 1);
    QVERIFY(pointers.remove(nullptr));
    QVERIFY(pointers.isEmpty());
}

void PluginRuntimeTest::uiSemanticDiscoveryAndAncestryStayLazy()
{
    Host host;
    auto root = createPartWindow(host);
    QVERIFY(root);
    const auto installation = activatePartPlugin(host, "test.semantic-demand", "", mountComponent);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    const auto baseParts = registry->partCount();
    auto *ref = scope->ui()->parts()->queryUnique({{"role", "page.test"}});
    QVERIFY(ref);
    auto keep = host.engine.newQObject(ref);
    QCOMPARE(registry->structureWatchCount(), 0);
    QCOMPARE(registry->partCount(), baseParts);
    auto *structure = registry->findChild<EchoUiStructure *>();
    QVERIFY(structure);
    QVERIFY(structure->declarationWatchCount() > 0);
    auto *owner =
        visual(qobject_cast<QQuickWindow *>(root.get())->contentItem(), "publicHost")->parentItem();
    QVERIFY(owner);
    owner->setObjectName("semanticOwnerOne");
    QTRY_VERIFY(ref->address().contains("semanticOwnerOne"));
    owner->setObjectName("semanticOwnerTwo");
    QTRY_VERIFY(ref->address().contains("semanticOwnerTwo"));
    QVERIFY(!ref->address().contains("semanticOwnerOne"));
    QVERIFY(!registry->selectorNeedsDiscovery({{"role", "page.*"}}));
    QVERIFY(registry->selectorNeedsDiscovery({{"role", "control.*"}}));
    QVERIFY(registry->selectorNeedsDiscovery(
        {{"role", "page.test"}, {"ancestor", QVariantMap{{"role", "page.*"}}}}));
    QVERIFY(registry->selectorNeedsDiscovery(
        {{"role", "page.test"}}, {{"destination", QVariantMap{{"role", "layout.row"}}}}));
    auto *rule = scope->ui()->styles()->registerRule("semantic-only", {{"role", "page.test"}},
                                                     {{"opacity", .7}});
    QVERIFY(rule);
    QTRY_COMPARE(
        visual(qobject_cast<QQuickWindow *>(root.get())->contentItem(), "publicHost")->opacity(),
        .7);
    QCOMPARE(registry->structureWatchCount(), 0);
    QObject general;
    registry->acquireStructure(&general);
    QVERIFY(registry->structureWatchCount() > 0);
    registry->releaseStructure(&general);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    QVERIFY(ref->valid());
    rule->dispose();
    // An explicit reference escalates only when native parent identity is read.
    QVERIFY(!ref->parentId().isEmpty());
    QVERIFY(registry->structureWatchCount() > 0);
    QVERIFY(registry->partCount() > baseParts);
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_VERIFY(!ref->valid());
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    QTRY_COMPARE(registry->partCount(), baseParts);
    QTRY_COMPARE(structure->declarationWatchCount(), 0);
}

void PluginRuntimeTest::uiAutomaticGeometryObservationIsDemandOwned()
{
    Host host;
    auto root = createPartWindow(host);
    QVERIFY(root);
    const auto installation = activatePartPlugin(host, "test.geometry-demand", "", mountComponent);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    auto *item = new QQuickItem(window->contentItem());
    item->setObjectName("demandOnlyLeaf");
    item->setSize({30, 20});
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    QObject discovery;
    registry->acquireStructure(&discovery);
    const auto found = registry->query({{"key", "demandOnlyLeaf"}});
    QCOMPARE(found.size(), 1);
    auto *part = found.first();
    QVERIFY(part->automatic());
    QVERIFY(!part->observed());
    QSignalSpy changes(part, &EchoUiPartRegistration::changed);
    item->setX(3);
    item->setWidth(40);
    QCOMPARE(changes.size(), 0);
    QCOMPARE(part->geometry().width(), 40.);
    part->acquireState();
    QVERIFY(part->observed());
    changes.clear();
    item->setX(7);
    item->setWidth(50);
    QVERIFY(!changes.isEmpty());
    part->releaseState();
    changes.clear();
    item->setX(9);
    item->setWidth(60);
    QCOMPARE(changes.size(), 0);
    auto *conditional =
        scope->ui()->styles()->registerRule("conditional-demand",
                                            {{"role", "item.region"},
                                             {"key", "demandOnlyLeaf"},
                                             {"state", QVariantMap{{"enabled", false}}}},
                                            {{"opacity", .3}});
    QVERIFY(conditional);
    QTRY_VERIFY(part->observed());
    item->setEnabled(false);
    QTRY_COMPARE(item->opacity(), .3);
    item->setEnabled(true);
    QTRY_COMPARE(item->opacity(), 1.);
    conditional->dispose();
    QTRY_VERIFY(!part->observed());
    // Identity changes remain observed without a state reader.
    const auto id = part->identity();
    item->setParentItem(nullptr);
    QTRY_VERIFY(registry->find(id) == nullptr);
    registry->releaseStructure(&discovery);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    delete item;
}

void PluginRuntimeTest::uiPooledDelegatesRetainDiscoveryObjects()
{
    Host host;
    QStandardItemModel model;
    for (int row = 0; row < 200; ++row)
        model.appendRow(new QStandardItem(QString("Label %1").arg(row)));
    host.engine.rootContext()->setContextProperty("auditRows", &model);
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
Window {
 width:400; height:240; visible:true
 function jump() { rows.positionViewAtIndex(150,ListView.Beginning); rows.forceLayout(); }
 ListView {
  id:rows; width:300; height:108; model:auditRows; reuseItems:true; cacheBuffer:0; currentIndex:-1
  delegate: Item {
   required property int index
   required property string display
   readonly property string resourceId:"resource-"+index
   width:300; height:36
   Text { objectName:"pooledLabel"; text:parent.display }
  }
 }
})",
                      QUrl("qrc:/pooled-discovery-objects.qml"));
    auto root = std::unique_ptr<QObject>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QObject observer;
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    registry->acquireStructure(&observer);
    QTest::qWait(100);
    struct Saved
    {
        QPointer<QQuickItem> target;
        QPointer<EchoUiPartRegistration> part;
        QString id;
    };
    QList<Saved> saved;
    for (auto *part : registry->query({{"role", "item.text"}, {"key", "pooledLabel"}}))
        saved.append({part->target(), part, part->identity()});
    QVERIFY(!saved.isEmpty());
    QVERIFY(QMetaObject::invokeMethod(root.get(), "jump"));
    QTest::qWait(100);
    int pooled = 0;
    for (const auto &item : saved)
        if (item.target && !EchoUiScope::accepts(item.target)) {
            ++pooled;
            QVERIFY(!registry->find(item.id));
            QVERIFY(item.part);
            QVERIFY(item.part->identity().isEmpty());
        }
    QVERIFY2(pooled > 0, "The native view did not retain a pooled delegate");
    registry->releaseStructure(&observer);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    for (const auto &item : saved)
        QTRY_VERIFY(!item.part);
}

void PluginRuntimeTest::uiPresentationChangesDoNotRescanStableDelegates()
{
    Host host;
    QStandardItemModel model;
    for (int row = 0; row < 200; ++row)
        model.appendRow(new QStandardItem(QString("Label %1").arg(row)));
    host.engine.rootContext()->setContextProperty("auditRows", &model);
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import EchoMusic.Controls
Window {
 width:400; height:240; visible:true
 ListView {
  width:300; height:180; model:auditRows; reuseItems:true; cacheBuffer:0
  delegate: Item {
   id: rowItem
   required property int index
   required property string display
   readonly property string resourceId: "resource-" + index
   width:300; height:36
   Text { text:parent.display }
   EchoUiPart { target:rowItem; role:"test.presentation-row"; key:"row" }
  }
 }
})",
                      QUrl("qrc:/stable-presentation-observation.qml"));
    auto root = std::unique_ptr<QObject>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QObject observer;
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    registry->acquireStructure(&observer);
    auto *structure = registry->findChild<EchoUiStructure *>();
    QVERIFY(structure);
    QTest::qWait(100);
    const auto before = structure->discoveryPassCount();
    QVERIFY(before > 0);
    const auto rows = registry->query({{"role", "test.presentation-row"}});
    QVERIFY(!rows.isEmpty());
    const auto originalId = rows.first()->identity();
    for (int row = 0; row < 5; ++row)
        QVERIFY(model.setData(model.index(row, 0), QString("Updated %1").arg(row)));
    QTest::qWait(50);
    QCOMPARE(structure->discoveryPassCount(), before);
    QVERIFY(registry->find(originalId));
    registry->releaseStructure(&observer);
}

void PluginRuntimeTest::uiSemanticVirtualDelegatesRetireWithoutDiscovery()
{
    Host host;
    QStandardItemModel model;
    for (int row = 0; row < 200; ++row)
        model.appendRow(new QStandardItem(QString("resource-%1").arg(row)));
    host.engine.rootContext()->setContextProperty("auditRows", &model);
    QQmlComponent component(&host.engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
ApplicationWindow {
 width:400; height:200; visible:true
 function jump(n) { rows.positionViewAtIndex(n,ListView.Beginning); rows.forceLayout(); }
 ListView {
  id:rows; width:300; height:108; model:auditRows; reuseItems:true; cacheBuffer:0; currentIndex:-1
  delegate: Item { id:rowItem
   required property int index; required property string display
   width:100; height:36; property string resourceId:display
   EchoUiPart { target:rowItem; role:"test.semantic-row"; key:"row" }
  }
 }
})",
                      QUrl("qrc:/semantic-delegate-demand.qml"));
    auto root = std::unique_ptr<QObject>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    const auto installation = activatePartPlugin(host, "test.semantic-reuse", "", mountComponent);
    auto *scope = host.runtime.context(installation);
    QVERIFY(scope);
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    auto *parts = scope->ui()->parts();
    EchoUiPartRef *ref = nullptr;
    QTRY_VERIFY(ref = parts->query({{"role", "test.semantic-row"}}));
    auto keep = host.engine.newQObject(ref);
    const auto original = ref->id();
    QCOMPARE(registry->structureWatchCount(), 0);
    QVERIFY(QMetaObject::invokeMethod(root.get(), "jump", Q_ARG(QVariant, 120)));
    QTRY_VERIFY(!ref->valid());
    QVERIFY(registry->find(original) == nullptr);
    QTRY_VERIFY(parts->query({{"role", "test.semantic-row"}}));
    QCOMPARE(registry->structureWatchCount(), 0);
    auto *resetRef = parts->query({{"role", "test.semantic-row"}});
    QVERIFY(resetRef);
    auto keepReset = host.engine.newQObject(resetRef);
    model.clear();
    QTRY_VERIFY(!resetRef->valid());
    QVERIFY(host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(registry->structureWatchCount(), 0);
}
void PluginRuntimeTest::localPackageDiscovery()
{
    const auto base = qEnvironmentVariable("ECHO_UI_DISCOVERY_PACKAGES");
    if (base.isEmpty())
        QSKIP("Set ECHO_UI_DISCOVERY_PACKAGES to a trusted directory with music-share-plus and "
              "miaomiao-tools");
    // Only the two package directories are imported. Host owns a fresh
    // profile, including settings, permissions and plugin storage.
    Host host;
    // Decline unrelated sharing permissions in this temporary profile so a
    // modal permission dialog cannot intercept the inspector click.
    auto *permissions = host.runtime.permissions();
    connect(permissions, &PluginPermissionStore::confirmationRequested, permissions,
            [permissions](const QString &id) { permissions->decide(id, false); });
    host.theme.setMotionEnabled(false);
    host.shell.attachPlayback(host.playback);
    host.shell.attachTheme(host.theme);
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Plugins
Window {
 id: win; width: 1100; height: 760; visible: true
 function openInspector() { owner.open(); }
 function closeInspector() { owner.close(); }
 EchoPopupLoader { id: owner; hostItem: win.contentItem; sourceComponent: Component { PluginUiInspectorDialog {} } }
 Column {
  property string echoUiSurface: "playback"
  EchoSoftButton { objectName: "lyricOffsetAction-0"; text: "0" }
 }
 Item { objectName:"songPageHeader"; x:100; width:120; height:48
  EchoSoftButton { text:"分享"; glyph:"share" }
 }
 ListView {
  id:rows; y:120; width:400; height:300; model:5000; reuseItems:true; cacheBuffer:0
  delegate: Item {
   required property int index
   readonly property string resourceId:"song-"+index
   width:400; height:40
   id: rowItem; EchoUiPart { target:rowItem; role:"song.row"; key:rowItem.resourceId }
   Text { objectName:"unrelated"; text:parent.resourceId }
  }
 }
 function jump(i:int) { rows.positionViewAtIndex(i,ListView.Beginning); rows.forceLayout(); }
})",
                      QUrl("qrc:/plugin-load.qml"));
    auto root = std::unique_ptr<QObject>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    for (const auto &id : {QString("music-share-plus"), QString("miaomiao-tools")}) {
        host.runtime.importDirectory(base + "/" + id);
        QTRY_VERIFY(!host.runtime.loading());
        const auto installation = host.runtime.installationForId(id);
        QTRY_COMPARE(host.runtime.state(installation), PluginRuntime::Active);
        qInfo() << id << "active" << registry->partCount() << registry->structureWatchCount();
    }
    const auto tools = host.runtime.installationForId("miaomiao-tools");
    auto *ctx = host.runtime.context(tools);
    QVERIFY(ctx);
    auto *op = ctx->executeCommand("miaomiao.patch", {{"speedrun", true}, {"singleClick", true}});
    QVERIFY(op);
    auto keep = host.engine.newQObject(op);
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QTRY_VERIFY(visual(window->contentItem(), "miaomiaoSpeedRunButton"));
    const QVariantMap header{{"owner", "@host"},
                             {"role", "control.button"},
                             {"ancestor", QVariantMap{{"key", "songPageHeader"}}}};
    QTRY_COMPARE(registry->query(header).size(), 1);
    QTRY_VERIFY([&] {
        const auto matches = registry->query(header);
        return matches.size() == 1 && matches.first()->observed();
    }());
    const QVariantMap rows{{"role", "song.row"}};
    QTRY_VERIFY([&] {
        const auto matches = registry->query(rows);
        return !matches.isEmpty() && matches.first()->observed();
    }());
    const auto oldRow = registry->query(rows).first()->identity();
    QVERIFY(registry->query({{"key", "unrelated"}}).isEmpty());
    int unrelated = 0;
    QObject observer;
    connect(registry, &EchoUiPartRegistry::added, &observer, [&](auto *part) {
        if (part->key() == "unrelated")
            ++unrelated;
    });
    for (int i = 0; i < 50; ++i) {
        QVERIFY(QMetaObject::invokeMethod(root.get(), "jump", Q_ARG(int, 80 * i)));
        QTest::qWait(6);
    }
    qInfo() << "both active with speedrun + singleClick: parts, watches, unrelated"
            << registry->partCount() << registry->structureWatchCount() << unrelated;
    QCOMPARE(unrelated, 0);
    QVERIFY(!registry->find(oldRow));
    QVERIFY(!registry->query(rows).isEmpty());
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openInspector"));
    QTRY_VERIFY(!registry->query({{"key", "unrelated"}}).isEmpty());
    QPointer<QQuickItem> toggle = visual(window->contentItem(), "uiInspectorEnabled");
    QVERIFY(toggle && Test::settleNativeItem(toggle));
    for (bool enabled : {false, true}) {
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          toggle->mapToScene(toggle->boundingRect().center()).toPoint());
        QCOMPARE(registry->enabled(), enabled);
        QTRY_COMPARE(bool(visual(window->contentItem(), "miaomiaoSpeedRunButton")), enabled);
        QVERIFY(!registry->query(rows).isEmpty());
    }
    QVERIFY(QMetaObject::invokeMethod(root.get(), "closeInspector"));
    QTRY_VERIFY(toggle.isNull());
    QTRY_VERIFY(registry->query({{"key", "unrelated"}}).isEmpty());
    QVERIFY(host.runtime.setEnabled(tools, false));
    QTRY_VERIFY(!visual(window->contentItem(), "miaomiaoSpeedRunButton"));
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("music-share-plus"), false));
    QTRY_COMPARE(registry->structureWatchCount(), 0);
}

void PluginRuntimeTest::uiNamedDiscoverySharesOnlyRequestedBranches()
{
    Host host;
    QQmlComponent component(&host.engine);
    component.setData(R"(import QtQuick
import QtQuick.Controls.Basic
Window {
 id: win; width:500; height:300; visible:true
 property bool headerLoaded: true
 Loader {
  active:win.headerLoaded
  sourceComponent:Item {
   objectName:"header"
   Item { Button { text:"Share" } }
  }
 }
 Item { objectName:"toolbar" }
 Item { objectName:"outside"; Button { objectName:"otherAction" } }
})",
                      QUrl("qrc:/named-discovery.qml"));
    auto root = std::unique_ptr<QObject>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *registry = EchoUiPartRegistry::forEngine(host.engine);
    const QVariantMap selector{{"owner", "@host"},
                               {"role", "control.button"},
                               {"ancestor", QVariantMap{{"key", "header"}}}};
    const QVariantMap toolbar{{"key", "toolbar"}};
    const QVariantMap unrelated{{"key", "otherAction"}};
    QObject first, action, inspector;
    auto second = std::make_unique<QObject>();
    registry->acquireStructureFor(&first, selector);
    auto *structure = registry->findChild<EchoUiStructure *>();
    QVERIFY(structure);
    QCOMPARE(registry->query(selector).size(), 1);
    const auto id = registry->query(selector).first()->identity();
    const auto passes = structure->discoveryPassCount();
    for (int i = 0; i < 32; ++i)
        registry->acquireStructureFor(new QObject(second.get()), selector);
    QCOMPARE(structure->discoveryPassCount(), passes);
    registry->releaseStructure(&first);
    registry->acquireStructureFor(&action, toolbar);
    QCOMPARE(registry->query(toolbar).size(), 1);
    QVERIFY(registry->query(unrelated).isEmpty());
    // Full access must expand the existing index and shed unrelated nodes
    // again without invalidating still requested references.
    registry->acquireStructure(&inspector, true);
    QCOMPARE(registry->query(unrelated).size(), 1);
    registry->releaseStructure(&inspector);
    QTRY_VERIFY(registry->query(unrelated).isEmpty());
    QCOMPARE(registry->query(selector).size(), 1);
    QCOMPARE(registry->query(selector).first()->identity(), id);
    auto *header = registry->query({{"key", "header"}}).first()->target();
    header->setObjectName("renamed");
    QTRY_VERIFY(registry->query(selector).isEmpty());
    header->setObjectName("header");
    QTRY_COMPARE(registry->query(selector).size(), 1);
    const auto current = registry->query(selector).first()->identity();
    QVERIFY(root->setProperty("headerLoaded", false));
    QTRY_VERIFY(!registry->find(current));
    QVERIFY(root->setProperty("headerLoaded", true));
    QTRY_COMPARE(registry->query(selector).size(), 1);
    QVERIFY(registry->query(selector).first()->identity() != current);
    auto *button = registry->query(selector).first();
    QObject pin;
    registry->retainPart(&pin, *button);
    const auto retained = button->identity();
    second.reset();
    QTRY_VERIFY(registry->query({{"key", "header"}}).isEmpty());
    QCOMPARE(registry->find(retained), button);
    registry->releaseStructure(&pin);
    QTRY_VERIFY(!registry->find(retained));
    QCOMPARE(registry->query(toolbar).size(), 1);
    registry->setEnabled(false);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
    QVERIFY(registry->query(toolbar).isEmpty());
    registry->setEnabled(true);
    QTRY_COMPARE(registry->query(toolbar).size(), 1);
    registry->releaseStructure(&action);
    QTRY_COMPARE(registry->structureWatchCount(), 0);
}
