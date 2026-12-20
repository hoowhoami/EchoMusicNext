#include "LyricPortraitAppearance.h"
#include "SettingsKeys.h"
#include <QColor>
#include <cmath>
namespace EchoMusic
{
LyricPortraitAppearance::LyricPortraitAppearance(EchoMusic::SettingsStore &settings,
                                                 QObject *parent)
    : LyricSkinStyle(settings, Layout::Portrait, parent)
{
    setBackdropOpacity(settings.value(SettingsKeys::Lyrics::PortraitBackdropOpacity, 50).toInt());
    setCarouselEnabled(
        settings.value(SettingsKeys::Lyrics::PortraitCarouselEnabled, true).toBool());
    setCarouselInterval(settings.value(SettingsKeys::Lyrics::PortraitCarouselInterval, 15).toInt());
    setFallbackCover(settings.value(SettingsKeys::Lyrics::PortraitFallbackCover, false).toBool());
    setAutoCollapse(settings.value(SettingsKeys::Lyrics::PortraitAutoCollapse, true).toBool());
    setCollapseDelay(settings.value(SettingsKeys::Lyrics::PortraitCollapseDelay, 5).toInt());
    setHideControls(settings.value(SettingsKeys::Lyrics::PortraitHideControls, false).toBool());
}
void LyricPortraitAppearance::setBackdropOpacity(int value)
{
    const auto normalized = qBound(10, value, 100);
    if (m_backdropOpacity == normalized)
        return;
    m_backdropOpacity = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitBackdropOpacity, normalized);
    emit changed();
}
void LyricPortraitAppearance::setCarouselEnabled(bool value)
{
    const auto normalized = value;
    if (m_carouselEnabled == normalized)
        return;
    m_carouselEnabled = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitCarouselEnabled, normalized);
    emit changed();
}
void LyricPortraitAppearance::setCarouselInterval(int value)
{
    const auto normalized = qBound(5, value, 60);
    if (m_carouselInterval == normalized)
        return;
    m_carouselInterval = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitCarouselInterval, normalized);
    emit changed();
}
void LyricPortraitAppearance::setFallbackCover(bool value)
{
    const auto normalized = value;
    if (m_fallbackCover == normalized)
        return;
    m_fallbackCover = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitFallbackCover, normalized);
    emit changed();
}
void LyricPortraitAppearance::setAutoCollapse(bool value)
{
    const auto normalized = value;
    if (m_autoCollapse == normalized)
        return;
    m_autoCollapse = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitAutoCollapse, normalized);
    emit changed();
}
void LyricPortraitAppearance::setCollapseDelay(int value)
{
    const auto normalized = qBound(5, value, 60);
    if (m_collapseDelay == normalized)
        return;
    m_collapseDelay = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitCollapseDelay, normalized);
    emit changed();
}
void LyricPortraitAppearance::setHideControls(bool value)
{
    const auto normalized = value;
    if (m_hideControls == normalized)
        return;
    m_hideControls = normalized;
    m_settings.setValue(SettingsKeys::Lyrics::PortraitHideControls, normalized);
    emit changed();
}
bool LyricPortraitAppearance::customized() const
{
    return LyricSkinStyle::customized() || m_backdropOpacity != 50 || !m_carouselEnabled ||
           m_carouselInterval != 15 || m_fallbackCover || !m_autoCollapse || m_collapseDelay != 5 ||
           m_hideControls;
}
void LyricPortraitAppearance::reset()
{
    resetSkin();
    setBackdropOpacity(50);
    setCarouselEnabled(true);
    setCarouselInterval(15);
    setFallbackCover(false);
    setAutoCollapse(true);
    setCollapseDelay(5);
    setHideControls(false);
}
} // namespace EchoMusic
