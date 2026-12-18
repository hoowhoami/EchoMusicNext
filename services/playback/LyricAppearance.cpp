#include "SettingsKeys.h"
#include "LyricAppearance.h"
#include <QColor>
#include <cmath>
namespace EchoMusic
{
static bool isBackgroundFps(double fps)
{
    // Zero lets the window drive each update without an application cap.
    return fps == 0 || fps == 30 || fps == 60;
}
static bool isBackgroundStyle(const QString &style)
{
    return style == "solid" || style == "flow" || style == "mesh" || style == "soft" ||
           style == "sand" || style == "aurora" || style == "water" || style == "galaxy" ||
           style == "dunes";
}
static bool validQuality(const QString &value)
{
    return value == "auto" || value == "ultra" || value == "high" || value == "medium" ||
           value == "low" || value == "minimal";
}
LyricAppearance::LyricAppearance(EchoMusic::SettingsStore &settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_portrait(settings, this), m_simple(settings, this)
{
    setSecondaryTextColor(
        settings.value(SettingsKeys::Lyrics::AppearanceSecondaryTextColor, QString()).toString());
    setSecondaryUseCoverColor(
        settings.value(SettingsKeys::Lyrics::AppearanceSecondaryUseCoverColor, false).toBool());
    setSecondaryColor(
        settings.value(SettingsKeys::Lyrics::PageSecondaryColor, QString()).toString());
    setSecondaryFollowCoverColor(
        settings.value(SettingsKeys::Lyrics::PageSecondaryFollowCoverColor, false).toBool());
    setPlayedColor(settings.value(EchoMusic::SettingsKeys::Lyrics::PagePlayedColor, "").toString());
    setUnplayedColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::PageUnplayedColor, "").toString());
    setFollowCoverColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::PageFollowCoverColor, false).toBool());
    setUnplayedFollowCoverColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::PageUnplayedFollowCoverColor, false)
            .toBool());
    setAlignPosition(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceAlignPosition, 0.5).toDouble());
    setEnableSpring(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableSpring, true).toBool());
    setHighRefreshRate(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceHighRefreshRate, false).toBool());
    setEnableBlur(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableBlur, true).toBool());
    setEnableScale(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableScale, true).toBool());
    setHidePassedLines(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceHidePassedLines, false).toBool());
    setWordFadeWidth(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceWordFadeWidth, 0.5).toDouble());
    setDynamicAlbumCover(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceDynamicAlbumCover, false)
            .toBool());
    setTextColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceTextColor, QString()).toString());
    setUnplayedTextColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceUnplayedTextColor, QString())
            .toString());
    setUnplayedUseCoverColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceUnplayedUseCoverColor, false)
            .toBool());
    setUseCoverColor(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceUseCoverColor, false).toBool());
    setFontScale(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceFontScale, 1.).toDouble());
    setFontWeight(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceFontWeight, 900).toInt());
    const auto style = settings.value(SettingsKeys::Lyrics::AppearanceBackgroundStyle).toString();
    if (isBackgroundStyle(style))
        m_backgroundStyle = style;
    bool ok = false;
    const double fps = settings.value(SettingsKeys::Lyrics::AppearanceBackgroundFps).toDouble(&ok);
    if (ok && isBackgroundFps(fps))
        m_backgroundFps = int(fps);
    m_freezeOnPause = settings.value(SettingsKeys::Lyrics::AppearanceFreezeOnPause, false).toBool();
    m_bassPulse = settings.value(SettingsKeys::Lyrics::AppearanceBassPulse, false).toBool();
    const auto quality = settings.value(SettingsKeys::Lyrics::WallQuality).toString();
    if (validQuality(quality))
        m_wallQuality = quality;
    m_wallSpeed = qBound(0.0, settings.value(SettingsKeys::Lyrics::WallSpeed, 1).toDouble(), 3.0);
    m_wallCardScale =
        qBound(0.7, settings.value(SettingsKeys::Lyrics::WallCardScale, 1).toDouble(), 1.4);
    m_wallLift = qBound(0.0, settings.value(SettingsKeys::Lyrics::WallLift, 12).toDouble(), 24.0);
    const auto source = settings.value(SettingsKeys::Lyrics::WallSource).toString();
    if (source == "favorites" || source == "history")
        m_wallSource = source;
    const auto images = settings.value(SettingsKeys::Lyrics::WallImages).toString();
    if (images == "mixed" || images == "portraits")
        m_wallImages = images;
    m_fullCoverDynamic = settings.value(SettingsKeys::Lyrics::FullCoverDynamic, true).toBool();
    m_fullCoverOpaque = settings.value(SettingsKeys::Lyrics::FullCoverOpaque, true).toBool();
    m_fullCoverAutoTrim = settings.value(SettingsKeys::Lyrics::FullCoverAutoTrim, true).toBool();
}
void LyricAppearance::setWallQuality(QString value)
{
    if (m_wallQuality == value || !(validQuality(value)))
        return;
    m_wallQuality = value;
    m_settings.setValue(SettingsKeys::Lyrics::WallQuality, value);
    emit wallInputChanged();
}
void LyricAppearance::setWallSpeed(qreal value)
{
    if (m_wallSpeed == value || !(value >= 0 && value <= 3))
        return;
    m_wallSpeed = value;
    m_settings.setValue(SettingsKeys::Lyrics::WallSpeed, value);
    emit wallInputChanged();
}
void LyricAppearance::setWallCardScale(qreal value)
{
    if (m_wallCardScale == value || !(value >= 0.7 && value <= 1.4))
        return;
    m_wallCardScale = value;
    m_settings.setValue(SettingsKeys::Lyrics::WallCardScale, value);
    emit wallInputChanged();
}
void LyricAppearance::setWallLift(qreal value)
{
    if (m_wallLift == value || !(value >= 0 && value <= 24))
        return;
    m_wallLift = value;
    m_settings.setValue(SettingsKeys::Lyrics::WallLift, value);
    emit wallInputChanged();
}
void LyricAppearance::setWallSource(const QString &source)
{
    if (m_wallSource == source ||
        (source != "queue" && source != "favorites" && source != "history"))
        return;
    m_wallSource = source;
    m_settings.setValue(SettingsKeys::Lyrics::WallSource, source);
    emit wallChanged();
}
void LyricAppearance::setWallImages(const QString &images)
{
    if (m_wallImages == images ||
        (images != "mixed" && images != "covers" && images != "portraits"))
        return;
    m_wallImages = images;
    m_settings.setValue(SettingsKeys::Lyrics::WallImages, images);
    emit wallChanged();
}
void LyricAppearance::setPlayedColor(const QString &value)
{
    if (!value.isEmpty() && !QColor(value).isValid())
        return;
    if (m_playedColor == value)
        return;
    m_playedColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::PagePlayedColor, value);
    emit changed();
}
void LyricAppearance::setUnplayedColor(const QString &value)
{
    if (!value.isEmpty() && !QColor(value).isValid())
        return;
    if (m_unplayedColor == value)
        return;
    m_unplayedColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::PageUnplayedColor, value);
    emit changed();
}
void LyricAppearance::setFollowCoverColor(bool value)
{
    if (m_followCoverColor == value)
        return;
    m_followCoverColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::PageFollowCoverColor, value);
    emit changed();
}
void LyricAppearance::setUnplayedFollowCoverColor(bool value)
{
    if (m_unplayedFollowCoverColor == value)
        return;
    m_unplayedFollowCoverColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::PageUnplayedFollowCoverColor, value);
    emit changed();
}
void LyricAppearance::setUnplayedTextColor(const QString &value)
{
    if (!value.isEmpty() && !QColor(value).isValid())
        return;
    if (m_unplayedTextColor == value)
        return;
    m_unplayedTextColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceUnplayedTextColor, value);
    emit changed();
}
void LyricAppearance::setUnplayedUseCoverColor(bool value)
{
    if (m_unplayedUseCoverColor == value)
        return;
    m_unplayedUseCoverColor = value;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceUnplayedUseCoverColor, value);
    emit changed();
}
void LyricAppearance::resetColors()
{
    setSecondaryColor("");
    setSecondaryFollowCoverColor(false);
    setPlayedColor("");
    setUnplayedColor("");
    setFollowCoverColor(false);
    setUnplayedFollowCoverColor(false);
}
void LyricAppearance::resetSkinColors()
{
    setSecondaryTextColor("");
    setSecondaryUseCoverColor(false);
    setTextColor(QString());
    setUseCoverColor(false);
    setUnplayedTextColor(QString());
    setUnplayedUseCoverColor(false);
}
bool LyricAppearance::customized() const
{
    return sharedCoverCustomized() || m_dynamicAlbumCover;
}
bool LyricAppearance::fullCoverCustomized() const
{
    return sharedCoverCustomized() || !m_fullCoverDynamic || !m_fullCoverOpaque ||
           !m_fullCoverAutoTrim;
}
bool LyricAppearance::sharedCoverCustomized() const
{
    return !m_secondaryTextColor.isEmpty() || m_secondaryUseCoverColor || m_alignPosition != 0.5 ||
           m_enableSpring != true || m_highRefreshRate != false || m_enableBlur != true ||
           m_enableScale != true || m_hidePassedLines != false || m_wordFadeWidth != 0.5 ||
           m_textColor != QString() || m_useCoverColor != false ||
           m_unplayedTextColor != QString() || m_unplayedUseCoverColor != false ||
           m_fontScale != 1. || m_fontWeight != 900;
}
void LyricAppearance::resetSkin()
{
    resetSharedCover();
    setDynamicAlbumCover(false);
}
void LyricAppearance::resetFullCover()
{
    resetSharedCover();
    setFullCoverAutoTrim(true);
    setFullCoverDynamic(true);
    setFullCoverOpaque(true);
}
void LyricAppearance::resetSharedCover()
{
    setAlignPosition(0.5);
    setEnableSpring(true);
    setHighRefreshRate(false);
    setEnableBlur(true);
    setEnableScale(true);
    setHidePassedLines(false);
    setWordFadeWidth(0.5);
    resetSkinColors();
    setFontScale(1.);
    setFontWeight(900);
}
void LyricAppearance::setAlignPosition(double value)
{
    if (!std::isfinite(value))
        return;
    const auto normalized = qBound(0., value, 1.);
    if (m_alignPosition == normalized)
        return;
    m_alignPosition = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceAlignPosition, normalized);
    emit changed();
}
void LyricAppearance::setEnableSpring(bool value)
{
    const auto normalized = value;
    if (m_enableSpring == normalized)
        return;
    m_enableSpring = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableSpring, normalized);
    emit changed();
}
void LyricAppearance::setHighRefreshRate(bool value)
{
    const auto normalized = value;
    if (m_highRefreshRate == normalized)
        return;
    m_highRefreshRate = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceHighRefreshRate, normalized);
    emit changed();
}
void LyricAppearance::setEnableBlur(bool value)
{
    const auto normalized = value;
    if (m_enableBlur == normalized)
        return;
    m_enableBlur = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableBlur, normalized);
    emit changed();
}
void LyricAppearance::setEnableScale(bool value)
{
    const auto normalized = value;
    if (m_enableScale == normalized)
        return;
    m_enableScale = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceEnableScale, normalized);
    emit changed();
}
void LyricAppearance::setHidePassedLines(bool value)
{
    const auto normalized = value;
    if (m_hidePassedLines == normalized)
        return;
    m_hidePassedLines = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceHidePassedLines, normalized);
    emit changed();
}
void LyricAppearance::setWordFadeWidth(double value)
{
    if (!std::isfinite(value))
        return;
    const auto normalized = qBound(.05, value, 1.);
    if (m_wordFadeWidth == normalized)
        return;
    m_wordFadeWidth = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceWordFadeWidth, normalized);
    emit changed();
}
void LyricAppearance::setDynamicAlbumCover(bool value)
{
    const auto normalized = value;
    if (m_dynamicAlbumCover == normalized)
        return;
    m_dynamicAlbumCover = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceDynamicAlbumCover, normalized);
    emit changed();
}
void LyricAppearance::setTextColor(const QString &value)
{
    if (!value.isEmpty() && !QColor(value).isValid())
        return;
    const auto normalized = value;
    if (m_textColor == normalized)
        return;
    m_textColor = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceTextColor, normalized);
    emit changed();
}
void LyricAppearance::setUseCoverColor(bool value)
{
    const auto normalized = value;
    if (m_useCoverColor == normalized)
        return;
    m_useCoverColor = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceUseCoverColor, normalized);
    emit changed();
}
void LyricAppearance::setFontScale(double value)
{
    if (!std::isfinite(value))
        return;
    const auto normalized = qBound(.7, value, 1.4);
    if (m_fontScale == normalized)
        return;
    m_fontScale = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceFontScale, normalized);
    emit changed();
}
void LyricAppearance::setFontWeight(int value)
{
    const auto normalized = qBound(100, qRound(value / 100.) * 100, 900);
    if (m_fontWeight == normalized)
        return;
    m_fontWeight = normalized;
    m_settings.setValue(EchoMusic::SettingsKeys::Lyrics::AppearanceFontWeight, normalized);
    emit changed();
}
void LyricAppearance::setBackgroundStyle(const QString &style)
{
    if (!isBackgroundStyle(style) || style == m_backgroundStyle)
        return;
    m_backgroundStyle = style;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceBackgroundStyle, style);
    emit changed();
}
void LyricAppearance::setBackgroundFps(int fps)
{
    if (!isBackgroundFps(fps) || m_backgroundFps == fps)
        return;
    m_backgroundFps = fps;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceBackgroundFps, fps);
    emit changed();
}
void LyricAppearance::setFreezeOnPause(bool enabled)
{
    if (m_freezeOnPause == enabled)
        return;
    m_freezeOnPause = enabled;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceFreezeOnPause, enabled);
    emit changed();
}
void LyricAppearance::setBassPulse(bool enabled)
{
    if (m_bassPulse == enabled)
        return;
    m_bassPulse = enabled;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceBassPulse, enabled);
    emit changed();
}
void LyricAppearance::setFullCoverDynamic(bool enabled)
{
    if (m_fullCoverDynamic == enabled)
        return;
    m_fullCoverDynamic = enabled;
    m_settings.setValue(SettingsKeys::Lyrics::FullCoverDynamic, enabled);
    emit changed();
}
void LyricAppearance::setFullCoverOpaque(bool enabled)
{
    if (m_fullCoverOpaque == enabled)
        return;
    m_fullCoverOpaque = enabled;
    m_settings.setValue(SettingsKeys::Lyrics::FullCoverOpaque, enabled);
    emit changed();
}
void LyricAppearance::setFullCoverAutoTrim(bool enabled)
{
    if (m_fullCoverAutoTrim == enabled)
        return;
    m_fullCoverAutoTrim = enabled;
    m_settings.setValue(SettingsKeys::Lyrics::FullCoverAutoTrim, enabled);
    emit changed();
}
void LyricAppearance::setSecondaryColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_secondaryColor == value)
        return;
    m_secondaryColor = value;
    m_settings.setValue(SettingsKeys::Lyrics::PageSecondaryColor, value);
    emit changed();
}
void LyricAppearance::setSecondaryFollowCoverColor(bool value)
{
    if (m_secondaryFollowCoverColor == value)
        return;
    m_secondaryFollowCoverColor = value;
    m_settings.setValue(SettingsKeys::Lyrics::PageSecondaryFollowCoverColor, value);
    emit changed();
}

void LyricAppearance::setSecondaryTextColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_secondaryTextColor == value)
        return;
    m_secondaryTextColor = value;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceSecondaryTextColor, value);
    emit changed();
}
void LyricAppearance::setSecondaryUseCoverColor(bool value)
{
    if (m_secondaryUseCoverColor == value)
        return;
    m_secondaryUseCoverColor = value;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceSecondaryUseCoverColor, value);
    emit changed();
}
} // namespace EchoMusic
