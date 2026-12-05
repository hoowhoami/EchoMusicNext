#include "EchoHintPopup.h"

#include <QtQuickTemplates2/private/qquickpopup_p_p.h>

namespace EchoMusic
{
EchoHintPopup::EchoHintPopup(QObject *parent) : QQuickPopup(parent)
{
    // Qt::Popup registers an interactive popup and grabs the host's input.
    // Hints must keep delivering hover and press/release to the real trigger.
    // Set the recipe before QQuickPopup creates its platform window, rather
    // than changing flags on a visible window or patching Cocoa decoration.
    QQuickPopupPrivate::get(this)->setPopupWindowFlags(
        Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
        Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
}
} // namespace EchoMusic
