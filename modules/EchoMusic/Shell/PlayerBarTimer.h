#pragma once
#include <QChronoTimer>
#include <QElapsedTimer>
#include <QtQml/qqmlregistration.h>
#include <algorithm>
#include <cmath>

namespace EchoMusic
{
// FrameAnimation keeps the entire shell presenting at the display refresh rate,
// even when its callback skips alternate frames. Only wake for a new sample.
class PlayerBarTimer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double delayMs READ delayMs WRITE setDelayMs NOTIFY delayChanged)

public:
    explicit PlayerBarTimer(QObject *parent = nullptr) : QObject(parent)
    {
        m_clock.start();
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QChronoTimer::timeout, this, &PlayerBarTimer::tick);
    }
    Q_INVOKABLE double nowMs() const
    {
        return m_clock.nsecsElapsed() / 1e6;
    }
    // Negative stops the timer. The minimum interval is one 60 Hz frame.
    double delayMs() const
    {
        return m_delay;
    }
    void setDelayMs(double delay)
    {
        if (m_delay == delay)
            return;
        m_delay = delay;
        if (delay < 0 || !std::isfinite(delay)) {
            m_timer.stop();
        } else {
            constexpr auto frame = std::chrono::nanoseconds(16666667);
            const auto wait = std::chrono::nanoseconds(qRound64(std::min(delay, 10000.) * 1e6));
            m_timer.setInterval(std::max(frame, wait));
            if (!m_timer.isActive())
                m_timer.start();
        }
        emit delayChanged();
    }

signals:
    void delayChanged();
    void tick();

private:
    double m_delay = -1;
    QElapsedTimer m_clock;
    QChronoTimer m_timer;
};
} // namespace EchoMusic
