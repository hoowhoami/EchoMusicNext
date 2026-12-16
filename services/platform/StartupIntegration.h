#pragma once
#include <QString>
namespace EchoMusic
{
/// Native login-item registration is independent of how this process started.
/// Test/nonpersistent windows disable platform access entirely.
class StartupIntegration final
{
public:
    explicit StartupIntegration(bool native) : m_native(native) {}
    bool enabled() const;
    QString setEnabled(bool enabled);
    static QString desktopEntry(const QString &executable);
    static QString windowsCommand(const QString &executable);
    void upgradeLoginItem();

    // GUI thread, at process launch only. Never updated by preference changes
    // or by an activation forwarded from another instance.
    static constexpr auto autoStartOption = "autostart";
    static void markAutoStarted()
    {
        s_autoStarted = true;
    }
    static bool autoStarted()
    {
        return s_autoStarted;
    }
#ifdef Q_OS_MACOS
    static void observeMacLaunch();
#endif

private:
    static inline bool s_autoStarted = false;
    bool m_native;
};
} // namespace EchoMusic
