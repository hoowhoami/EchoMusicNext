#pragma once
#include "EchoPluginOperation.h"
#include <QJSValue>
#include <functional>

namespace EchoMusic
{
class EchoPluginContext;

/// GUI-thread port implemented by the runtime. Only the SDK facade is scriptable.
/// The target identity is private and pins a request across the permission prompt.
class PluginManagementHost
{
public:
    virtual ~PluginManagementHost() = default;
    virtual QVariantList installedPlugins(const QString &caller) const = 0;
    virtual void watchInstalled(QObject *owner, const std::function<void()> &notify) = 0;
    virtual QString targetIdentity(const QString &installation) const = 0;
    virtual QString changeEnabled(const QString &caller, const QString &installation,
                                  const QString &identity, bool enabled, QVariantMap &result) = 0;
};

/// Authorized access to installation metadata, separate from dependency services.
class EchoPluginManagement final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginContext")
public:
    explicit EchoPluginManagement(EchoPluginContext &scope);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *list();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *observe(const QString &id,
                                                        const QJSValue &callback);
    /// Success confirms the saved preference. Activation is observed separately.
    Q_INVOKABLE EchoMusic::EchoPluginOperation *setEnabled(const QString &installationId,
                                                           const QVariant &enabled);

private:
    EchoPluginContext &m_scope;
};
} // namespace EchoMusic
