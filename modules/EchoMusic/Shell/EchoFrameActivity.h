#pragma once
#include <QElapsedTimer>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// Observe frames already presented by the window. Never request one or
// keep Qt's animation driver running while the scene is idle.
class EchoFrameActivity : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow *sourceWindow READ sourceWindow WRITE setSourceWindow NOTIFY
                   sourceWindowChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    explicit EchoFrameActivity(QObject *parent = nullptr) : QObject(parent)
    {
        m_clock.start();
        m_idle.setSingleShot(true);
        // Extend the deadline with a timestamp, without re-registering
        // a native timer on every frame.
        connect(&m_idle, &QTimer::timeout, this, [this] {
            const auto remaining = m_deadline - m_clock.elapsed();
            if (remaining > 0)
                m_idle.start(int(remaining));
            else
                reset();
        });
    }

    QQuickWindow *sourceWindow() const
    {
        return m_window;
    }
    bool active() const
    {
        return m_active;
    }

    void setSourceWindow(QQuickWindow *window)
    {
        if (m_window == window)
            return;
        disconnect(m_frames);
        reset();
        m_window = window;
        if (window) {
            // frameSwapped may originate on the render thread. Keep all
            // state and property notifications on the owning GUI thread.
            m_frames = connect(window, &QQuickWindow::frameSwapped, this,
                               &EchoFrameActivity::observe, Qt::QueuedConnection);
        }
        emit sourceWindowChanged();
    }

    Q_INVOKABLE void reset()
    {
        m_last = -1;
        if (active()) {
            m_idle.stop();
            m_active = false;
            emit activeChanged();
        }
    }

signals:
    void sourceWindowChanged();
    void activeChanged();

private:
    void observe()
    {
        if (!m_window || sender() != m_window)
            return;
        const auto now = m_clock.elapsed();
        // Slow changes (e.g. a progress indicator) and short bursts are
        // cheaper to draw directly. Absorb short gaps once the layer exists.
        const bool dense = m_last >= 0 && now - m_last <= 70;
        m_last = now;
        if (!dense) {
            m_start = now;
            return;
        }
        if (!active() && now - m_start < 180)
            return;
        constexpr int holdMs = 500;
        m_deadline = now + holdMs;
        if (!active()) {
            m_idle.start(holdMs);
            m_active = true;
            emit activeChanged();
        }
    }

    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_frames;
    QElapsedTimer m_clock;
    QTimer m_idle;
    bool m_active = false;
    qint64 m_deadline = 0;
    qint64 m_start = 0;
    qint64 m_last = -1;
};
} // namespace EchoMusic
