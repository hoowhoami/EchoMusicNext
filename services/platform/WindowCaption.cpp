#include "WindowCaption.h"
#include <QGuiApplication>
#include <QPointer>
#include <utility>
#include <QQuickItem>
#include <QQuickWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <QtGui/qguiapplication_platform.h>
#include <QtGui/qpa/qplatformnativeinterface.h>
#include <wayland-client.h>
#if QT_CONFIG(xcb)
#include <X11/Xlib.h>
#endif
#endif

namespace EchoMusic::WindowCaption
{
// A window may host several mutually exclusive headers. Keep only weak references
// and map through the current Quick transforms at hit time, including app zoom.
class Buttons final : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    QList<QPointer<QQuickItem>> items;
};

void registerMaximize(QQuickItem *button)
{
    auto *window = button ? button->window() : nullptr;
    if (!window)
        return;
    auto *buttons = window->findChild<Buttons *>(Qt::FindDirectChildrenOnly);
    if (!buttons)
        buttons = new Buttons(window);
    buttons->items.removeAll(nullptr);
    if (!buttons->items.contains(button))
        buttons->items.append(button);
}

bool hitsMaximize(QWindow *window, QPointF scenePosition)
{
    if (!window || window->visibility() == QWindow::FullScreen)
        return false;
    auto *buttons = window->findChild<Buttons *>(Qt::FindDirectChildrenOnly);
    if (!buttons)
        return false;
    for (const auto &button : std::as_const(buttons->items)) {
        if (!button || button->window() != window || !button->isVisible() || !button->isEnabled() ||
            !button->contains(button->mapFromScene(scenePosition)))
            continue;
        bool exposed = true;
        for (auto *item = button.data(); item; item = item->parentItem()) {
            if (item->opacity() <= 0 ||
                (item->clip() && !item->contains(item->mapFromScene(scenePosition)))) {
                exposed = false;
                break;
            }
        }
        if (!exposed || button->property("captionBlocked").toBool())
            continue;
        // ToastViewport keeps the overlay visible even over empty space.
        // The main header is reachable there, but a playback header must
        // belong to the top popup under the pointer.
        auto *overlay = button->property("captionOverlay").value<QQuickItem *>();
        if (overlay && overlay->isVisible()) {
            const auto point = overlay->mapFromScene(scenePosition);
            auto *surface = overlay->childAt(point.x(), point.y());
            if (surface ? surface != button && !surface->isAncestorOf(button)
                        : overlay->isAncestorOf(button))
                continue;
        }
        return true;
    }
    return false;
}

void showMenu(QQuickItem *area, QPointF position)
{
    auto *window = area ? area->window() : nullptr;
    if (!window || !window->isVisible() || window->visibility() == QWindow::FullScreen)
        return;
#ifdef Q_OS_WIN
    POINT cursor{};
    if (QGuiApplication::platformName() != QStringLiteral("windows") || !GetCursorPos(&cursor))
        return;
    // Enter the native menu loop after Quick has finished releasing its grab.
    // A frameless HWND cannot rely on WM_CONTEXTMENU finding a native caption.
    QMetaObject::invokeMethod(
        window,
        [window, cursor] {
            if (!window->isVisible() || window->visibility() == QWindow::FullScreen)
                return;
            const auto handle = reinterpret_cast<HWND>(window->winId());
            const auto menu = GetSystemMenu(handle, FALSE);
            if (!menu)
                return;
            const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
            const bool zoomed = IsZoomed(handle);
            const auto enable = [menu](UINT command, bool allowed) {
                EnableMenuItem(menu, command, MF_BYCOMMAND | (allowed ? MF_ENABLED : MF_GRAYED));
            };
            enable(SC_RESTORE, zoomed);
            enable(SC_MOVE, !zoomed);
            enable(SC_SIZE, !zoomed && (style & WS_THICKFRAME));
            enable(SC_MAXIMIZE, !zoomed && (style & WS_MAXIMIZEBOX));
            enable(SC_MINIMIZE, style & WS_MINIMIZEBOX);
            QPointer<QWindow> owner(window);
            const UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, cursor.x,
                                                  cursor.y, handle, nullptr);
            if (command && owner && owner->isVisible() &&
                owner->visibility() != QWindow::FullScreen &&
                reinterpret_cast<HWND>(owner->winId()) == handle)
                PostMessageW(handle, WM_SYSCOMMAND, command, MAKELPARAM(cursor.x, cursor.y));
        },
        Qt::QueuedConnection);
#elif defined(Q_OS_LINUX)
#if QT_CONFIG(wayland)
    if (auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
        auto *native = QGuiApplication::platformNativeInterface();
        auto *top =
            native
                ? static_cast<wl_proxy *>(native->nativeResourceForWindow("xdg_toplevel", window))
                : nullptr;
        auto *seat = app->lastInputSeat();
        const auto serial = app->lastInputSerial();
        if (top && seat && serial) {
            // Stable xdg-shell xdg_toplevel.show_window_menu (opcode 4).
            // The compositor expects surface coordinates and the current press serial.
            const QPoint point = area->mapToScene(position).toPoint();
            wl_proxy_marshal(top, 4, seat, serial, point.x(), point.y());
        }
        return;
    }
#endif
#if QT_CONFIG(xcb)
    if (auto *app = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
        auto *display = app->display();
        const Atom menu = XInternAtom(display, "_GTK_SHOW_WINDOW_MENU", True);
        Window root, child;
        int x, y, localX, localY;
        unsigned mask;
        if (!menu || !XQueryPointer(display, window->winId(), &root, &child, &x, &y, &localX,
                                    &localY, &mask))
            return;
        XEvent event{};
        event.xclient.type = ClientMessage;
        event.xclient.window = window->winId();
        event.xclient.message_type = menu;
        event.xclient.format = 32;
        event.xclient.data.l[1] = x;
        event.xclient.data.l[2] = y;
        XSendEvent(display, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
        XFlush(display);
    }
#endif
#endif
    Q_UNUSED(position);
}
} // namespace EchoMusic::WindowCaption
#include "WindowCaption.moc"
