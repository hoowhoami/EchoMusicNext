#pragma once
#include "PluginRuntime.h"
#include "PluginMarketplaceStats.h"
#include <QSortFilterProxyModel>

namespace EchoMusic
{
/// Installed view: Runtime retains records and install times; only visible
/// records acquire marketplace statistics. No second installed-state catalog.
class PluginInstalledModel final : public QSortFilterProxyModel
{
public:
    explicit PluginInstalledModel(QObject *parent = nullptr) : QSortFilterProxyModel(parent)
    {
        setSortRole(PluginRuntime::InstalledAtRole);
        setDynamicSortFilter(true);
        sort(0, Qt::DescendingOrder);
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        auto value = QSortFilterProxyModel::data(index, role);
        if (role != PluginRuntime::RecordRole || !value.isValid())
            return value;
        auto record = value.toMap();
        const auto stats = m_statistics.value(record.value("installationId").toString());
        record["stats"] = stats;
        record["heatStars"] = PluginMarketplaceStats::heatStars(stats);
        return record;
    }
    void setStatistics(const QHash<QString, QVariantMap> &statistics)
    {
        if (m_statistics == statistics)
            return;
        m_statistics = statistics;
        if (rowCount())
            emit dataChanged(index(0, 0), index(rowCount() - 1, 0), {PluginRuntime::RecordRole});
    }

protected:
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
    {
        const auto a = left.data(PluginRuntime::InstalledAtRole).toLongLong();
        const auto b = right.data(PluginRuntime::InstalledAtRole).toLongLong();
        // Legacy records have no timestamp. Their saved insertion order still
        // provides a stable newest-record-first fallback without inventing dates.
        return a != b ? a < b : left.row() < right.row();
    }

private:
    QHash<QString, QVariantMap> m_statistics;
};
} // namespace EchoMusic
