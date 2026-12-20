#include "LyricTypography.h"
#include "SettingsKeys.h"
#include "SettingsStore.h"
#include <cmath>
namespace EchoMusic
{
LyricTypography::Keys LyricTypography::keysFor(Layout layout)
{
    using namespace SettingsKeys::Lyrics;
    switch (layout) {
    case Layout::Cover:
        return {AppearanceFontScale, AppearanceFontWeight, AppearanceLineSpacingScale,
                AppearanceSecondarySpacingScale};
    case Layout::FullCover:
        return {FullCoverFontScale, FullCoverFontWeight, FullCoverLineSpacingScale,
                FullCoverSecondarySpacingScale};
    case Layout::Simple:
        return {SimpleFontScale, SimpleFontWeight, SimpleLineSpacingScale,
                SimpleSecondarySpacingScale};
    case Layout::Portrait:
        return {PortraitFontScale, PortraitFontWeight, PortraitLineSpacingScale,
                PortraitSecondarySpacingScale, 700};
    case Layout::PhotoWall:
        return {WallFontScale, WallFontWeight, WallLineSpacingScale, WallSecondarySpacingScale};
    case Layout::Ktv:
        return {KtvFontScale, KtvFontWeight, KtvLineSpacingScale, KtvSecondarySpacingScale};
    }
    Q_UNREACHABLE();
}
LyricTypography::LyricTypography(SettingsStore &settings, Layout layout, QObject *parent)
    : QObject(parent), m_settings(settings), m_typographyKeys(keysFor(layout)),
      m_fontWeight(m_typographyKeys.defaultWeight)
{
    const auto load = [&settings](QLatin1StringView key, double minimum, double maximum) {
        bool ok = false;
        const double value = settings.value(key, 1.).toDouble(&ok);
        return ok && std::isfinite(value) && value >= minimum && value <= maximum ? value : 1.;
    };
    m_fontScale = load(m_typographyKeys.scale, .7, 1.4);
    const int weight = settings.value(m_typographyKeys.weight, m_fontWeight).toInt();
    if (weight >= 100 && weight <= 900 && weight % 100 == 0)
        m_fontWeight = weight;
    m_line = load(m_typographyKeys.line, minimumLine, maximumSpacing);
    m_secondary = load(m_typographyKeys.secondary, minimumSecondary, maximumSpacing);
}
void LyricTypography::setFontScale(double value)
{
    if (!std::isfinite(value))
        return;
    value = qBound(.7, value, 1.4);
    if (m_fontScale == value)
        return;
    m_fontScale = value;
    m_settings.setValue(m_typographyKeys.scale, value);
    emit typographyChanged();
}
void LyricTypography::setFontWeight(int value)
{
    value = qRound(qBound(100, value, 900) / 100.) * 100;
    if (m_fontWeight == value)
        return;
    m_fontWeight = value;
    m_settings.setValue(m_typographyKeys.weight, value);
    emit typographyChanged();
}
void LyricTypography::saveSpacing(QLatin1StringView key, double &current, double value,
                                  double minimum)
{
    if (!std::isfinite(value) || value < minimum || value > maximumSpacing || current == value)
        return;
    current = value;
    m_settings.setValue(key, value);
    emit typographyChanged();
}
void LyricTypography::setLineSpacingScale(double value)
{
    saveSpacing(m_typographyKeys.line, m_line, value, minimumLine);
}
void LyricTypography::setSecondarySpacingScale(double value)
{
    saveSpacing(m_typographyKeys.secondary, m_secondary, value, minimumSecondary);
}
bool LyricTypography::typographyCustomized() const
{
    return m_fontScale != 1. || m_fontWeight != m_typographyKeys.defaultWeight || m_line != 1. ||
           m_secondary != 1.;
}
void LyricTypography::resetTypography()
{
    setFontScale(1.);
    setFontWeight(m_typographyKeys.defaultWeight);
    setLineSpacingScale(1.);
    setSecondarySpacingScale(1.);
}
} // namespace EchoMusic
