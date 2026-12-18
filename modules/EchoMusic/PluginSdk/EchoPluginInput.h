#pragma once
#include "EchoPluginTouchpad.h"
namespace EchoMusic
{
class EchoPluginContext;
class EchoPluginInput final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginContext")
    Q_PROPERTY(EchoMusic::EchoPluginTouchpad *touchpad READ touchpad CONSTANT)
public:
    explicit EchoPluginInput(EchoPluginContext &scope);
    EchoPluginTouchpad *touchpad() const
    {
        return m_touchpad;
    }

private:
    EchoPluginTouchpad *m_touchpad = nullptr;
};
} // namespace EchoMusic
