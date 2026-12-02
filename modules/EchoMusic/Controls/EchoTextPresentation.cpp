#include "EchoTextPresentation.h"
#include <QFontMetricsF>
#include <algorithm>
#include <cmath>

namespace EchoMusic
{
QVariantMap EchoTextPresentation::fitArtists(const QVariantList &artists, const QFont &font,
                                             qreal width, qreal spacing) const
{
    const QFontMetricsF metrics(font);
    const qreal separator = std::ceil(metrics.horizontalAdvance(QStringLiteral("/"))) + spacing * 2;
    QList<qreal> prefixes{0};
    for (const auto &artist : artists)
        prefixes.append(
            prefixes.last() + (prefixes.size() > 1 ? separator : 0) +
            std::ceil(metrics.horizontalAdvance(artist.toMap().value("name").toString())));
    const qreal natural = prefixes.last();
    const int count = artists.size();
    int visible = count;
    qreal overflow = 0;
    if (count > 1 && natural > width) {
        visible = 0;
        for (int candidate = count - 1; candidate >= 0; --candidate) {
            const auto counter =
                std::ceil(metrics.horizontalAdvance("+" + QString::number(count - candidate)));
            if (prefixes[candidate] + (candidate ? spacing : 0) + counter <= width) {
                visible = candidate;
                break;
            }
        }
        overflow = std::ceil(metrics.horizontalAdvance("+" + QString::number(count - visible)));
    }
    return {{"visibleCount", visible},
            {"hiddenCount", count - visible},
            {"overflowWidth", overflow},
            {"naturalWidth", natural},
            {"displayedWidth",
             count == 1 ? qMin(natural, qMax(qreal(0), width))
                        : prefixes[visible] + (overflow > 0 && visible ? spacing : 0) + overflow}};
}
QString EchoTextPresentation::highlighted(const QString &displayText, const QString &sourceText,
                                          const QVariantList &ranges, const QColor &color) const
{
    // Qt's elision keeps a prefix. Do not color the ellipsis or rematch keywords.
    qsizetype retained = 0;
    while (retained < displayText.size() && retained < sourceText.size() &&
           displayText[retained] == sourceText[retained])
        ++retained;
    QList<QPair<qsizetype, qsizetype>> spans;
    for (const auto &value : ranges) {
        const auto range = value.toMap();
        const auto start = range.value("start").toLongLong();
        const auto length = range.value("length").toLongLong();
        if (start >= 0 && start < retained && length > 0)
            spans.append({start, start + qMin(length, qint64(retained - start))});
    }
    std::sort(spans.begin(), spans.end());
    QString result;
    qsizetype cursor = 0;
    for (auto [begin, end] : spans) {
        begin = qMax(begin, cursor);
        if (begin >= end)
            continue;
        result += displayText.mid(cursor, begin - cursor).toHtmlEscaped();
        result += "<font color=\"" + color.name() + "\">" +
                  displayText.mid(begin, end - begin).toHtmlEscaped() + "</font>";
        cursor = end;
    }
    result += displayText.mid(cursor).toHtmlEscaped();
    return result;
}
} // namespace EchoMusic
