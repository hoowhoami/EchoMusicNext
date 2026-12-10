#include "EchoTextInkMetrics.h"
#include <QFontMetricsF>
#include <QPainterPath>
#include <QTextLayout>
#include <algorithm>

namespace EchoMusic
{
qreal EchoTextInkMetrics::fontCapCenterFromBaseline() const
{
    if (capCenter_)
        return *capCenter_;
    // A stable font reference keeps capitals in names level when punctuation
    // or descenders change the outline bounds of the particular string.
    QPainterPath reference;
    reference.addText(QPointF(0, 0), font_, QStringLiteral("H"));
    const auto bounds = reference.boundingRect();
    capCenter_ = bounds.isEmpty() ? -QFontMetricsF(font_).capHeight() / 2 : bounds.center().y();
    return *capCenter_;
}
void EchoTextInkMetrics::componentComplete()
{
    initializing_ = false;
    measure();
}
void EchoTextInkMetrics::setFont(const QFont &font)
{
    if (font_ == font)
        return;
    font_ = font;
    capCenter_.reset();
    naturalWidthDirty_ = true;
    outlineText_.clear();
    outlineBounds_ = {};
    measure();
    emit fontChanged();
}
void EchoTextInkMetrics::setText(const QString &text)
{
    if (text_ == text)
        return;
    text_ = text;
    naturalWidthDirty_ = true;
    measure();
    emit textChanged();
}
void EchoTextInkMetrics::setLayoutWidth(qreal width)
{
    width = std::max(qreal(0), width);
    if (width_ == width)
        return;
    width_ = width;
    measure();
    emit layoutWidthChanged();
}
void EchoTextInkMetrics::setLineHeight(qreal height)
{
    height = std::max(qreal(0), height);
    if (lineHeight_ == height)
        return;
    lineHeight_ = height;
    measure();
    emit lineHeightChanged();
}
void EchoTextInkMetrics::setWrap(bool wrap)
{
    if (wrap_ == wrap)
        return;
    wrap_ = wrap;
    measure();
    emit wrapChanged();
}
void EchoTextInkMetrics::setElide(bool elide)
{
    if (elide_ == elide)
        return;
    elide_ = elide;
    measure();
    emit elideChanged();
}
void EchoTextInkMetrics::setMaximumLineCount(int count)
{
    count = std::max(0, count);
    if (maximumLineCount_ == count)
        return;
    maximumLineCount_ = count;
    measure();
    emit maximumLineCountChanged();
}
void EchoTextInkMetrics::measure()
{
    // QML assigns font/text/width/wrap separately during construction. Shape
    // their final values once instead of publishing every intermediate layout.
    if (initializing_)
        return;
    const QFontMetricsF fm(font_);
    // Width/line-height changes do not change the unelided text advance. QML
    // layouts can settle through several widths while a delegate is reused.
    if (naturalWidthDirty_) {
        naturalWidthDirty_ = false;
        qreal naturalWidth = 0;
        for (const auto &line : text_.split(u'\n'))
            naturalWidth = std::max(naturalWidth, fm.horizontalAdvance(line));
        if (naturalWidth_ != naturalWidth) {
            naturalWidth_ = naturalWidth;
            emit naturalWidthChanged();
        }
    }
    displayText_ = elide_ && !wrap_ ? fm.elidedText(text_, Qt::ElideRight, width_) : text_;
    QTextOption option;
    option.setUseDesignMetrics(true); // Qt Quick's default distance-field Text layout.
    option.setWrapMode(wrap_ ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
    if (wrap_ && maximumLineCount_ > 0) {
        // Qt owns line breaking and elision. Measure the same bounded text that
        // will be painted, so hidden lines cannot shift the visible ink center.
        QTextLayout bounded(QString(text_).replace(u'\n', QChar::LineSeparator), font_);
        bounded.setTextOption(option);
        QStringList lines;
        bounded.beginLayout();
        while (true) {
            auto line = bounded.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(std::max(qreal(1), width_));
            if (lines.size() == maximumLineCount_) {
                lines.last() = fm.elidedText(lines.last() + QChar(0x2026), Qt::ElideRight, width_);
                displayText_ = lines.join(u'\n');
                break;
            }
            auto text = bounded.text().mid(line.textStart(), line.textLength());
            if (text.endsWith(QChar::LineSeparator))
                text.chop(1);
            lines.append(text);
        }
        bounded.endLayout();
    }
    const auto lineBounds = [&](const QString &text) {
        if (outlineText_ == text && !outlineBounds_.isEmpty())
            return outlineBounds_;
        // Native font metrics can include a descender pixel absent from the
        // visible outline, including fallback faces. Qt shapes the entire
        // line; no custom glyph walk or per-entry correction. Color/symbol text
        // keeps native metrics (including emoji with no vector outline).
        const bool outlineLine = std::all_of(text.cbegin(), text.cend(), [](QChar c) {
            // Ordinary script/punctuation runs share the same outline path;
            // a Han-only allowlist would miss Korean/Japanese descriptions.
            // Keep variation/keycap sequences on native color-glyph metrics.
            if ((c.unicode() >= 0xfe00 && c.unicode() <= 0xfe0f) || c == QChar(0x20e3))
                return false;
            return (c.unicode() >= 32 && c.unicode() < 127) || c.isLetterOrNumber() ||
                   c.isPunct() || c.isSpace() || c.isMark();
        });
        if (outlineLine) {
            // Cache only the last measured line/bounds, including the common
            // one-line wrap case. Temporary outline data is released after
            // measuring; multiline layout does not retain a path per line.
            if (outlineText_ != text) {
                QPainterPath outline;
                outline.addText(QPointF(), font_, text);
                outlineText_ = text;
                outlineBounds_ = outline.boundingRect();
            }
            if (!outlineBounds_.isEmpty())
                return outlineBounds_;
        }
        return fm.tightBoundingRect(text, option);
    };
    if (!wrap_ && !displayText_.contains(u'\n')) {
        const auto bounds = lineBounds(displayText_);
        hasInk_ = !bounds.isEmpty();
        inkCenter_ = hasInk_ ? bounds.center().y() : 0;
        firstLineInkCenter_ = inkCenter_;
        emit metricsChanged();
        return;
    }
    QTextLayout layout(QString(displayText_).replace(u'\n', QChar::LineSeparator), font_);
    layout.setTextOption(option);
    layout.beginLayout();
    qreal y = 0, firstBaseline = 0;
    QRectF ink;
    bool first = true;
    firstLineInkCenter_ = 0;
    while (true) {
        auto line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(wrap_ ? std::max(qreal(1), width_) : 1e9);
        line.setPosition({0, y});
        // Use the same shaped bounds as the no-wrap path, even when wrapping
        // is enabled but only one visual line fits. QTextLayout owns line
        // breaks and baselines; no per-glyph reconstruction or row offsets.
        const auto lineText = layout.text().mid(line.textStart(), line.textLength());
        const auto bounds = lineBounds(lineText);
        if (first) {
            firstBaseline = line.ascent();
            firstLineInkCenter_ = bounds.isEmpty() ? 0 : bounds.center().y();
            first = false;
        }
        if (!bounds.isEmpty())
            ink = ink.united(bounds.translated(0, line.y() + line.ascent()));
        y += lineHeight_ > 0 ? lineHeight_ : line.height();
    }
    layout.endLayout();
    hasInk_ = !ink.isEmpty();
    inkCenter_ = hasInk_ ? ink.center().y() - firstBaseline : 0;
    emit metricsChanged();
}
} // namespace EchoMusic
