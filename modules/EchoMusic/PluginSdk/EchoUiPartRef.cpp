#include "EchoUiPartRef.h"
#include "EchoPluginContext.h"
#include "EchoUiPartRegistration.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiPresentation.h"
#include "EchoQueuedNotice.h"
#include "EchoUiValue.h"
#include <QtQuick/private/qquickitem_p.h>
#include <QJsonDocument>
#include <QColor>
#include <QMetaProperty>
#include <QMetaMethod>
#include <algorithm>
#include <cmath>
namespace EchoMusic
{
EchoUiPartRef::EchoUiPartRef(EchoPluginContext &scope, EchoUiPartRegistration &part,
                             QObject *parent)
    : QObject(parent), m_scope(&scope), m_part(&part), m_id(part.identity()), m_role(part.role()),
      m_key(part.key()), m_surface(part.surface()), m_window(part.windowId()),
      m_actions(part.actions()), m_replaceable(part.replaceable() || part.canCompose())
{
    m_owner = part.owner();
    m_epoch = scope.accountEpoch();
    if (m_role == "scroll.container") {
        connect(&part, &EchoUiPartRegistration::scrollPositionChanged, this,
                &EchoUiPartRef::scrollPositionChanged);
        connect(&part, &EchoUiPartRegistration::scrollAtBottomChanged, this,
                &EchoUiPartRef::scrollAtBottomChanged);
    }
    connect(&part, &EchoUiPartRegistration::stateChanged, this,
            [this] { publish(&EchoUiPartRef::stateChanged); });
    connect(&part, &EchoUiPartRegistration::visualsChanged, this,
            [this] { publish(&EchoUiPartRef::visualsChanged); });
    connect(&part, &EchoUiPartRegistration::modelContextChanged, this,
            [this] { publish(&EchoUiPartRef::modelContextChanged); });
    connect(&part, &EchoUiPartRegistration::declarationChanged, this,
            &EchoUiPartRef::refreshStructure);
    connect(&part, &EchoUiPartRegistration::factoryChanged, this, &EchoUiPartRef::refreshStructure);
    connect(&part, &QObject::destroyed, this, &EchoUiPartRef::invalidate);
    connect(&part, &EchoUiPartRegistration::eventOccurred, this,
            [this](const auto &event, const auto &payload) {
                if (valid())
                    emit eventOccurred(event, payload);
            });
    connect(&scope, &EchoPluginContext::activeChanged, this, &EchoUiPartRef::invalidate);
    connect(&scope, &QObject::destroyed, this, &EchoUiPartRef::invalidate);
    m_registry = EchoUiPartRegistry::forEngine(scope.engine());
    if (m_registry) {
        m_registry->retainPart(this, part);
        connect(m_registry, &EchoUiPartRegistry::removed, this, [this](const auto &id) {
            if (id == m_id)
                invalidate();
        });
        connect(m_registry, &EchoUiPartRegistry::structureChanged, this,
                &EchoUiPartRef::refreshStructure);
    }
    m_structure = structure();
    if (auto *target = part.target()) {
        m_visible = visible();
        m_size = target->size();
        m_bounds = target->boundingRect();
        m_transform = QQuickItemPrivate::get(target)->itemToWindowTransform();
        m_presentation = new EchoUiPresentation(target, this);
        connect(m_presentation, &EchoUiPresentation::changed, this,
                &EchoUiPartRef::presentationChanged);
    }
    watchPalette();
    part.acquireState();
}
EchoUiPartRef::~EchoUiPartRef()
{
    if (m_registry)
        m_registry->releaseStructure(this);
    if (m_part) {
        disconnect(m_part, nullptr, this, nullptr);
        m_part->releaseState();
    }
}
bool EchoUiPartRef::valid() const
{
    return m_scope && m_scope->active() && m_scope->accountEpoch() == m_epoch && m_part &&
           m_part->identity() == m_id;
}
bool EchoUiPartRef::belongsTo(const EchoPluginContext *scope) const
{
    return m_scope == scope;
}
EchoUiPartRegistration *EchoUiPartRef::registration() const
{
    return valid() ? m_part.data() : nullptr;
}
bool EchoUiPartRef::visible() const
{
    return valid() && m_part->presented();
}
QSizeF EchoUiPartRef::localSize() const
{
    return valid() && m_part->target() ? m_part->target()->size() : QSizeF(0, 0);
}
QRectF EchoUiPartRef::geometry() const
{
    return valid() ? m_part->geometry() : QRectF();
}
QVariantMap EchoUiPartRef::mapPoint(const QVariantMap &point, const QString &space) const
{
    if (!valid() || !m_part->target() || (space != "local" && space != "window") ||
        point.size() != 2 || !point.contains("x") || !point.contains("y"))
        return {{"valid", false}};
    const auto isNumber = [](const QVariant &value) {
        const auto type = value.metaType().id();
        return (type == QMetaType::Int || type == QMetaType::Double ||
                type == QMetaType::LongLong) &&
               std::isfinite(value.toDouble());
    };
    if (!isNumber(point.value("x")) || !isNumber(point.value("y")))
        return {{"valid", false}};
    const QPointF input(point.value("x").toDouble(), point.value("y").toDouble());
    const auto mapped = space == "window" ? m_part->target()->mapToScene(input)
                                          : m_part->target()->mapFromScene(input);
    if (!std::isfinite(mapped.x()) || !std::isfinite(mapped.y()))
        return {{"valid", false}};
    return {{"valid", true}, {"x", mapped.x()}, {"y", mapped.y()}, {"window", window()}};
}
QVariantMap EchoUiPartRef::stateSchema() const
{
    QVariantMap schema;
    const auto values = state();
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto type = it.value().metaType().id();
        const QString name = type == QMetaType::Bool ? "boolean"
                             : type == QMetaType::Int || type == QMetaType::LongLong ||
                                     type == QMetaType::UInt || type == QMetaType::ULongLong
                                 ? "integer"
                             : type == QMetaType::Double || type == QMetaType::Float ? "number"
                             : type == QMetaType::QString                            ? "string"
                             : type == QMetaType::QVariantList || type == QMetaType::QStringList
                                 ? "array"
                             : type == QMetaType::QVariantMap ? "object"
                                                              : "null";
        schema[it.key()] = QVariantMap{{"type", name}, {"readOnly", true}};
    }
    return schema;
}
QVariantMap EchoUiPartRef::actionSchema() const
{
    QVariantMap schema;
    if (!valid())
        return schema;
    for (const auto &action : actions()) {
        const bool declared = m_part->declaredActions().contains(action);
        QVariantMap properties;
        QStringList required;
        if (!declared && action == "setValue") {
            properties["value"] = QVariantMap{{"type", "number"}};
            required = QStringList{"value"};
        } else if (!declared && action == "selectIndex") {
            properties["index"] = QVariantMap{{"type", "integer"}};
            required = QStringList{"index"};
        } else if (!declared && action == "scrollTo") {
            properties["x"] = QVariantMap{{"type", "number"}};
            properties["y"] = QVariantMap{{"type", "number"}};
        } else if (!declared && action == "selectText") {
            properties["start"] = QVariantMap{{"type", "integer"}};
            properties["end"] = QVariantMap{{"type", "integer"}};
            required = QStringList{"start", "end"};
        } else if (!declared && action == "insertText") {
            properties["text"] = QVariantMap{{"type", "string"}, {"maxLength", 4096}};
            required = QStringList{"text"};
        }
        const bool native =
            !declared &&
            QStringList{"activate",    "focus",    "focusNext",  "focusPrevious", "setValue",
                        "selectIndex", "scrollTo", "selectText", "selectAll",     "insertText"}
                .contains(action);
        schema[action] = QVariantMap{{"type", "object"},
                                     {"properties", properties},
                                     {"required", required},
                                     {"additionalProperties", !native}};
    }
    return schema;
}
qreal EchoUiPartRef::scrollPosition() const
{
    return valid() && m_role == "scroll.container" ? m_part->scrollPosition() : 0;
}
bool EchoUiPartRef::scrollAtBottom() const
{
    return valid() && m_role == "scroll.container" && m_part->scrollAtBottom();
}
QVariantMap EchoUiPartRef::state() const
{
    qsizetype budget = 65536;
    return valid() ? EchoUiValue::json(m_part->state(), budget).toMap() : QVariantMap();
}
QVariantMap EchoUiPartRef::modelContext() const
{
    return valid() ? m_part->modelContext() : QVariantMap();
}
QVariantMap EchoUiPartRef::visualSources() const
{
    return valid() && m_registry ? m_registry->styleSources(m_id) : QVariantMap();
}
QVariantMap EchoUiPartRef::visuals() const
{
    if (!valid())
        return {};
    auto values = m_part->baseValues();
    const auto overrides = m_part->overrides();
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        values.insert(it.key(), it.value());
    return values;
}
namespace
{
const QStringList paletteFields{"text", "tone",   "secondaryText", "elevated",
                                "card", "border", "accent",        "accentText"};
QObject *paletteFor(QQuickItem *target)
{
    for (auto *item = target; item; item = item->parentItem()) {
        auto *palette = item->property("colors").value<QObject *>();
        if (palette && std::all_of(paletteFields.cbegin(), paletteFields.cend(),
                                   [palette](const QString &name) {
                                       return palette->property(name.toUtf8()).canConvert<QColor>();
                                   }))
            return palette;
    }
    return nullptr;
}
} // namespace
QVariantMap EchoUiPartRef::palette() const
{
    QVariantMap result;
    if (auto *colors = valid() ? paletteFor(m_part->target()) : nullptr)
        for (const auto &name : paletteFields)
            result.insert(name, colors->property(name.toUtf8()));
    return result;
}
void EchoUiPartRef::refreshPalette()
{
    watchPalette();
    paletteColorChanged();
}
void EchoUiPartRef::paletteColorChanged()
{
    publish(&EchoUiPartRef::paletteChanged);
}
QStringList EchoUiPartRef::structure() const
{
    // Do not call parentId() here: only explicit parent traversal opts into
    // discovery of unnamed intermediate nodes.
    if (!valid())
        return {};
    return QStringList{
               m_part->parentId(), address(),    scope(),        resourceKey(),
               surface(),          layoutKind(), layoutEngine(), QString::number(composable())} +
           insertionPositions() + properties();
}
void EchoUiPartRef::refreshStructure()
{
    const auto next = structure();
    if (next == m_structure)
        return;
    m_structure = next;
    publish(&EchoUiPartRef::structureChanged);
}
void EchoUiPartRef::presentationChanged()
{
    if (!valid())
        return;
    // Data-only bindings need neither polygon clipping nor a queued transform.
    // A newly connected reader after an unobserved interval gets a fresh sample.
    if (isSignalConnected(QMetaMethod::fromSignal(&EchoUiPartRef::geometryChanged)) ||
        (m_size != localSize() &&
         isSignalConnected(QMetaMethod::fromSignal(&EchoUiPartRef::localSizeChanged)))) {
        queueCoalescedNotice(this, m_geometryPending, [this] {
            if (!valid() || !m_part->target())
                return;
            auto *target = m_part->target();
            const auto size = target->size();
            const auto resized = std::exchange(m_size, size) != size;
            if (!isSignalConnected(QMetaMethod::fromSignal(&EchoUiPartRef::geometryChanged))) {
                m_geometryKnown = false;
                if (resized)
                    emit localSizeChanged();
                return;
            }
            // mapPoint also observes rotations and flips with the same bounding box.
            const auto bounds = target->boundingRect();
            const auto transform = QQuickItemPrivate::get(target)->itemToWindowTransform();
            const bool moved = !m_geometryKnown || m_bounds != bounds || m_transform != transform;
            m_geometryKnown = true;
            m_bounds = bounds;
            m_transform = transform;
            const QPointer<EchoUiPartRef> self(this);
            if (resized)
                emit localSizeChanged();
            if (self && valid() && moved)
                emit geometryChanged();
        });
    } else {
        m_size = localSize();
        m_geometryKnown = false;
    }
    if (isSignalConnected(QMetaMethod::fromSignal(&EchoUiPartRef::visibleChanged))) {
        const bool shown = visible();
        const bool transition = std::exchange(m_visible, shown) != shown;
        if (!std::exchange(m_visibilityKnown, true) || transition)
            publish(&EchoUiPartRef::visibleChanged);
    } else {
        m_visibilityKnown = false;
    }
}
void EchoUiPartRef::publish(Change signal)
{
    if (!valid())
        return;
    (this->*signal)();
}
void EchoUiPartRef::invalidate()
{
    if (valid() || std::exchange(m_invalidated, true))
        return;
    if (m_registry)
        m_registry->releaseStructure(this);
    for (const auto &connection : m_paletteConnections)
        disconnect(connection);
    m_paletteConnections.clear();
    delete m_presentation;
    m_presentation = nullptr;
    if (m_part)
        disconnect(m_part, nullptr, this, nullptr);
    if (m_scope)
        disconnect(m_scope, nullptr, this, nullptr);
    if (m_registry)
        disconnect(m_registry, nullptr, this, nullptr);
    if (m_part)
        m_part->releaseState();
    m_part = nullptr;
    // Bindings that only read a data property must also clear their value.
    const QPointer<EchoUiPartRef> self(this);
    for (auto signal : {&EchoUiPartRef::invalidated, &EchoUiPartRef::localSizeChanged,
                        &EchoUiPartRef::visibleChanged, &EchoUiPartRef::geometryChanged,
                        &EchoUiPartRef::stateChanged, &EchoUiPartRef::modelContextChanged,
                        &EchoUiPartRef::visualsChanged, &EchoUiPartRef::paletteChanged,
                        &EchoUiPartRef::structureChanged, &EchoUiPartRef::scrollPositionChanged,
                        &EchoUiPartRef::scrollAtBottomChanged}) {
        if (!self)
            break;
        (this->*signal)();
    }
}
void EchoUiPartRef::watchPalette()
{
    for (const auto &c : m_paletteConnections)
        disconnect(c);
    m_paletteConnections.clear();
    if (!valid())
        return;
    for (auto *item = m_part->target(); item; item = item->parentItem()) {
        // EchoUiPresentation already observes transforms, clipping and geometry.
        m_paletteConnections << connect(item, &QQuickItem::parentChanged, this, [this] {
            // A new visual parent can change inherited layout and scope.
            const QPointer<EchoUiPartRef> self(this);
            refreshPalette();
            if (self)
                publish(&EchoUiPartRef::modelContextChanged);
            if (self)
                publish(&EchoUiPartRef::visualsChanged);
        });
        const auto index = item->metaObject()->indexOfProperty("colors");
        if (index >= 0) {
            const auto property = item->metaObject()->property(index);
            if (property.hasNotifySignal())
                m_paletteConnections
                    << connect(item, property.notifySignal(), this,
                               metaObject()->method(metaObject()->indexOfSlot("refreshPalette()")));
        }
    }
    if (auto *colors = paletteFor(m_part->target()))
        for (const auto &name : paletteFields) {
            const auto index = colors->metaObject()->indexOfProperty(name.toUtf8());
            if (index >= 0) {
                const auto property = colors->metaObject()->property(index);
                if (property.hasNotifySignal())
                    m_paletteConnections << connect(
                        colors, property.notifySignal(), this,
                        metaObject()->method(metaObject()->indexOfSlot("paletteColorChanged()")));
            }
        }
}
EchoPluginOperation *EchoUiPartRef::invoke(const QString &action, const QVariantMap &arguments)
{
    if (!m_scope)
        return nullptr;
    if (!valid() || !m_actions.contains(action))
        return m_scope->rejected("Unavailable", "UI part/action is no longer available");
    if (QJsonDocument::fromVariant(arguments).toJson(QJsonDocument::Compact).size() > 65536)
        return m_scope->rejected("InvalidArguments", "UI part action exceeds 64 KiB");
    // Dispatch through the host's declared action, keeping normal enabled and
    // session checks. No private QObject or slot name is returned to plugins.
    auto *op = m_scope->operation();
    if (op->finished())
        return op;
    if (!m_part->invoke(action, arguments))
        op->fail("Unavailable", "UI part action is disabled or hidden");
    else
        op->succeed();
    return op;
}
} // namespace EchoMusic

