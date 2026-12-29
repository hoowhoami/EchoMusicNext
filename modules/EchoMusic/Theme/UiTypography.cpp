#include "UiTypography.h"
#include <QFontDatabase>
#include <QFontInfo>
#include <cmath>
#include <QGuiApplication>
#ifdef Q_OS_MACOS
#include "ThemeStore.h"
#include <QFontMetricsF>
#include <QQuickWindow>
#endif

namespace EchoMusic
{
QFont styledUiFont(const QFont &base, qreal pixelSize, int weight, qreal letterSpacing, bool italic,
                   bool underline)
{
    auto font = base;
    if (pixelSize == std::floor(pixelSize)) {
        font.setPixelSize(int(pixelSize));
    } else {
        // QFont's pixel setter takes int. Retain fractional sizes through its
        // point-size setter using Qt's own conversion. A large reference size
        // avoids minimum-size rounding at 1px.
        font.setPixelSize(100);
        // A platform that cannot resolve the probe reports a non-positive point
        // size (offscreen yields -0.75); the setter would then reject the result
        // and silently keep the 100px probe, inflating every metric downstream.
        const auto pointsPerPixel = QFontInfo(font).pointSizeF() / 100;
        if (pointsPerPixel > 0)
            font.setPointSizeF(pixelSize * pointsPerPixel);
        else
            font.setPixelSize(qMax(1, qRound(pixelSize)));
    }
    font.setWeight(static_cast<QFont::Weight>(weight));
    font.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacing);
    font.setItalic(italic);
    font.setUnderline(underline);
    return font;
}

QFont uiFont(const QString &family)
{
    auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    if (family != QStringLiteral("system-ui") && QFontDatabase::hasFamily(family)) {
        // EchoMusic's user font precedes system-ui, rather than replacing its
        // fallback. Retain that chain even for installed Latin-only families.
        auto families = font.families();
        families.removeAll(family);
        families.prepend(family);
        font.setFamilies(families);
    }
    font.setPixelSize(13);
    font.setWeight(QFont::Normal);
    font.setStyleHint(QFont::SansSerif);
#ifdef Q_OS_MACOS
    // Qt's CoreText cascade selects .AppleSimplifiedChineseFont Regular even
    // for a 600 request (QRawFont::weight() still reports 600). An explicit
    // public family lets Qt select PingFang's Medium/Semibold faces, including
    // CJK punctuation. Keep system-ui first so Latin retains the platform face.
    // A Han-only script fallback misses punctuation in mixed-script titles.
    const auto chineseFamily = QStringLiteral("PingFang SC");
    if (QFontDatabase::hasFamily(chineseFamily)) {
        auto families = font.families();
        if (!families.contains(chineseFamily))
            families.append(chineseFamily);
        font.setFamilies(families);
    }
#endif
    // Keep Qt's remaining glyph fallback for other scripts and platforms.
    return font;
}

void configureUiTypography(const QString &family)
{
    QGuiApplication::setFont(uiFont(family));
}
#ifdef Q_OS_MACOS
std::unique_ptr<QObject> prepareShellFontMetrics(QQuickWindow &window, const ThemeStore &theme)
{
    if (!window.isVisible() || window.visibility() == QWindow::Minimized)
        return {};

    // CoreText resolves variation axes on first use of each face and size.
    // Only ask for height, leaving shaping, fallback and glyphs to real text.
    const auto base = theme.applicationFont();
    const auto font = [&](int size, QFont::Weight weight) {
        return styledUiFont(base, size * theme.globalFontSizeScale() / 100.0,
                            qBound(1, int(weight) + theme.globalFontWeightOffset(), 1000), 0, false,
                            false);
    };
    // Search, playback metadata, navigation and the standard page heading.
    const QList<QFont> fonts{font(13, QFont::Medium), font(14, QFont::Normal),
                             font(14, QFont::Bold),   font(12, QFont::Normal),
                             font(13, QFont::Normal), font(24, QFont::DemiBold)};
    auto scope = std::make_unique<QObject>();
    // Qt's caches are thread-local. Alternate completed frames so the render
    // and GUI threads do not compete for the font database on the same frame.
    const auto prepare = [fonts](int parity) {
        return [fonts, parity, frame = 0]() mutable {
            if (frame >= 2 * fonts.size())
                return;
            const int current = frame++;
            if (current % 2 == parity)
                (void)QFontMetricsF(fonts.at(current / 2)).height();
        };
    };
    QObject::connect(&window, &QQuickWindow::afterFrameEnd, scope.get(), prepare(0),
                     Qt::DirectConnection);
    QObject::connect(&window, &QQuickWindow::afterFrameEnd, scope.get(), prepare(1),
                     Qt::QueuedConnection);
    return scope;
}
#endif
} // namespace EchoMusic
