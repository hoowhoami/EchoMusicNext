#include "StartupIntegration.h"
#include <QCoreApplication>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
namespace EchoMusic
{
#ifdef Q_OS_MACOS
bool macLoginItemEnabled();
QString setMacLoginItemEnabled(bool enabled);
#endif
namespace
{
#ifdef Q_OS_LINUX
QString linuxEntryPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) +
           "/autostart/EchoMusicNext.desktop";
}
#endif
QString autoStartSuffix()
{
    return QStringLiteral(" --") + StartupIntegration::autoStartOption;
}
QString makeDesktopEntry(const QString &executable, bool marked)
{
    if (executable.isEmpty() || executable.contains('=') || executable.contains(QChar::Null))
        return {};
    // Desktop Entry applies string-value unescaping BEFORE Exec argument
    // unquoting. Two layers are required: a path backslash needs four in the
    // file; a quoted dollar sign needs two. Never pass this through a shell.
    auto escaped = executable;
    escaped.replace("\\", "\\\\")
        .replace("\"", "\\\"")
        .replace("`", "\\`")
        .replace("$", "\\$")
        .replace("%", "%%");
    escaped.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t");
    return "[Desktop Entry]\nType=Application\nName=EchoMusicNext\nExec=\"" + escaped + "\"" +
           (marked ? autoStartSuffix() : QString()) +
           "\nTerminal=false\nX-GNOME-Autostart-enabled=true\n";
}
QString quotedWindowsPath(QString executable)
{
    return "\"" + executable.replace('/', '\\') + "\"";
}
#ifndef Q_OS_MACOS
enum class LoginItem
{
    Other,
    Legacy,
    Marked
};
LoginItem loginItem()
{
    const auto executable = QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    QSettings startup("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      QSettings::NativeFormat);
    const auto value = startup.value("EchoMusicNext").toString();
    if (value == StartupIntegration::windowsCommand(executable))
        return LoginItem::Marked;
    if (value == quotedWindowsPath(executable))
        return LoginItem::Legacy;
#else
    QFile file(linuxEntryPath());
    if (!file.open(QIODevice::ReadOnly))
        return LoginItem::Other;
    const auto expected = StartupIntegration::desktopEntry(executable).toUtf8();
    if (expected.isEmpty())
        return LoginItem::Other;
    const auto value = file.read(expected.size() + 1);
    if (value == expected)
        return LoginItem::Marked;
    if (value == makeDesktopEntry(executable, false).toUtf8())
        return LoginItem::Legacy;
#endif
    return LoginItem::Other;
}
#endif
} // namespace
QString StartupIntegration::desktopEntry(const QString &executable)
{
    return makeDesktopEntry(executable, true);
}
QString StartupIntegration::windowsCommand(const QString &executable)
{
    return quotedWindowsPath(executable) + autoStartSuffix();
}
bool StartupIntegration::enabled() const
{
    if (!m_native)
        return false;
#ifdef Q_OS_MACOS
    return macLoginItemEnabled();
#else
    return loginItem() != LoginItem::Other;
#endif
}
void StartupIntegration::upgradeLoginItem()
{
#ifndef Q_OS_MACOS
    // Only upgrade our exact old registration for this binary. A missing or
    // customized entry is not permission to register or overwrite anything.
    if (m_native && loginItem() == LoginItem::Legacy) {
        const auto error = setEnabled(true);
        if (!error.isEmpty())
            qWarning().noquote() << error;
    }
#endif
}
QString StartupIntegration::setEnabled(bool enabled)
{
    if (!m_native)
        return QCoreApplication::translate("StartupIntegration",
                                           "当前运行环境不提供系统自启动注册");
#ifdef Q_OS_MACOS
    return setMacLoginItemEnabled(enabled);
#elif defined(Q_OS_WIN)
    QSettings startup("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      QSettings::NativeFormat);
    if (enabled)
        startup.setValue("EchoMusicNext", windowsCommand(QCoreApplication::applicationFilePath()));
    else
        startup.remove("EchoMusicNext");
    startup.sync();
    return startup.status() == QSettings::NoError
               ? QString()
               : QCoreApplication::translate("StartupIntegration", "系统自启动设置失败");
#else
    const auto path = linuxEntryPath();
    if (!enabled) {
        if (!QFile::exists(path) || QFile::remove(path))
            return {};
    } else if (QDir().mkpath(QFileInfo(path).absolutePath())) {
        QSaveFile file(path);
        const auto bytes = desktopEntry(QCoreApplication::applicationFilePath()).toUtf8();
        if (bytes.isEmpty())
            return QCoreApplication::translate("StartupIntegration",
                                               "应用路径无法注册为系统自启动项");
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit())
            return {};
    }
    return QCoreApplication::translate("StartupIntegration", "系统自启动设置失败");
#endif
}
} // namespace EchoMusic
