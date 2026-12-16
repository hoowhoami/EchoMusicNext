#pragma once
#include "SettingsStore.h"
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>
namespace EchoMusic
{
/// Preferences live independently of the main window and per-output renderers.
class WallpaperController final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by WindowController")
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap options READ options NOTIFY changed)
    Q_PROPERTY(QVariantMap refreshRates READ refreshRates NOTIFY refreshRatesChanged)
    Q_PROPERTY(QVariantMap displays READ displays NOTIFY displaysChanged)
public:
    WallpaperController(SettingsStore &settings, bool persist, QObject *parent = nullptr);
    bool available() const
    {
        return m_available;
    }
    bool enabled() const
    {
        return m_available && m_options.value("enabled").toBool();
    }
    QString error() const
    {
        return m_error;
    }
    void setEnabled(bool value);
    /// Retire disposable views before playback dies. Keep the user's startup choice.
    void shutdown();
    QVariantMap options() const
    {
        return m_options;
    }
    QVariantMap displays() const
    {
        return m_displays;
    }
    QVariantMap refreshRates() const;
    Q_INVOKABLE QList<int> frameRates(qreal refreshRate) const;
    Q_INVOKABLE int effectiveFps(int preferred, qreal refreshRate) const;
    Q_INVOKABLE void setOption(const QString &key, int value);
    Q_INVOKABLE void configureDisplay(const QString &key, bool enabled, int fps);
    Q_INVOKABLE QString displayKey(const QString &name, const QString &serial,
                                   const QString &manufacturer, const QString &model) const;
    Q_INVOKABLE bool mount(QQuickWindow *window);
signals:
    void enabledChanged();
    void changed();
    void displaysChanged();
    void refreshRatesChanged();
    void mountFailed(const QString &message);

protected:
    bool eventFilter(QObject *, QEvent *) override;

private:
    SettingsStore &m_settings;
    bool m_persist, m_available;
    QVariantMap m_options, m_displays;
    QString m_error;
};
} // namespace EchoMusic
