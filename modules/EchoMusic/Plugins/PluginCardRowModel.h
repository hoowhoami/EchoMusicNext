#pragma once
#include <QAbstractListModel>
#include <QPointer>
#include <QtQml/qqmlregistration.h>
#include <algorithm>

namespace EchoMusic
{
/// A native grid row owns a bounded projection, retained through pooling.
/// Column changes resize the tail and rebind the surviving slots in place.
class PluginCardRowModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QAbstractItemModel *source READ source WRITE setSource NOTIFY changed)
    Q_PROPERTY(int gridRow READ gridRow WRITE setGridRow NOTIFY changed)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY changed)
public:
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : m_count;
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!m_source || !index.isValid() || index.row() < 0 || index.row() >= m_count ||
            role != Qt::UserRole + 1 || m_recordRole < 0)
            return {};
        return m_source->data(m_source->index(m_start + index.row(), 0), m_recordRole);
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "pluginRecord"}};
    }
    QAbstractItemModel *source() const
    {
        return m_source;
    }
    int gridRow() const
    {
        return m_gridRow;
    }
    int limit() const
    {
        return m_limit;
    }
    void setSource(QAbstractItemModel *source)
    {
        if (m_source == source)
            return;
        if (m_source)
            disconnect(m_source, nullptr, this, nullptr);
        m_source = source;
        if (source) {
            connect(source, &QAbstractItemModel::dataChanged, this,
                    [this](const QModelIndex &first, const QModelIndex &last) {
                        if (first.parent().isValid())
                            return;
                        const int begin = std::max(0, first.row() - m_start);
                        const int end = std::min(m_count - 1, last.row() - m_start);
                        if (begin <= end)
                            emit dataChanged(index(begin), index(end), {Qt::UserRole + 1});
                    });
            connect(source, &QAbstractItemModel::modelReset, this, [this] { resetSource(); });
            connect(source, &QAbstractItemModel::rowsInserted, this, [this] { resetSource(); });
            connect(source, &QAbstractItemModel::rowsRemoved, this, [this] { resetSource(); });
            connect(source, &QObject::destroyed, this, [this] {
                m_source = nullptr;
                resetSource();
            });
        }
        resetSource();
        emit changed();
    }
    void setGridRow(int value)
    {
        value = std::max(0, value);
        if (m_gridRow == value)
            return;
        m_gridRow = value;
        updateRange();
        emit changed();
    }
    void setLimit(int value)
    {
        value = std::clamp(value, 1, 8);
        if (m_limit == value)
            return;
        m_limit = value;
        updateRange();
        emit changed();
    }
signals:
    void changed();

private:
    int firstRecord() const
    {
        // A pooled row can outlive a shrink of the source.
        return m_source ? int(std::min(qint64(m_gridRow) * m_limit, qint64(m_source->rowCount())))
                        : 0;
    }
    void resetSource()
    {
        beginResetModel();
        m_recordRole = m_source ? m_source->roleNames().key("pluginRecord", -1) : -1;
        m_start = firstRecord();
        m_count = m_source ? std::min(m_source->rowCount() - m_start, m_limit) : 0;
        endResetModel();
    }
    void updateRange()
    {
        // Derive both ends together. A column change must never publish an
        // intermediate slice using the previous stride and the new length.
        const int start = firstRecord();
        const int count = m_source ? std::min(m_source->rowCount() - start, m_limit) : 0;
        if (count < m_count) {
            beginRemoveRows({}, count, m_count - 1);
            m_count = count;
            endRemoveRows();
        }
        if (m_start != start) {
            m_start = start;
            if (m_count)
                emit dataChanged(index(0), index(m_count - 1), {Qt::UserRole + 1});
        }
        if (count > m_count) {
            beginInsertRows({}, m_count, count - 1);
            m_count = count;
            endInsertRows();
        }
    }
    QPointer<QAbstractItemModel> m_source;
    int m_gridRow = 0, m_start = 0, m_limit = 1, m_count = 0, m_recordRole = -1;
};
} // namespace EchoMusic
