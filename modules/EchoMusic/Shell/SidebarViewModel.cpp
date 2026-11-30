#include "SidebarViewModel_p.h"
#include "SidebarLayoutModel.h"
#include "SidebarProjectionModel_p.h"
#include "LibraryController.h"
#include "SidebarPlaylistModel.h"
#include <QIdentityProxyModel>
#include <QAbstractProxyModel>
#include <QTimer>

namespace EchoMusic
{
class SidebarPlaylistProjection final : public QIdentityProxyModel
{
public:
    explicit SidebarPlaylistProjection(QObject *parent) : QIdentityProxyModel(parent)
    {
        setHandleSourceDataChanges(false);
    }
    void setSourceModel(QAbstractItemModel *source) override
    {
        QObject::disconnect(m_dataChanged);
        QIdentityProxyModel::setSourceModel(source);
        if (source)
            m_dataChanged = connect(source, &QAbstractItemModel::dataChanged, this,
                                    [this](const QModelIndex &top, const QModelIndex &bottom) {
                                        emit dataChanged(mapFromSource(top), mapFromSource(bottom),
                                                         {Qt::UserRole + 1});
                                    });
    }
    int columnCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : 1;
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "rowData"}};
    }
    QMetaObject::Connection m_dataChanged;
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || role != Qt::UserRole + 1 || !sourceModel())
            return {};
        const auto source = mapToSource(index);
        QVariantMap row{{"rowType", "playlist"}};
        const auto roles = sourceModel()->roleNames();
        for (auto it = roles.cbegin(); it != roles.cend(); ++it)
            row.insert(QString::fromUtf8(it.value()), sourceModel()->data(source, it.key()));
        return row;
    }
};
SidebarViewModel::SidebarViewModel(SidebarLayoutModel &layout)
    : QConcatenateTablesProxyModel(&layout), m_layout(layout),
      m_playlists(new QConcatenateTablesProxyModel(this)),
      m_playlistRows(new SidebarPlaylistProjection(this)),
      m_status(new SidebarProjectionModel({}, this, true))
{
    for (const auto signal : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved})
        connect(m_playlistRows, signal, this, [this] { scheduleRefresh(); });
    connect(m_playlistRows, &QAbstractItemModel::modelReset, this, [this] { scheduleRefresh(); });
}
QPersistentModelIndex SidebarViewModel::anchor(int row) const
{
    if (row < 0 || row >= rowCount())
        return {};
    auto current = index(row, 0);
    while (current.isValid()) {
        if (const auto *joined =
                qobject_cast<const QConcatenateTablesProxyModel *>(current.model()))
            current = joined->mapToSource(current);
        else if (const auto *proxy = qobject_cast<const QAbstractProxyModel *>(current.model()))
            current = proxy->mapToSource(current);
        else
            break;
    }
    return current;
}
namespace
{
QModelIndex liftAnchor(const QAbstractItemModel *target, const QModelIndex &leaf)
{
    if (!leaf.isValid() || !target)
        return {};
    if (leaf.model() == target)
        return leaf;
    if (const auto *joined = qobject_cast<const QConcatenateTablesProxyModel *>(target)) {
        for (auto *source : joined->sourceModels()) {
            const auto local = liftAnchor(source, leaf);
            if (local.isValid())
                return joined->mapFromSource(local);
        }
    } else if (const auto *proxy = qobject_cast<const QAbstractProxyModel *>(target)) {
        const auto local = liftAnchor(proxy->sourceModel(), leaf);
        if (local.isValid())
            return proxy->mapFromSource(local);
    }
    return {};
}
} // namespace
int SidebarViewModel::rowForAnchor(const QPersistentModelIndex &index) const
{
    const auto restored = liftAnchor(this, index);
    return restored.isValid() ? restored.row() : -1;
}
void SidebarViewModel::scheduleRefresh()
{
    if (m_refreshQueued)
        return;
    m_refreshQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_refreshQueued = false;
        rebuild();
    });
}
void SidebarViewModel::refresh()
{
    // A library notification can arrive inside a source proxy's row transaction.
    // Recompose only after Qt has completed that transaction.
    scheduleRefresh();
}
namespace
{
void reconcileSources(QConcatenateTablesProxyModel &model, const QList<QAbstractItemModel *> &next)
{
    const auto previous = model.sourceModels();
    int prefix = 0;
    while (prefix < previous.size() && prefix < next.size() && previous[prefix] == next[prefix])
        ++prefix;
    for (int index = previous.size() - 1; index >= prefix; --index)
        model.removeSourceModel(previous[index]);
    for (int index = prefix; index < next.size(); ++index)
        model.addSourceModel(next[index]);
}
} // namespace
void SidebarViewModel::rebuild()
{
    auto *library = m_layout.libraryController();
    auto *playlistSource = library ? library->playlists() : nullptr;
    if (m_playlistRows->sourceModel() != playlistSource)
        m_playlistRows->setSourceModel(playlistSource);
    QList<QAbstractItemModel *> sources;
    QSet<QString> retained;
    for (const auto &value : m_layout.groups()) {
        const auto group = value.toMap();
        const auto key = group.value("key").toString();
        retained.insert(key);
        auto *&rows = m_sections[key];
        if (!rows)
            rows = new SidebarProjectionModel({}, this, true);
        if (key == "playlists" && !library) {
            rows->reconcile({});
            continue;
        }
        QVariantList entries{QVariantMap{{"key", "section:" + key},
                                         {"section", key},
                                         {"rowType", "heading"},
                                         {"first", sources.isEmpty()},
                                         {"title", group.value("title")},
                                         {"collapsible", group.value("collapsible", true)},
                                         {"editable", true},
                                         {"collapsed", group.value("collapsed")}}};
        const bool expanded = m_layout.railMode() || !group.value("collapsed").toBool();
        if (key == "playlists") {
            if (expanded)
                entries.append(
                    QVariantMap{{"key", "playlist-toolbar"}, {"rowType", "playlistToolbar"}});
            rows->reconcile(entries);
            QList<QAbstractItemModel *> playlistParts{rows};
            if (expanded) {
                playlistParts.append(m_playlistRows);
                m_status->reconcile(m_playlistRows->rowCount() == 0
                                        ? QVariantList{QVariantMap{{"key", "playlist-status"},
                                                                   {"rowType", "playlistStatus"}}}
                                        : QVariantList{});
                playlistParts.append(m_status);
            }
            reconcileSources(*m_playlists, playlistParts);
        } else {
            int entryIndex = 0;
            if (expanded)
                for (const auto &item : group.value("items").toList()) {
                    auto row = item.toMap();
                    if (row.value("hidden").toBool())
                        continue;
                    row.insert("rowType", key == "shortcuts" ? "shortcut" : "menu");
                    row.insert("section", key);
                    row.insert("entryIndex", entryIndex++);
                    entries.append(row);
                }
            rows->reconcile(entries);
        }
        if (!group.value("hidden").toBool())
            sources.append(key == "playlists" ? static_cast<QAbstractItemModel *>(m_playlists)
                                              : rows);
    }
    reconcileSources(*this, sources);
    for (const auto &key : m_sections.keys())
        if (!retained.contains(key))
            m_sections.take(key)->deleteLater();
}
} // namespace EchoMusic
