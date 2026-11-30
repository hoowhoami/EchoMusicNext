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
    explicit SidebarPlaylistProjection(int tab, QObject *parent)
        : QIdentityProxyModel(parent), m_tab(tab)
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
    int m_tab;
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || role != Qt::UserRole + 1 || !sourceModel())
            return {};
        const auto source = mapToSource(index);
        QVariantMap row{{"rowType", "playlist"}, {"playlistTab", m_tab}};
        const auto roles = sourceModel()->roleNames();
        for (auto it = roles.cbegin(); it != roles.cend(); ++it)
            row.insert(QString::fromUtf8(it.value()), sourceModel()->data(source, it.key()));
        return row;
    }
};
SidebarViewModel::SidebarViewModel(SidebarLayoutModel &layout)
    : QConcatenateTablesProxyModel(&layout), m_layout(layout)
{
    connect(this, &QAbstractItemModel::rowsInserted, &layout,
            &SidebarLayoutModel::sidebarMetricsChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, &layout,
            &SidebarLayoutModel::sidebarMetricsChanged);
    connect(this, &QAbstractItemModel::modelReset, &layout,
            &SidebarLayoutModel::sidebarMetricsChanged);
    for (int tab = 0; tab < 2; ++tab) {
        auto &part = m_playlists[tab];
        part.model = new QConcatenateTablesProxyModel(this);
        part.rows = new SidebarPlaylistProjection(tab, this);
        part.status = new SidebarProjectionModel({}, this, true);
        connect(part.rows, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
            // Both filters share the catalog. Its reset reaches them in turn;
            // a concatenate model cannot nest two source reset transactions.
            // Detach both branches before either forwards the reset, retaining
            // the unrelated navigation sources until the queued rebuild.
            for (const auto &section : m_playlists)
                if (section.model && sourceModels().contains(section.model))
                    removeSourceModel(section.model);
        });
        for (const auto signal :
             {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved})
            connect(part.rows, signal, this, [this] { scheduleRefresh(); });
        connect(part.rows, &QAbstractItemModel::modelReset, this, [this] { scheduleRefresh(); });
    }
}
QVariantMap SidebarViewModel::metrics() const
{
    int headings = 0, navigation = 0, playlists = 0, status = 0;
    QVariantList sections;
    int first = 0;
    // Count joined sources rather than reading every cloud playlist role.
    for (auto *source : sourceModels()) {
        int sectionNavigation = 0, sectionPlaylists = 0;
        bool playlistSection = false;
        for (const auto &part : m_playlists)
            if (source == part.model) {
                playlistSection = true;
                ++headings;
                const auto joined = part.model->sourceModels();
                if (joined.contains(part.rows)) {
                    sectionPlaylists = part.rows->rowCount();
                    playlists += sectionPlaylists;
                }
                if (joined.contains(part.status))
                    status += part.status->rowCount();
                break;
            }
        if (!playlistSection && source->rowCount() > 0) {
            ++headings;
            navigation += source->rowCount() - 1;
            sectionNavigation = source->rowCount() - 1;
        }
        sections.append(QVariantMap{{"first", first},
                                    {"count", source->rowCount()},
                                    {"navigation", sectionNavigation},
                                    {"playlists", sectionPlaylists}});
        first += source->rowCount();
    }
    return {{"headings", headings},
            {"navigation", navigation},
            {"playlists", playlists},
            {"status", status},
            {"sections", sections}};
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
    for (int tab = 0; tab < 2; ++tab) {
        auto *source = !library   ? nullptr
                       : tab == 0 ? library->ownedPlaylists()
                                  : library->collectedPlaylists();
        if (m_playlists[tab].rows->sourceModel() != source)
            m_playlists[tab].rows->setSourceModel(source);
    }
    QList<QAbstractItemModel *> sources;
    QSet<QString> retained;
    for (const auto &value : m_layout.groups()) {
        const auto group = value.toMap();
        const auto key = group.value("key").toString();
        retained.insert(key);
        auto *&rows = m_sections[key];
        if (!rows)
            rows = new SidebarProjectionModel({}, this, true);
        const int tab = group.value("playlistTab", -1).toInt();
        if (tab >= 0 && !library) {
            rows->reconcile({});
            continue;
        }
        QVariantList entries{QVariantMap{{"key", "section:" + key},
                                         {"section", key},
                                         {"rowType", "heading"},
                                         {"first", sources.isEmpty()},
                                         {"title", group.value("title")},
                                         {"collapsible", group.value("collapsible", true)},
                                         {"editable", key == "shortcuts"},
                                         {"playlistTab", tab},
                                         {"collapsed", group.value("collapsed")}}};
        const bool expanded = m_layout.railMode() || !group.value("collapsed").toBool();
        if (tab >= 0) {
            auto &part = m_playlists[tab];
            rows->reconcile(entries);
            QList<QAbstractItemModel *> playlistParts{rows};
            if (expanded) {
                playlistParts.append(part.rows);
                part.status->reconcile(
                    part.rows->rowCount() == 0
                        ? QVariantList{QVariantMap{{"key", "playlist-status:" + key},
                                                   {"rowType", "playlistStatus"},
                                                   {"playlistTab", tab}}}
                        : QVariantList{});
                playlistParts.append(part.status);
            }
            reconcileSources(*part.model, playlistParts);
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
            sources.append(tab >= 0 ? static_cast<QAbstractItemModel *>(m_playlists[tab].model)
                                    : rows);
    }
    reconcileSources(*this, sources);
    for (const auto &key : m_sections.keys())
        if (!retained.contains(key))
            m_sections.take(key)->deleteLater();
}
} // namespace EchoMusic
