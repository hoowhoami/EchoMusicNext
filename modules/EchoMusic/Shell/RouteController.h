#pragma once
#include "EchoPageState.h"
#include <QAbstractListModel>
#include <QPointer>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
class SidebarLayoutModel;
/// One mounted page's identity and lifecycle. QML owns only visual state; services
/// must stop page-scoped work when active becomes false and on destruction.
class RouteContext final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by RouteController")
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(QString key READ key CONSTANT)
    Q_PROPERTY(QString instanceId READ instanceId CONSTANT)
    Q_PROPERTY(QString resourceId READ resourceId CONSTANT)
    Q_PROPERTY(QUrl component READ component CONSTANT)
    Q_PROPERTY(QUrl loadingComponent READ loadingComponent CONSTANT)
    Q_PROPERTY(QVariantMap loadingProperties READ loadingProperties CONSTANT)
    Q_PROPERTY(QVariantMap query READ query NOTIFY queryChanged)
    Q_PROPERTY(QVariantMap initialProperties READ initialProperties CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool presented READ presented NOTIFY presentationChanged)
    Q_PROPERTY(bool pluginOwned READ pluginOwned CONSTANT)
    Q_PROPERTY(EchoMusic::EchoPageStateStore *viewState READ viewState CONSTANT)
public:
    EchoPageStateStore *viewState() const
    {
        return m_viewState;
    }
    QString name() const
    {
        return m_name;
    }
    QString key() const
    {
        return m_key;
    }
    QString instanceId() const
    {
        return m_instance;
    }
    QString resourceId() const
    {
        return m_resource;
    }
    QUrl component() const
    {
        return m_component;
    }
    QUrl loadingComponent() const
    {
        return m_loadingComponent;
    }
    QVariantMap loadingProperties() const
    {
        return m_loadingProperties;
    }
    QVariantMap initialProperties() const
    {
        return m_initialProperties;
    }
    QVariantMap query() const
    {
        return m_query;
    }
    bool pluginOwned() const
    {
        return m_pluginOwned;
    }
    bool active() const
    {
        return m_active;
    }
    bool presented() const
    {
        return m_active && m_presentationActive;
    }
signals:
    void activeChanged();
    void presentationChanged();
    void queryChanged();

private:
    friend class RouteController;
    explicit RouteContext(QObject *parent)
        : QObject(parent), m_viewState(new EchoPageStateStore(this))
    {
        m_viewState->setWritable(false);
    }
    void setActive(bool active)
    {
        if (m_active == active)
            return;
        m_active = active;
        // Deactivation can synchronously clear models/change view geometry.
        // Freeze snapshots before notifying any visual or business subscriber.
        m_viewState->setWritable(presented());
        // Withdraw presentation windows/models while their items still exist.
        // RouteHost retires the complete visual tree on activeChanged; doing
        // that first can strand native delegates inside a dying QML context.
        emit presentationChanged();
        emit activeChanged();
    }
    void setPresentationActive(bool active)
    {
        if (m_presentationActive == active)
            return;
        m_presentationActive = active;
        m_viewState->setWritable(presented());
        emit presentationChanged();
    }
    EchoPageStateStore *const m_viewState;
    QString m_name, m_key, m_instance, m_canonical, m_resource;
    QUrl m_component, m_loadingComponent;
    QVariantMap m_query, m_initialProperties, m_loadingProperties;
    bool m_active = false, m_pluginOwned = false, m_presentationActive = true;
    quint64 m_used = 0;
};

/// GUI-thread router and bounded LRU data/state cache. Route-owned business
/// contexts survive navigation; RouteHost independently unloads visual items.
class RouteController : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the application")
    Q_PROPERTY(EchoMusic::RouteContext *current READ current NOTIFY routeChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY routeChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY routeChanged)
    Q_PROPERTY(int mountedCount READ mountedCount NOTIFY cacheChanged)
    Q_PROPERTY(bool keepAliveEnabled READ keepAliveEnabled NOTIFY cacheChanged)
    Q_PROPERTY(int keepAliveMax READ keepAliveMax NOTIFY cacheChanged)
