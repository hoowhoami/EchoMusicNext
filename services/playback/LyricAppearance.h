#pragma once
#include <QObject>
#include "SettingsStore.h"
#include "LyricPortraitAppearance.h"
#include "LyricSimpleAppearance.h"
namespace EchoMusic
{
/// GUI-thread, application-owned global and cover lyric preferences, with an
/// independent portrait and lyrics-only children. No mutable QML preference copy.
///
/// Explicit skin colors take priority over explicit global colors, per slot.
/// Each view resolves its own defaults when neither layer is configured.
/// Selecting the cover skin's default ink is an explicit skin color, so it
/// can override a customized global color without clearing that global slot.
class LyricAppearance final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString secondaryTextColor READ secondaryTextColor WRITE setSecondaryTextColor NOTIFY
                   changed)
    Q_PROPERTY(bool secondaryUseCoverColor READ secondaryUseCoverColor WRITE
                   setSecondaryUseCoverColor NOTIFY changed)
    Q_PROPERTY(QString secondaryColor READ secondaryColor WRITE setSecondaryColor NOTIFY changed)
    Q_PROPERTY(bool secondaryFollowCoverColor READ secondaryFollowCoverColor WRITE
                   setSecondaryFollowCoverColor NOTIFY changed)
    Q_PROPERTY(QString skinKey READ skinKey CONSTANT)
    Q_PROPERTY(EchoMusic::LyricPortraitAppearance *portrait READ portrait CONSTANT)
    Q_PROPERTY(EchoMusic::LyricSimpleAppearance *simple READ simple CONSTANT)
    Q_PROPERTY(bool customized READ customized NOTIFY changed)
    Q_PROPERTY(QString wallHorizontalKey READ wallHorizontalKey WRITE setWallHorizontalKey NOTIFY
                   wallInputChanged)
    Q_PROPERTY(QString wallVerticalKey READ wallVerticalKey WRITE setWallVerticalKey NOTIFY
                   wallInputChanged)
    Q_PROPERTY(bool wallClickPlay READ wallClickPlay WRITE setWallClickPlay NOTIFY wallInputChanged)
    Q_PROPERTY(QString wallSource READ wallSource WRITE setWallSource NOTIFY wallChanged)
    Q_PROPERTY(QString wallImages READ wallImages WRITE setWallImages NOTIFY wallChanged)
    Q_PROPERTY(bool fullCoverCustomized READ fullCoverCustomized NOTIFY changed)
    Q_PROPERTY(bool fullCoverDynamic READ fullCoverDynamic WRITE setFullCoverDynamic NOTIFY changed)
    Q_PROPERTY(bool fullCoverOpaque READ fullCoverOpaque WRITE setFullCoverOpaque NOTIFY changed)
    Q_PROPERTY(double alignPosition READ alignPosition WRITE setAlignPosition NOTIFY changed)
    Q_PROPERTY(bool enableSpring READ enableSpring WRITE setEnableSpring NOTIFY changed)
    Q_PROPERTY(bool highRefreshRate READ highRefreshRate WRITE setHighRefreshRate NOTIFY changed)
    Q_PROPERTY(bool enableBlur READ enableBlur WRITE setEnableBlur NOTIFY changed)
    Q_PROPERTY(bool enableScale READ enableScale WRITE setEnableScale NOTIFY changed)
    Q_PROPERTY(bool hidePassedLines READ hidePassedLines WRITE setHidePassedLines NOTIFY changed)
    Q_PROPERTY(double wordFadeWidth READ wordFadeWidth WRITE setWordFadeWidth NOTIFY changed)
    Q_PROPERTY(
        bool dynamicAlbumCover READ dynamicAlbumCover WRITE setDynamicAlbumCover NOTIFY changed)
    Q_PROPERTY(QString textColor READ textColor WRITE setTextColor NOTIFY changed)
    Q_PROPERTY(bool useCoverColor READ useCoverColor WRITE setUseCoverColor NOTIFY changed)
    Q_PROPERTY(double fontScale READ fontScale WRITE setFontScale NOTIFY changed)
    Q_PROPERTY(int fontWeight READ fontWeight WRITE setFontWeight NOTIFY changed)
    Q_PROPERTY(QString backgroundStyle READ backgroundStyle WRITE setBackgroundStyle NOTIFY changed)
    Q_PROPERTY(int backgroundFps READ backgroundFps WRITE setBackgroundFps NOTIFY changed)
    Q_PROPERTY(bool freezeOnPause READ freezeOnPause WRITE setFreezeOnPause NOTIFY changed)
    Q_PROPERTY(bool bassPulse READ bassPulse WRITE setBassPulse NOTIFY changed)
    Q_PROPERTY(
        bool fullCoverAutoTrim READ fullCoverAutoTrim WRITE setFullCoverAutoTrim NOTIFY changed)
    Q_PROPERTY(bool dynamicBackground READ dynamicBackground NOTIFY changed)
    Q_PROPERTY(QString playedColor READ playedColor WRITE setPlayedColor NOTIFY changed)
    Q_PROPERTY(QString unplayedColor READ unplayedColor WRITE setUnplayedColor NOTIFY changed)
    Q_PROPERTY(bool followCoverColor READ followCoverColor WRITE setFollowCoverColor NOTIFY changed)
    Q_PROPERTY(bool unplayedFollowCoverColor READ unplayedFollowCoverColor WRITE
                   setUnplayedFollowCoverColor NOTIFY changed)
    Q_PROPERTY(
        QString unplayedTextColor READ unplayedTextColor WRITE setUnplayedTextColor NOTIFY changed)
    Q_PROPERTY(bool unplayedUseCoverColor READ unplayedUseCoverColor WRITE setUnplayedUseCoverColor
                   NOTIFY changed)
