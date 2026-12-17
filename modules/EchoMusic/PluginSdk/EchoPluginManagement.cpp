#include "EchoPluginManagement.h"
#include "EchoPluginContext.h"
#include "EchoPluginScriptValue_p.h"
#include <QTimer>

namespace EchoMusic
{
EchoPluginManagement *EchoPluginContext::pluginManagement()
{
    if (!m_management)
        m_management = new EchoPluginManagement(*this);
    return m_management;
}

EchoPluginManagement::EchoPluginManagement(EchoPluginContext &scope)
    : QObject(&scope), m_scope(scope)
{
}

EchoPluginOperation *EchoPluginManagement::list()
{
    return m_scope.permissions()->authorize(
        "pluginsRead", tr("读取已安装插件列表"), [this](auto *op) {
            if (auto *host = m_scope.host().management)
                op->succeed(host->installedPlugins(m_scope.installationId()));
            else
                op->fail("Unavailable", "Plugin management unavailable");
        });
}

EchoPluginOperation *EchoPluginManagement::observe(const QString &id, const QJSValue &callback)
{
    if (!callback.isCallable())
        return m_scope.rejected("InvalidArgument", "Expected a callback");
    return m_scope.permissions()->authorize(
        "pluginsRead", tr("订阅已安装插件的状态变化"), [this, id, callback](auto *op) {
            auto *host = m_scope.host().management;
            if (!host) {
                op->fail("Unavailable", "Plugin management unavailable");
                return;
            }
            auto *lease = m_scope.registration("installedPlugins", id);
            if (!lease) {
                op->fail("InvalidArgument", "Invalid observer ID");
                return;
            }
            // A replaced lease can synchronously close the presentation or revoke access.
            if (!lease->active() || op->finished() ||
                !m_scope.permissions()->granted("pluginsRead")) {
                lease->dispose();
                op->cancel();
                return;
            }
            auto *timer = new QTimer(lease);
            timer->setSingleShot(true);
            connect(lease, &EchoPluginRegistration::activeChanged, lease, [lease, timer] {
                timer->stop();
                timer->deleteLater();
                lease->setParent(nullptr);
                QQmlEngine::setObjectOwnership(lease, QQmlEngine::JavaScriptOwnership);
            });
            connect(&m_scope, &EchoPluginContext::sessionInvalidated, timer,
                    [lease] { lease->dispose(); });
            connect(m_scope.host().permissions, &PluginPermissionStore::revoked, timer,
                    [caller = m_scope.installationId(), lease](const QString &installation,
                                                               const QString &cap) {
                        if (installation == caller && cap == "pluginsRead")
                            lease->dispose();
                    });
            connect(timer, &QTimer::timeout, timer,
                    [this, lease, host, callback, last = QVariantList{}, initial = true]() mutable {
                        if (!lease->active() || !m_scope.permissions()->granted("pluginsRead"))
                            return;
                        const auto rows = host->installedPlugins(m_scope.installationId());
                        if (!initial && rows == last)
                            return;
                        initial = false;
                        last = rows;
                        m_scope.call(callback, {PluginScript::nativeValue(m_scope.engine(), rows)});
                    });
            lease->stage(
                [host, timer] {
                    host->watchInstalled(timer, [timer] { timer->start(); });
                    timer->start();
                    return true;
                },
                {});
            if (m_scope.committed())
                lease->commit();
            op->succeed(QVariant::fromValue(lease));
        });
}

EchoPluginOperation *EchoPluginManagement::setEnabled(const QString &installationId,
                                                      const QVariant &enabled)
{
    if (enabled.metaType().id() != QMetaType::Bool || installationId.isEmpty())
        return m_scope.rejected("InvalidArgument", "Expected an installation ID and boolean");
    // Never probe a target or return installation-specific errors without read access.
    if (!m_scope.permissions()->granted("pluginsRead"))
        return m_scope.rejected("PermissionDenied", "Read the installed plugins first");
    auto *host = m_scope.host().management;
    if (!host)
        return m_scope.rejected("Unavailable", "Plugin management unavailable");
    const auto identity = host->targetIdentity(installationId);
    auto *op = m_scope.permissions()->authorize(
        "pluginsControl", tr("保存其他插件的启用状态"),
        [this, host, installationId, identity, value = enabled.toBool()](auto *operation) {
            if (!m_scope.permissions()->granted("pluginsRead")) {
                operation->cancel();
                return;
            }
            QVariantMap result;
            const auto error = host->changeEnabled(m_scope.installationId(), installationId,
                                                   identity, value, result);
            if (error.isEmpty())
                operation->succeed(result);
            else
                operation->fail(error, "Plugin state change rejected: " + error);
        });
    if (!op->finished()) {
        const auto pending = connect(
            m_scope.host().permissions, &PluginPermissionStore::revoked, op,
            [op, caller = m_scope.installationId()](const QString &installation,
                                                    const QString &cap) {
                if (caller == installation && (cap == "pluginsRead" || cap == "pluginsControl"))
                    op->cancel();
            });
        connect(op, &EchoPluginOperation::completed, op, [pending] { disconnect(pending); });
    }
    return op;
}
} // namespace EchoMusic
