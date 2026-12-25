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
void LyricAppearance::setKtvVideoEnabled(bool value)
{
    if (m_ktvVideoEnabled == value)
        return;
    m_ktvVideoEnabled = value;
    m_settings.setValue(SettingsKeys::Lyrics::KtvVideo, value);
    emit ktvVideoChanged();
}
void LyricAppearance::setKtvVideoFit(bool value)
{
    if (m_ktvVideoFit == value)
        return;
    m_ktvVideoFit = value;
    m_settings.setValue(SettingsKeys::Lyrics::KtvVideoFit, value);
    emit ktvVideoFitChanged();
}
void LyricAppearance::setKtvQuality(int value)
{
    if (value < 1 || value > 4 || value == m_ktvQuality)
        return;
    m_ktvQuality = value;
    m_settings.setValue(SettingsKeys::Lyrics::KtvQuality, value);
    emit ktvVideoChanged();
}
LyricAppearance::LyricAppearance(EchoMusic::SettingsStore &settings, QObject *parent)
    : LyricSkinStyle(settings, Layout::Cover, parent),
      m_fullCoverStyle(settings, Layout::FullCover, this),
      m_wallStyle(settings, Layout::PhotoWall, this), m_portrait(settings, this),
      m_simple(settings, Layout::Simple, this), m_ktv(settings, Layout::Ktv, this)
{
    connect(&m_fullCoverStyle, &LyricSkinStyle::changed, this, &LyricAppearance::changed);
    setKtvVideoEnabled(settings.value(SettingsKeys::Lyrics::KtvVideo, true).toBool());
    m_ktvVideoFit = settings.value(SettingsKeys::Lyrics::KtvVideoFit, false).toBool();
    setKtvQuality(settings.value(SettingsKeys::Lyrics::KtvQuality, 2).toInt());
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
    setCoverInteraction(
        settings.value(SettingsKeys::Lyrics::AppearanceCoverInteraction, false).toBool());
    setDynamicAlbumCover(
        settings.value(EchoMusic::SettingsKeys::Lyrics::AppearanceDynamicAlbumCover, false)
            .toBool());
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
void LyricAppearance::resetColors()
{
    setSecondaryColor("");
    setSecondaryFollowCoverColor(false);
    setPlayedColor("");
    setUnplayedColor("");
    setFollowCoverColor(false);
    setUnplayedFollowCoverColor(false);
}
bool LyricAppearance::customized() const
{
    return LyricSkinStyle::customized() || m_dynamicAlbumCover || m_coverInteraction;
}
bool LyricAppearance::fullCoverCustomized() const
{
    return m_fullCoverStyle.customized() || !m_fullCoverDynamic || !m_fullCoverOpaque ||
           !m_fullCoverAutoTrim;
}
void LyricAppearance::resetSkin()
{
    LyricSkinStyle::resetSkin();
    setDynamicAlbumCover(false);
    setCoverInteraction(false);
}
void LyricAppearance::resetFullCover()
{
    m_fullCoverStyle.resetSkin();
    setFullCoverAutoTrim(true);
    setFullCoverDynamic(true);
    setFullCoverOpaque(true);
}
void LyricAppearance::setCoverInteraction(bool value)
{
    if (m_coverInteraction == value)
        return;
    m_coverInteraction = value;
    m_settings.setValue(SettingsKeys::Lyrics::AppearanceCoverInteraction, value);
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

} // namespace EchoMusic
