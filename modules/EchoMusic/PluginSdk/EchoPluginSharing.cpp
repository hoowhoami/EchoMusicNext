#include "EchoPluginSharing.h"
#include "EchoPluginContext.h"
#include "SharingCommands.h"
#include <QJSValueIterator>
#include <QJsonDocument>
#include <QTimer>
#include <cmath>

namespace EchoMusic
{
EchoPluginShareRequest::EchoPluginShareRequest(EchoPluginContext &scope, QObject *parent)
    : QObject(parent), m_context(scope.createPresentation(this, "share"))
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
}
EchoPluginContext *EchoPluginShareRequest::context() const
{
    return m_context;
}
EchoPluginSharing::EchoPluginSharing(EchoPluginContext &scope) : QObject(&scope), m_scope(scope) {}
EchoPluginOperation *EchoPluginSharing::authorize(const QString &purpose,
                                                  std::function<void(EchoPluginOperation *)> ready)
{
    auto *op = m_scope.permissions()->authorize("sharing", purpose, std::move(ready));
    if (!op->finished() && m_scope.host().permissions) {
        const auto connection =
            connect(m_scope.host().permissions, &PluginPermissionStore::revoked, op,
                    [op, installation = m_scope.installationId()](
                        const QString &revokedInstallation, const QString &capability) {
                        if (revokedInstallation == installation && capability == "sharing")
                            op->cancel();
                    });
        connect(op, &EchoPluginOperation::completed, op, [connection] { disconnect(connection); });
    }
    return op;
}
EchoPluginRegistration *EchoPluginSharing::registerResolver(const QString &id,
                                                            const QJSValue &definition)
{
    return registerProvider(id, definition, true);
}
EchoPluginRegistration *EchoPluginSharing::registerHandler(const QString &id,
                                                           const QJSValue &definition)
{
    return registerProvider(id, definition, false);
}
EchoPluginRegistration *
EchoPluginSharing::registerProvider(const QString &id, const QJSValue &definition, bool resolver)
{
    auto *host = m_scope.host().sharing;
    if (!host || m_scope.activationContext() != &m_scope || !m_scope.active() ||
        !m_scope.permissions()->granted("sharing") || !definition.isObject() ||
        definition.isArray())
        return nullptr;
    const QString method = resolver ? "resolve" : "handle";
    QJSValueIterator fields(definition);
    while (fields.hasNext()) {
        fields.next();
        if (fields.name() != method && fields.name() != "priority" &&
            (resolver || fields.name() != "types"))
            return nullptr;
    }
    if (!definition.property(method).isCallable())
        return nullptr;
    const auto priority = definition.property("priority");
    if (!priority.isUndefined() && (!priority.isNumber() || !std::isfinite(priority.toNumber()) ||
                                    std::floor(priority.toNumber()) != priority.toNumber() ||
                                    std::abs(priority.toNumber()) > 1000000))
        return nullptr;
    SharingExtensions::Provider provider;
    provider.resolver = resolver;
    provider.priority = priority.isUndefined() ? 0 : priority.toInt();
    const auto types = definition.property("types");
    if (!types.isUndefined()) {
        if (!types.isArray() || !types.property("length").toUInt() ||
            types.property("length").toUInt() > 6)
            return nullptr;
        for (quint32 i = 0; i < types.property("length").toUInt(); ++i) {
            const auto type = types.property(i);
            if (!type.isString() ||
                !QStringList{"song", "playlist", "artist", "album", "plugin", "listen-together"}
                     .contains(type.toString()) ||
                provider.types.contains(type.toString()))
                return nullptr;
            provider.types.append(type.toString());
        }
    }
    auto *lease = m_scope.registration(resolver ? "shareResolver" : "shareHandler", id);
    if (!lease)
        return nullptr;
    const QPointer<EchoPluginContext> scope(&m_scope);
    // Disposed handles can remain readable while JS retains them, but the
    // activation must not accumulate every past subscription/registration.
    m_scope.engine().newQObject(lease);
    connect(lease, &EchoPluginRegistration::activeChanged, lease, [lease] {
        if (!lease->active())
            QTimer::singleShot(0, lease, [lease] {
                lease->setParent(nullptr);
                QQmlEngine::setObjectOwnership(lease, QQmlEngine::JavaScriptOwnership);
            });
    });
    const QPointer<EchoPluginRegistration> guard(lease);
    const auto epoch = m_scope.accountEpoch();
    provider.key = lease->key();
    provider.revision = lease->revision();
    provider.valid = [scope, guard, epoch] {
        return scope && scope->active() && scope->committed() && scope->accountEpoch() == epoch &&
               guard && guard->active() && scope->permissions()->granted("sharing");
    };
    provider.invoke = [scope, guard, definition, method](const QVariantMap &arguments,
                                                         QObject *lifetime,
                                                         SharingExtensions::Reply reply) {
        if (!scope || !guard || !guard->active() || !scope->active() ||
            !scope->permissions()->granted("sharing")) {
            reply({{}, "Canceled"});
            return;
        }
        auto *request = new EchoPluginShareRequest(*scope, lifetime);
        if (!request->context()) {
            reply({{}, "Busy"});
            return;
        }
        auto values = arguments;
        values.insert("request", QVariant::fromValue(request));
        auto *op = scope->invokeRegistered(definition.property(method), guard, values, false);
        // Callback completion may retire lifetime synchronously. Queue result
        // delivery outside the Promise bridge before destroying its I/O scope.
        connect(lifetime, &QObject::destroyed, op, &EchoPluginOperation::cancel);
        connect(guard, &EchoPluginRegistration::activeChanged, op, [guard, op] {
            if (!guard || !guard->active())
                op->cancel();
        });
        const auto root = scope->engine().newQObject(op);
        const auto settle = [op, reply, root] { reply({op->result(), op->errorCode()}); };
        connect(op, &EchoPluginOperation::completed, lifetime, settle, Qt::QueuedConnection);
        if (op->finished())
            QTimer::singleShot(0, lifetime, settle);
    };
    auto *registry = host->extensions();
    lease->stage([registry, provider] { return registry->add(provider); },
                 [registry, key = provider.key, revision = provider.revision] {
                     registry->remove(key, revision);
                 });
    connect(&m_scope, &EchoPluginContext::sessionInvalidated, lease,
            &EchoPluginRegistration::dispose);
    connect(m_scope.host().permissions, &PluginPermissionStore::revoked, lease,
            [scope, guard](const QString &installation, const QString &capability) {
                if (scope && guard && installation == scope->installationId() &&
                    capability == "sharing")
                    guard->dispose();
            });
    if (m_scope.committed() && !lease->commit())
        lease->dispose();
    return lease;
}
EchoPluginOperation *EchoPluginSharing::resolve(const QString &text)
{
    if (text.size() > 65536)
        return m_scope.rejected("LimitExceeded", "Share text exceeds 65536 characters");
    if (m_scope.host().sharing &&
        m_scope.host().sharing->extensions()->invoking(m_scope.id() + ":shareResolver:"))
        return m_scope.rejected("InvalidState",
                                "A share resolver cannot recursively invoke itself");
    return authorize(tr("解析分享文本"), [this, text](auto *op) {
        auto *host = m_scope.host().sharing;
        if (!host) {
            op->fail("Unavailable", "Host sharing is unavailable");
            return;
        }
        auto *job = host->extensions()->resolve(text, "plugin", op, [op](auto result) {
            if (op->finished())
                return;
            if (result.errorCode == "Canceled")
                op->cancel();
            else if (!result.errorCode.isEmpty())
                op->fail(result.errorCode, "Share resolution failed");
            else
                op->succeed(result.value);
        });
        if (!job) {
            op->fail("Busy", "Too many share requests");
            return;
        }
        connect(op, &EchoPluginOperation::completed, job, [guard = QPointer<QObject>(job)] {
            if (guard)
                delete guard.data();
        });
        connect(job, &QObject::destroyed, op, [op] {
            if (!op->finished())
                op->cancel();
        });
    });
}
EchoPluginOperation *EchoPluginSharing::open(const QVariantMap &value)
{
    const auto target = shareTargetFromValue(value);
    if (!target)
        return m_scope.rejected("InvalidArgument", "Invalid share target");
    return authorize(tr("打开分享内容"), [this, target](auto *op) {
        auto *host = m_scope.host().sharing;
        if (!host || !host->openTarget(*target))
            op->fail("Unavailable", "Share destination is unavailable");
        else
            op->succeed(true);
    });
}
EchoPluginOperation *EchoPluginSharing::copy(const QVariantMap &value, const QString &title)
{
    const auto target = shareTargetFromValue(value);
    if (!target || title.size() > 4096)
        return m_scope.rejected("InvalidArgument", "Invalid share target or title");
    return authorize(tr("复制分享链接"), [this, target, title](auto *op) {
        auto *host = m_scope.host().sharing;
        if (!host || !host->copyTarget(*target, title))
            op->fail("Unavailable", "Share copy failed");
        else
            op->succeed(true);
    });
}
EchoPluginOperation *EchoPluginSharing::share(const QVariantMap &value, const QVariantMap &options)
{
    const auto target = shareTargetFromValue(value);
    for (auto i = options.cbegin(); i != options.cend(); ++i)
        if (i.key() != "title" && i.key() != "metadata")
            return m_scope.rejected("InvalidArgument", "Unknown share option");
    if (!target ||
        (options.contains("title") &&
         options.value("title").metaType().id() != QMetaType::QString) ||
        options.value("title").toString().size() > 4096 ||
        (options.contains("metadata") &&
         options.value("metadata").metaType().id() != QMetaType::QVariantMap) ||
        QJsonDocument::fromVariant(options).toJson(QJsonDocument::Compact).size() > 1024 * 1024)
        return m_scope.rejected("InvalidArgument", "Invalid share target or options");
    return authorize(tr("发起分享"), [this, target, options](auto *op) {
        auto *host = m_scope.host().sharing;
        if (!host) {
            op->fail("Unavailable", "Host sharing is unavailable");
            return;
        }
        auto *job = host->requestShare(*target, options.value("title").toString(),
                                       options.value("metadata").toMap(), op, [op](auto result) {
                                           if (op->finished())
                                               return;
                                           if (result.errorCode == "Canceled")
                                               op->cancel();
                                           else if (!result.errorCode.isEmpty())
                                               op->fail(result.errorCode, "Share request failed");
                                           else
                                               op->succeed(result.value);
                                       });
        if (!job) {
            op->fail("Busy", "A share request is already pending");
            return;
        }
        connect(op, &EchoPluginOperation::completed, job, [guard = QPointer<QObject>(job)] {
            if (guard)
                delete guard.data();
        });
        connect(job, &QObject::destroyed, op, [op] {
            if (!op->finished())
                op->cancel();
        });
    });
}
} // namespace EchoMusic
