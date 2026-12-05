#include "SidebarPlaylistModel.h"
namespace EchoMusic
{
SidebarPlaylistModel::SidebarPlaylistModel(UserPlaylistModel &source, QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setSourceModel(&source);
    connect(&source, &UserPlaylistModel::defaultPlaylistVisibilityChanged, this, [this] {
        beginFilterChange();
        endFilterChange(Direction::Rows);
        emit changed();
    });
    setDynamicSortFilter(true);
    setSortRole(UserPlaylistModel::SortIndexRole);
    sort(0);
    connect(this, &QAbstractItemModel::rowsInserted, this, &SidebarPlaylistModel::changed);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &SidebarPlaylistModel::changed);
    connect(this, &QAbstractItemModel::modelReset, this, &SidebarPlaylistModel::changed);
}
void SidebarPlaylistModel::setCollected(bool value)
{
    if (m_collected == value)
        return;
    beginFilterChange();
    m_collected = value;
    endFilterChange(Direction::Rows);
    emit changed();
}
bool SidebarPlaylistModel::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const auto index = sourceModel()->index(row, 0, parent);
    return index.data(UserPlaylistModel::SourceCodeRole).toUInt() != 2 &&
           (index.data(UserPlaylistModel::KindRole).toString() == QStringLiteral("collected")) ==
               m_collected &&
           static_cast<UserPlaylistModel *>(sourceModel())->defaultPlaylistVisibleAt(row);
}
bool SidebarPlaylistModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    return static_cast<UserPlaylistModel *>(sourceModel())
        ->displayLessThan(left.row(), right.row());
}
int SidebarPlaylistModel::sourceRow(quint64 cloudId) const
{
    for (int row = 0; row < sourceModel()->rowCount(); ++row)
        if (sourceModel()->index(row, 0).data(UserPlaylistModel::CloudListIdRole).toULongLong() ==
            cloudId)
            return row;
    return -1;
}
} // namespace EchoMusic
