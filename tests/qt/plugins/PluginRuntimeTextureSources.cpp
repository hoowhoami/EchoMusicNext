#include "PluginRuntimeGraphicsFixture.h"
#include "EchoBackdropTexture.h"
#include "EchoPluginUiParts.h"
#include "EchoUiPartMount.h"
#include <QQmlComponent>
#include <QSignalSpy>

void PluginRuntimeTest::graphicsQtTextureSourcesLifecycle()
{
    GraphicsFixture f;
    QVERIFY(f.gpu);
    const auto memory = f.gpu->memoryBudget();
    const auto installation = f.scope->installationId();
    QQmlComponent component(&f.host.engine);
    component.setData(R"(
import QtQuick
Rectangle {
    property var plugin
    property bool glyphVisible: false
    width: 128; height: 40; color: "red"
    layer.enabled: true
    Text { text: "Ag星😀"; font.pixelSize: 22; color: "black"; visible: parent.glyphVisible }
})",
                      QUrl("file:///texture-source.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(
        component.createWithInitialProperties({{"plugin", QVariant::fromValue(f.scope)}}));
    auto *source = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(source);
    QQuickWindow window;
    window.resize(220, 100);
    source->setParentItem(window.contentItem());
    source->setX(240);
    EchoGpuSurface surface;
    surface.setParentItem(window.contentItem());
    surface.setSize(QSizeF(64, 40));
    surface.setGraphics(f.gpu);
    QVERIFY(!surface.importTextureSource(nullptr));
    auto *image = surface.importTextureSource(source);
    QVERIFY2(image, qPrintable(f.gpu->errorMessage()));
    QCOMPARE(surface.importTextureSource(source), image);
    QVERIFY(image->readOnly());
    QVERIFY(!image->ready());
    QVERIFY(!f.gpu->writeTexture(image, f.host.engine.evaluate("new ArrayBuffer(4)")));
    QVERIFY(f.gpu->shareResource(image).isEmpty());
    QQuickItem ancestor;
    ancestor.setProperty("plugin", QVariant::fromValue(f.scope));
    surface.setParentItem(&ancestor);
    ancestor.setParentItem(window.contentItem());
    QVERIFY(!surface.importTextureSource(&ancestor));
    surface.setParentItem(window.contentItem());
    QQuickWindow other;
    QQuickItem moving;
    moving.setProperty("plugin", QVariant::fromValue(f.scope));
    moving.setParentItem(window.contentItem());
    auto *movingLease = surface.importTextureSource(&moving);
    QVERIFY(movingLease);
    moving.setParentItem(nullptr);
    QVERIFY(!movingLease->active());
    moving.setParentItem(other.contentItem());
    QVERIFY(!surface.importTextureSource(&moving));
    source->setProperty("plugin", QVariant::fromValue<QObject *>(nullptr));
    QVERIFY(!surface.importTextureSource(source));
    source->setProperty("plugin", QVariant::fromValue(f.scope));
    const auto foreignPackage =
        pluginPackage(f.host.temporary.path(), "source.foreign", "export function activate(c) {}");
    f.host.runtime.importDirectory(foreignPackage);
    QTRY_COMPARE(f.host.runtime.rowCount(), 2);
    QString foreignInstallation;
    for (int row = 0; row < f.host.runtime.rowCount(); ++row)
        if (f.host.runtime.data(f.host.runtime.index(row), PluginRuntime::IdRole) ==
            "source.foreign")
            foreignInstallation =
                f.host.runtime.data(f.host.runtime.index(row), PluginRuntime::InstallationRole)
                    .toString();
    QVERIFY(!foreignInstallation.isEmpty());
    QTRY_COMPARE(f.host.runtime.state(foreignInstallation), PluginRuntime::Active);
    source->setProperty("plugin", QVariant::fromValue(f.host.runtime.context(foreignInstallation)));
    QVERIFY(!surface.importTextureSource(source));
    source->setProperty("plugin", QVariant::fromValue(f.scope));
    {
        EchoGpuSurface nested;
        nested.setParentItem(source);
        QVERIFY(!surface.importTextureSource(source));
    }
    {
        EchoGpuSurface transient;
        transient.setParentItem(window.contentItem());
        transient.setGraphics(f.gpu);
        auto *lease = transient.importTextureSource(source);
        QVERIFY(lease && lease->active());
        transient.setGraphics(nullptr);
        QVERIFY(!lease->active());
        QVERIFY(image->active());
    }
    {
        std::unique_ptr<QObject> raced(
            component.createWithInitialProperties({{"plugin", QVariant::fromValue(f.scope)}}));
        auto *item = qobject_cast<QQuickItem *>(raced.get());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        connect(
            f.gpu, &EchoPluginGraphics::changed, &window, [&] { raced.reset(); },
            Qt::SingleShotConnection);
        QVERIFY(!surface.importTextureSource(item));
    }
    if (!qEnvironmentVariableIsSet("ECHO_TEST_NATIVE_GPU"))
        return;
    auto *pipeline = f.pipeline("source.frag");
    auto *vertices = f.vertices();
    auto *sampler = f.gpu->createSampler();
    QVERIFY(pipeline && vertices && sampler);
    const QVariantMap pass{
        {"pipeline", pipeline->id()},
        {"bindings",
         QVariantList{QVariantMap{{"binding", 0}, {"kind", "uniform"}, {"resource", "frame"}},
                      QVariantMap{{"binding", 2},
                                  {"kind", "texture"},
                                  {"resource", image->id()},
                                  {"sampler", sampler->id()}}}},
        {"draws", QVariantList{QVariantMap{{"count", 4}, {"vertexBuffer", vertices->id()}}}}};
    QVERIFY(surface.submit({{"passes", QVariantList{pass}}}));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_VERIFY_WITH_TIMEOUT(image->ready(), 7000);
    QVERIFY2(surface.status().value("state") == "ready",
             qPrintable(surface.status().value("reason").toString()));
    QVERIFY(f.pixels(surface, nullptr, {}, 255, 0, 0));
    auto frames = std::make_unique<Test::FrameSpy>(&window);
    source->setProperty("color", QColor(Qt::blue));
    QTRY_VERIFY(frames->size() >= 2);
    QVERIFY(f.pixels(surface, nullptr, {}, 0, 0, 255));
    source->setProperty("color", QColor("#808080"));
    frames->clear();
    QTRY_VERIFY(frames->size() >= 2);
    QVERIFY(f.pixels(surface, nullptr, {}, 128, 128, 128));
    const auto generation = image->generation();
    source->setWidth(96);
    QTRY_VERIFY(image->generation() > generation);
    source->setProperty("glyphVisible", true);
    source->setProperty("color", QColor(Qt::transparent));
    frames->clear();
    QTRY_VERIFY(frames->size() >= 2);
    auto *read = surface.readback();
    QVERIFY(f.success(read));
    const auto pixels = read->result().toMap().value("data").toByteArray();
    int ink = 0, transparent = 0;
    for (int i = 3; i < pixels.size(); i += 4) {
        ink += quint8(pixels[i]) > 32;
        transparent += pixels[i] == 0;
    }
    QVERIFY(ink > 10 && transparent > 10);
    const auto stableGeneration = image->generation();
    const auto stableBytes = memory->native.used.load();
    for (int i = 0; i < 4; ++i) {
        const auto priorFrames = frames->size();
        surface.requestFrame();
        QTRY_VERIFY(frames->size() > priorFrames);
    }
    QCOMPARE(image->generation(), stableGeneration);
    QCOMPARE(memory->native.used.load(), stableBytes);
    surface.setPaused(true);
    QTRY_VERIFY(surface.drained());
    QVERIFY(!image->ready());
    surface.setPaused(false);
    QTRY_VERIFY(image->ready());
    object.reset();
    QVERIFY(!image->active());
    auto *pending = f.keep(surface.readback());
    QVERIFY(QMetaObject::invokeMethod(&f.host.api, "sessionChanged", Q_ARG(quint64, 1)));
    QTRY_VERIFY(pending->finished());
    QCOMPARE(pending->state(), EchoPluginOperation::Canceled);
    QVERIFY(f.host.runtime.setEnabled(installation, false));
    QTRY_COMPARE(f.host.runtime.state(installation), PluginRuntime::Disabled);
    QTRY_COMPARE(memory->native.used.load(), 0);
}

