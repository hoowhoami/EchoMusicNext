#pragma once
#include "LyricTypography.h"
#include "SettingsStore.h"
namespace EchoMusic
{
/// One persistent style per playback skin. Empty color slots defer to global
/// preferences. The KTV duet has no scrolling-list controls.
class LyricSkinStyle : public LyricTypography
{
    Q_OBJECT
    Q_PROPERTY(QString textColor READ textColor WRITE setTextColor NOTIFY changed)
    Q_PROPERTY(bool useCoverColor READ useCoverColor WRITE setUseCoverColor NOTIFY changed)
    Q_PROPERTY(
        QString unplayedTextColor READ unplayedTextColor WRITE setUnplayedTextColor NOTIFY changed)
    Q_PROPERTY(bool unplayedUseCoverColor READ unplayedUseCoverColor WRITE setUnplayedUseCoverColor
                   NOTIFY changed)
    Q_PROPERTY(QString secondaryTextColor READ secondaryTextColor WRITE setSecondaryTextColor NOTIFY
                   changed)
    Q_PROPERTY(bool secondaryUseCoverColor READ secondaryUseCoverColor WRITE
                   setSecondaryUseCoverColor NOTIFY changed)
    Q_PROPERTY(bool highRefreshRate READ highRefreshRate WRITE setHighRefreshRate NOTIFY changed)
    Q_PROPERTY(double wordFadeWidth READ wordFadeWidth WRITE setWordFadeWidth NOTIFY changed)
    Q_PROPERTY(bool enableSpring READ enableSpring WRITE setEnableSpring NOTIFY changed)
    Q_PROPERTY(bool enableBlur READ enableBlur WRITE setEnableBlur NOTIFY changed)
    Q_PROPERTY(bool enableScale READ enableScale WRITE setEnableScale NOTIFY changed)
    Q_PROPERTY(bool hidePassedLines READ hidePassedLines WRITE setHidePassedLines NOTIFY changed)
    Q_PROPERTY(double alignPosition READ alignPosition WRITE setAlignPosition NOTIFY changed)
    Q_PROPERTY(bool autoCollapse READ autoCollapse WRITE setAutoCollapse NOTIFY changed)
    Q_PROPERTY(int collapseDelay READ collapseDelay WRITE setCollapseDelay NOTIFY changed)
    Q_PROPERTY(bool customized READ customized NOTIFY changed)
public:
    LyricSkinStyle(SettingsStore &settings, Layout layout, QObject *parent);
    virtual bool customized() const;
    Q_INVOKABLE virtual void resetSkin();
    Q_INVOKABLE void resetSkinColors();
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
    QString textColor() const
    {
        return m_textColor;
    }
    void setTextColor(const QString &value);
    bool useCoverColor() const
    {
        return m_useCoverColor;
    }
    void setUseCoverColor(bool value);
    QString unplayedTextColor() const
    {
        return m_unplayedTextColor;
    }
    void setUnplayedTextColor(const QString &value);
    bool unplayedUseCoverColor() const
    {
        return m_unplayedUseCoverColor;
    }
    void setUnplayedUseCoverColor(bool value);
    QString secondaryTextColor() const
    {
        return m_secondaryTextColor;
    }
    void setSecondaryTextColor(const QString &value);
    bool secondaryUseCoverColor() const
    {
        return m_secondaryUseCoverColor;
    }
    void setSecondaryUseCoverColor(bool value);
    bool highRefreshRate() const
    {
        return m_highRefreshRate;
    }
    void setHighRefreshRate(bool value);
    double wordFadeWidth() const
    {
        return m_wordFadeWidth;
    }
    void setWordFadeWidth(double value);
    bool enableSpring() const
    {
        return m_enableSpring;
    }
    void setEnableSpring(bool value);
    bool enableBlur() const
    {
        return m_enableBlur;
    }
    void setEnableBlur(bool value);
    bool enableScale() const
    {
        return m_enableScale;
    }
    void setEnableScale(bool value);
    bool hidePassedLines() const
    {
        return m_hidePassedLines;
    }
    void setHidePassedLines(bool value);
    double alignPosition() const
    {
        return m_alignPosition;
    }
    void setAlignPosition(double value);
signals:
    void changed();

private:
    struct Keys
    {
        QLatin1StringView autoCollapse{}, collapseDelay{};
        QLatin1StringView textColor{};
        QLatin1StringView useCoverColor{};
        QLatin1StringView unplayedTextColor{};
        QLatin1StringView unplayedUseCoverColor{};
        QLatin1StringView secondaryTextColor{};
        QLatin1StringView secondaryUseCoverColor{};
        QLatin1StringView highRefreshRate{};
        QLatin1StringView wordFadeWidth{};
        QLatin1StringView enableSpring{};
        QLatin1StringView enableBlur{};
        QLatin1StringView enableScale{};
        QLatin1StringView hidePassedLines{};
        QLatin1StringView alignPosition{};
        double defaultPosition = .5;
        double defaultFade = .5;
    };
    static Keys keysFor(Layout layout);
    const Keys m_keys;
    QString m_textColor = QString();
    bool m_useCoverColor = false;
    QString m_unplayedTextColor = QString();
    bool m_unplayedUseCoverColor = false;
    QString m_secondaryTextColor = QString();
    bool m_secondaryUseCoverColor = false;
    bool m_autoCollapse = false;
    int m_collapseDelay = 5;
    bool m_highRefreshRate = false;
    double m_wordFadeWidth = .5;
    bool m_enableSpring = true;
    bool m_enableBlur = true;
    bool m_enableScale = true;
    bool m_hidePassedLines = false;
    double m_alignPosition = .5;
};
} // namespace EchoMusic
