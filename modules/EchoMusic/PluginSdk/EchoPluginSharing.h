#pragma once
#include "EchoPluginOperation.h"
#include "EchoPluginRegistration.h"
#include <QJSValue>
#include <QPointer>

namespace EchoMusic
{
class EchoPluginContext;
/// A single provider invocation. Use context for cancellable I/O; use the main
/// plugin context for UI that must outlive successful completion.
class EchoPluginShareRequest final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided to share callbacks")
    Q_PROPERTY(EchoMusic::EchoPluginContext *context READ context CONSTANT)
public:
    explicit EchoPluginShareRequest(EchoPluginContext &, QObject *parent);
    EchoPluginContext *context() const;

private:
    QPointer<EchoPluginContext> m_context;
};
/// General share translation and dispatch; no provider-specific parsing lives
/// here. All callbacks are revocable, account-bound main-context registrations.
class EchoPluginSharing final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by plugin context")
public:
    explicit EchoPluginSharing(EchoPluginContext &);
    Q_INVOKABLE EchoMusic::EchoPluginRegistration *registerResolver(const QString &id,
                                                                    const QJSValue &definition);
    Q_INVOKABLE EchoMusic::EchoPluginRegistration *registerHandler(const QString &id,
                                                                   const QJSValue &definition);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *resolve(const QString &text);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *open(const QVariantMap &target);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *share(const QVariantMap &target,
                                                      const QVariantMap &options = {});
    Q_INVOKABLE EchoMusic::EchoPluginOperation *copy(const QVariantMap &target,
                                                     const QString &title = {});

private:
    EchoPluginOperation *authorize(const QString &, std::function<void(EchoPluginOperation *)>);
    EchoPluginRegistration *registerProvider(const QString &, const QJSValue &, bool resolver);
    EchoPluginContext &m_scope;
};
} // namespace EchoMusic