public:
    QString secondaryTextColor() const
    {
        return m_secondaryTextColor;
    }
    bool secondaryUseCoverColor() const
    {
        return m_secondaryUseCoverColor;
    }
    void setSecondaryTextColor(const QString &value);
    void setSecondaryUseCoverColor(bool value);
    QString secondaryColor() const
    {
        return m_secondaryColor;
    }
    bool secondaryFollowCoverColor() const
    {
        return m_secondaryFollowCoverColor;
    }
    void setSecondaryColor(const QString &value);
    void setSecondaryFollowCoverColor(bool value);
    LyricSimpleAppearance *simple()
    {
        return &m_simple;
    }
    LyricPortraitAppearance *portrait()
    {
        return &m_portrait;
    }
    QString playedColor() const
    {
        return m_playedColor;
    }
    QString unplayedColor() const
    {
        return m_unplayedColor;
    }
    bool followCoverColor() const
    {
        return m_followCoverColor;
    }
    bool unplayedFollowCoverColor() const
    {
        return m_unplayedFollowCoverColor;
    }
    QString unplayedTextColor() const
    {
        return m_unplayedTextColor;
    }
    bool unplayedUseCoverColor() const
    {
        return m_unplayedUseCoverColor;
    }
    void setPlayedColor(const QString &);
    void setUnplayedColor(const QString &);
    void setFollowCoverColor(bool);
    void setUnplayedFollowCoverColor(bool);
    void setUnplayedTextColor(const QString &);
    void setUnplayedUseCoverColor(bool);
    Q_INVOKABLE void resetColors();
    Q_INVOKABLE void resetSkinColors();
    explicit LyricAppearance(EchoMusic::SettingsStore &settings, QObject *parent = nullptr);
    QString skinKey() const
    {
        return QStringLiteral("cover");
    }
    bool customized() const;
    Q_INVOKABLE void resetSkin();
    QString wallSource() const
    {
        return m_wallSource;
    }
    QString wallImages() const
    {
        return m_wallImages;
    }
    QString wallHorizontalKey() const
    {
        return m_wallHorizontalKey;
    }
    QString wallVerticalKey() const
    {
        return m_wallVerticalKey;
    }
    void setWallHorizontalKey(const QString &key);
    void setWallVerticalKey(const QString &key);
    bool wallClickPlay() const
    {
        return m_wallClickPlay;
    }
    void setWallClickPlay(bool enabled);
    void setWallSource(const QString &);
    void setWallImages(const QString &);
    bool fullCoverCustomized() const;
    Q_INVOKABLE void resetFullCover();
    double alignPosition() const
    {
        return m_alignPosition;
    }
    void setAlignPosition(double value);
    bool enableSpring() const
    {
        return m_enableSpring;
    }
    void setEnableSpring(bool value);
    bool highRefreshRate() const
    {
        return m_highRefreshRate;
    }
    void setHighRefreshRate(bool value);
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
    double wordFadeWidth() const
    {
        return m_wordFadeWidth;
    }
    void setWordFadeWidth(double value);
    bool dynamicAlbumCover() const
    {
        return m_dynamicAlbumCover;
    }
    void setDynamicAlbumCover(bool value);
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
    double fontScale() const
    {
        return m_fontScale;
    }
    void setFontScale(double value);
    int fontWeight() const
    {
        return m_fontWeight;
    }
    void setFontWeight(int value);
    QString backgroundStyle() const
    {
        return m_backgroundStyle;
    }
    void setBackgroundStyle(const QString &style);
    int backgroundFps() const
    {
        return m_backgroundFps;
    }
    void setBackgroundFps(int fps);
    bool freezeOnPause() const
    {
        return m_freezeOnPause;
    }
    void setFreezeOnPause(bool enabled);
    bool bassPulse() const
    {
        return m_bassPulse;
    }
    void setBassPulse(bool enabled);
    bool fullCoverDynamic() const
    {
        return m_fullCoverDynamic;
    }
    void setFullCoverDynamic(bool enabled);
    bool fullCoverOpaque() const
    {
        return m_fullCoverOpaque;
    }
    void setFullCoverOpaque(bool enabled);
    bool fullCoverAutoTrim() const
    {
        return m_fullCoverAutoTrim;
    }
    void setFullCoverAutoTrim(bool enabled);
    bool dynamicBackground() const
    {
        return m_backgroundStyle != "solid" && m_backgroundStyle != "mesh" &&
               m_backgroundStyle != "soft";
    }
