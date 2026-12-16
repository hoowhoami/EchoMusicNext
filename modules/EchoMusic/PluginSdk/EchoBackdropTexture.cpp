#include "EchoBackdropTexture.h"
#include "EchoBackdropRoot.h"
#include "EchoItemObserver.h"
#include "EchoPluginContext.h"
#include "EchoUiPresentation.h"
#include "ThemeStore.h"
#include <QQuickWindow>
#include <QtQuick/private/qquickitem_p.h>
#include <QtQuick/private/qquickshadereffectsource_p.h>
#include <cmath>

namespace EchoMusic
{
// One bounded set per activation, populated only by the two native composition
// paths. Never discover a scope by trusting a plugin-supplied item property.
class BackdropMounts final : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    static BackdropMounts *get(EchoPluginContext *scope)
    {
        return scope->activationContext()->findChild<BackdropMounts *>(Qt::FindDirectChildrenOnly);
    }
    QHash<EchoPluginContext *, QPointer<QQuickItem>> items;
signals:
    void changed();
};

void EchoBackdropTexture::registerMount(EchoPluginContext *scope, QQuickItem *item)
{
    if (!scope->package().features.contains("graphics.backdropTexture") &&
        !scope->package().features.contains("graphics.liquidGlass"))
        return;
    auto *mounts = BackdropMounts::get(scope);
    if (!mounts)
        mounts = new BackdropMounts(scope->activationContext());
    mounts->items.insert(scope, item);
    connect(item, &QQuickItem::parentChanged, mounts, &BackdropMounts::changed);
    connect(item, &QQuickItem::windowChanged, mounts, &BackdropMounts::changed);
    connect(scope, &QObject::destroyed, mounts, [mounts, scope] {
        mounts->items.remove(scope);
        emit mounts->changed();
    });
    emit mounts->changed();
}

// Do not publish the writable ShaderEffectSource or a host item as the sampler.
// Both ShaderEffect and the RHI bridge borrow this same Qt texture provider.
class BackdropProvider final : public QQuickItem
{
public:
    BackdropProvider(EchoBackdropTexture *owner, qint64 reserved)
        : QQuickItem(owner), budget(owner->graphics()->memoryBudget()), bytes(reserved)
    {
        setVisible(false);
        // Bind the private capture to the scene graph without adding it to
        // the QML-visible children of the exported texture provider.
        QQuickItemPrivate::get(&capture)->refWindow(owner->window());
        capture.setVisible(false);
        capture.setRecursive(false);
        capture.setLive(true);
        capture.setSmooth(true);
    }
    ~BackdropProvider() override
    {
        capture.setSourceItem(nullptr);
        if (capture.window())
            QQuickItemPrivate::get(&capture)->derefWindow();
        budget->targets.release(bytes);
        --budget->surfaces;
    }
    bool isTextureProvider() const override
    {
        return true;
    }
    QSGTextureProvider *textureProvider() const override
    {
        return capture.textureProvider();
    }
    bool configure(QQuickItem *source, const QRectF &rect, const QSize &pixels)
    {
        const qint64 next = qint64(pixels.width()) * pixels.height() * 8;
        if (bytes < next && !budget->targets.reserve(next - bytes))
            return false;
        if (bytes > next)
            budget->targets.release(bytes - next);
        bytes = next;
        setSize(rect.size());
        capture.setSize(rect.size());
        capture.setSourceRect(rect);
        capture.setTextureSize(pixels);
        capture.setSourceItem(source);
        return true;
    }
    QQuickShaderEffectSource capture;
    const std::shared_ptr<GpuMemoryBudget> budget;
    qint64 bytes = 0;
};

EchoBackdropTexture::EchoBackdropTexture(QQuickItem *parent)
    : QQuickItem(parent), m_sampler(new EchoBackdropSampler(this)), m_density(observeItem(this))
{
    m_sampler->setPadding(0);
    m_sampler->setSurface(this);
    auto *observer = new EchoUiPresentation(this, this);
    connect(observer, &EchoUiPresentation::changed, &m_callbacks, [this] { refresh(); });
    connect(m_density.data(), &EchoItemObserver::changed, &m_callbacks, [this] { refresh(); });
    connect(m_sampler, &EchoBackdropSampler::changed, &m_callbacks, [this] { refresh(); });
    connect(this, &QQuickItem::enabledChanged, &m_callbacks, [this] { refresh(); });
}
EchoBackdropTexture::~EchoBackdropTexture() = default;

QQuickItem *EchoBackdropTexture::texture() const
{
    return m_provider;
}

void EchoBackdropTexture::setGraphics(EchoPluginGraphics *value)
{
    if (m_graphics == value)
        return;
    for (const auto &connection : std::exchange(m_connections, {}))
        disconnect(connection);
    m_graphics = value;
    if (value) {
        auto &scope = value->scope();
        const auto update = [this] { refresh(); };
        m_connections << connect(value, &QObject::destroyed, &m_callbacks, update)
                      << connect(value, &EchoPluginGraphics::activeChanged, &m_callbacks, update)
                      << connect(&scope, &EchoPluginContext::appearanceChanged, &m_callbacks,
                                 update);
        if (scope.host().permissions)
            m_connections << connect(scope.host().permissions, &PluginPermissionStore::changed,
                                     &m_callbacks, update);
        if (auto *mounts = BackdropMounts::get(&scope))
            m_connections << connect(mounts, &BackdropMounts::changed, &m_callbacks, update);
    }
    QPointer<EchoBackdropTexture> guard(this);
    invalidate();
    if (guard)
        emit graphicsChanged();
}

