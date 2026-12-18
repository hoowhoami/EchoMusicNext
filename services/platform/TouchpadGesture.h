#pragma once
#include "PrecisionTouchpad.h"
#include <QPointF>
#include <optional>

namespace EchoMusic
{
// A report can contain only part of a scan. Keep pending data per HID device.
class TouchpadScan
{
public:
    std::optional<TouchpadFrame> append(int count, int scan, const TouchpadFrame &packet);
    void reset();

private:
    int m_expected = 0;
    int m_scan = -1;
    TouchpadFrame m_pending;
};

struct TouchpadGesture
{
    enum Phase
    {
        Begin,
        Update,
        End,
        Cancel
    };
    Phase phase = Begin;
    QPointF delta;    // Fraction of the pad, positive right/down. Never axis locked.
    double scale = 1; // Incremental distance ratio, corrected for physical aspect.
};

// A consumer owns its baseline: focus changes and new leases never inherit movement.
class TouchpadGestureTracker
{
public:
    std::optional<TouchpadGesture> update(const TouchpadFrame &frame);
    std::optional<TouchpadGesture> cancel();
    bool active() const
    {
        return m_first >= 0;
    }

private:
    int m_first = -1;
    int m_second = -1;
    QPointF m_center;
    double m_distance = 0;
};
} // namespace EchoMusic
