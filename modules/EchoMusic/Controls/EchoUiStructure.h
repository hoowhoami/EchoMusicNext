#pragma once
#include <QObject>
#include <QHash>
#include <QSet>
#include <QPointer>
#include <QTimer>
#include "EchoUiIndexSet.h"

class QQuickItem;
class QQuickWindow;
namespace EchoMusic
{
class EchoUiPartRegistry;
class EchoUiPartRegistration;
// Native discovery always follows structural changes. Only materialize full
// registrations for the union of candidates needed by live SDK consumers.
struct EchoUiDiscovery
{
    bool full = false;
    QSet<QString> keys, branches, identities;
    bool required() const
    {
        return full || !keys.isEmpty() || !branches.isEmpty() || !identities.isEmpty();
    }
    void merge(const EchoUiDiscovery &other)
    {
        full |= other.full;
        keys.unite(other.keys);
        branches.unite(other.branches);
        identities.unite(other.identities);
    }
    bool operator==(const EchoUiDiscovery &) const = default;
};
// Demand-owned view of the live Qt Quick tree. It observes structural changes,
// never polls frames and never creates or replaces a visual host item.
class EchoUiStructure final : public QObject
{
    Q_OBJECT
public:
    explicit EchoUiStructure(EchoUiPartRegistry &);
    void acquire(QObject *consumer, bool inspector, bool immediate,
                 const EchoUiDiscovery &discovery);
    void release(QObject *consumer);
    void requestSync();
    void schedule(QQuickItem *root = nullptr);
    void synchronize();
    void supersede(QQuickItem *);
    int watchCount() const
    {
        return m_watches.size();
    }
    int declarationWatchCount() const
    {
        return m_declarationAncestors.size();
    }
    bool hasConsumers() const
    {
        return !m_consumers.isEmpty();
    }
    bool needsDiscovery() const;
    bool owns(EchoUiPartRegistration *) const;
    quint64 discoveryPassCount() const
    {
        return m_discoveryPasses;
    }

protected:
    bool eventFilter(QObject *, QEvent *) override;

private:
    void watchDelegate(QQuickItem *);
    void watchView(QQuickItem *);
    void bindModel(QQuickItem *);
    void renewView(QQuickItem *, int first = -1, int last = -1, bool unknownOnly = false,
                   bool deactivate = false);
    void releaseDelegates();
    void releaseDelegate(QQuickItem *);
    void releaseView(QQuickItem *);
    void synchronizeDeclarations();
    void clearDiscovery();
    void clearDeclarationAncestors();
    struct Delegate
    {
        QPointer<QObject> attached, relay;
        QPointer<QQuickItem> view;
        QList<QMetaObject::Connection> connections;
        bool managedResource = false;
        bool pooled = false;
    };
    QHash<QQuickItem *, Delegate> m_delegates;
    struct View
    {
        QList<QMetaObject::Connection> connections, modelConnections;
    };
    QHash<QQuickItem *, View> m_views;
private slots:
    void viewModelChanged();

private:
    struct Consumer
    {
        bool inspector = false;
        EchoUiDiscovery discovery;
        QMetaObject::Connection destroyed;
    };
    void clear();
    void updateDemand();
    bool branchRoot(QQuickItem *) const;
    EchoUiDiscovery m_demand;
    bool m_demandDirty = false;
    int m_nativeConsumers = 0;
    void indexParent(QQuickItem *);
    void forgetIndex(QQuickItem *);
    EchoUiPartRegistry &m_registry;
    QTimer m_update;
    QHash<QObject *, Consumer> m_consumers;
    QHash<QQuickItem *, QPointer<EchoUiPartRegistration>> m_nodes;
    QHash<QQuickItem *, QList<QMetaObject::Connection>> m_watches;
    QHash<QQuickItem *, QPointer<QQuickItem>> m_dirty;
    QHash<QQuickItem *, QQuickItem *> m_parents;
    QHash<QQuickItem *, EchoUiIndexSet<QQuickItem *>> m_children;
    QSet<QQuickWindow *> m_windows;
    quint64 m_sequence = 0;
    quint64 m_discoveryPasses = 0;
    bool m_full = true;
    bool m_declarationsDirty = true;
    bool m_building = false, m_filterInstalled = false;
    QHash<QQuickItem *, QList<QMetaObject::Connection>> m_declarationAncestors;
};
} // namespace EchoMusic