void EchoBackdropTexture::clear()
{
    if (!m_provider)
        return;
    QPointer<EchoBackdropTexture> guard(this);
    delete std::exchange(m_provider, {}).data();
    if (guard)
        emit textureChanged();
}
void EchoBackdropTexture::invalidate()
{
    polish();
    clear();
}
void EchoBackdropTexture::refresh()
{
    if (!isEnabled() || !m_graphics || !m_graphics->active() ||
        !EchoUiPresentation::presented(this) ||
        !m_graphics->scope().permissions()->granted("backdropRead")) {
        if (m_sampler->enabled()) {
            m_sampler->setEnabled(false);
            return;
        }
        clear();
        return;
    }
    polish();
}

namespace
{
// A source must be a separate lower branch of this scene. In particular an
// inline control cannot recursively capture its own shell or another window.
bool below(QQuickItem *source, QQuickItem *item)
{
    for (auto *a = source; a && a->parentItem(); a = a->parentItem())
        for (auto *b = item; b && b->parentItem(); b = b->parentItem())
            if (a->parentItem() == b->parentItem()) {
                if (a == b)
                    return false;
                if (a->z() != b->z())
                    return a->z() < b->z();
                const auto siblings = a->parentItem()->childItems();
                return siblings.indexOf(a) < siblings.indexOf(b);
            }
    return false;
}
} // namespace
void EchoBackdropTexture::updatePolish()
{
    const auto reject = [this] { clear(); };
    if (!m_graphics || !m_graphics->active() || !isEnabled() ||
        !EchoUiPresentation::presented(this))
        return reject();
    auto &scope = m_graphics->scope();
    const auto &host = scope.host();
    const auto *mounts = BackdropMounts::get(&scope);
    auto *mount = mounts ? mounts->items.value(&scope).data() : nullptr;
    if (!mount || !mount->isAncestorOf(this) || !host.mainWindow || host.mainWindow() != window() ||
        !scope.permissions()->granted("backdropRead") ||
        !QSGRendererInterface::isApiRhiBased(window()->rendererInterface()->graphicsApi()))
        return reject();
    if (!m_sampler->enabled())
        m_sampler->setEnabled(true);
    auto *root = qobject_cast<EchoBackdropRoot *>(m_sampler->source());
    if (m_root != root) {
        disconnect(m_underlayChanged);
        m_root = root;
        if (root)
            m_underlayChanged = connect(root, &EchoBackdropRoot::pluginUnderlayChanged,
                                        &m_callbacks, [this] { refresh(); });
    }
    if (!root || !root->pluginUnderlay() || !root->isVisible())
        return reject();
    if (const auto *theme = host.theme.extensions()->theme();
        theme && theme->installation == scope.installationId())
        return reject();
    QQuickItem *source = root;
    for (const auto &other : std::as_const(mounts->items)) {
        if (!other || other->window() != window())
            continue;
        if (root->pluginUnderlay() == other || root->pluginUnderlay()->isAncestorOf(other))
            return reject();
        if (root->isAncestorOf(other))
            source = root->pluginUnderlay();
    }
    if (source->window() != window() || !source->isVisible() || source->opacity() <= 0 ||
        !below(source, this))
        return reject();

    const auto scene = mapRectToScene(boundingRect());
    const auto rect = mapRectToItem(source, boundingRect());
    const auto dpr = window()->effectiveDevicePixelRatio();
    const auto w = std::ceil(scene.width() * dpr), h = std::ceil(scene.height() * dpr);
    if (!(w >= 1 && w <= 4096 && h >= 1 && h <= 4096 && w * h <= 8 * 1024 * 1024) ||
        !source->boundingRect().contains(rect) ||
        !QRectF(QPointF(), window()->size()).contains(scene))
        return reject();
    // Do not disclose pixels outside a clipped or transformed mount by taking
    // the axis-aligned bounding box of a rotated item.
    for (auto *item = this->parentItem(); item; item = item->parentItem())
        if ((item == mount || item->clip()) &&
            !item->boundingRect().contains(mapRectToItem(item, boundingRect())))
            return reject();
    bool invertible = false;
    const auto transform = itemTransform(source, &invertible);
    if (!invertible || transform.type() > QTransform::TxScale || transform.m11() <= 0 ||
        transform.m22() <= 0)
        return reject();

    const bool publish = !m_provider;
    if (publish) {
        const auto budget = m_graphics->memoryBudget();
        const qint64 bytes = qint64(w * h) * 8;
        if (budget->surfaces >= 16 || !budget->targets.reserve(bytes))
            return;
        ++budget->surfaces;
        m_provider = new BackdropProvider(this, bytes);
    }
    if (!m_provider->configure(source, rect, QSize(int(w), int(h))))
        return reject();
    if (publish)
        emit textureChanged();
}
} // namespace EchoMusic
#include "EchoBackdropTexture.moc"
