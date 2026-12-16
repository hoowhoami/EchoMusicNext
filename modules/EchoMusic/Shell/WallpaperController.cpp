#include "WallpaperController.h"
#include "SettingsKeys.h"
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <QPointer>
#endif
#ifdef ECHO_WALL_XCB
#if QT_CONFIG(xcb)
#include <xcb/xcb.h>
#define WALL_X11
#endif
#endif
#ifdef ECHO_WALL_LAYER
#include <LayerShellQt/Window>
#include <wayland-client.h>
#endif

namespace EchoMusic
{
#ifdef Q_OS_MACOS
bool mountMacWallpaper(QQuickWindow *);
#endif
namespace
{
bool platformAvailable()
{
#ifdef Q_OS_MACOS
    return QGuiApplication::platformName() == "cocoa";
#elif defined(Q_OS_WIN)
    return QGuiApplication::platformName() == "windows";
#else
#ifdef WALL_X11
    if (QGuiApplication::platformName() == "xcb")
        return true;
#endif
#ifdef ECHO_WALL_LAYER
    if (QGuiApplication::platformName().startsWith("wayland")) {
        auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!native || !native->display())
            return false;
        bool found = false;
        static const wl_registry_listener listener{
            [](void *data, wl_registry *, uint32_t, const char *name, uint32_t) {
                if (qstrcmp(name, "zwlr_layer_shell_v1") == 0)
                    *static_cast<bool *>(data) = true;
            },
            [](void *, wl_registry *, uint32_t) {}};
        auto *registry = wl_display_get_registry(native->display());
        wl_registry_add_listener(registry, &listener, &found);
        wl_display_roundtrip(native->display());
        wl_registry_destroy(registry);
        return found;
    }
#endif
    return false;
#endif
}
#ifdef Q_OS_WIN
// WorkerW children use physical client coordinates. A newly created HWND can
// still be on the primary monitor even when Qt requested a different output.
bool positionDesktop(HWND handle, HWND worker, QScreen *screen, HWND after, UINT flags)
{
    auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!native || !GetMonitorInfoW(native->handle(), &monitor))
        return false;
    const auto r = monitor.rcMonitor;
    RECT current{};
    if ((flags & SWP_NOZORDER) && GetWindowRect(handle, &current) && EqualRect(&current, &r))
        return true;
    POINT origin{r.left, r.top};
    return ScreenToClient(worker, &origin) &&
           SetWindowPos(handle, after, origin.x, origin.y, r.right - r.left, r.bottom - r.top,
                        SWP_NOACTIVATE | flags);
}
bool attachDesktop(QQuickWindow *window, QScreen *screen)
{
    auto desktop = FindWindowW(L"Progman", nullptr);
    if (!desktop)
        return false;
    DWORD_PTR result = 0;
    SendMessageTimeoutW(desktop, 0x052c, 0xd, 1, SMTO_ABORTIFHUNG, 500, &result);
    auto icons = FindWindowExW(desktop, nullptr, L"SHELLDLL_DefView", nullptr);
    HWND worker = nullptr;
    if (icons && FindWindowExW(desktop, nullptr, L"WorkerW", nullptr))
        worker = desktop;
    else {
        EnumWindows(
            [](HWND top, LPARAM out) -> BOOL {
                if (!FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr))
                    return TRUE;
                *reinterpret_cast<HWND *>(out) = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
                return !*reinterpret_cast<HWND *>(out);
            },
            reinterpret_cast<LPARAM>(&worker));
    }
    if (!worker)
        return false;
    auto handle = reinterpret_cast<HWND>(window->winId());
    SetWindowLongPtrW(handle, GWL_STYLE,
                      (GetWindowLongPtrW(handle, GWL_STYLE) & ~WS_POPUP) | WS_CHILD);
    SetLastError(0);
    if (!SetParent(handle, worker) && GetLastError() != 0)
        return false;
    if (!positionDesktop(handle, worker, screen, worker == desktop ? icons : HWND_TOP,
                         SWP_FRAMECHANGED))
        return false;

    // Explorer and Qt may reposition the child while the desktop settles.
    // Coalesce bursts, never reactivate a hidden window or change its Z order.
    for (int delay : {0, 300, 1000}) {
        auto *timer = new QTimer(window);
        timer->setSingleShot(true);
        timer->setInterval(delay);
        QObject::connect(timer, &QTimer::timeout, window,
                         [window, target = QPointer<QScreen>(screen), handle, worker] {
                             if (target && window->isVisible() && GetParent(handle) == worker &&
                                 QGuiApplication::screens().contains(target.data()))
                                 positionDesktop(handle, worker, target.data(), nullptr,
                                                 SWP_NOZORDER);
                         });
        const auto schedule = [timer] { timer->start(); };
        QObject::connect(screen, &QScreen::geometryChanged, timer, schedule);
        QObject::connect(screen, &QScreen::availableGeometryChanged, timer, schedule);
        QObject::connect(screen, &QScreen::virtualGeometryChanged, timer, schedule);
        QObject::connect(screen, &QScreen::logicalDotsPerInchChanged, timer, schedule);
        QObject::connect(qGuiApp, &QGuiApplication::screenAdded, timer, schedule);
        QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, timer, schedule);
        timer->start();
    }
    return true;
}
#endif
#ifdef WALL_X11
bool attachX11(QQuickWindow *window)
{
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!native)
        return false;
    auto *connection = native->connection();
    const auto atom = [connection](const char *name) -> xcb_atom_t {
        auto *reply = xcb_intern_atom_reply(
            connection, xcb_intern_atom(connection, 0, qstrlen(name), name), nullptr);
        if (!reply)
            return XCB_ATOM_NONE;
        const auto value = reply->atom;
        free(reply);
        return value;
    };
    const auto id = static_cast<xcb_window_t>(window->winId());
    const auto type = atom("_NET_WM_WINDOW_TYPE_DESKTOP");
    const xcb_atom_t state[] = {atom("_NET_WM_STATE_BELOW"), atom("_NET_WM_STATE_STICKY"),
                                atom("_NET_WM_STATE_SKIP_TASKBAR"),
                                atom("_NET_WM_STATE_SKIP_PAGER")};
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, id, atom("_NET_WM_WINDOW_TYPE"),
                        XCB_ATOM_ATOM, 32, 1, &type);
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, id, atom("_NET_WM_STATE"), XCB_ATOM_ATOM,
                        32, 4, state);
    const uint32_t all = 0xffffffffu;
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, id, atom("_NET_WM_DESKTOP"),
                        XCB_ATOM_CARDINAL, 32, 1, &all);
    return xcb_flush(connection) > 0;
}
#endif
const QMap<QString, int> limits = {{"enabled", 1}, {"hidePaused", 1}, {"follow", 1}, {"opaque", 1},
                                   {"dim", 90},    {"palette", 3},    {"dust", 100}};
} // namespace
WallpaperController::WallpaperController(SettingsStore &settings, bool persist, QObject *parent)
    : QObject(parent), m_settings(settings), m_persist(persist), m_available(platformAvailable())
{
    const auto observe = [this](QScreen *screen) {
        connect(screen, &QScreen::refreshRateChanged, this,
                &WallpaperController::refreshRatesChanged);
    };
    for (auto *screen : QGuiApplication::screens())
        observe(screen);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this, observe](QScreen *screen) {
        observe(screen);
        emit refreshRatesChanged();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this,
            &WallpaperController::refreshRatesChanged);
    const auto saved =
        persist ? settings.value(SettingsKeys::Wallpaper::Preferences).toMap() : QVariantMap{};
    for (auto it = limits.cbegin(); it != limits.cend(); ++it) {
        const int fallback = it.key() == "follow" ? 1 : 0;
        m_options[it.key()] = qBound(0, saved.value(it.key(), fallback).toInt(), it.value());
    }
    if (persist)
        m_displays = settings.value(SettingsKeys::Wallpaper::Displays).toMap();
    if (!m_available)
        m_error = tr("当前桌面环境或构建不支持壁纸层。Linux 可使用 X11 或支持 Layer Shell 的 "
                     "Wayland 环境。");
}
QString WallpaperController::displayKey(const QString &name, const QString &serial,
                                        const QString &manufacturer, const QString &model) const
{
    return manufacturer + "|" + model + "|" + (serial.isEmpty() ? name : serial);
}
QVariantMap WallpaperController::refreshRates() const
{
    QVariantMap rates;
    for (const auto *screen : QGuiApplication::screens())
        rates.insert(displayKey(screen->name(), screen->serialNumber(), screen->manufacturer(),
                                screen->model()),
                     screen->refreshRate());
    return rates;
}
QList<int> WallpaperController::frameRates(qreal refreshRate) const
{
    const int hz = qIsFinite(refreshRate) && refreshRate > 0 ? qRound(refreshRate) : 0;
    QList<int> choices;
    for (int fps : {15, 24, 30, 60, 90, 120})
        if (!hz || fps <= hz)
            choices.append(fps);
    if (choices.isEmpty())
        choices.append(hz);
    choices.append(0);
    return choices;
}
int WallpaperController::effectiveFps(int preferred, qreal refreshRate) const
{
    const auto choices = frameRates(refreshRate);
    if (preferred == 0)
        return 0;
    int result = choices.first();
    for (int fps : choices)
        if (fps > 0 && fps <= preferred)
            result = fps;
    return result;
}
void WallpaperController::shutdown()
{
    m_persist = false;
    setOption("enabled", 0);
}
void WallpaperController::setEnabled(bool value)
{
    if (!m_available)
        return;
    m_error.clear();
    setOption("enabled", value);
}
void WallpaperController::setOption(const QString &key, int value)
{
    if (!limits.contains(key))
        return;
    value = qBound(0, value, limits.value(key));
    if (m_options.value(key).toInt() == value)
        return;
    m_options[key] = value;
    if (m_persist)
        m_settings.setValue(SettingsKeys::Wallpaper::Preferences, m_options);
    // Only replacing the enabled screen list should remount desktop windows.
    if (key == "enabled")
        emit enabledChanged();
    emit changed();
}
void WallpaperController::configureDisplay(const QString &key, bool enabled, int fps)
{
    if (key.isEmpty())
        return;
    m_displays[key] = QVariantMap{{"enabled", enabled}, {"fps", qBound(0, fps, 120)}};
    if (m_persist)
        m_settings.setValue(SettingsKeys::Wallpaper::Displays, m_displays);
    emit displaysChanged();
}
bool WallpaperController::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Expose || event->type() == QEvent::Hide) {
        if (auto *window = qobject_cast<QQuickWindow *>(object))
            window->setProperty("exposed", event->type() != QEvent::Hide && window->isExposed());
    }
    return false;
}
bool WallpaperController::mount(QQuickWindow *window)
{
    if (!enabled() || !window || !window->screen())
        return false;
    window->setTransientParent(nullptr);
    auto *screen = window->screen();
    window->setGeometry(screen->geometry());
#ifndef Q_OS_WIN
    connect(screen, &QScreen::geometryChanged, window,
            [window](const QRect &geometry) { window->setGeometry(geometry); });
#endif
    bool ok = false;
#ifdef ECHO_WALL_LAYER
    if (QGuiApplication::platformName().startsWith("wayland")) {
        using Layer = LayerShellQt::Window;
        auto *layer = Layer::get(window);
        // LayerShellQt 6.5 reads QWindow::screen(); setScreen was added in 6.6.
        layer->setActivateOnShow(false);
        layer->setLayer(Layer::LayerBackground);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft |
                          Layer::AnchorRight | Layer::AnchorBottom);
        layer->setExclusiveZone(-1);
        layer->setScope("echomusicnext-wallpaper");
        ok = true;
    }
