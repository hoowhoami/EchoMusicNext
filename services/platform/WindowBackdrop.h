#pragma once
#include <QPointer>
#include <QObject>
#include <memory>
#include <QString>
class QWindow;
namespace EchoMusic
{
class WaylandBackgroundEffect;
class HyprlandWindowBackdrop;
#ifdef Q_OS_WIN
class WindowsWindowBackdrop;
#endif
/// GUI-thread platform presentation only. Preferences belong to ThemeStore.
/// Owns native effects and checks the attached surface's backend capabilities.
class WindowBackdrop final : public QObject
{
    Q_OBJECT
public:
    explicit WindowBackdrop(bool native);
    ~WindowBackdrop();
    /// Select before native creation; appearance changes keep the same surface.
    static Qt::WindowFlags mainWindowFlags();
    void attach(QWindow *window);
    /// Opt-in resize snapping; see WindowsWindowBackdrop::setOptimizeResizeSnap.
    void setOptimizeResizeSnap(bool enabled);
    bool supported() const;
    bool snapLayouts() const;
    QString apply(bool enabled, bool dark, int transparency = 0);
    /// Call right before minimizing/maximizing/restoring the window so the
    /// DWM window transitions animate (a transient caption on Windows;
    /// no-op elsewhere).
    void prepareWindowTransition(bool maximizing = false);

signals:
    void snapLayoutsChanged();
    void completed(const QString &error);
    void supportedChanged();

private:
    void reportError(const QString &error);
    std::unique_ptr<WaylandBackgroundEffect> m_wayland;
    std::unique_ptr<HyprlandWindowBackdrop> m_hyprland;
    bool m_hyprlandActive = false;
#ifdef Q_OS_WIN
    std::unique_ptr<WindowsWindowBackdrop> m_windows;
#endif
    QString m_error;
    bool m_native;
    QPointer<QWindow> m_window;
    void *m_effect = nullptr;
};
} // namespace EchoMusic
