#include "TouchpadGesture.h"
#include <cmath>
#include <utility>

namespace EchoMusic
{
void TouchpadScan::reset()
{
    m_expected = 0;
    m_scan = -1;
    m_pending = {};
}

std::optional<TouchpadFrame> TouchpadScan::append(int count, int scan, const TouchpadFrame &packet)
{
    // Only the first report carries Contact Count. A new scan replaces a truncated one.
    if (count != 0 || scan != m_scan)
        reset();
    if (count < 0 || count > 127)
        return {};
    if (count) {
        m_expected = count;
        m_scan = scan;
        m_pending.widthMm = packet.widthMm;
        m_pending.heightMm = packet.heightMm;
    }
    if (!m_expected)
        return TouchpadFrame{};
    for (const auto &contact : packet.contacts) {
        for (const auto &previous : std::as_const(m_pending.contacts)) {
            if (previous.id == contact.id) {
                reset();
                return TouchpadFrame{};
            }
        }
        m_pending.contacts.append(contact);
        if (m_pending.contacts.size() == m_expected) {
            auto result = std::move(m_pending);
            reset();
            return result;
        }
    }
    return {};
}

std::optional<TouchpadGesture> TouchpadGestureTracker::cancel()
{
    if (!active())
        return {};
    m_first = -1;
    return TouchpadGesture{TouchpadGesture::Cancel, {}, 1};
}

std::optional<TouchpadGesture> TouchpadGestureTracker::update(const TouchpadFrame &frame)
{
    const TouchpadContact *a = nullptr, *b = nullptr;
    for (const auto &contact : frame.contacts) {
        if (!contact.tip)
            continue;
        if (b || !contact.confident || contact.id < 0 || !std::isfinite(contact.x) ||
            !std::isfinite(contact.y))
            return cancel();
        if (!a)
            a = &contact;
        else
            b = &contact;
    }
    if (!b) {
        if (!active())
            return {};
        m_first = -1;
        return TouchpadGesture{TouchpadGesture::End, {}, 1};
    }
    if (a->id == b->id)
        return cancel();
    if (a->id > b->id)
        std::swap(a, b);
    if (active() && (m_first != a->id || m_second != b->id))
        return cancel();
    const QPointF center((a->x + b->x) / 2, (a->y + b->y) / 2);
    const bool physical = frame.widthMm > 0 && frame.heightMm > 0;
    const double distance = std::hypot((a->x - b->x) * (physical ? frame.widthMm : 1),
                                       (a->y - b->y) * (physical ? frame.heightMm : 1));
    TouchpadGesture gesture;
    if (active()) {
        gesture.phase = TouchpadGesture::Update;
        gesture.delta = center - m_center;
        if (distance > 0 && m_distance > 0)
            gesture.scale = distance / m_distance;
    }
    m_first = a->id;
    m_second = b->id;
    m_center = center;
    m_distance = distance;
    return gesture;
}
} // namespace EchoMusic
