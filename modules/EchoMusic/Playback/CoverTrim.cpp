#include "CoverTrim.h"

#include <QtQuick/private/qquickimagebase_p.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace EchoMusic
{
namespace
{
// Color distance is independent of RGB/BGR order. Keep the sum, so thresholds
// below are three times the mean channel difference.
int distance(QRgb a, QRgb b)
{
    return std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) +
           std::abs(qBlue(a) - qBlue(b));
}

const QRgb *row(const QImage &image, int y)
{
    return reinterpret_cast<const QRgb *>(image.constScanLine(y));
}

int scanBand(const QImage &image, std::span<const int> columns, int start, int step)
{
    const auto line = [&](int y) { return row(image, start + y * step); };
    const auto *edge = line(0);
    const int count = int(columns.size());
    const int limit = image.height() * 30 / 100;
    int boundary = 1;
    // Always compare with the edge. Stop at even a short ink stroke so a
    // gradient, caption or logo cannot be swallowed into a blank band.
    for (; boundary <= limit; ++boundary) {
        const auto *pixels = line(boundary);
        int changed = 0, subtle = 0, run = 0, total = 0;
        bool stroke = false;
        for (int x : columns) {
            if (qAlpha(pixels[x]) < 245)
                return 0;
            const int d = distance(edge[x], pixels[x]);
            total += d;
            changed += d > 3 * 22;
            subtle += d > 3 * 6;
            run = d > 3 * 44 ? run + 1 : 0;
            stroke |= run >= 2;
        }
        if (stroke || total > count * 3 * 8 || subtle * 5 > count * 4 || changed * 100 > count)
            break;
    }
    if (boundary > limit || boundary < std::max(3, qCeil(image.height() * .008)))
        return 0;

    // Require a sustained, broad transition into the picture, not just a line.
    int wide = 0, spread = 0, next = 0;
    const auto *second = line(boundary + 1);
    for (int y = boundary; y < boundary + 8; ++y) {
        const auto *pixels = line(y);
        int changed = 0, subtle = 0;
        for (int x : columns) {
            const int d = distance(edge[x], pixels[x]);
            changed += d > 3 * 20;
            subtle += d > 3 * 6;
            if (y == boundary) {
                spread = std::max(spread, d);
                next += distance(pixels[x], second[x]);
            }
        }
        wide += changed * 100 >= count * 54 || subtle * 5 >= count * 4;
    }
    if (wide < 6)
        return 0;
    // JPEG ringing can add a single nearly uniform row before the real edge.
    if (boundary < limit && spread < 3 * 20 && next >= count * 3 * 24)
        ++boundary;
    const auto *first = line(boundary);
    const auto *previous = line(boundary - 1);
    int abrupt = 0;
    for (int x : columns)
        abrupt += distance(first[x], previous[x]) > 3 * 5;
    return abrupt * 100 >= count * 45 ? boundary : 0;
}
// A thin, uniform mat can surround all four sides. Check concentric rings
// against one color so shaded edges, lettering and asymmetric frames survive.
int thinFrame(const QImage &image)
{
    const int width = image.width(), height = image.height();
    const int limit = std::min(width, height) * 6 / 100;
    const QRgb color = row(image, 0)[0];
    const int samples = std::min({width, height, 256});
    int transition = -1;
    for (int depth = 0; depth <= limit; ++depth) {
        std::array<int, 4> changed{};
        const auto *top = row(image, depth);
        const auto *bottom = row(image, height - 1 - depth);
        for (int i = 0; i < samples; ++i) {
            const int x = depth + (2 * i + 1) * (width - 2 * depth) / (2 * samples);
            const int y = depth + (2 * i + 1) * (height - 2 * depth) / (2 * samples);
            const auto *side = row(image, y);
            const QRgb pixels[] = {top[x], bottom[x], side[depth], side[width - 1 - depth]};
            for (int edge = 0; edge < 4; ++edge) {
                if (qAlpha(pixels[edge]) < 245)
                    return 0;
                const int d = distance(pixels[edge], color);
                if (transition < 0 && d > 3 * 22)
                    transition = depth;
                changed[edge] += d > 3 * 20;
            }
        }
        // JPEG chroma subsampling can soften an otherwise crisp boundary.
        if (transition >= 0 && depth - transition > 2)
            return 0;
        if (*std::min_element(changed.begin(), changed.end()) * 100 >= samples * 45)
            return depth >= 3 ? depth : 0;
    }
    return 0;
}
} // namespace

QPoint CoverTrim::margins(const QImage &image)
{
    const int width = image.width(), height = image.height();
    if (width < 32 || height < 32 || width > 4096 || height > 4096)
        return {};
    // Work directly on the decoded Qt Quick texture data. Never allocate a
    // converted cover for an uncommon format.
    switch (image.format()) {
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    case QImage::Format_RGBX8888:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
#endif
        break;
    default:
        return {};
    }

    std::array<int, 512> samples;
    const int count = std::min(width, int(samples.size()));
    const std::span columns(samples.data(), count);
    const auto *first = row(image, 0);
    const auto *last = row(image, height - 1);
    int mismatch = 0, noise = 0;
    for (int i = 0; i < count; ++i) {
        const int x = columns[i] = (2 * i + 1) * width / (2 * count);
        if (qAlpha(first[x]) < 245 || qAlpha(last[x]) < 245)
            return {};
        mismatch += distance(first[x], last[x]);
        if (i > 0)
            noise +=
                distance(first[x], first[columns[i - 1]]) + distance(last[x], last[columns[i - 1]]);
    }
    if (mismatch > count * 3 * 12 || noise > 2 * count * 3 * 3)
        return {};

    // Check side rails before the horizontal band detector. A retained
    // frame must never be cropped along only one axis.
    const auto hasRail = [&](int x) {
        int same = 0;
        for (int y = 0; y < height; ++y)
            same += distance(first[x], row(image, y)[x]) < 3 * 15;
        return same * 10 > height * 9;
    };
    const bool framed = hasRail(0) && hasRail(width - 1);
    const int top = framed ? thinFrame(image) : scanBand(image, columns, 0, 1);
    if (!top)
        return {};
    const int bottom = framed ? top : scanBand(image, columns, height - 1, -1);
    const int margin = std::min(top, bottom);
    if (!margin || std::abs(top - bottom) > std::max(2., margin * .12))
        return {};

    // Preserve flat graphic designs.
    const int retained = height - top - bottom;
    int detailed = 0;
    for (int j = 1; j <= 12; ++j) {
        const auto *pixels = row(image, top + retained * j / 13);
        int detail = 0;
        for (int i = 8; i < count; ++i)
            detail += distance(pixels[columns[i]], pixels[columns[i - 8]]);
        detailed += detail > (count - 8) * 3 * 4;
    }
    return detailed >= 3 ? QPoint(framed ? margin : 0, margin) : QPoint{};
}

QVector2D CoverTrim::inset(QQuickItem *cover) const
{
    const auto *source = qobject_cast<QQuickImageBase *>(cover);
    if (!source || source->status() != QQuickImageBase::Ready)
        return {};
    const QImage image = source->image();
    const auto trim = margins(image);
    if (trim.isNull())
        return {};
    return {float(trim.x()) / image.width(), float(trim.y()) / image.height()};
}
} // namespace EchoMusic
