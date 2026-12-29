#include "PhotoWallLayout.h"
#include <QLineF>
#include <QThread>
#include <QTransform>
#include <QtMath>
#include <utility>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <limits>

namespace EchoMusic
{
namespace
{
int wrap(qint64 number, int period)
{
    return int((number % period + period) % period);
}

constexpr int widths[] = {236, 272, 220, 264, 240, 282, 226, 236, 272, 220, 264, 240};
constexpr int heights[] = {230, 340, 190, 280};
constexpr qreal pitch = (230 + 340 + 190 + 280) / 4. + 8;
constexpr qreal expanded = 560;

qreal rowTop(int lane, int row)
{
    const int tail = wrap(row, 4);
    qreal y = (row - tail) * pitch;
    for (int k = 0; k < tail; ++k)
        y += heights[wrap(lane + k, 4)] + 8;
    return y;
}
// Both pointer samples and clicks use the unprojected, unlifted poster.
bool containsPoster(const QRectF &box, QPointF point, qreal radius)
{
    if (!box.contains(point))
        return false;
    const auto dx = qMax(0., radius - qMin(point.x() - box.left(), box.right() - point.x()));
    const auto dy = qMax(0., radius - qMin(point.y() - box.top(), box.bottom() - point.y()));
    return dx * dx + dy * dy <= radius * radius;
}
QRectF interpolate(QRectF start, QRectF end, qreal t)
{
    return {start.topLeft() * (1 - t) + end.topLeft() * t, start.size() * (1 - t) + end.size() * t};
}
} // namespace

PhotoWallLayout::PhotoWallLayout(QObject *parent) : QAbstractListModel(parent)
{
    for (int i = 0; i < Columns; ++i)
        m_phase[i] = (std::fmod(i * .37, 1.) - .5) * pitch * 1.6;
    m_phase[0] = 0;
    m_settleCards.setInterval(120);
    m_settleCards.setSingleShot(true);
    connect(&m_settleCards, &QTimer::timeout, this, [this] {
        m_referenceExtent = 0;
        emit inputChanged();
    });
}
int PhotoWallLayout::autoQuality() const
{
    const int cores = QThread::idealThreadCount();
    return cores >= 12 ? 4 : cores >= 8 ? 3 : cores >= 4 ? 2 : 1;
}
int PhotoWallLayout::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_tiles.size();
}
QHash<int, QByteArray> PhotoWallLayout::roleNames() const
{
    return {{Box, "bounds"},
            {Address, "address"},
            {Song, "song"},
            {Selected, "selectedCard"},
            {Hovered, "pointerInside"},
            {PosterEdge, "posterEdge"}};
}
QVariant PhotoWallLayout::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_tiles.size())
        return {};
    const auto &tile = m_tiles.at(index.row());
    switch (role) {
    case Box:
        return tile.bounds;
    case Address:
        return tile.address;
    case Song:
        return tile.song;
    case Selected:
        return tile.selected;
    case Hovered:
        return tile.hovered;
    case PosterEdge:
        return tile.posterEdge;
    default:
        return {};
    }
}

