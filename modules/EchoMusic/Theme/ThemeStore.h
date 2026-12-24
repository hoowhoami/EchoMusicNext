#pragma once
#include "AppearanceCatalog.h"
#include "AppearanceOverrides.h"
#include <QColor>
#include <atomic>
#include <memory>
#include <QFont>
#include <QObject>
#include <QQmlEngine>
#include "SettingsStore.h"
#include <QJsonObject>
#include <QRectF>
#include <QThreadPool>
#include <QTimer>
#include <QVariantAnimation>
#include <array>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
struct ThemePalette
{
    QColor shell, sidebar, main, player, card, elevated, text, secondary, border;
};
/// Application-owned appearance preferences and derived semantic colors. Every
/// window uses the same instance; QML has no independent mutable theme state.
class ThemeStore final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(EchoMusic::AppearanceCatalog *extensions READ extensions CONSTANT)
    Q_PROPERTY(QVariantMap extensionAppearance READ extensionAppearance NOTIFY changed)
    Q_PROPERTY(QVariantList temporaryAppearance READ temporaryAppearance NOTIFY changed)
    Q_PROPERTY(bool colorModeOverridden READ colorModeOverridden NOTIFY changed)
    Q_PROPERTY(QString colorModeOverrideOwner READ colorModeOverrideOwner NOTIFY changed)
    Q_PROPERTY(QString effectiveColorMode READ effectiveColorMode NOTIFY changed)
    Q_PROPERTY(bool supportsWindowFrost READ supportsWindowFrost NOTIFY windowCapabilityChanged)
    Q_PROPERTY(
        QString windowAppearanceError READ windowAppearanceError NOTIFY windowCapabilityChanged)
    Q_PROPERTY(QVariantMap builtinProfiles READ builtinProfiles NOTIFY profilesChanged)
    Q_PROPERTY(bool motionEnabled READ motionEnabled NOTIFY changed)
    Q_PROPERTY(int colorTransitionDuration READ colorTransitionDuration CONSTANT)
    Q_PROPERTY(bool colorTransitionActive READ colorTransitionActive NOTIFY changed)
    Q_PROPERTY(QFont applicationFont READ applicationFont NOTIFY fontChanged)
    Q_PROPERTY(QString globalFont READ globalFont WRITE setGlobalFont NOTIFY fontChanged)
    // 全局字号缩放（百分比）与全局字重偏移：作用于所有 Theme.font() 请求。
    Q_PROPERTY(int globalFontSizeScale READ globalFontSizeScale WRITE setGlobalFontSizeScale NOTIFY
                   fontChanged)
    Q_PROPERTY(int globalFontWeightOffset READ globalFontWeightOffset WRITE
                   setGlobalFontWeightOffset NOTIFY fontChanged)
    Q_PROPERTY(QString lyricFont READ lyricFont WRITE setLyricFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QString desktopLyricFont READ desktopLyricFont WRITE setDesktopLyricFont NOTIFY
                   lyricFontsChanged)
    Q_PROPERTY(
        QString miniLyricFont READ miniLyricFont WRITE setMiniLyricFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QString taskbarLyricFont READ taskbarLyricFont WRITE setTaskbarLyricFont NOTIFY
                   lyricFontsChanged)
    Q_PROPERTY(QFont lyricBaseFont READ lyricBaseFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QFont desktopLyricBaseFont READ desktopLyricBaseFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QFont miniLyricBaseFont READ miniLyricBaseFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QFont taskbarLyricBaseFont READ taskbarLyricBaseFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QString menuBarLyricFont READ menuBarLyricFont WRITE setMenuBarLyricFont NOTIFY
                   lyricFontsChanged)
    Q_PROPERTY(QFont menuBarLyricBaseFont READ menuBarLyricBaseFont NOTIFY lyricFontsChanged)
    Q_PROPERTY(QStringList fontFamilies READ fontFamilies CONSTANT)
    Q_PROPERTY(Mode mode READ mode NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    Q_PROPERTY(QString themeKey READ themeKey NOTIFY changed)
    Q_PROPERTY(QColor seedColor READ seedColor NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentText READ accentText NOTIFY changed)
    Q_PROPERTY(QColor customColor READ customColor NOTIFY changed)
    Q_PROPERTY(bool customAccent READ customAccent NOTIFY changed)
    Q_PROPERTY(QColor onAccent READ onAccent NOTIFY changed)
    Q_PROPERTY(QColor accentHover READ accentHover NOTIFY changed)
    Q_PROPERTY(QColor accentPressed READ accentPressed NOTIFY changed)
    Q_PROPERTY(QColor atmosphere READ atmosphere NOTIFY changed)
    Q_PROPERTY(QColor shell READ shell NOTIFY changed)
    Q_PROPERTY(QColor sidebar READ sidebar NOTIFY changed)
    Q_PROPERTY(QColor main READ main NOTIFY changed)
    Q_PROPERTY(QColor player READ player NOTIFY changed)
    Q_PROPERTY(QColor card READ card NOTIFY changed)
    Q_PROPERTY(QColor elevated READ elevated NOTIFY changed)
    Q_PROPERTY(QColor text READ text NOTIFY changed)
    Q_PROPERTY(QColor tone READ tone NOTIFY changed)
    Q_PROPERTY(QColor floatingBackground READ floatingBackground NOTIFY changed)
    Q_PROPERTY(QColor floatingTone READ floatingTone NOTIFY changed)
    Q_PROPERTY(QColor secondaryText READ secondaryText NOTIFY changed)
    Q_PROPERTY(QColor border READ border NOTIFY changed)
    Q_PROPERTY(QColor controlHover READ controlHover NOTIFY changed)
    Q_PROPERTY(QColor mutedSurface READ mutedSurface NOTIFY changed)
    Q_PROPERTY(QColor selectedSurface READ selectedSurface NOTIFY changed)
    Q_PROPERTY(int panelOpacity READ panelOpacity NOTIFY changed)
    Q_PROPERTY(QColor panelColor READ panelColor NOTIFY changed)
    Q_PROPERTY(QColor panelBackdrop READ panelBackdrop NOTIFY changed)
    Q_PROPERTY(QColor floatingText READ floatingText NOTIFY changed)
    Q_PROPERTY(QColor floatingSecondaryText READ floatingSecondaryText NOTIFY changed)
    Q_PROPERTY(QColor floatingCard READ floatingCard NOTIFY changed)
    Q_PROPERTY(QColor floatingBorder READ floatingBorder NOTIFY changed)
    Q_PROPERTY(QColor floatingAccentText READ floatingAccentText NOTIFY changed)
    Q_PROPERTY(QColor floatingAccent READ floatingAccent NOTIFY changed)
    Q_PROPERTY(QString accentSource READ accentSource NOTIFY changed)
    Q_PROPERTY(bool coverAtmosphere READ coverAtmosphere WRITE setCoverAtmosphere NOTIFY changed)
    Q_PROPERTY(int atmosphereHeight READ atmosphereHeight WRITE setAtmosphereHeight NOTIFY changed)
    Q_PROPERTY(
        int atmosphereStrength READ atmosphereStrength WRITE setAtmosphereStrength NOTIFY changed)
    Q_PROPERTY(QColor coverAtmosphereColor READ coverAtmosphereColor NOTIFY changed)
    Q_PROPERTY(int transparency READ transparency WRITE setTransparency NOTIFY changed)
    Q_PROPERTY(bool windowFrosted READ windowFrosted WRITE setWindowFrosted NOTIFY changed)
    Q_PROPERTY(bool liquidGlass READ liquidGlass NOTIFY changed)
    Q_PROPERTY(bool floatingFrosted READ floatingFrosted WRITE setFloatingFrosted NOTIFY changed)
    Q_PROPERTY(QUrl backgroundImage READ backgroundImage NOTIFY changed)
    Q_PROPERTY(QSize backgroundSize READ backgroundSize NOTIFY changed)
    Q_PROPERTY(QRectF backgroundCrop READ backgroundCrop NOTIFY changed)
    Q_PROPERTY(QColor backgroundText READ backgroundText NOTIFY changed)
    Q_PROPERTY(int backgroundShade READ backgroundShade NOTIFY changed)
    Q_PROPERTY(int imageShade READ imageShade NOTIFY changed)
    Q_PROPERTY(bool backgroundPreview READ backgroundPreview NOTIFY changed)
    Q_PROPERTY(bool imageImporting READ imageImporting NOTIFY changed)
    Q_PROPERTY(QString imageError READ imageError NOTIFY changed)
public:
    AppearanceOverrides &overrides()
    {
        return m_overrides;
    }
    QVariantList temporaryAppearance() const
    {
        return m_overrides.records();
    }
    AppearanceCatalog *extensions() const
    {
        return m_extensions;
    }
    QVariantMap extensionAppearance() const
    {
        return m_extensionAppearance;
    }
    enum Mode
    {
        System,
        Light,
        Dark
    };
    Q_ENUM(Mode)
    Q_INVOKABLE QFont styledFont(const QFont &base, qreal pixelSize, int weight,
                                 qreal letterSpacing, bool italic, bool underline) const;
    explicit ThemeStore(EchoMusic::SettingsStore &settings, QObject *parent = nullptr,
                        const QString &imageDirectory = {});
    ~ThemeStore() override;
    /// Bind before loading QML. The engine borrows this application-owned store;
    /// each engine's binding is immutable and never falls back to global state.
    void attachToEngine(QQmlEngine &engine);
    static ThemeStore *create(QQmlEngine *engine, QJSEngine *);
    QFont applicationFont() const;
    QString globalFont() const
    {
        return m_globalFont;
    }
    int globalFontSizeScale() const
    {
        return m_globalFontSizeScale;
    }
    int globalFontWeightOffset() const
    {
        return m_globalFontWeightOffset;
    }
    QStringList fontFamilies() const;
    void setGlobalFont(const QString &family);
    void setGlobalFontSizeScale(int scale);
    void setGlobalFontWeightOffset(int offset);
    QString lyricFont() const
    {
        return m_lyricFont;
    }
    QString desktopLyricFont() const
    {
        return m_desktopLyricFont;
    }
    QString miniLyricFont() const
    {
        return m_miniLyricFont;
    }
    QString taskbarLyricFont() const
    {
        return m_taskbarLyricFont;
    }
    void setLyricFont(const QString &family);
    void setDesktopLyricFont(const QString &family);
    void setMiniLyricFont(const QString &family);
    void setTaskbarLyricFont(const QString &family);
    QString menuBarLyricFont() const
    {
        return m_menuBarLyricFont;
    }
    void setMenuBarLyricFont(const QString &family);
    QFont menuBarLyricBaseFont() const;
    QFont lyricBaseFont() const;
    QFont desktopLyricBaseFont() const;
    QFont miniLyricBaseFont() const;
    QFont taskbarLyricBaseFont() const;
    bool motionEnabled() const
    {
        return m_motion;
    }
    void setMotionEnabled(bool enabled)
    {
        if (m_motion != enabled) {
            m_motion = enabled;
            if (!enabled)
                finishColorTransition();
            emit changed();
        }
    }
    static constexpr int colorTransitionDuration()
    {
        return 400;
    }
    bool colorTransitionActive() const
    {
        return m_colorTransition.state() == QAbstractAnimation::Running;
    }
    Mode mode() const
    {
        return m_mode;
    }
    bool dark() const
    {
        return m_dark;
    }
    QString hostColorMode() const
    {
        return m_mode == Dark    ? QStringLiteral("dark")
               : m_mode == Light ? QStringLiteral("light")
                                 : QStringLiteral("system");
    }
    QString effectiveColorMode() const
    {
        return m_effectiveMode;
    }
    bool colorModeOverridden() const
    {
        return !m_modeOwner.isEmpty();
    }
    QString colorModeOverrideOwner() const
    {
        return m_modeOwner;
    }
    bool supportsWindowFrost() const
    {
        return m_supportsFrost;
    }
    QString windowAppearanceError() const
    {
        return m_windowError;
    }
    void setWindowFrostCapability(bool supported, const QString &error);
    QVariantMap builtinProfiles() const
    {
        return m_profiles;
    }
    Q_INVOKABLE bool selectBuiltinTheme(const QString &key);
    Q_INVOKABLE QVariantMap builtinProfile(const QString &key) const
    {
        return m_profiles.value(key).toMap();
    }
    Q_INVOKABLE QVariantMap builtinProfileDefaults(const QString &key) const;
    Q_INVOKABLE QVariantList builtinSections(const QString &key) const;
    Q_INVOKABLE bool patchBuiltinProfile(const QString &key, const QVariantMap &patch);
    Q_INVOKABLE void resetBuiltinProfile(const QString &key);
    QString themeKey() const
    {
        return m_key;
    }
    QColor seedColor() const
    {
        return QColor(builtinProfile(m_key).value("seedColor").toString());
    }
    QColor accent() const
    {
        return m_accent;
    }
    QColor accentText() const
    {
        return m_accentText;
    }
    QColor customColor() const
    {
        return m_selectedAccent;
    }
    bool customAccent() const
    {
        return m_customAccent;
    }
    QColor onAccent() const
    {
        return m_onAccent;
    }
    QColor accentHover() const
    {
        return m_accentHover;
    }
    QColor accentPressed() const
    {
        return m_accentPressed;
    }
    QColor atmosphere() const
    {
        return m_atmosphere;
    }
    QColor tone() const
    {
        return m_tone;
    }
    QColor floatingBackground() const
    {
        return m_floatingBackground;
    }
    QColor floatingTone() const
    {
        return contrast(m_floatingText, Qt::black) >= contrast(m_floatingText, Qt::white)
                   ? QColor(Qt::white)
                   : QColor(Qt::black);
    }
    QColor shell() const
    {
        return extensionSurface("shell", m_palette.shell);
    }
    QColor sidebar() const
    {
        return extensionSurface("sidebar", m_palette.sidebar);
    }
    QColor main() const
    {
        return extensionSurface("main", m_palette.main);
    }
    QColor player() const
    {
        return extensionSurface("player", m_palette.player);
    }
    QColor card() const
    {
        return extensionSurface("card", m_palette.card);
    }
    QColor elevated() const
    {
        return extensionSurface("elevated", m_palette.elevated);
    }
    QColor text() const
    {
        return m_palette.text;
    }
    QColor secondaryText() const
    {
        return m_palette.secondary;
    }
    QColor border() const
    {
        return m_palette.border;
    }
    QColor controlHover() const;
    QColor mutedSurface() const;
    QColor selectedSurface() const;
    int panelOpacity() const
    {
        return m_panelOpacity;
    }
    QColor panelColor() const;
    QColor panelBackdrop() const;
    QColor floatingText() const
    {
        return m_floatingText;
    }
    QColor floatingSecondaryText() const
    {
        return m_floatingSecondary;
    }
    QColor floatingCard() const
    {
        return m_floatingCard;
    }
    QColor floatingBorder() const
    {
        return m_floatingBorder;
    }
    QColor floatingAccent() const
    {
        return m_floatingAccent;
    }
    QColor floatingAccentText() const
    {
        return m_floatingAccentText;
    }
    Q_INVOKABLE void setPanelOpacity(int opacity);
    Q_INVOKABLE void setMode(Mode mode);
    Q_INVOKABLE void selectEcho();
    Q_INVOKABLE void selectSolid(const QColor &seed);
    Q_INVOKABLE void setAccent(const QColor &color);
    Q_INVOKABLE void useThemeAccent();
    Q_INVOKABLE void resetAppearanceAdjustments();
    QString accentSource() const
    {
        return m_coverAccent ? "cover" : m_customAccent ? "custom" : "theme";
    }
    Q_INVOKABLE void useCoverAccent();
    void setCoverColor(const QColor &color);
    /// Composition root calls once after the single-instance gate.
    void pruneImageAssets();
    bool coverAtmosphere() const
    {
        return m_coverAtmosphere;
    }
    int atmosphereHeight() const
    {
        return m_atmosphereHeight;
    }
    int atmosphereStrength() const
    {
        return m_atmosphereStrength;
    }
    QColor coverAtmosphereColor() const;
    int transparency() const
    {
        return m_transparency;
    }
    bool windowFrosted() const
    {
        return m_windowFrosted;
    }
    void setWindowFrosted(bool enabled);
    // Controls use the resolved material across all theme providers.
    bool liquidGlass() const
    {
        return m_extensionAppearance.value("material").toMap().value("style").toString() ==
               QStringLiteral("liquidGlass");
    }
    bool floatingFrosted() const
    {
        return m_floatingFrosted;
    }
    void setCoverAtmosphere(bool enabled);
    void setAtmosphereHeight(int value);
    void setAtmosphereStrength(int value);
    void setTransparency(int value);
    void setFloatingFrosted(bool enabled);
    QUrl backgroundImage() const;
    QSize backgroundSize() const
    {
        return m_imageSize;
    }
    QRectF backgroundCrop() const
    {
        return m_crop;
    }
    QColor backgroundText() const
    {
        return m_imageText;
    }
    int backgroundShade() const
    {
        return m_backgroundShade;
    }
    int imageShade() const
    {
        return m_imageShade;
    }
    bool backgroundPreview() const
    {
        return !m_beforeBackground.isEmpty();
    }
    bool imageImporting() const
    {
        return m_importing;
    }
    bool pendingImageImports() const
    {
        return m_pendingImports != 0;
    }
    /// Stop pending preview delivery before settings/reset commits. Import
    /// writers are excluded by the maintenance guard; sampling jobs only read.
    void cancelImageWorkForShutdown();
    QString imageError() const
    {
        return m_imageError;
    }
    Q_INVOKABLE void importBackground(const QUrl &file);
    Q_INVOKABLE void previewBackground();
    Q_INVOKABLE void cancelBackground(bool stayOnCustom = false);
    Q_INVOKABLE bool applyBackground();
    Q_INVOKABLE void setBackgroundCrop(const QRectF &crop);
    Q_INVOKABLE void setBackgroundText(const QColor &color);
    Q_INVOKABLE void setBackgroundShade(int value);
    Q_INVOKABLE void resetBackgroundAdjustments();
    Q_INVOKABLE void endBackgroundPreview();
    /// Ignore errors from an older Image URL after switching or cancelling.
    Q_INVOKABLE void reportBackgroundUnavailable(const QUrl &source);
    Q_INVOKABLE QVariantMap previewPalette(bool dark, const QColor &seed, bool solid) const;
    Q_INVOKABLE QColor lyricAccent(const QColor &cover) const;
    Q_INVOKABLE QColor lyricBackground(const QColor &cover) const;
    Q_INVOKABLE QVariantMap lyricPalette(const QColor &background, const QColor &accent) const;
    static ThemePalette neutral(bool dark);
    static ThemePalette fromSeed(const QColor &seed, bool dark);
    static qreal contrast(const QColor &a, const QColor &b);
    // System events do not save preferences or override a user's pinned mode.
    // Unknown preserves the last known scheme rather than implying light.
    void adoptSystemScheme(Qt::ColorScheme scheme);
signals:
    void profilesChanged();
    void windowCapabilityChanged();
    void fontChanged();
    void lyricFontsChanged();
    void changed();
    void backgroundUnavailable(const QString &message);

private:
    friend class ThemeStoreTestAccess;
    bool eventFilter(QObject *object, QEvent *event) override;
    QString m_globalFont = QStringLiteral("system-ui");
    int m_globalFontSizeScale = 100;
    int m_globalFontWeightOffset = 0;
    QString m_lyricFont = QStringLiteral("follow");
    QString m_desktopLyricFont = QStringLiteral("follow");
    QString m_miniLyricFont = QStringLiteral("follow");
    QString m_taskbarLyricFont = QStringLiteral("follow");
    QString m_menuBarLyricFont = QStringLiteral("follow");
    void setLyricFontPreference(QString &preference, const QString &key, const QString &family);
    QFont resolvedLyricFont(const QString &family) const;
    QColor extensionSurface(const QString &, const QColor &) const;
    void resolve();
    void resolveControls();
    void restoreProfiles(const QJsonObject &object);
    void patchActive(const QVariantMap &patch);
    QVariantMap m_profiles;
    bool m_dark = false, m_supportsFrost = false;
    QString m_effectiveMode, m_modeOwner, m_windowError;
    QString m_beforeKey;
    static constexpr std::size_t colorCount = 24;
    using ColorFrame = std::array<QColor, colorCount>;
    std::array<QColor *, colorCount> colorMembers();
    ColorFrame colorFrame();
    void applyColorTransition(qreal progress);
    void finishColorTransition();
    bool colorMotionAllowed() const;
    void save();
    QJsonObject backgroundDraft() const;
    void restoreBackgroundDraft(const QJsonObject &draft);
    void beginBackground();
    bool catalogThemeActive() const
    {
        return !backgroundPreview() && m_extensions && m_extensions->theme();
    }
    void scheduleImageSample();
    void cleanImages();
    EchoMusic::SettingsStore &m_settings;
    AppearanceOverrides m_overrides;
    AppearanceCatalog *m_extensions = nullptr;
    QVariantMap m_extensionAppearance;
    ThemePalette m_palette;
    Mode m_mode = System;
    bool m_motion = true, m_systemDark = false, m_customAccent = false;
    QString m_key = "echo";
    QColor m_selectedAccent = QColor("#0071e3"), m_accent, m_accentText;
    int m_panelOpacity = 50, m_backgroundShade = 0;
    bool m_coverAccent = false, m_coverAtmosphere = false, m_floatingFrosted = false,
         m_windowFrosted = false;
    int m_atmosphereHeight = 70, m_atmosphereStrength = 100, m_transparency = 0;
    QColor m_coverColor = QColor("#0071e3"), m_coverAtmosphereColor;
    QVariantAnimation m_colorTransition;
    ColorFrame m_colorFrom, m_colorTo;
    QString m_imageDirectory, m_imageId, m_imageError;
    QSize m_imageSize;
    QRectF m_crop;
    QColor m_imageText = Qt::white, m_imageSample;
    int m_imageShade = 0, m_pendingImports = 0;
    bool m_importing = false, m_sampleRunning = false, m_sampleDirty = true,
         m_imageWorkClosing = false;
    quint64 m_importRevision = 0, m_sampleRevision = 0;
    QJsonObject m_beforeBackground;
    QThreadPool m_imageWorkers;
    std::shared_ptr<std::atomic_bool> m_importCancellation;
    QTimer m_sampleTimer;
    QColor m_floatingBackground, m_floatingText, m_floatingSecondary, m_floatingCard,
        m_floatingBorder, m_floatingAccent, m_floatingAccentText;
    QColor m_onAccent, m_accentHover, m_accentPressed, m_atmosphere, m_tone;
};
} // namespace EchoMusic
