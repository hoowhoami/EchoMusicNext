#pragma once
#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// Only the selected node retains diagnostic values. The index never holds live targets.
class PluginUiInspectorModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantMap selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(QVariantList contributions READ contributions NOTIFY contributionsChanged)
public:
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void refresh(const QVariantMap &roleNames);
    Q_INVOKABLE QString pickedId(const QString &identity) const;
    Q_INVOKABLE void select(const QString &identity);
    QVariantMap selected() const
    {
        return m_selected;
    }
    QVariantList contributions() const
    {
        return m_selected.value("contributions").toList();
    }
    Q_INVOKABLE void filter(const QString &text, bool showAll);
    Q_INVOKABLE int indexOf(const QString &identity) const;

signals:
    void selectedChanged();
    void contributionsChanged();

private:
    QVariantMap m_selected;
    enum Role
    {
        Identity = Qt::UserRole + 1,
        Key,
        Label,
        KindLabel,
        Owner,
        Depth
    };
    struct Node
    {
        QString id, key, kind, owner, label, kindLabel;
        int depth, declaredDepth;
        bool declared;
        bool operator==(const Node &) const = default;
    };
    void project();
    QList<Node> m_tree, m_rows;
    QString m_filter;
    bool m_showAll = false;
};
} // namespace EchoMusic