int PhotoWallLayout::songAt(QPoint address) const
{
    // Row stride is coprime to the queue length. A single column can reach
    // every song, including the current song (represented by slot zero).
    const int column = wrap(address.x() + Columns / 2, Columns) - Columns / 2;
    const int index = wrap(qint64(address.y()) * m_step + column + m_origin, qMax(1, m_songs));
    if (m_current < 0)
        return index + 1;
    if (index == m_current)
        return 0;
    return index < m_current ? index + 1 : index;
}
void PhotoWallLayout::changeMode(QPoint anchor, bool compact, bool inPlace)
{
    const QPointF center(m_viewport.width() / 2, m_viewport.height() * .445);
    m_previous.clear();
    m_displacement = {};
    for (const auto &tile : std::as_const(m_tiles)) {
        if (tile.song < 0)
            continue;
        if (m_animate)
            m_previous.insert(tile.address, tile.box);
        if (inPlace && tile.address == anchor)
            m_displacement = tile.box.center() - center + m_pan;
    }
    m_transition = m_previous.isEmpty() ? 1 : 0;
    m_fromFlat = m_flat;
    m_anchor = anchor;
    m_anchorPhase = m_phase[wrap(anchor.x(), Columns)];
    if (m_compact != compact)
        m_referenceExtent = 0;
    m_compact = compact;
    emit modeChanged();
    emit inputChanged();
}
void PhotoWallLayout::focusCard(QPoint address)
{
    if (!m_compact || address != m_anchor)
        changeMode(address, true, false);
}
void PhotoWallLayout::home()
{
    if (!m_compact || m_anchor != m_playing || !m_displacement.isNull())
        changeMode(m_playing, true, false);
}
void PhotoWallLayout::toggleMode()
{
    // A key or click can follow a pan before the deferred refresh.
    advance(0);
    QPoint target = m_compact ? m_anchor : m_playing;
    if (!m_compact) {
        qreal best = std::numeric_limits<qreal>::max();
        for (const auto &tile : std::as_const(m_tiles)) {
            if (tile.song != 0)
                continue;
            const qreal distance =
                QLineF(tile.box.center(), QPointF(m_viewport.width() / 2, m_viewport.height() / 2))
                    .length();
            if (distance < best) {
                best = distance;
                target = tile.address;
            }
        }
    }
    changeMode(target, !m_compact, true);
}
QPointF PhotoWallLayout::unproject(QPointF point) const
{
    return m_projection.toTransform().inverted().map(point);
}
QVariantMap PhotoWallLayout::hit(QPointF point) const
{
    const auto local = unproject(point);
    const qreal radius = cardRadius() * m_cardTransform(0, 0);
    for (const auto &tile : m_tiles)
        if (tile.song >= 0 && containsPoster(tile.box, local, radius))
            return {{"address", tile.address}, {"song", tile.song}};
    return {};
}
// Only the poster layer uses this coordinate system. Hit tests, transitions,
// culling and the lyric viewport continue to use the exact current boxes.
qreal PhotoWallLayout::updateCardTransform(QPointF center, qreal extent, qreal unit)
{
    // Avoid resizing every texture consumer for small consecutive changes.
    // Reset at mode/setting changes and bound the temporary magnification.
    if (m_referenceExtent <= 0 || m_lastCardScale != m_cardScale ||
        std::abs(extent - m_referenceExtent) > m_referenceExtent * .2) {
        m_settleCards.stop();
        m_referenceExtent = extent;
        m_lastCardScale = m_cardScale;
        if (m_cardUnit != unit) {
            m_cardUnit = unit;
            emit cardUnitChanged();
        }
    } else if (extent == m_referenceExtent) {
        m_settleCards.stop();
    } else if (extent != m_lastExtent) {
        // Panning and column drift must not postpone the final layout.
        m_settleCards.start();
    }
    m_lastExtent = extent;
    const qreal factor = extent / m_referenceExtent;
    QMatrix4x4 transform;
    transform.translate(center.x(), center.y());
    transform.scale(factor, factor, 1);
    if (transform != m_cardTransform) {
        m_cardTransform = transform;
        emit cardTransformChanged();
    }
    return factor;
}
void PhotoWallLayout::advance(qreal seconds)
{
    if (m_viewport.isEmpty() || m_pageSize < 1)
        return;
    const qreal dt = qBound(0., seconds, .1);
    m_step = 12;
    while (m_songs > 1 && std::gcd(m_step, m_songs) != 1)
        ++m_step;
    if (m_songs != m_lastCount || m_current != m_lastCurrent) {
        // Keep queue positions stable when the playing index advances. In
        // particular a double click should not replace every visible cover.
        bool found = false;
        if (m_songs == m_lastCount) {
            const QPointF center(m_viewport.width() / 2, m_viewport.height() * .445);
            qreal best = std::numeric_limits<qreal>::max();
            for (const auto &tile : std::as_const(m_tiles)) {
                if (tile.song < 0 || songAt(tile.address) != 0)
                    continue;
                const qreal distance =
                    tile.address == m_anchor ? 0 : QLineF(tile.box.center(), center).length();
                if (distance < best) {
                    m_playing = tile.address;
                    best = distance;
                    found = true;
                }
            }
        }
        if (!found) {
            m_origin = qMax(0, m_current);
            m_playing = {};
        }
        m_lastCount = m_songs;
        m_lastCurrent = m_current;
        if (m_compact && m_anchor != m_playing)
            home();
    }
    const auto chosen = m_compact ? songAt(m_anchor) : -1;
    if (chosen != m_selection) {
        m_selection = chosen;
        emit selectionChanged();
    }
    m_transition = m_animate ? qMin(1., m_transition + dt / .52) : 1;
    const qreal u = 2 * qMin(m_transition, 1 - m_transition);
    const qreal ease = m_transition < .5 ? .5 * u * u * u : 1 - .5 * u * u * u;
    m_flat = std::lerp(m_fromFlat, m_compact ? 1. : 0., ease);
    const qreal w = m_viewport.width(), h = m_viewport.height();
    const int quality = qBound(0, m_quality, 4);
    const qreal tilt = quality < 2 ? 0 : quality * 3;
    const bool pointing = QRectF({}, m_viewport).contains(m_pointer);
    const QPointF aim = pointing && m_animate && !m_compact
                            ? QPointF((m_pointer.x() / w - .5) * 6, (m_pointer.y() / h - .5) * 4)
                            : QPointF();
    m_tilt += (aim - m_tilt) * (1 - std::exp(-dt / .072));
    m_settling = m_animate && QLineF(m_tilt, aim).length() >= .005;
    if (!m_settling)
        m_tilt = aim;
    QMatrix4x4 matrix;
    matrix.translate(w / 2, h / 2);
    QMatrix4x4 perspective;
    perspective(3, 2) = -1 / qMax(900., w * .75);
    matrix *= perspective;
    matrix.scale(m_zoom, m_zoom, 1);
    matrix.rotate((tilt + m_tilt.y()) * (1 - m_flat), 1, 0, 0);
    matrix.rotate(m_tilt.x() * tilt / 12 * (1 - m_flat), 0, 1, 0);
    matrix.translate(-w / 2, -h / 2, -tilt * (160. / 12) * (1 - m_flat));
    if (matrix != m_projection) {
        m_projection = matrix;
        emit projectionChanged();
    }
    const QRectF view = matrix.toTransform().inverted().mapRect(QRectF({}, m_viewport));
    const QPointF mouse = unproject(m_pointer);
    const qreal margin = std::array{80, 120, 180, 240, 300}[quality];
    // Load ahead of fast two-finger pans. Leave the normal overscan behind
    // the cursor as well, so reversing direction keeps those images alive.
    const QPointF delta = m_pan - m_lastPan;
    m_lastPan = m_pan;
    if (!delta.isNull()) {
        const auto lead = [](qreal step, qreal extent) {
            const qreal limit = qMin(extent, 900.);
            return qBound(-limit, step * 14, limit);
        };
        m_prefetch = m_pan.isNull() || m_transition < 1
                         ? QPointF{}
                         : QPointF(lead(delta.x(), view.width()), lead(delta.y(), view.height()));
    }
    if (dt > 0)
        m_prefetch *= std::exp(-dt / .24);
    // Columns drift on their own. Keep several incoming rows decoded on
    // either side, within the same total delegate budget.
    const qreal vertical = qMin(view.height(), margin * 3);
    const QRectF normal = view.adjusted(-margin, -vertical, margin, vertical);
    const QRectF cache = normal.united(normal.translated(m_prefetch));
    const qreal scale =
        m_cardScale * (m_compact ? qBound(.42, qMin(w / 1450., (h - 218) / expanded), 1.) : 1.18);
    const qreal square = qMax(220 * qBound(.62, w / 1000., 1.), h / 3.75 - 38);
    const qreal gap = m_compact ? 8 : 38;
    const qreal stride = m_compact ? pitch : square + gap;
    const int focal = wrap(m_anchor.x(), Columns);
    const auto laneWidth = [&](int lane) -> qreal {
        if (!m_compact)
            return square;
        return lane == focal ? expanded : widths[wrap(lane + 6, 12)];
    };
    const auto height = [&](int lane, int row) -> qreal {
        return m_compact ? heights[wrap(lane + row, 4)] : square;
    };
    const auto top = [&](int lane, int row) -> qreal {
        return m_compact ? rowTop(lane, row) : row * stride;
    };
    const auto center = QPointF(w / 2, h * .445) + m_displacement - m_pan;
    const qreal focusHeight = height(focal, m_anchor.y());
    const qreal baseline =
        top(focal, m_anchor.y()) + focusHeight / 2 + m_anchorPhase * stride / pitch;
    const qreal halfExtra = m_compact ? (expanded - focusHeight) / 2 : 0;
    const bool drift = m_animate && quality > 0 && m_speed > 0;
    const qreal factor =
        updateCardTransform(center, (m_compact ? expanded : square) * scale, scale);
    const qreal radius = cardRadius() * factor;
    QList<Tile> candidates;
    int hovered = -1;
    qreal start = center.x() - laneWidth(focal) * scale / 2;
    qreal period = 0;
    for (int col = 0; col < Columns; ++col)
        period += (laneWidth(col) + gap) * scale;
    for (int col = 0; col < Columns; ++col) {
        const int lane = wrap(focal + col, Columns);
        if (drift && !(m_compact && lane == focal) && lane != m_hoverLane)
            m_phase[lane] += (lane % 2 ? 1 : -1) * 32 * m_speed * dt *
                             (.725 + .55 * std::fmod((lane + 1) * .618034, 1.));
        const qreal width = laneWidth(lane) * scale;
        const int turn = qRound((view.center().x() - start - width / 2) / period);
        const qreal x = start + turn * period;
        start += width + gap * scale;
        if (x > cache.right() || x + width < cache.left())
            continue;
        const int column = m_anchor.x() + col + turn * Columns;
        const qreal originY = center.y() + (m_phase[lane] * stride / pitch - baseline) * scale;
        const int first = qFloor((cache.top() - originY) / scale / stride) - 3;
        const int last = qCeil((cache.bottom() - originY) / scale / stride) + 3;
        for (int row = first; row <= last; ++row) {
            const QPoint address(column, row);
            const bool selected = m_compact && m_anchor == address;
            const qreal adjustment = column != m_anchor.x() ? 0
                                     : row > m_anchor.y()   ? halfExtra
                                                            : -halfExtra;
            const qreal y = originY + (top(lane, row) + adjustment) * scale;
            QRectF box(x, y, width, (selected ? expanded : height(lane, row)) * scale);
            if (!cache.intersects(box))
                continue;
            if (m_transition < 1)
                box = interpolate(m_previous.value(address, box), box, ease);
            const bool hover = pointing && m_transition >= 1 && containsPoster(box, mouse, radius);
            if (hover)
                hovered = lane;
            candidates.append({address, box, songAt(address), selected, hover, {}});
        }
    }
    m_hoverLane = hovered;
    if (m_transition >= 1)
        m_previous.clear();
    std::sort(candidates.begin(), candidates.end(), [&](const Tile &a, const Tile &b) {
        if (a.selected != b.selected)
            return a.selected;
        const auto distance = [&](const QRectF &box) {
            const auto delta = box.center() - view.center();
            return std::max(std::abs(delta.x()) - box.width() / 2 - view.width() / 2,
                            std::abs(delta.y()) - box.height() / 2 - view.height() / 2);
        };
        return distance(a.box) < distance(b.box);
    });
    const int limit = std::array{48, 72, 96, 120, 144}[quality];
    const int visible = std::count_if(candidates.cbegin(), candidates.cend(),
                                      [&](const Tile &t) { return view.intersects(t.box); });
    candidates.resize(qMin<int>(candidates.size(), qMin(336, qMax(limit, visible + 8))));
    if (m_songs < 1)
        candidates.clear();
    // All crops in a lane share a square decode key. The animated box can
    // still belong to the old mode or be halfway between two different crops.
    const qreal thumbnail = std::ranges::max(heights) * m_cardUnit;
    for (auto &tile : candidates) {
        tile.bounds = QRectF((tile.box.topLeft() - center) / factor, tile.box.size() / factor);
        tile.posterEdge =
            m_compact && wrap(tile.address.x(), Columns) != focal ? thumbnail : m_referenceExtent;
    }
    publish(candidates);
}
void PhotoWallLayout::publish(QList<Tile> &tiles)
{
    // Reuse the same slot throughout a crossing. Only recycled, offscreen
    // slots receive a new source. Limit new delegate work at page boundaries.
    QHash<QPoint, int> live;
    for (int i = 0; i < m_tiles.size(); ++i)
        if (m_tiles.at(i).song >= 0)
            live.insert(m_tiles.at(i).address, i);
    QList<Tile> next(m_tiles.size());
    QList<Tile> incoming;
    QList<int> pages;
    QRectF focus;
    for (const auto &tile : std::as_const(tiles)) {
        if (tile.selected)
            focus = tile.box;
        if (tile.song > 0) {
            const int page = (tile.song - 1) / m_pageSize;
            if (!pages.contains(page))
                pages.append(page);
        }
        const int slot = live.value(tile.address, -1);
        if (slot < 0)
            incoming.append(tile);
        else
            next[slot] = tile;
    }
    std::sort(pages.begin(), pages.end());
    if (m_pages != pages) {
        m_pages = pages;
        emit pagesChanged();
    }
    const int budget = !m_animate ? incoming.size() : m_tiles.isEmpty() ? 12 : 5;
    const int admitted = qMin<int>(budget, incoming.size());
    int slot = 0;
    for (int i = 0; i < admitted; ++i) {
        while (slot < next.size() && next.at(slot).song >= 0)
            ++slot;
        if (slot == next.size())
            next.append(incoming.at(i));
        else
            next[slot] = incoming.at(i);
        ++slot;
    }
    const int previous = m_tiles.size();
    if (next.size() > previous)
        beginInsertRows({}, previous, next.size() - 1);
    const auto old = std::exchange(m_tiles, std::move(next));
    if (m_tiles.size() > previous)
        endInsertRows();
    // Drifting columns and the fixed gap in roaming mode can still move
    // many adjacent slots together. Only recycled slots need a full rebind.
    int firstMoved = -1;
    for (int i = 0; i < previous; ++i) {
        const auto &before = old.at(i);
        const auto &after = m_tiles.at(i);
        const bool recycled = before.address != after.address || before.song != after.song;
        if (!recycled && before.bounds != after.bounds) {
            if (firstMoved < 0)
                firstMoved = i;
        } else if (firstMoved >= 0) {
            emit dataChanged(index(firstMoved), index(i - 1), {Box});
            firstMoved = -1;
        }
        if (!recycled && before.posterEdge != after.posterEdge)
            emit dataChanged(index(i), index(i), {PosterEdge});
        if (recycled)
            emit dataChanged(index(i), index(i));
        else if (before.selected != after.selected || before.hovered != after.hovered)
            emit dataChanged(index(i), index(i), {Selected, Hovered});
    }
    if (firstMoved >= 0)
        emit dataChanged(index(firstMoved), index(previous - 1), {Box});
    if (m_focusRect != focus) {
        m_focusRect = focus;
        emit focusRectChanged();
    }
    const bool running = m_settling || m_transition < 1 || incoming.size() > admitted;
    if (running != m_busy) {
        m_busy = running;
        emit busyChanged();
    }
}
} // namespace EchoMusic