namespace EchoMusic
{
QString EchoUiPartRef::parentId() const
{
    // A declared semantic target can be used without indexing every native
    // sibling. Asking for its public parent explicitly needs unnamed native
    // intermediate nodes too; retain that discovery for this reference.
    if (valid() && m_registry)
        m_registry->acquireStructure(const_cast<EchoUiPartRef *>(this));
    return valid() ? m_part->parentId() : QString();
}
QString EchoUiPartRef::address() const
{
    return valid() ? m_part->address() : QString();
}
QString EchoUiPartRef::scope() const
{
    return valid() ? m_part->scope() : QString();
}
QString EchoUiPartRef::resourceKey() const
{
    return valid() ? m_part->resourceKey() : QString();
}
bool EchoUiPartRef::persistent() const
{
    return valid() && m_part->persistent();
}
QString EchoUiPartRef::surface() const
{
    return valid() ? m_part->surface() : m_surface;
}
QString EchoUiPartRef::layoutKind() const
{
    return valid() ? m_part->layoutKind() : QString();
}
QString EchoUiPartRef::layoutEngine() const
{
    return valid() ? m_part->layoutEngine() : QString();
}
QStringList EchoUiPartRef::insertionPositions() const
{
    return valid() ? m_part->insertionPositions() : QStringList();
}
QStringList EchoUiPartRef::properties() const
{
    return valid() ? m_part->properties() : QStringList();
}
bool EchoUiPartRef::automatic() const
{
    return valid() && m_part->automatic();
}
bool EchoUiPartRef::composable() const
{
    return valid() && m_part->canCompose();
}
} // namespace EchoMusic
