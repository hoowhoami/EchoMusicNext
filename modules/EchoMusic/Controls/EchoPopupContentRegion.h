#pragma once
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// Restricts direct popup painting to the three rectangles between corner tiles.
// The corner sources read Qt's effect root below this clip and retain their AA.
class EchoPopupContentRegion : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickItem *target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(QRectF frame READ frame WRITE setFrame NOTIFY changed)
    Q_PROPERTY(QRectF interior READ interior WRITE setInterior NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
public:
    explicit EchoPopupContentRegion(QObject *parent = nullptr);
    ~EchoPopupContentRegion() override;
    QQuickItem *target() const
    {
        return m_target;
    }
    QRectF frame() const
    {
        return m_frame;
    }
    QRectF interior() const
    {
        return m_interior;
    }
    bool enabled() const
    {
        return m_enabled;
    }
    void setTarget(QQuickItem *target);
    void setFrame(const QRectF &frame);
    void setInterior(const QRectF &interior);
    void setEnabled(bool enabled);
signals:
    void changed();

private:
    void bindWindow();
    void synchronize();
    void update();
    void detach();
    QPointer<QQuickItem> m_target;
    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_syncConnection, m_windowConnection;
    QRectF m_frame, m_interior;
    QRectF m_appliedFrame, m_appliedInterior;
    bool m_enabled = false;
};
} // namespace EchoMusic