void PluginRuntimeTest::graphicsBackdropTexture_data()
{
    QTest::addColumn<bool>("overlay");
    QTest::newRow("foreground-mount") << true;
    QTest::newRow("inline-composition") << false;
}

void PluginRuntimeTest::graphicsBackdropTexture()
{
    QFETCH(bool, overlay);
    GraphicsFixture f({}, R"(
import QtQuick
import EchoMusic.PluginSdk
Rectangle {
    id: view
    required property EchoPluginContext plugin
    required property EchoUiPartRef part
    color: "magenta"
    BackdropTexture {
        id: glass
        objectName: "glassSample"
        anchors.fill: parent
        graphics: view.plugin.graphics
    }
    Loader {
        anchors.fill: parent
        active: glass.texture !== null
        sourceComponent: ShaderEffect {
            property var source: glass.texture
        }
    }
})");
    QVERIFY(f.gpu);
    QQmlComponent component(&f.host.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
    id: hostWindow
    width: 176; height: 100; flags: Qt.Tool | Qt.WindowDoesNotAcceptFocus
    property bool allowSampling: true
    EchoBackdropRoot {
        id: scene
        anchors.fill: parent
        pluginUnderlay: hostWindow.allowSampling ? artwork : null
        Rectangle {
            id: artwork
            anchors.fill: parent; color: "yellow"
            Rectangle { objectName: "inlineColor"; x: 16; y: 20; width: 64; height: 40; color: "red" }
        }
        Rectangle { objectName: "overlayColor"; x: 16; y: 20; width: 64; height: 40; color: "blue" }
        Item { objectName: "inlineMount"; x: 16; y: 20; width: 64; height: 40 }
    }
    Item { objectName: "overlayMount"; x: 16; y: 20; width: 64; height: 40 }
})",
                      QUrl("qrc:/backdrop.qml"));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    f.host.mainWindow = window;
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *parts = f.scope->ui()->parts();
    const QVariantMap selector{{"key", overlay ? "overlayMount" : "inlineMount"}};
    if (overlay) {
        auto *target = parts->query(selector);
        QVERIFY(target);
        QVERIFY2(parts->mount("glass", target, "foreground", "Backdrop.qml"),
                 qPrintable(parts->errorMessage()));
    } else {
        QVERIFY2(parts->contribute("glass", selector,
                                   {{"operation", "insert"},
                                    {"position", "foreground"},
                                    {"component", "Backdrop.qml"}}),
                 qPrintable(parts->errorMessage()));
    }
    auto *content = window->contentItem();
    QTRY_VERIFY(visual(content, "glassSample"));
    QPointer<EchoBackdropTexture> glass =
        qobject_cast<EchoBackdropTexture *>(visual(content, "glassSample"));
    QVERIFY(glass && glass->graphics() && !glass->texture());
    const auto memory = f.gpu->memoryBudget();
    const auto baseline = memory->targets.used.load();
    auto *store = f.host.runtime.permissions();
    connect(store, &PluginPermissionStore::confirmationRequested, store,
            [store](const QString &id, const QVariantMap &) { store->decide(id, true); });
    QVERIFY(f.success(f.scope->permissions()->request("backdropRead", "local reflection")));
    if (!qEnvironmentVariableIsSet("ECHO_TEST_NATIVE_GPU")) {
        window->grabWindow();
        QVERIFY(!glass->texture());
        QCOMPARE(memory->targets.used.load(), baseline);
        return;
    }
    QTRY_VERIFY(glass->texture());
    QVERIFY(glass->texture()->childItems().isEmpty());
    window->setProperty("allowSampling", false);
    QTRY_VERIFY(!glass->texture());
    QCOMPARE(memory->targets.used.load(), baseline);
    window->setProperty("allowSampling", true);
    QTRY_VERIFY(glass->texture());
    glass->setRotation(30);
    QTRY_VERIFY(!glass->texture());
    glass->setRotation(0);
    QTRY_VERIFY(glass->texture());
    glass->setOpacity(0);
    QVERIFY(!glass->texture());
    glass->setOpacity(1);
    QTRY_VERIFY(glass->texture());
    auto *target = visual(content, selector.value("key").toString());
    QVERIFY(target);
    const auto pixel = [&] {
        const auto frame = window->grabWindow();
        const auto center = target->mapToScene(target->boundingRect().center());
        return frame.pixelColor((center * window->effectiveDevicePixelRatio()).toPoint());
    };
    QTRY_COMPARE(pixel(), QColor(overlay ? Qt::blue : Qt::red));
    target->setX(96);
    QTRY_COMPARE(pixel(), QColor(Qt::yellow));
    target->setX(16);
    QTRY_COMPARE(pixel(), QColor(overlay ? Qt::blue : Qt::red));
    if (overlay) {
        auto *other = parts->query({{"key", "inlineMount"}});
        QVERIFY(other);
        auto *nested = parts->mount("nested", other, "foreground", "Backdrop.qml");
        QVERIFY(nested);
        // Even a second presentation of this plugin must not enter the source.
        QTRY_COMPARE(pixel(), QColor(Qt::red));
        nested->dispose();
        QTRY_COMPARE(pixel(), QColor(Qt::blue));
    }
    const auto dpr = window->effectiveDevicePixelRatio();
    QCOMPARE(memory->targets.used.load() - baseline,
             qint64(std::ceil(64 * dpr) * std::ceil(40 * dpr)) * 8);
    {
        EchoGpuSurface surface;
        surface.setParentItem(content);
        surface.setX(96);
        surface.setSize({64, 40});
        surface.setGraphics(f.gpu);
        QQuickWindow other;
        surface.setParentItem(other.contentItem());
        QVERIFY(!surface.importTextureSource(glass->texture()));
        surface.setParentItem(content);
        QPointer<EchoGpuResource> image = surface.importTextureSource(glass->texture());
        QVERIFY2(image && image->readOnly(), qPrintable(f.gpu->errorMessage()));
        QVERIFY(f.gpu->shareResource(image).isEmpty());
        auto *pipeline = f.pipeline("source.frag");
        auto *vertices = f.vertices();
        auto *sampler = f.gpu->createSampler();
        QVERIFY(pipeline && vertices && sampler);
        const QVariantMap pass{
            {"pipeline", pipeline->id()},
            {"bindings",
             QVariantList{QVariantMap{{"binding", 0}, {"kind", "uniform"}, {"resource", "frame"}},
                          QVariantMap{{"binding", 2},
                                      {"kind", "texture"},
                                      {"resource", image->id()},
                                      {"sampler", sampler->id()}}}},
            {"draws", QVariantList{QVariantMap{{"count", 4}, {"vertexBuffer", vertices->id()}}}}};
        QVERIFY(surface.submit({{"passes", QVariantList{pass}}}));
        QTRY_VERIFY(image->ready());
        QVERIFY(f.pixels(surface, nullptr, {}, overlay ? 0 : 255, 0, overlay ? 255 : 0));
        auto *color = visual(content, overlay ? "overlayColor" : "inlineColor");
        QVERIFY(color);
        color->setProperty("color", QColor(Qt::green));
        QTRY_COMPARE(pixel(), QColor(Qt::green));
        QTRY_VERIFY(f.pixels(surface, nullptr, {}, 0, 255, 0));
        glass->setVisible(false);
        QVERIFY(!glass->texture());
        QVERIFY(!image || !image->active());
    }
    QTRY_COMPARE(memory->targets.used.load(), baseline);
    glass->setVisible(true);
    QTRY_VERIFY(glass->texture());
    QPointer<QQuickItem> previous = glass->texture();
    window->hide();
    QTRY_VERIFY(!previous);
    QTRY_COMPARE(memory->targets.used.load(), baseline);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(visual(content, "glassSample"));
    glass = qobject_cast<EchoBackdropTexture *>(visual(content, "glassSample"));
    QTRY_VERIFY(glass && glass->texture());
    QVERIFY(store->revoke(store->records().first().toMap().value("id").toString()));
    QVERIFY(!glass->texture());
    QCOMPARE(memory->targets.used.load(), baseline);
    QVERIFY(f.success(f.scope->permissions()->request("backdropRead", "local reflection")));
    QTRY_VERIFY(glass->texture());
    QVERIFY(QMetaObject::invokeMethod(&f.host.api, "sessionChanged", Q_ARG(quint64, 1)));
    QTRY_VERIFY(!glass || !glass->texture());
    QTRY_COMPARE(memory->targets.used.load(), baseline);
}

