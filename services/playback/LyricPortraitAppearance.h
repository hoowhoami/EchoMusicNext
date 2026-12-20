#pragma once
#include "LyricSkinStyle.h"
#include "SettingsStore.h"
namespace EchoMusic
{
/// Independent portrait skin settings; global lyric preferences stay in LyricAppearance.
class LyricPortraitAppearance final : public LyricSkinStyle
{
    Q_OBJECT
    Q_PROPERTY(int backdropOpacity READ backdropOpacity WRITE setBackdropOpacity NOTIFY changed)
    Q_PROPERTY(bool carouselEnabled READ carouselEnabled WRITE setCarouselEnabled NOTIFY changed)
    Q_PROPERTY(int carouselInterval READ carouselInterval WRITE setCarouselInterval NOTIFY changed)
    Q_PROPERTY(bool fallbackCover READ fallbackCover WRITE setFallbackCover NOTIFY changed)
    Q_PROPERTY(bool autoCollapse READ autoCollapse WRITE setAutoCollapse NOTIFY changed)
    Q_PROPERTY(int collapseDelay READ collapseDelay WRITE setCollapseDelay NOTIFY changed)
    Q_PROPERTY(bool hideControls READ hideControls WRITE setHideControls NOTIFY changed)
public:
    explicit LyricPortraitAppearance(EchoMusic::SettingsStore &settings, QObject *parent = nullptr);
    int backdropOpacity() const
    {
        return m_backdropOpacity;
    }
    void setBackdropOpacity(int value);
    bool carouselEnabled() const
    {
        return m_carouselEnabled;
    }
    void setCarouselEnabled(bool value);
    int carouselInterval() const
    {
        return m_carouselInterval;
    }
    void setCarouselInterval(int value);
    bool fallbackCover() const
    {
        return m_fallbackCover;
    }
    void setFallbackCover(bool value);
    bool autoCollapse() const
    {
        return m_autoCollapse;
    }
    void setAutoCollapse(bool value);
    int collapseDelay() const
    {
        return m_collapseDelay;
    }
    void setCollapseDelay(int value);
    bool hideControls() const
    {
        return m_hideControls;
    }
    void setHideControls(bool value);
    bool customized() const override;
    Q_INVOKABLE void reset();

private:
    int m_backdropOpacity = 50;
    bool m_carouselEnabled = true;
    int m_carouselInterval = 15;
    bool m_fallbackCover = false;
    bool m_autoCollapse = true;
    int m_collapseDelay = 5;
    bool m_hideControls = false;
};
} // namespace EchoMusic
