#include "PluginUiInspectorModel.h"
#include "EchoUiPartRegistry.h"
#include "EchoUiPartRegistration.h"

namespace EchoMusic
{
int PluginUiInspectorModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}
QHash<int, QByteArray> PluginUiInspectorModel::roleNames() const
{
    return {{Identity, "nodeId"},     {Key, "nodeKey"},     {Label, "nodeLabel"},
            {KindLabel, "kindLabel"}, {Owner, "nodeOwner"}, {Depth, "depth"}};
}
QVariant PluginUiInspectorModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount())
        return {};
    const auto &node = m_rows.at(index.row());
    switch (role) {
    case Identity:
        return node.id;
    case Key:
        return node.key;
    case Label:
        return node.label;
    case KindLabel:
        return node.kindLabel;
    case Owner:
        return node.owner;
    case Depth:
        return node.depth;
    default:
        return {};
    }
}
int PluginUiInspectorModel::indexOf(const QString &identity) const
{
    for (int i = 0; i < rowCount(); ++i)
        if (m_rows.at(i).id == identity)
            return i;
    return -1;
}
QString PluginUiInspectorModel::pickedId(const QString &identity) const
{
    // In the declared view a button's glyph belongs to its button. The full
    // view still exposes the exact leaf hit by the pointer.
    if (!m_showAll) {
        const auto *registry = EchoUiPartRegistry::forEngine(*qmlEngine(this));
        for (auto *part = registry->find(identity); part; part = registry->find(part->parentId()))
            if (indexOf(part->identity()) >= 0)
                return part->identity();
    }
    return identity;
}
void PluginUiInspectorModel::select(const QString &identity)
{
    const auto *registry = EchoUiPartRegistry::forEngine(*qmlEngine(this));
    auto next = identity.isEmpty() ? QVariantMap{} : registry->describe(identity);
    if (!next.isEmpty()) {
        const int row = indexOf(identity);
        if (row >= 0 && !m_rows.at(row).label.isEmpty())
            next.insert("label", m_rows.at(row).label);
    }
    if (next == m_selected)
        return;
    const bool changed = next.value("contributions") != m_selected.value("contributions");
    m_selected = std::move(next);
    emit selectedChanged();
    if (changed)
        emit contributionsChanged();
}
void PluginUiInspectorModel::refresh(const QVariantMap &roleNames)
{
    const auto *registry = EchoUiPartRegistry::forEngine(*qmlEngine(this));
    // query() preserves registration order. Only the selected identity needs describe().
    const auto parts = registry->query({});
    QHash<QString, QList<EchoUiPartRegistration *>> children;
    QSet<QString> known;
    for (auto *part : parts)
        if (part->surface() != "inspector")
            known.insert(part->identity());
    for (auto *part : parts) {
        if (!known.contains(part->identity()))
            continue;
        const auto parent = part->parentId();
        children[known.contains(parent) ? parent : QString()].append(part);
    }
    m_tree.clear();
    m_tree.reserve(known.size());
    const auto append = [&](auto &&self, const QString &parent, int depth,
                            int declaredDepth) -> void {
        const auto it = children.constFind(parent);
        if (it == children.cend())
            return;
        for (auto *part : *it) {
            const auto key = part->key();
            const bool declared = !part->automatic() && !key.isEmpty() && !key.startsWith('@');
            const auto owner = part->owner();
            // Only host button captions are labels. Never read editor or arbitrary item text.
            const auto *target = part->target();
            const auto label =
                declared && owner == "@host" && target && target->inherits("QQuickAbstractButton")
                    ? target->property("text").toString()
                    : QString();
            const Node node{part->identity(),
                            key,
                            part->role(),
                            owner,
                            label,
                            roleNames.value(part->role(), part->role()).toString(),
                            depth,
                            declaredDepth,
                            declared};
            m_tree.append(node);
            self(self, node.id, depth + 1, declaredDepth + node.declared);
        }
    };
    append(append, {}, 0, 0);
    project();
}
void PluginUiInspectorModel::filter(const QString &text, bool showAll)
{
    m_filter = text.trimmed();
    m_showAll = showAll;
    project();
}
void PluginUiInspectorModel::project()
{
    QList<Node> next;
    for (auto node : std::as_const(m_tree)) {
        if (!m_showAll && !node.declared)
            continue;
        if (!m_filter.isEmpty() && !node.key.contains(m_filter, Qt::CaseInsensitive) &&
            !node.kind.contains(m_filter, Qt::CaseInsensitive) &&
            !node.label.contains(m_filter, Qt::CaseInsensitive) &&
            !node.kindLabel.contains(m_filter, Qt::CaseInsensitive) &&
            !node.owner.contains(m_filter, Qt::CaseInsensitive))
            continue;
        if (!m_showAll)
            node.depth = node.declaredDepth;
        if (!m_filter.isEmpty())
            node.depth = 0;
        next.append(node);
    }
    // Keep the view's scroll anchor and live delegates on local branch changes.
    const int common = qMin(m_rows.size(), next.size());
    int first = 0;
    while (first < common && m_rows.at(first) == next.at(first))
        ++first;
    int tail = 0;
    while (tail < common - first &&
           m_rows.at(m_rows.size() - 1 - tail) == next.at(next.size() - 1 - tail))
        ++tail;
    const int remove = rowCount() - first - tail;
    if (remove) {
        beginRemoveRows({}, first, first + remove - 1);
        m_rows.remove(first, remove);
        endRemoveRows();
    }
    if (next.size() > first + tail) {
        beginInsertRows({}, first, next.size() - tail - 1);
        m_rows = std::move(next);
        endInsertRows();
    }
}
} // namespace EchoMusic