void PluginRuntimeTest::graphicsLiquidGlass()
{
    GraphicsFixture f({}, R"(
import QtQuick
import EchoMusic.PluginSdk
Item {
    id: view
    required property EchoPluginContext plugin
    required property EchoUiPartRef part
    LiquidGlass {
        objectName: "mountedGlass"
        anchors.fill: parent
        graphics: view.plugin.graphics
        radius: 20; thickness: 16; refraction: 0; dispersion: 0
        blur: 0; highlight: 0; interactive: false
        tint: "transparent"; fallbackColor: "magenta"
    }
})",
                      "graphics.liquidGlass");
    QVERIFY(f.gpu);
    QQmlComponent component(&f.host.engine);
    component.setData(R"(
import QtQuick
import EchoMusic.Controls
Window {
    width: 212; height: 100; flags: Qt.Tool | Qt.WindowDoesNotAcceptFocus
    EchoBackdropRoot {
        anchors.fill: parent
        pluginUnderlay: artwork
        Rectangle {
            id: artwork
            anchors.fill: parent; color: "blue"
            Rectangle { x: 26; width: 36; height: parent.height; color: "red" }
        }
    }
    Item { objectName: "glassMount"; x: 16; y: 20; width: 80; height: 48 }

})",
                      QUrl("qrc:/liquid-glass.qml"));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    QVERIFY(window);
    f.host.mainWindow = window;
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *content = window->contentItem();
    auto *parts = f.scope->ui()->parts();
    auto *target = parts->query({{"key", "glassMount"}});
    QVERIFY(target);
    QVERIFY2(parts->mount("lens", target, "foreground", "Backdrop.qml"),
             qPrintable(parts->errorMessage()));
    QTRY_VERIFY(visual(content, "mountedGlass"));
    auto *glass = visual(content, "mountedGlass");
    const auto ready = [&] { return glass->property("ready").toBool(); };
    const auto pixel = [&](int x, int y) {
        return window->grabWindow().pixelColor(
            (QPointF(x, y) * window->effectiveDevicePixelRatio()).toPoint());
    };
    const auto memory = f.gpu->memoryBudget();
    const auto baseline = memory->targets.used.load();
    QVERIFY(!ready());
    QTRY_COMPARE(pixel(40, 44), QColor(Qt::magenta));
    QCOMPARE(pixel(17, 21), QColor(Qt::blue));
    const bool native = qEnvironmentVariableIsSet("ECHO_TEST_NATIVE_GPU");
    auto *store = f.host.runtime.permissions();
    connect(store, &PluginPermissionStore::confirmationRequested, store,
            [store](const QString &id, const QVariantMap &) { store->decide(id, true); });
    QVERIFY(f.success(f.scope->permissions()->request("backdropRead", "local reflection")));
    if (!native) {
        QCOMPARE(pixel(40, 44), QColor(Qt::magenta));
        QVERIFY(!ready());
        QCOMPARE(memory->targets.used.load(), baseline);
        return;
    }
    QTRY_VERIFY(ready());
    QTRY_COMPARE(pixel(20, 44), QColor(Qt::blue));
    // A single capsule spans the entire mount even if the caller's
    // normal radius is square. Only the outside corners reveal the base.
    QVERIFY(glass->setProperty("radius", 0));
    QVERIFY(glass->setProperty("tint", QColor(Qt::green)));
    QTRY_COMPARE(pixel(17, 21), QColor(Qt::green));
    QVERIFY(glass->setProperty("buttonGroup", true));
    QTRY_COMPARE(pixel(17, 21), QColor(Qt::blue));
    for (int x = 40; x < 72; ++x) {
        QCOMPARE(pixel(x, 21), QColor(Qt::green));
        QCOMPARE(pixel(x, 66), QColor(Qt::green));
    }
    QVERIFY(glass->setProperty("tint", QColor(Qt::transparent)));
    QVERIFY(glass->setProperty("buttonGroup", false));
    QVERIFY(glass->setProperty("radius", 20));
    glass->setProperty("refraction", 1);
    QTRY_COMPARE(pixel(20, 44), QColor(Qt::red));
    QCOMPARE(pixel(17, 21), QColor(Qt::blue));
    glass->setVisible(false);
    QTRY_VERIFY(!ready());
    QTRY_COMPARE(memory->targets.used.load(), baseline);
    glass->setVisible(true);
    QTRY_VERIFY(ready());
    QTRY_COMPARE(pixel(20, 44), QColor(Qt::red));
    QVERIFY(store->revoke(store->records().first().toMap().value("id").toString()));
    QTRY_VERIFY(!ready());
    QTRY_COMPARE(pixel(40, 44), QColor(Qt::magenta));
    QCOMPARE(memory->targets.used.load(), baseline);
}