public:
    struct Definition
    {
        QString name, path;
        QUrl component;
        QStringList tabQueryKeys;
        bool cache = true, accountScoped = true, skipHistory = false;
        // Trusted page-specific QObject dependencies; no global context properties.
        QVariantMap initialProperties;
        bool pluginOwned = false;
        // Domain-owned lightweight presentation, available before the real
        // asynchronous page exists. It must not fetch or own business data.
        QUrl loadingComponent = {};
        QVariantMap loadingProperties = {};
    };
    explicit RouteController(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    RouteContext *current() const
    {
        return m_current;
    }
    bool canGoBack() const
    {
        return m_cursor > 0;
    }
    bool canGoForward() const
    {
        return m_cursor + 1 < m_history.size();
    }
    int mountedCount() const
    {
        return int(m_pages.size());
    }
    bool keepAliveEnabled() const
    {
        return m_enabled;
    }
    int keepAliveMax() const
    {
        return m_max;
    }
    /// Trusted application/plugin registration only. QML cannot supply URLs.
    bool registerPage(Definition definition);
    /// Only external plugin definitions can be unregistered. Evicts mounted
    /// items and history before their injected plugin context is destroyed.
    quint64 registerPluginPage(Definition definition);
    bool unregisterPage(const QString &name, quint64 revision);
    Q_INVOKABLE bool available(const QString &name) const;
    Q_INVOKABLE bool navigate(const QString &name, const QVariantMap &query = {},
                              const QString &resourceId = {});
    Q_INVOKABLE bool replace(const QString &name, const QVariantMap &query = {},
                             const QString &resourceId = {});
    Q_INVOKABLE void replaceQuery(const QVariantMap &query);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    Q_INVOKABLE void refresh();
    void setCachePolicy(bool enabled, int maximum);
    /// Read the first shortcut from its existing owner at navigation time.
    void setHomeLayout(SidebarLayoutModel *layout);
    QString homeRoute() const;
    QString homeResourceId() const;
    bool changing() const
    {
        return m_changing;
    }
    bool navigateHome(bool replaceCurrent = false);
    /// Explicit login, account switching and logout reset to the current first card.
    void invalidateAccount();
    /// Startup restoration keeps its landing location, but recreates every page
    /// and resets history/epoch exactly like normal account invalidation.
    void invalidateAccountPreservingRoute();
    void shutdown();
    /// Freeze visual snapshots before tearing down a window; keep route
    /// identity and domain models alive without replaying page activation.
    void setPresentationActive(bool active);
signals:
    void registryChanged();
    void routeChanged();
    void cacheChanged();
    void settingsRequested(const QString &section = {});
    void dismissOverlays();
    void navigationRejected(const QString &name);
    void pageActivated(EchoMusic::RouteContext *page);
    /// Explicit titlebar refresh, after the replacement route is activated.
    void pageRefreshed(EchoMusic::RouteContext *page);

private:
    struct Location
    {
        QString name, resource;
        QVariantMap query;
    };
    bool goTo(const QString &name, const QVariantMap &query, const QString &resourceId,
              bool replace);
    void resetAccount(bool preserveRoute);
    bool validateAndNormalize(Location &location) const;
    QString canonical(const Location &location) const;
    void present(const Location &location);
    void removePage(int index);
    void prune();
    bool cacheable(const RouteContext *page) const;
    QPointer<SidebarLayoutModel> m_homeLayout;
    QHash<QString, Definition> m_definitions;
    QList<Location> m_history;
    QList<RouteContext *> m_pages;
    QHash<QString, quint64> m_revisions, m_pluginPageRevisions;
    quint64 m_registrationRevision = 0, m_queryRevision = 0;
    RouteContext *m_current = nullptr;
    int m_cursor = -1, m_max = 20;
    bool m_enabled = true, m_changing = false, m_closed = false, m_presentationActive = true;
    quint64 m_clock = 0, m_instance = 0, m_accountEpoch = 0;
};
} // namespace EchoMusic
