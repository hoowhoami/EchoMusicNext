#include "PhotoWallTouchpad.h"
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQuickWindow>
#include <cmath>

namespace EchoMusic
{
PhotoWallTouchpad::PhotoWallTouchpad(QQuickItem *parent) : QQuickItem(parent)
{
    connect(this, &QQuickItem::enabledChanged, this, &PhotoWallTouchpad::observe);
    connect(this, &QQuickItem::visibleChanged, this, &PhotoWallTouchpad::observe);
    connect(this, &QQuickItem::windowChanged, this, &PhotoWallTouchpad::observe);
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &PhotoWallTouchpad::observe);
}
PhotoWallTouchpad::~PhotoWallTouchpad()
{
    if (m_service)
        m_service->stop();
}
void PhotoWallTouchpad::componentComplete()
{
    QQuickItem::componentComplete();
    observe();
}
void PhotoWallTouchpad::observe()
{
    auto *engine = qmlEngine(this);
    const bool eligible = isComponentComplete() && isVisible() && isEnabled() && window() &&
                          window() == QGuiApplication::focusWindow() && engine;
    auto *next =
        eligible ? engine->findChild<PrecisionTouchpad *>(Qt::FindDirectChildrenOnly) : nullptr;
    if (next == m_service)
        return;
    if (m_service) {
        disconnect(m_service, nullptr, this, nullptr);
        m_service->stop();
        m_service = nullptr;
        reset();
    }
    if (next && next->start()) {
        m_service = next;
        connect(next, &PrecisionTouchpad::frame, this, &PhotoWallTouchpad::consume);
        connect(next, &PrecisionTouchpad::interrupted, this, &PhotoWallTouchpad::reset);
    }
}
void PhotoWallTouchpad::reset()
{
    if (m_tracker.cancel())
        emit activeChanged();
}
void PhotoWallTouchpad::consume(const TouchpadFrame &frame)
{
    const auto gesture = m_tracker.update(frame);
    if (!gesture)
        return;
    if (gesture->phase != TouchpadGesture::Update) {
        m_pendingScale = 1;
        m_scaling = false;
        emit activeChanged();
        return;
    }
    // Ignore incidental finger-spacing jitter during a pan, never filter either
    // translation axis. Once a pinch starts, apply every incremental scale.
    m_pendingScale *= gesture->scale;
    if (!m_scaling && std::abs(m_pendingScale - 1) > .035)
        m_scaling = true;
    const double scale = m_scaling ? m_pendingScale : 1;
    if (m_scaling)
        m_pendingScale = 1;
    const double width = frame.widthMm > 0 ? frame.widthMm : 100;
    const double height = frame.heightMm > 0 ? frame.heightMm : 65;
    emit transformed({gesture->delta.x() * width * 10, gesture->delta.y() * height * 10}, scale);
}
} // namespace EchoMusic
