#pragma once
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// One passive sample for the whole wall. Children can take mouse grabs and
// wheel gestures without becoming responsible for restoring hover afterwards.
class PhotoWallPointer : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QPointF location READ location NOTIFY sampleChanged FINAL)
    Q_PROPERTY(bool held READ held NOTIFY sampleChanged FINAL)
public:
    explicit PhotoWallPointer(QQuickItem *parent = nullptr);
    QPointF location() const
    {
        return m_location;
    }
    bool held() const
    {
        return m_held;
    }
signals:
    void sampleChanged();

private:
    void observe();
    void updateSample(QPointF location = {-1, -1}, bool held = false);
    bool eventFilter(QObject *object, QEvent *event) override;
    QPointer<QQuickWindow> m_window;
    QPointF m_location{-1, -1};
    bool m_held = false;
};
} // namespace EchoMusic
