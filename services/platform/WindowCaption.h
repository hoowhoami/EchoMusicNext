#pragma once
#include <QPointF>
class QQuickItem;
class QWindow;

namespace EchoMusic::WindowCaption
{
void showMenu(QQuickItem *area, QPointF position);
void registerMaximize(QQuickItem *button);
bool hitsMaximize(QWindow *window, QPointF scenePosition);
} // namespace EchoMusic::WindowCaption
