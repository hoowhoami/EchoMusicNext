#pragma once
#include <QColor>
#include <QHash>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// One overlay for a set of non-overlapping, axis-aligned placeholders
// mounted together. The rectangles keep their own layout and background.
class EchoSkeletonSweep : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(qreal phase MEMBER m_phase NOTIFY appearanceChanged)
    Q_PROPERTY(QColor shimmerColor MEMBER m_color NOTIFY appearanceChanged)
public:
    explicit EchoSkeletonSweep(QQuickItem *parent = nullptr);
    Q_INVOKABLE void track(QQuickItem *shape, qreal radius);

signals:
    void appearanceChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    QHash<QQuickItem *, qreal> m_shapes;
    QColor m_color;
    qreal m_phase = 0;
};
} // namespace EchoMusic
