#include "LyricSkinStyle.h"
#include "SettingsKeys.h"
#include <QColor>
#include <cmath>
namespace EchoMusic
{
LyricSkinStyle::Keys LyricSkinStyle::keysFor(Layout layout)
{
    using namespace SettingsKeys::Lyrics;
    switch (layout) {
    case Layout::Cover:
        return {
            .autoCollapse = AppearanceAutoCollapse,
            .collapseDelay = AppearanceCollapseDelay,
            .textColor = AppearanceTextColor,
            .useCoverColor = AppearanceUseCoverColor,
            .unplayedTextColor = AppearanceUnplayedTextColor,
            .unplayedUseCoverColor = AppearanceUnplayedUseCoverColor,
            .secondaryTextColor = AppearanceSecondaryTextColor,
            .secondaryUseCoverColor = AppearanceSecondaryUseCoverColor,
            .highRefreshRate = AppearanceHighRefreshRate,
            .wordFadeWidth = AppearanceWordFadeWidth,
            .enableSpring = AppearanceEnableSpring,
            .enableBlur = AppearanceEnableBlur,
            .enableScale = AppearanceEnableScale,
            .hidePassedLines = AppearanceHidePassedLines,
            .alignPosition = AppearanceAlignPosition,
        };
    case Layout::FullCover:
        return {
            .autoCollapse = FullCoverAutoCollapse,
            .collapseDelay = FullCoverCollapseDelay,
            .textColor = FullCoverTextColor,
            .useCoverColor = FullCoverUseCoverColor,
            .unplayedTextColor = FullCoverUnplayedTextColor,
            .unplayedUseCoverColor = FullCoverUnplayedUseCoverColor,
            .secondaryTextColor = FullCoverSecondaryTextColor,
            .secondaryUseCoverColor = FullCoverSecondaryUseCoverColor,
            .highRefreshRate = FullCoverHighRefreshRate,
            .wordFadeWidth = FullCoverWordFadeWidth,
            .enableSpring = FullCoverEnableSpring,
            .enableBlur = FullCoverEnableBlur,
            .enableScale = FullCoverEnableScale,
            .hidePassedLines = FullCoverHidePassedLines,
            .alignPosition = FullCoverAlignPosition,
        };
    case Layout::Simple:
        return {
            .autoCollapse = SimpleAutoCollapse,
            .collapseDelay = SimpleCollapseDelay,
            .textColor = SimpleTextColor,
            .useCoverColor = SimpleUseCoverColor,
            .unplayedTextColor = SimpleUnplayedTextColor,
            .unplayedUseCoverColor = SimpleUnplayedUseCoverColor,
            .secondaryTextColor = SimpleSecondaryTextColor,
            .secondaryUseCoverColor = SimpleSecondaryUseCoverColor,
            .highRefreshRate = SimpleHighRefreshRate,
            .wordFadeWidth = SimpleWordFadeWidth,
            .enableSpring = SimpleEnableSpring,
            .enableBlur = SimpleEnableBlur,
            .enableScale = SimpleEnableScale,
            .hidePassedLines = SimpleHidePassedLines,
            .alignPosition = SimpleAlignPosition,
        };
    case Layout::PhotoWall:
        return {.autoCollapse = WallAutoCollapse,
                .collapseDelay = WallCollapseDelay,
                .textColor = WallTextColor,
                .useCoverColor = WallUseCoverColor,
                .unplayedTextColor = WallUnplayedTextColor,
                .unplayedUseCoverColor = WallUnplayedUseCoverColor,
                .secondaryTextColor = WallSecondaryTextColor,
                .secondaryUseCoverColor = WallSecondaryUseCoverColor,
                .highRefreshRate = WallHighRefreshRate,
                .wordFadeWidth = WallWordFadeWidth,
                .enableSpring = WallEnableSpring,
                .enableBlur = WallEnableBlur,
                .enableScale = WallEnableScale,
                .hidePassedLines = WallHidePassedLines,
                .alignPosition = WallAlignPosition,
                .defaultPosition = .46};
    case Layout::Portrait:
        return {.autoCollapse = PortraitAutoCollapse,
                .collapseDelay = PortraitCollapseDelay,
                .textColor = PortraitTextColor,
                .useCoverColor = PortraitUseCoverColor,
                .unplayedTextColor = PortraitUnplayedTextColor,
                .unplayedUseCoverColor = PortraitUnplayedUseCoverColor,
                .secondaryTextColor = PortraitSecondaryTextColor,
                .secondaryUseCoverColor = PortraitSecondaryUseCoverColor,
                .highRefreshRate = PortraitHighRefreshRate,
                .wordFadeWidth = PortraitWordFadeWidth,
                .enableSpring = PortraitEnableSpring,
                .enableBlur = PortraitEnableBlur,
                .enableScale = PortraitEnableScale,
                .hidePassedLines = PortraitHidePassedLines,
                .alignPosition = PortraitAlignPosition,
                .defaultPosition = .55};
    case Layout::Ktv:
        return {.autoCollapse = KtvAutoCollapse,
                .collapseDelay = KtvCollapseDelay,
                .textColor = KtvTextColor,
                .useCoverColor = KtvUseCoverColor,
                .unplayedTextColor = KtvUnplayedTextColor,
                .unplayedUseCoverColor = KtvUnplayedUseCoverColor,
                .secondaryTextColor = KtvSecondaryTextColor,
                .secondaryUseCoverColor = KtvSecondaryUseCoverColor,
                .highRefreshRate = KtvHighRefreshRate,
                .wordFadeWidth = KtvWordFadeWidth,
                .defaultFade = .05};
    }
    Q_UNREACHABLE();
}
LyricSkinStyle::LyricSkinStyle(SettingsStore &settings, Layout layout, QObject *parent)
    : LyricTypography(settings, layout, parent), m_keys(keysFor(layout))
{
    connect(this, &LyricTypography::typographyChanged, this, &LyricSkinStyle::changed);
    const auto loadColor = [&settings](QLatin1StringView key) {
        const auto value = settings.value(key).toString();
        return QColor(value).isValid() ? value : QString();
    };
    m_autoCollapse = settings.value(m_keys.autoCollapse, false).toBool();
    m_collapseDelay = qBound(5, settings.value(m_keys.collapseDelay, 5).toInt(), 60);
    m_textColor = loadColor(m_keys.textColor);
    m_unplayedTextColor = loadColor(m_keys.unplayedTextColor);
    m_secondaryTextColor = loadColor(m_keys.secondaryTextColor);
    m_useCoverColor = settings.value(m_keys.useCoverColor, false).toBool();
    m_unplayedUseCoverColor = settings.value(m_keys.unplayedUseCoverColor, false).toBool();
    m_secondaryUseCoverColor = settings.value(m_keys.secondaryUseCoverColor, false).toBool();
    m_highRefreshRate = settings.value(m_keys.highRefreshRate, m_highRefreshRate).toBool();
    const auto loadRatio = [&settings](QLatin1StringView key, double minimum, double fallback) {
        bool ok = false;
        const auto value = settings.value(key).toDouble(&ok);
        return ok && value >= minimum && value <= 1. ? value : fallback;
    };
    m_wordFadeWidth = loadRatio(m_keys.wordFadeWidth, .05, m_keys.defaultFade);
    if (layout == Layout::Ktv)
        return;
    m_enableSpring = settings.value(m_keys.enableSpring, m_enableSpring).toBool();
    m_enableBlur = settings.value(m_keys.enableBlur, m_enableBlur).toBool();
    m_enableScale = settings.value(m_keys.enableScale, m_enableScale).toBool();
    m_hidePassedLines = settings.value(m_keys.hidePassedLines, m_hidePassedLines).toBool();
    m_alignPosition = loadRatio(m_keys.alignPosition, 0., m_keys.defaultPosition);
}
void LyricSkinStyle::setTextColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_textColor == value)
        return;
    m_textColor = value;
    m_settings.setValue(m_keys.textColor, value);
    emit changed();
}
void LyricSkinStyle::setUseCoverColor(bool value)
{
    if (m_useCoverColor == value)
        return;
    m_useCoverColor = value;
    m_settings.setValue(m_keys.useCoverColor, value);
    emit changed();
}
void LyricSkinStyle::setUnplayedTextColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_unplayedTextColor == value)
        return;
    m_unplayedTextColor = value;
    m_settings.setValue(m_keys.unplayedTextColor, value);
    emit changed();
}
void LyricSkinStyle::setUnplayedUseCoverColor(bool value)
{
    if (m_unplayedUseCoverColor == value)
        return;
    m_unplayedUseCoverColor = value;
    m_settings.setValue(m_keys.unplayedUseCoverColor, value);
    emit changed();
}
void LyricSkinStyle::setSecondaryTextColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_secondaryTextColor == value)
        return;
    m_secondaryTextColor = value;
    m_settings.setValue(m_keys.secondaryTextColor, value);
    emit changed();
}
void LyricSkinStyle::setSecondaryUseCoverColor(bool value)
{
    if (m_secondaryUseCoverColor == value)
        return;
    m_secondaryUseCoverColor = value;
    m_settings.setValue(m_keys.secondaryUseCoverColor, value);
    emit changed();
}
void LyricSkinStyle::setHighRefreshRate(bool value)
{
    if (m_highRefreshRate == value)
        return;
    m_highRefreshRate = value;
    m_settings.setValue(m_keys.highRefreshRate, value);
    emit changed();
}
void LyricSkinStyle::setWordFadeWidth(double value)
{
    if (!std::isfinite(value))
        return;
    value = qBound(.05, value, 1.);
    if (m_wordFadeWidth == value)
        return;
    m_wordFadeWidth = value;
    m_settings.setValue(m_keys.wordFadeWidth, value);
    emit changed();
}
void LyricSkinStyle::setEnableSpring(bool value)
{
    if (m_keys.enableSpring.isEmpty() || m_enableSpring == value)
        return;
    m_enableSpring = value;
    m_settings.setValue(m_keys.enableSpring, value);
    emit changed();
}
void LyricSkinStyle::setEnableBlur(bool value)
{
    if (m_keys.enableBlur.isEmpty() || m_enableBlur == value)
        return;
    m_enableBlur = value;
    m_settings.setValue(m_keys.enableBlur, value);
    emit changed();
}
void LyricSkinStyle::setEnableScale(bool value)
{
    if (m_keys.enableScale.isEmpty() || m_enableScale == value)
        return;
    m_enableScale = value;
    m_settings.setValue(m_keys.enableScale, value);
    emit changed();
}
void LyricSkinStyle::setHidePassedLines(bool value)
{
    if (m_keys.hidePassedLines.isEmpty() || m_hidePassedLines == value)
        return;
    m_hidePassedLines = value;
    m_settings.setValue(m_keys.hidePassedLines, value);
    emit changed();
}
void LyricSkinStyle::setAlignPosition(double value)
{
    if (!std::isfinite(value))
        return;
    value = qBound(0., value, 1.);
    if (m_keys.alignPosition.isEmpty() || m_alignPosition == value)
        return;
    m_alignPosition = value;
    m_settings.setValue(m_keys.alignPosition, value);
    emit changed();
}
void LyricSkinStyle::setAutoCollapse(bool value)
{
    if (m_autoCollapse == value)
        return;
    m_autoCollapse = value;
    m_settings.setValue(m_keys.autoCollapse, value);
    emit changed();
}
void LyricSkinStyle::setCollapseDelay(int value)
{
    value = qBound(5, value, 60);
    if (m_collapseDelay == value)
        return;
    m_collapseDelay = value;
    m_settings.setValue(m_keys.collapseDelay, value);
    emit changed();
}
bool LyricSkinStyle::customized() const
{
    return m_autoCollapse || m_collapseDelay != 5 || typographyCustomized() ||
           !m_textColor.isEmpty() || m_useCoverColor || !m_unplayedTextColor.isEmpty() ||
           m_unplayedUseCoverColor || !m_secondaryTextColor.isEmpty() || m_secondaryUseCoverColor ||
           m_highRefreshRate || m_wordFadeWidth != m_keys.defaultFade || !m_enableSpring ||
           !m_enableBlur || !m_enableScale || m_hidePassedLines ||
           m_alignPosition != m_keys.defaultPosition;
}
void LyricSkinStyle::resetSkinColors()
{
    setTextColor(QString());
    setUseCoverColor(false);
    setUnplayedTextColor(QString());
    setUnplayedUseCoverColor(false);
    setSecondaryTextColor(QString());
    setSecondaryUseCoverColor(false);
}
void LyricSkinStyle::resetSkin()
{
    setAutoCollapse(false);
    setCollapseDelay(5);
    resetTypography();
    resetSkinColors();
    setHighRefreshRate(false);
    setWordFadeWidth(m_keys.defaultFade);
    setEnableSpring(true);
    setEnableBlur(true);
    setEnableScale(true);
    setHidePassedLines(false);
    setAlignPosition(m_keys.defaultPosition);
}
} // namespace EchoMusic
