#pragma once
#include <QAbstractListModel>
#include <QJsonArray>
namespace EchoMusic
{
/// One server page, not an ever-growing copy of a rank list.
class ListeningRankModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
public:
    explicit ListeningRankModel(QObject *parent) : QAbstractListModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : count();
    }
    int count() const
    {
        return m_rows.size();
    }
    QVariant data(const QModelIndex &, int) const override;
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "entry"}};
    }
    void replace(const QJsonArray &);
signals:
    void changed();

private:
    QVariantList m_rows;
};
} // namespace EchoMusic
