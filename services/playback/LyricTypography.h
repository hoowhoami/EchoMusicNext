#pragma once
#include <QObject>
#include <QLatin1StringView>
namespace EchoMusic
{
class SettingsStore;
/// GUI-thread typography preferences for a single native playback skin.
/// Each view, settings panel and plugin domain uses the same persistent owner.
class LyricTypography : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double fontScale READ fontScale WRITE setFontScale NOTIFY typographyChanged)
    Q_PROPERTY(int fontWeight READ fontWeight WRITE setFontWeight NOTIFY typographyChanged)
    Q_PROPERTY(double lineSpacingScale READ lineSpacingScale WRITE setLineSpacingScale NOTIFY
                   typographyChanged)
    Q_PROPERTY(double secondarySpacingScale READ secondarySpacingScale WRITE
                   setSecondarySpacingScale NOTIFY typographyChanged)
    Q_PROPERTY(bool typographyCustomized READ typographyCustomized NOTIFY typographyChanged)
public:
    enum class Layout
    {
        Cover,
        FullCover,
        Simple,
        Portrait,
        PhotoWall,
        Ktv
    };
    LyricTypography(SettingsStore &settings, Layout layout, QObject *parent);
    static constexpr double minimumLine = .5;
    static constexpr double minimumSecondary = 0.;
    static constexpr double maximumSpacing = 2.;
    double fontScale() const
    {
        return m_fontScale;
    }
    int fontWeight() const
    {
        return m_fontWeight;
    }
    double lineSpacingScale() const
    {
        return m_line;
    }
    double secondarySpacingScale() const
    {
        return m_secondary;
    }
    void setFontScale(double value);
    void setFontWeight(int value);
    void setLineSpacingScale(double value);
    void setSecondarySpacingScale(double value);
    bool typographyCustomized() const;
    Q_INVOKABLE void resetTypography();
signals:
    void typographyChanged();

protected:
    SettingsStore &m_settings;

private:
    struct Keys
    {
        QLatin1StringView scale, weight, line, secondary;
        int defaultWeight = 900;
    };
    static Keys keysFor(Layout layout);
    void saveSpacing(QLatin1StringView key, double &current, double value, double minimum);
    const Keys m_typographyKeys;
    double m_fontScale = 1.;
    int m_fontWeight;
    double m_line = 1., m_secondary = 1.;
};
} // namespace EchoMusic
