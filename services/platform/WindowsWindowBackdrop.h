#pragma once
#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <qt_windows.h>
class QWindow;
namespace EchoMusic
{
/// Qt owns window state, normal geometry and its alpha swapchain. This adapter
/// scopes D3D surface policy, DWM material and fullscreen input to that HWND.
/// The custom expanded caption keeps client input in Qt Quick; only normal
/// resize borders use native non-client hit testing.
class WindowsWindowBackdrop final : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT
public:
    WindowsWindowBackdrop();
    ~WindowsWindowBackdrop() override;
    static Qt::WindowFlags windowFlags(int build);
    void attach(QWindow *window);
    bool supported() const;
    bool snapLayouts() const;
    QString apply(bool enabled, bool dark, int transparency = 0);
    /// Call right before the app minimizes, maximizes or restores the window.
    /// All three add the transient caption that gates the DWM window
    /// transitions (ensureCaption); it outlives the state change by a beat so
    /// the animation is not cut short. Maximizes (maximizing = true) mark the
    /// settle: once the animation has played out the timer uncaptions the
    /// maximized window and shrinks it onto the bare work area, because the
    /// ring rect a captioned maximize lands covers the taskbar for topmost
    /// windows.
    void prepareWindowTransition(bool maximizing = false);
    /// Snap interactive resizes to the smallest device-pixel unit whose logical
    /// size is whole (the DPR fraction's numerator), which pins the renderer's
    /// logical-to-client mapping phase and removes the resize-edge jitter on
    /// fractional-DPI displays. Opt-in from the appearance settings.
    void setOptimizeResizeSnap(bool enabled)
    {
        m_optimizeResizeSnap = enabled;
    }
    QVariantMap diagnostics() const;
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

signals:
    void snapLayoutsChanged();
    void completed(const QString &error);

private:
    enum class Applied
    {
        None,
        LegacyAccent
    };
    void clear();
    bool accent(int state);
    bool applyMaterialState(bool enabled, bool dark, int transparency);
    void releaseSurface();
    bool fullscreen() const;
    void logState(const char *reason);
    static LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                            UINT_PTR id, DWORD_PTR data);
    void applyWindowPolicy();
    void applyFullscreenGeometry();
    void applyFullscreenGeometryNow();
    void queueRepair();
    void updateSnapLayouts();
    bool m_lastSnapLayouts = false;
    bool snapButtonAt(POINT screenPoint) const;
    bool hitTest(const MSG &event, qintptr *result) const;
    QMetaObject::Connection m_visibilityConnection;
    QMetaObject::Connection m_stateConnection;
    QMetaObject::Connection m_screenConnection;
    QPointer<QWindow> m_window;
    HWND m_handle = nullptr;
    QString m_error;
    QVariantMap m_lastDiagnostics;
    int m_build = 0;
    int m_transparency = 0;
    // Last appearance request, kept across failed applies so the queued repair
    // can retry the state once the native surface report is available.
    int m_requestedEnabled = -1, m_requestedDark = -1, m_requestedTransparency = -1;
    bool m_enabled = false, m_dark = false, m_repairQueued = false;
    bool m_geometryQueued = false;
    bool m_restoreFullscreen = false;
    bool m_snapHover = false;
    bool m_optimizeResizeSnap = false;
    bool m_framelessForFullscreen = false;
    // Set by every maximize entry; consumed by the first queued repair, which
    // uncaptions the maximized window and shrinks it onto the bare work area
    // while the DWM animation morph is still covering the screen.
    bool m_maximizeSettlePending = false;
    bool m_initialized = false, m_subclassInstalled = false;
    Applied m_applied = Applied::None;
    // Keeps the transient transition caption alive until the DWM animation
    // has played out; the timeout re-queues the repair that strips it.
    QTimer m_transitionCaption;
};
} // namespace EchoMusic
