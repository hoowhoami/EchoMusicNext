#include "WindowsTaskbarThumbar.h"
#include "TaskbarThumbarState.h"
#include "WindowsTaskbarInterop.h"
#include <QLoggingCategory>
#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shobjidl.h>
#endif
namespace EchoMusic
{
#ifdef Q_OS_WIN
namespace
{
Q_LOGGING_CATEGORY(thumbarLog, "echo.taskbar.thumbar")
constexpr UINT_PTR ThumbarSubclassId = 0x45434842;
// The decoding spells the shell's numbers out; they have to match the SDK's.
static_assert(TaskbarThumbarCommand == WM_COMMAND);
static_assert(TaskbarThumbarClicked == THBN_CLICKED);
QString hresultText(HRESULT result)
{
    return QStringLiteral("0x%1").arg(quint32(result), 8, 16, QLatin1Char('0'));
}
LRESULT CALLBACK thumbarSubclass(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR,
                                 DWORD_PTR ref)
{
    auto *self = reinterpret_cast<WindowsTaskbarThumbar *>(ref);
    if (message == WM_NCDESTROY) {
        if (self)
            self->detach();
        RemoveWindowSubclass(hwnd, thumbarSubclass, ThumbarSubclassId);
    } else if (self && message == self->taskbarCreatedMessage()) {
        // Explorer has a taskbar button for the window again (the window was
        // hidden to the tray, or the shell restarted). Qt reads the same
        // message to refresh its application badge, so it is passed on.
        self->buttonCreated();
    } else if (message == TaskbarThumbarCommand) {
        const int id = taskbarThumbarClickId(message, wparam);
        if (self) {
            self->traceCommand(wparam, lparam, id);
            if (id >= 0)
                self->notifyClicked(id);
        }
        if (id >= 0)
            return 0;
    }
    return DefSubclassProc(hwnd, message, wparam, lparam);
}
} // namespace
WindowsTaskbarThumbar::WindowsTaskbarThumbar(QObject *parent)
    : QObject(parent), m_diagnostics(qEnvironmentVariableIntValue("ECHO_TASKBAR_DIAGNOSTICS") == 1)
{
    // Registered before the window exists: Explorer sends this whenever it
    // creates (or recreates) the taskbar button for a window.
    m_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarButtonCreated");
}
WindowsTaskbarThumbar::~WindowsTaskbarThumbar()
{
    detach();
    if (auto *list = taskbarListFrom(m_taskbar))
        list->Release();
    m_taskbar = nullptr;
}
bool WindowsTaskbarThumbar::available()
{
    if (m_taskbar)
        return true;
    if (m_attempted)
        return false;
    m_attempted = true;
    m_taskbar = acquireTaskbarList3();
    return m_taskbar != nullptr;
}
void WindowsTaskbarThumbar::releaseIcons()
{
    for (const auto icon : m_icons)
        DestroyIcon(reinterpret_cast<HICON>(icon));
    m_icons.clear();
}
void WindowsTaskbarThumbar::detach()
{
    releaseIcons();
    m_buttons.clear();
    const auto handle = reinterpret_cast<HWND>(m_hwnd);
    if (m_subclassed && handle && IsWindow(handle))
        RemoveWindowSubclass(handle, thumbarSubclass, ThumbarSubclassId);
    m_subclassed = false;
    m_hwnd = 0;
    m_registration.reset();
}
void WindowsTaskbarThumbar::apply(quintptr hwnd, const QList<TaskbarThumbarButton> &buttons)
{
    if (hwnd == 0 || buttons.isEmpty() || !available()) {
        detach();
        return;
    }
    const auto handle = reinterpret_cast<HWND>(hwnd);
    if (!IsWindow(handle))
        return;
    if (m_hwnd != hwnd) {
        if (m_subclassed)
            detach();
        if (!SetWindowSubclass(handle, thumbarSubclass, ThumbarSubclassId,
                               reinterpret_cast<DWORD_PTR>(this)))
            return;
        m_subclassed = true;
        m_hwnd = hwnd;
        // The host attaches before its first show, and the buttons wait for
        // Explorer's message. A window that is already up got that message
        // before the subclass existed.
        if (IsWindowVisible(handle))
            m_registration.buttonCreated();
    }
    m_buttons = buttons;
    push();
}
void WindowsTaskbarThumbar::push()
{
    if (m_hwnd == 0 || !m_taskbar)
        return;
    const auto handle = reinterpret_cast<HWND>(m_hwnd);
    if (!IsWindow(handle))
        return;
    const int count = int(m_buttons.size());
    const auto action = m_registration.plan(count);
    // Before the taskbar button exists Explorer refuses the buttons; the set
    // goes out with buttonCreated().
    if (action == TaskbarThumbarRegistration::Action::Wait)
        return;
    releaseIcons();
    QList<THUMBBUTTON> native;
    native.reserve(m_buttons.size());
    for (const auto &button : m_buttons) {
        THUMBBUTTON entry{};
        entry.dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
        entry.iId = UINT(button.id);
        entry.dwFlags = button.enabled ? THBF_ENABLED : THBF_DISABLED;
        const auto icon = quintptr(createTaskbarIcon(button.image));
        if (icon)
            m_icons.append(icon);
        entry.hIcon = reinterpret_cast<HICON>(icon);
        const auto tip = button.tooltip.toStdWString();
        wcsncpy_s(entry.szTip, tip.c_str(), _TRUNCATE);
        native.append(entry);
    }
    auto *list = taskbarListFrom(m_taskbar);
    const bool add = action == TaskbarThumbarRegistration::Action::Add;
    HRESULT result = add ? list->ThumbBarAddButtons(handle, UINT(count), native.data())
                         : list->ThumbBarUpdateButtons(handle, UINT(count), native.data());
    const HRESULT added = add ? result : S_OK;
    if (FAILED(result) && add) {
        // A set Explorer already holds can only be altered in place, so an add
        // it refuses is retried as an update.
        result = list->ThumbBarUpdateButtons(handle, UINT(count), native.data());
    }
    m_registration.settle(count, SUCCEEDED(result));
    if (FAILED(result)) {
        // Both calls are named when the add was refused as well.
        const QString detail =
            FAILED(added) ? QStringLiteral("ThumbBarAddButtons %1, ThumbBarUpdateButtons %2")
                                .arg(hresultText(added), hresultText(result))
                          : QStringLiteral("ThumbBarUpdateButtons %1").arg(hresultText(result));
        qCWarning(thumbarLog).noquote()
            << "Thumbnail toolbar push failed" << detail << "buttons" << count;
    } else if (FAILED(added) && m_diagnostics) {
        qCInfo(thumbarLog) << "ThumbBarAddButtons refused" << hresultText(added)
                           << "; updated the set in place";
    }
}
void WindowsTaskbarThumbar::buttonCreated()
{
    // The toolbar went with the previous button, so this is a first add again.
    m_registration.buttonCreated();
    push();
}
void WindowsTaskbarThumbar::traceCommand(quintptr wparam, quintptr lparam, int id)
{
    // lParam is the one thing that differs between the shells: Windows 10
    // names the toolbar control, Windows 11 sends null.
    if (!m_diagnostics)
        return;
    qCInfo(thumbarLog).noquote() << QStringLiteral("WM_COMMAND wParam=0x%1 lParam=0x%2 button=%3")
                                        .arg(wparam, 0, 16)
                                        .arg(lparam, 0, 16)
                                        .arg(id);
}
void WindowsTaskbarThumbar::notifyClicked(int id)
{
    // Deferred: the click is delivered inside the message dispatch, and the
    // receivers move the playback queue.
    QMetaObject::invokeMethod(this, [this, id] { emit buttonClicked(id); }, Qt::QueuedConnection);
}
#else
WindowsTaskbarThumbar::WindowsTaskbarThumbar(QObject *parent) : QObject(parent) {}
WindowsTaskbarThumbar::~WindowsTaskbarThumbar() = default;
bool WindowsTaskbarThumbar::available()
{
    return false;
}
void WindowsTaskbarThumbar::apply(quintptr hwnd, const QList<TaskbarThumbarButton> &buttons)
{
    Q_UNUSED(hwnd)
    Q_UNUSED(buttons)
}
void WindowsTaskbarThumbar::detach() {}
void WindowsTaskbarThumbar::releaseIcons() {}
void WindowsTaskbarThumbar::push() {}
void WindowsTaskbarThumbar::buttonCreated() {}
void WindowsTaskbarThumbar::traceCommand(quintptr wparam, quintptr lparam, int id)
{
    Q_UNUSED(wparam)
    Q_UNUSED(lparam)
    Q_UNUSED(id)
}
void WindowsTaskbarThumbar::notifyClicked(int id)
{
    Q_UNUSED(id)
}
#endif
} // namespace EchoMusic
