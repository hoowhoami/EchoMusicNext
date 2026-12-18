#pragma once
#include "EchoPluginRegistration.h"
#include <QJSValue>
#include <QVariantMap>
namespace EchoMusic
{
class EchoPluginContext;
class EchoPluginTouchpad final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginContext")
public:
    explicit EchoPluginTouchpad(EchoPluginContext &scope);
    Q_INVOKABLE QVariantMap getStatus() const;
    Q_INVOKABLE EchoMusic::EchoPluginRegistration *subscribe(const QJSValue &callback,
                                                             const QJSValue &options = {});

    Q_INVOKABLE EchoMusic::EchoPluginRegistration *subscribeGesture(const QJSValue &callback,
                                                                    const QJSValue &options = {});

private:
    EchoPluginRegistration *listen(const QJSValue &callback, const QJSValue &options,
                                   bool gestures);
    EchoPluginContext &m_scope;
    int m_sequence = 0;
};
} // namespace EchoMusic
