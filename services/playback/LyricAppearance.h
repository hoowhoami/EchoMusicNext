#pragma once
#include "SettingsStore.h"
#include "LyricPortraitAppearance.h"
#include "LyricSkinStyle.h"
namespace EchoMusic
{
/// Global lyric preferences and the ordinary cover style. Other skins have independent owners.
///
/// Explicit skin colors take priority over explicit global colors, per slot.
/// Each view resolves its own defaults when neither layer is configured.
/// Selecting the cover skin's default ink is an explicit skin color, so it
/// can override a customized global color without clearing that global slot.
class LyricAppearance final : public LyricSkinStyle
{
    Q_OBJECT
    Q_PROPERTY(EchoMusic::LyricSkinStyle *fullCoverStyle READ fullCoverStyle CONSTANT)
    Q_PROPERTY(EchoMusic::LyricSkinStyle *wallStyle READ wallStyle CONSTANT)
    Q_PROPERTY(QString secondaryColor READ secondaryColor WRITE setSecondaryColor NOTIFY changed)
    Q_PROPERTY(bool secondaryFollowCoverColor READ secondaryFollowCoverColor WRITE
                   setSecondaryFollowCoverColor NOTIFY changed)
    Q_PROPERTY(QString skinKey READ skinKey CONSTANT)
    Q_PROPERTY(EchoMusic::LyricPortraitAppearance *portrait READ portrait CONSTANT)
    Q_PROPERTY(
        bool ktvVideoEnabled READ ktvVideoEnabled WRITE setKtvVideoEnabled NOTIFY ktvVideoChanged)
    Q_PROPERTY(int ktvQuality READ ktvQuality WRITE setKtvQuality NOTIFY ktvVideoChanged)
    Q_PROPERTY(bool ktvVideoFit READ ktvVideoFit WRITE setKtvVideoFit NOTIFY ktvVideoFitChanged)
    Q_PROPERTY(EchoMusic::LyricSkinStyle *ktv READ ktv CONSTANT)
    Q_PROPERTY(EchoMusic::LyricSkinStyle *simple READ simple CONSTANT)
    Q_PROPERTY(QString wallQuality READ wallQuality WRITE setWallQuality NOTIFY wallInputChanged)
    Q_PROPERTY(qreal wallSpeed READ wallSpeed WRITE setWallSpeed NOTIFY wallInputChanged)
    Q_PROPERTY(
        qreal wallCardScale READ wallCardScale WRITE setWallCardScale NOTIFY wallInputChanged)
    Q_PROPERTY(qreal wallLift READ wallLift WRITE setWallLift NOTIFY wallInputChanged)
    Q_PROPERTY(QString wallSource READ wallSource WRITE setWallSource NOTIFY wallChanged)
    Q_PROPERTY(QString wallImages READ wallImages WRITE setWallImages NOTIFY wallChanged)
    Q_PROPERTY(bool fullCoverCustomized READ fullCoverCustomized NOTIFY changed)
    Q_PROPERTY(bool fullCoverDynamic READ fullCoverDynamic WRITE setFullCoverDynamic NOTIFY changed)
    Q_PROPERTY(bool fullCoverOpaque READ fullCoverOpaque WRITE setFullCoverOpaque NOTIFY changed)
    Q_PROPERTY(
        bool dynamicAlbumCover READ dynamicAlbumCover WRITE setDynamicAlbumCover NOTIFY changed)
    Q_PROPERTY(bool coverInteraction READ coverInteraction WRITE setCoverInteraction NOTIFY changed)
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
public:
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
    bool ktvVideoEnabled() const
    {
        return m_ktvVideoEnabled;
    }
    int ktvQuality() const
    {
        return m_ktvQuality;
    }
    bool ktvVideoFit() const
    {
        return m_ktvVideoFit;
    }
    void setKtvVideoFit(bool value);
    void setKtvVideoEnabled(bool value);
    void setKtvQuality(int value);
    LyricSkinStyle *fullCoverStyle()
    {
        return &m_fullCoverStyle;
    }
    LyricSkinStyle *wallStyle()
    {
        return &m_wallStyle;
    }
    LyricSkinStyle *ktv()
    {
        return &m_ktv;
    }
    LyricSkinStyle *simple()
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
    void setPlayedColor(const QString &);
    void setUnplayedColor(const QString &);
    void setFollowCoverColor(bool);
    void setUnplayedFollowCoverColor(bool);
    Q_INVOKABLE void resetColors();
    explicit LyricAppearance(EchoMusic::SettingsStore &settings, QObject *parent = nullptr);
    QString skinKey() const
    {
        return QStringLiteral("cover");
    }
    bool customized() const override;
    void resetSkin() override;
    QString wallSource() const
    {
        return m_wallSource;
    }
    QString wallImages() const
    {
        return m_wallImages;
    }
    QString wallQuality() const
    {
        return m_wallQuality;
    }
    void setWallQuality(QString value);
    qreal wallSpeed() const
    {
        return m_wallSpeed;
    }
    void setWallSpeed(qreal value);
    qreal wallCardScale() const
    {
        return m_wallCardScale;
    }
    void setWallCardScale(qreal value);
    qreal wallLift() const
    {
        return m_wallLift;
    }
    void setWallLift(qreal value);
    void setWallSource(const QString &);
    void setWallImages(const QString &);
    bool fullCoverCustomized() const;
    Q_INVOKABLE void resetFullCover();
    bool coverInteraction() const
    {
        return m_coverInteraction;
    }
    void setCoverInteraction(bool value);
    bool dynamicAlbumCover() const
    {
        return m_dynamicAlbumCover;
    }
    void setDynamicAlbumCover(bool value);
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
    void ktvVideoChanged();
    void ktvVideoFitChanged();
    void wallChanged();
    void wallInputChanged();

private:
    QString m_secondaryColor;
    bool m_secondaryFollowCoverColor = false;
    LyricSkinStyle m_fullCoverStyle, m_wallStyle;
    LyricPortraitAppearance m_portrait;
    LyricSkinStyle m_simple, m_ktv;
    bool m_ktvVideoEnabled = true;
    bool m_ktvVideoFit = false;
    int m_ktvQuality = 2;
    QString m_playedColor, m_unplayedColor;
    bool m_followCoverColor = false, m_unplayedFollowCoverColor = false;
    bool m_coverInteraction = false;
    bool m_dynamicAlbumCover = false;
    QString m_backgroundStyle = QStringLiteral("solid");
    int m_backgroundFps = 60;
    bool m_freezeOnPause = false;
    bool m_bassPulse = false;
    QString m_wallQuality = "auto";
    qreal m_wallSpeed = 1;
    qreal m_wallCardScale = 1;
    qreal m_wallLift = 12;
    QString m_wallSource = QStringLiteral("queue");
    QString m_wallImages = QStringLiteral("covers");
    bool m_fullCoverDynamic = true;
    bool m_fullCoverOpaque = true;
    bool m_fullCoverAutoTrim = true;
};
} // namespace EchoMusic
