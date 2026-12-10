#include "EchoPopupContentRegion.h"
#include <QQuickWindow>
#include <QRunnable>
#include <QtQuick/private/qquickitem_p.h>

namespace EchoMusic
{
namespace
{
void restoreClip(QQuickItem *item)
{
    if (item) {
        if (auto *node = QQuickItemPrivate::get(item)->clipNode()) {
            node->setRect(item->clipRect());
            node->setRadius(0);
            node->update();
            node->geometry()->setDrawingMode(QSGGeometry::DrawTriangleStrip);
            node->markDirty(QSGNode::DirtyGeometry);
        }
    }
}
class RestoreClip final : public QRunnable
{
public:
    RestoreClip(QQuickItem *item, EchoPopupContentRegion *owner, QQuickWindow *window)
        : m_item(item), m_owner(owner), m_window(window)
    {
    }
    void run() override
    {
        if (m_item && m_window && m_item->window() == m_window &&
            (!m_owner || m_owner->target() != m_item || !m_owner->enabled()))
            restoreClip(m_item);
    }

private:
    QPointer<QQuickItem> m_item;
    QPointer<EchoPopupContentRegion> m_owner;
    QPointer<QQuickWindow> m_window;
};
} // namespace
EchoPopupContentRegion::EchoPopupContentRegion(QObject *parent) : QObject(parent) {}
EchoPopupContentRegion::~EchoPopupContentRegion()
{
    detach();
}
void EchoPopupContentRegion::detach()
{
    disconnect(m_syncConnection);
    disconnect(m_windowConnection);
    // Nodes belong to the render thread. Also restore a borrowed pre-existing
    // rectangular clip when a recipe changes its content without destroying it.
    if (m_window && m_target && m_window->isVisible()) {
        m_window->scheduleRenderJob(new RestoreClip(m_target, this, m_window),
                                    QQuickWindow::AfterSynchronizingStage);
        m_window->update();
    }
    m_window = nullptr;
}
void EchoPopupContentRegion::setTarget(QQuickItem *target)
{
    if (m_target == target)
        return;
    detach();
    m_target = target;
    if (target)
        m_windowConnection =
            connect(target, &QQuickItem::windowChanged, this, &EchoPopupContentRegion::bindWindow);
    bindWindow();
    emit changed();
}
void EchoPopupContentRegion::bindWindow()
{
    disconnect(m_syncConnection);
    m_window = m_target ? m_target->window() : nullptr;
    if (m_window) {
        // Qt has installed/updated the item's clip and effect-root nodes here,
        // with the GUI thread blocked. No frame clock or node reparenting.
        m_syncConnection = connect(m_window, &QQuickWindow::afterSynchronizing, this,
                                   &EchoPopupContentRegion::synchronize, Qt::DirectConnection);
        m_window->update();
    }
}
void EchoPopupContentRegion::setFrame(const QRectF &frame)
{
    if (m_frame == frame)
        return;
    m_frame = frame;
    update();
    emit changed();
}
void EchoPopupContentRegion::setInterior(const QRectF &interior)
{
    if (m_interior == interior)
        return;
    m_interior = interior;
    update();
    emit changed();
}
void EchoPopupContentRegion::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    update();
    emit changed();
}
void EchoPopupContentRegion::update()
{
    if (m_window)
        m_window->update();
}
void EchoPopupContentRegion::synchronize()
{
    if (!m_target)
        return;
    auto *node = QQuickItemPrivate::get(m_target)->clipNode();
    if (!node)
        return;
    if (!m_enabled) {
        if (!node->isRectangular())
            restoreClip(m_target);
        return;
    }
    const QRectF frame = m_frame.intersected(m_target->clipRect());
    const QRectF interior = m_interior.intersected(frame);
    auto *g = node->geometry();
    // Synchronization itself must not turn an unchanged popup into geometry
    // work every frame. Qt can rebuild its rectangular clip after a resize.
    if (m_appliedFrame == frame && m_appliedInterior == interior && g->vertexCount() == 18 &&
        g->drawingMode() == QSGGeometry::DrawTriangles && !node->isRectangular())
        return;
    m_appliedFrame = frame;
    m_appliedInterior = interior;
    g->allocate(18);
    g->setDrawingMode(QSGGeometry::DrawTriangles);
    auto *v = g->vertexDataAsPoint2D();
    int i = 0;
    const QRectF regions[] = {
        {interior.left(), frame.top(), interior.width(), interior.top() - frame.top()},
        {frame.left(), interior.top(), frame.width(), interior.height()},
        {interior.left(), interior.bottom(), interior.width(), frame.bottom() - interior.bottom()}};
    for (const auto &r : regions) {
        v[i++].set(r.left(), r.top());
        v[i++].set(r.right(), r.top());
        v[i++].set(r.left(), r.bottom());
        v[i++].set(r.left(), r.bottom());
        v[i++].set(r.right(), r.top());
        v[i++].set(r.right(), r.bottom());
    }
    node->setIsRectangular(false);
    node->markDirty(QSGNode::DirtyGeometry);
}
} // namespace EchoMusic
