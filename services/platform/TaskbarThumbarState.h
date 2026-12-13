#pragma once
#include <QtGlobal>
namespace EchoMusic
{
/// WM_COMMAND, which Explorer posts to the host window when a thumbnail
/// toolbar button is pressed. Spelled out so the decoding is testable without
/// the Windows SDK; the adapter checks it against the SDK value.
inline constexpr unsigned TaskbarThumbarCommand = 0x0111;
/// THBN_CLICKED, the notification code in HIWORD(wParam) of that message.
inline constexpr unsigned TaskbarThumbarClicked = 0x1800;
/// Qt numbers its native menu commands from 1 upward. A private base far above
/// any real menu keeps the toolbar's commands apart from them.
inline constexpr unsigned TaskbarThumbarIdBase = 0xec00;
inline constexpr unsigned TaskbarThumbarIdCount = 32;
/// Decodes a thumbnail toolbar click. Returns the button id, or -1 when the
/// message is not one.
///
/// Only the message and wParam carry the click: the id in LOWORD(wParam) and
/// the notification in HIWORD(wParam). lParam is the toolbar control on
/// Windows 10 and null on Windows 11, so it is not consulted.
int taskbarThumbarClickId(unsigned message, quintptr wparam);
/// What Explorer holds for one window's thumbnail toolbar. Explorer ties the
/// toolbar to the taskbar button: buttons cannot be added before the button
/// exists, and a set it already holds can only be altered in place.
class TaskbarThumbarRegistration
{
public:
    enum class Action
    {
        /// No taskbar button yet. The set is kept until Explorer reports one.
        Wait,
        /// Explorer holds no set: add it.
        Add,
        /// Explorer holds this set: update it in place.
        Update
    };
    /// Explorer reports a taskbar button for the window: the first one, a fresh
    /// one after the window was hidden, or the shell restarting.
    void buttonCreated();
    /// Lets go of the window and of everything Explorer held for it.
    void reset();
    /// How to push a set of `count` buttons.
    Action plan(int count) const;
    /// Records the outcome of a push. A refused push leaves Explorer without
    /// the set, so the next push starts over from Add.
    void settle(int count, bool accepted);

private:
    bool m_ready = false;
    int m_count = 0;
};
} // namespace EchoMusic
