#pragma once
#include <QAbstractListModel>
#include <QSet>
#include <utility>

namespace EchoMusic
{
// Stable finite presentation rows; mutable preferences remain in SidebarLayoutModel.
class SidebarProjectionModel : public QAbstractListModel
{
public:
    explicit SidebarProjectionModel(QVariantList rows, QObject *parent, bool rowData = false)
        : QAbstractListModel(parent), m_rows(std::move(rows)), m_rowData(rowData)
    {
    }
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : m_rows.size();
    }
    QHash<int, QByteArray> roleNames() const override
    {
        if (m_rowData)
            return {{Qt::UserRole + 1, "rowData"}};
        return {{Qt::UserRole + 1, "shortcutKey"},   {Qt::UserRole + 2, "shortcutTitle"},
                {Qt::UserRole + 3, "shortcutGlyph"}, {Qt::UserRole + 4, "shortcutRoute"},
                {Qt::UserRole + 5, "shortcutCover"}, {Qt::UserRole + 6, "shortcutResourceId"}};
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
            return {};
        const auto row = m_rows[index.row()].toMap();
        if (m_rowData)
            return role == Qt::UserRole + 1 ? QVariant(row) : QVariant{};
        switch (role) {
        case Qt::UserRole + 1:
            return row.value("key");
        case Qt::UserRole + 2:
            return row.value("title");
        case Qt::UserRole + 3:
            return row.value("glyph");
        case Qt::UserRole + 4:
            return row.value("route");
        case Qt::UserRole + 5:
            return row.value("cover", "");
        case Qt::UserRole + 6:
            return row.value("resourceId", "");
        default:
            return {};
        }
    }
    void reconcile(const QVariantList &next)
    {
        QSet<QString> keys;
        for (const auto &value : next)
            keys.insert(value.toMap().value("key").toString());
        for (int row = m_rows.size() - 1; row >= 0; --row) {
            if (keys.contains(m_rows[row].toMap().value("key").toString()))
                continue;
            beginRemoveRows({}, row, row);
            m_rows.removeAt(row);
            endRemoveRows();
        }
        for (int row = 0; row < next.size(); ++row) {
            const auto key = next[row].toMap().value("key");
            int from = row;
            while (from < m_rows.size() && m_rows[from].toMap().value("key") != key)
                ++from;
            if (from == m_rows.size()) {
                beginInsertRows({}, row, row);
                m_rows.insert(row, next[row]);
                endInsertRows();
            } else if (from != row) {
                beginMoveRows({}, from, from, {}, row);
                m_rows.move(from, row);
                endMoveRows();
            }
            if (m_rows[row] != next[row]) {
                m_rows[row] = next[row];
                emit dataChanged(index(row), index(row));
            }
        }
    }

private:
    QVariantList m_rows;
    bool m_rowData;
};
} // namespace EchoMusic
