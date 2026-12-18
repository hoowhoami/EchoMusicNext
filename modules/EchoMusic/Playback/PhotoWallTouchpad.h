#pragma once
#include "TouchpadGesture.h"
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// Only the interactive wall under the pointer acquires a native subscription.
class PhotoWallTouchpad : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged FINAL)
public:
    explicit PhotoWallTouchpad(QQuickItem *parent = nullptr);
    ~PhotoWallTouchpad() override;
    bool active() const
    {
        return m_tracker.active();
    }

signals:
    void activeChanged();
    void transformed(QPointF delta, double scale);

private:
    void componentComplete() override;
    void observe();
    void reset();
    void consume(const TouchpadFrame &frame);
    QPointer<PrecisionTouchpad> m_service;
    TouchpadGestureTracker m_tracker;
    double m_pendingScale = 1;
    bool m_scaling = false;
};
} // namespace EchoMusic
