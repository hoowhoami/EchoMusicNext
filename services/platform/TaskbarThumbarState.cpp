#include "TaskbarThumbarState.h"
namespace EchoMusic
{
int taskbarThumbarClickId(unsigned message, quintptr wparam)
{
    if (message != TaskbarThumbarCommand)
        return -1;
    // The click lives in the two low words, as in LOWORD and HIWORD.
    const unsigned command = unsigned(wparam & 0xffffffffu);
    if (command >> 16 != TaskbarThumbarClicked)
        return -1;
    const unsigned id = command & 0xffffu;
    if (id < TaskbarThumbarIdBase || id >= TaskbarThumbarIdBase + TaskbarThumbarIdCount)
        return -1;
    return int(id);
}
void TaskbarThumbarRegistration::buttonCreated()
{
    m_ready = true;
    m_count = 0;
}
void TaskbarThumbarRegistration::reset()
{
    m_ready = false;
    m_count = 0;
}
TaskbarThumbarRegistration::Action TaskbarThumbarRegistration::plan(int count) const
{
    if (!m_ready || count <= 0)
        return Action::Wait;
    return count == m_count ? Action::Update : Action::Add;
}
void TaskbarThumbarRegistration::settle(int count, bool accepted)
{
    m_count = accepted ? count : 0;
}
} // namespace EchoMusic
