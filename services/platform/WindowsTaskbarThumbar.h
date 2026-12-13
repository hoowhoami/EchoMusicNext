#pragma once
#include "TaskbarThumbarState.h"
#include <QImage>
#include <QList>
#include <QObject>
#include <QString>
namespace EchoMusic
{
/// One thumbnail toolbar button. The image is pre-rendered by the shell module
/// so the platform layer stays free of icon/theme dependencies.
struct TaskbarThumbarButton
{
    QImage image;
    QString tooltip;
    bool enabled = true;
    /// Routed back verbatim through buttonClicked().
    int id = 0;
};
/// Windows thumbnail toolbar (ITaskbarList3 thumbbar): the transport buttons
/// beside the taskbar hover preview. Off Windows every call is a no-op.
///
/// Explorer ties the toolbar to the window's taskbar button, so the window is
/// subclassed to learn when that button exists. Clicks arrive there as
/// WM_COMMAND and are translated into a queued signal; running playback work
/// inside the message dispatch would re-enter the shell.
class WindowsTaskbarThumbar final : public QObject
{
    Q_OBJECT
public:
    explicit WindowsTaskbarThumbar(QObject *parent = nullptr);
    ~WindowsTaskbarThumbar() override;
    bool available();
    /// Replaces the button set of the given window. An empty list hides every
    /// button and detaches the host.
    void apply(quintptr hwnd, const QList<TaskbarThumbarButton> &buttons);
    void detach();
    /// Called by the window subclass when a button is pressed.
    void notifyClicked(int id);
    /// Called by the window subclass for a WM_COMMAND of the host window;
    /// logs it with the decoded button, -1 for the window's own commands.
    void traceCommand(quintptr wparam, quintptr lparam, int id);
    /// Explorer's "taskbar button was created" message.
    unsigned taskbarCreatedMessage() const
    {
        return m_taskbarCreatedMessage;
    }
    /// Called by the window subclass once Explorer reports a taskbar button:
    /// the first one, a fresh one after the window was hidden to the tray, or
    /// the shell restarting. The toolbar belongs to that button, so the current
    /// set is added again.
    void buttonCreated();

signals:
    void buttonClicked(int id);

private:
    void releaseIcons();
    /// Pushes the last button set to the current window.
    void push();
    /// ITaskbarList3*, owned here.
    void *m_taskbar = nullptr;
    bool m_attempted = false;
    quintptr m_hwnd = 0;
    bool m_subclassed = false;
    unsigned m_taskbarCreatedMessage = 0;
    /// ECHO_TASKBAR_DIAGNOSTICS=1: logs every WM_COMMAND and every refused
    /// add that an update then landed.
    bool m_diagnostics = false;
    TaskbarThumbarRegistration m_registration;
    /// Last set while attached, so Explorer button recreation does not need
    /// another render. Retiring the host also releases these source images.
    QList<TaskbarThumbarButton> m_buttons;
    /// HICONs handed to Explorer; it reads them after the call returns, so they
    /// outlive the call and are released with the button set.
    QList<quintptr> m_icons;
};
} // namespace EchoMusic
