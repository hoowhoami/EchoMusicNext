#include "EchoPluginInput.h"
#include "EchoPluginContext.h"
namespace EchoMusic
{
EchoPluginInput::EchoPluginInput(EchoPluginContext &scope) : QObject(&scope)
{
    m_touchpad = new EchoPluginTouchpad(scope);
    m_touchpad->setParent(this);
}
} // namespace EchoMusic
