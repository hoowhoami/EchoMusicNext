#include "PhotoWallPointer.h"
#include <QCursor>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QWheelEvent>

namespace EchoMusic
{
PhotoWallPointer::PhotoWallPointer(QQuickItem *parent) : QQuickItem(parent)
{
    connect(this, &QQuickItem::windowChanged, this, &PhotoWallPointer::observe);
    connect(this, &QQuickItem::visibleChanged, this, &PhotoWallPointer::observe);
    connect(this, &QQuickItem::enabledChanged, this, &PhotoWallPointer::observe);
    observe();
}
void PhotoWallPointer::observe()
{
    auto *next = isVisible() && isEnabled() ? window() : nullptr;
    if (next == m_window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = next;
    if (m_window)
        m_window->installEventFilter(this);
    // A two-finger gesture need not move the system pointer. Sample once when
    // the wall becomes interactive again, even if the window stayed focused.
    if (m_window && m_window->isActive())
        updateSample(mapFromGlobal(QCursor::pos()));
    else
        updateSample();
}
void PhotoWallPointer::updateSample(QPointF location, bool held)
{
    if (m_location == location && m_held == held)
        return;
    m_location = location;
    m_held = held;
    emit sampleChanged();
}
bool PhotoWallPointer::eventFilter(QObject *object, QEvent *event)
{
    if (object != m_window)
        return false;
    switch (event->type()) {
    case QEvent::Enter:
        updateSample(mapFromScene(static_cast<QEnterEvent *>(event)->position()));
        break;
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        updateSample(mapFromScene(mouse->position()), mouse->buttons().testFlag(Qt::LeftButton));
        break;
    }
    case QEvent::Wheel: {
        const auto *wheel = static_cast<QWheelEvent *>(event);
        // A wheel need not be preceded by MouseMove. Momentum and end
        // packets can still carry the gesture origin after the cursor moved.
        if (wheel->phase() != Qt::ScrollMomentum && wheel->phase() != Qt::ScrollEnd)
            updateSample(mapFromScene(wheel->position()),
                         wheel->buttons().testFlag(Qt::LeftButton));
        break;
    }
    case QEvent::WindowActivate:
        updateSample(mapFromGlobal(QCursor::pos()));
        break;
    case QEvent::WindowDeactivate:
    case QEvent::Leave:
    case QEvent::Hide:
        updateSample();
        break;
    default:
        break;
    }
    return false;
}
} // namespace EchoMusic
