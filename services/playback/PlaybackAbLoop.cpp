#include "PlaybackAbLoop.h"
#include "PlaybackService.h"
#include <cmath>

namespace EchoMusic
{
PlaybackAbLoop::PlaybackAbLoop(PlaybackService &player)
    : QObject(&player), m_player(player), m_deadline(this)
{
    m_deadline.setSingleShot(true);
    m_deadline.setTimerType(Qt::PreciseTimer);
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        if (!m_enabled || !m_available || !m_player.playing() || !m_player.m_autoplay ||
            !m_player.clock().value("isAdvancing").toBool())
            return;
        if (m_player.clockPosition() >= m_end)
            m_player.seek(m_start);
        else
            schedule();
    });
}

QVariantMap PlaybackAbLoop::snapshot() const
{
    return {
        {"available", m_available}, {"enabled", m_enabled}, {"startMs", m_start}, {"endMs", m_end}};
}

void PlaybackAbLoop::refresh()
{
    const bool supported = !m_player.m_closing && m_player.hasTrack() && !m_player.live() &&
                           m_player.seekable() && !m_player.cast()->remoteMedia();
    const auto duration = m_player.durationMs();
    // Resuming a loaded decoder briefly sets startPending. The range and
    // seek support remain valid while waiting for that acknowledgement.
    const bool ready =
        supported && duration > 0 && !m_player.m_loading && m_player.m_error.isEmpty();
    const bool updated = std::exchange(m_available, ready) != ready;
    if ((!supported || (ready && (m_start >= duration || m_end > duration))) &&
        (m_start >= 0 || m_end >= 0)) {
        reset();
        return;
    }
    if (updated) {
        schedule();
        emit changed();
    }
}

void PlaybackAbLoop::reset()
{
    apply(-1, -1, false);
}

void PlaybackAbLoop::mark(bool end)
{
    if (!m_available)
        return;
    // A just-released slider already owns the snapped destination even if the
    // decoder has not confirmed the seek yet. Never snap a fine adjustment.
    const auto current = m_player.m_clockSeeking && m_player.m_seekCheckpoint >= 0
                             ? m_player.m_seekCheckpoint
                             : qRound64(m_player.clockPosition());
    const auto pos = qBound<qint64>(0, current, m_player.durationMs() - (end ? 0 : 1));
    const auto a = end ? m_start : pos;
    const auto b = end ? pos : m_end;
    configure(a, b, m_enabled && a >= 0 && b > a);
}

bool PlaybackAbLoop::configure(qint64 start, qint64 end, bool enabled)
{
    if (!m_available || start < -1 || end < -1 || start >= m_player.durationMs() ||
        end > m_player.durationMs() || (enabled && (start < 0 || end <= start)))
        return false;
    apply(start, end, enabled);
    return true;
}

void PlaybackAbLoop::apply(qint64 start, qint64 end, bool enabled)
{
    if (m_start == start && m_end == end && m_enabled == enabled)
        return;
    m_start = start;
    m_end = end;
    const bool toggled = std::exchange(m_enabled, enabled) != enabled;
    if (toggled)
        m_player.syncFileLoop();
    // Start with a clean pass. The normal seek retires the prepared successor
    // and flushes any crossfade samples already buffered for the old timeline.
    const auto position = m_player.clockPosition();
    if (enabled && (toggled || position < start || position >= end))
        m_player.seek(start);
    schedule();
    emit changed();
}

void PlaybackAbLoop::schedule()
{
    // Arm only within the shared clock's projection horizon. Regular native
    // samples re-anchor the deadline on rate changes, stalls and seeks.
    m_deadline.stop();
    if (!m_enabled || !m_available || !m_player.playing() || !m_player.m_autoplay)
        return;
    const auto anchor = m_player.clock();
    const auto rate = anchor.value("playbackRate").toDouble();
    if (!anchor.value("isAdvancing").toBool() || !(rate > 0))
        return;
    // PlaybackClock caps extrapolation one second after the last sample.
    // An unreachable B must wait for clockChanged, even if only 1 ms away.
    if (m_end > anchor.value("positionMs").toDouble() + 1000. * rate)
        return;
    const auto delay = (m_end - m_player.clockPosition()) / rate;
    m_deadline.start(int(std::ceil(qMax(0., delay))));
}

bool PlaybackAbLoop::restartAtEnd()
{
    if (!m_enabled || !m_available || !m_player.m_autoplay || m_player.m_pauseFadePending)
        return false;
    m_deadline.stop();
    if (!m_player.m_clockSeeking)
        m_player.seek(m_start);
    m_player.play();
    return true;
}
} // namespace EchoMusic