signals:
    void wallChanged();
    void wallInputChanged();
    void changed();

private:
    QString m_secondaryTextColor;
    bool m_secondaryUseCoverColor = false;
    QString m_secondaryColor;
    bool m_secondaryFollowCoverColor = false;
    EchoMusic::SettingsStore &m_settings;
    LyricPortraitAppearance m_portrait;
    LyricSimpleAppearance m_simple;
    QString m_playedColor, m_unplayedColor;
    bool m_followCoverColor = false, m_unplayedFollowCoverColor = false;
    QString m_unplayedTextColor;
    bool m_unplayedUseCoverColor = false;
    double m_alignPosition = 0.5;
    bool m_enableSpring = true;
    bool m_highRefreshRate = false;
    bool m_enableBlur = true;
    bool m_enableScale = true;
    bool m_hidePassedLines = false;
    double m_wordFadeWidth = 0.5;
    bool m_dynamicAlbumCover = false;
    QString m_textColor = {};
    bool m_useCoverColor = false;
    double m_fontScale = 1.;
    int m_fontWeight = 900;
    QString m_backgroundStyle = QStringLiteral("solid");
    int m_backgroundFps = 60;
    bool m_freezeOnPause = false;
    bool m_bassPulse = false;
    bool sharedCoverCustomized() const;
    void resetSharedCover();
    void setWallKey(const QString &key, QString &axis, QString &other);
    QString m_wallHorizontalKey = QStringLiteral("shift");
    QString m_wallVerticalKey = QStringLiteral("ctrl");
    bool m_wallClickPlay = false;
    QString m_wallSource = QStringLiteral("queue");
    QString m_wallImages = QStringLiteral("mixed");
    bool m_fullCoverDynamic = true;
    bool m_fullCoverOpaque = true;
    bool m_fullCoverAutoTrim = true;
};
} // namespace EchoMusic
