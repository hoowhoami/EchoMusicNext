#pragma once
#include <QPointF>
class QQuickItem;
class QWindow;

namespace EchoMusic::WindowCaption
{
// Native availability is independent of temporary pointer grabs or popup occlusion.
constexpr bool supportsSnapLayouts(int build, bool subclassInstalled, bool maximizeBox,
                                   bool fullscreen)
{
    return build >= 22000 && subclassInstalled && maximizeBox && !fullscreen;
}
void showMenu(QQuickItem *area, QPointF position);
void registerMaximize(QQuickItem *button);
bool hitsMaximize(QWindow *window, QPointF scenePosition);
} // namespace EchoMusic::WindowCaption