#endif
#ifdef WALL_X11
    if (QGuiApplication::platformName() == "xcb")
        ok = attachX11(window);
#endif
#ifdef Q_OS_WIN
    ok = attachDesktop(window, screen);
#endif
#ifdef Q_OS_MACOS
    ok = mountMacWallpaper(window);
#endif
    if (!ok) {
        QTimer::singleShot(0, this, [this] {
            m_error = tr("无法挂载动态歌词壁纸，请检查桌面环境后重试");
            setOption("enabled", 0);
            emit mountFailed(m_error);
        });
        return false;
    }
    window->installEventFilter(this);
    window->show();
    window->setProperty("exposed", window->isExposed());
#ifdef Q_OS_WIN
    // WorkerW child windows may still receive expose events under a fullscreen app.
    auto *visibility = new QTimer(window);
    connect(visibility, &QTimer::timeout, window, [window] {
        auto foreground = GetForegroundWindow();
        auto handle = reinterpret_cast<HWND>(window->winId());
        RECT bounds{};
        MONITORINFO monitor{sizeof(MONITORINFO)};
        const bool covered =
            foreground && foreground != GetDesktopWindow() && foreground != GetShellWindow() &&
            GetWindowRect(foreground, &bounds) &&
            GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor) &&
            bounds.left <= monitor.rcMonitor.left && bounds.top <= monitor.rcMonitor.top &&
            bounds.right >= monitor.rcMonitor.right && bounds.bottom >= monitor.rcMonitor.bottom;
        window->setProperty("exposed", window->isExposed() && !covered);
    });
    visibility->start(1000);
#endif
#ifdef Q_OS_MACOS
    mountMacWallpaper(window);
#endif
    return true;
}
} // namespace EchoMusic
