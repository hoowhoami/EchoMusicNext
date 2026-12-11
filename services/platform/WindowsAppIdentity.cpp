#include "WindowsAppIdentity.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif
namespace EchoMusic
{
QString WindowsAppIdentity::appUserModelId()
{
    return QStringLiteral(ECHO_APPLICATION_ID);
}
void WindowsAppIdentity::publish()
{
#ifdef Q_OS_WIN
    // The shell copies the string, so the temporary wide string's lifetime ends
    // with this call.
    const auto aumid = appUserModelId().toStdWString();
    SetCurrentProcessExplicitAppUserModelID(aumid.c_str());
#endif
}
#ifdef Q_OS_WIN
namespace
{
/// CoInitializeEx is per-thread and reference counted. Qt's Windows plugin has
/// usually initialized the GUI thread already; then this increments the count
/// and the destructor decrements it again, which is the documented balance.
class ScopedCom final
{
public:
    ScopedCom()
        : m_ownsCall(
              SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
    {
    }
    ~ScopedCom()
    {
        if (m_ownsCall)
            CoUninitialize();
    }
    ScopedCom(const ScopedCom &) = delete;
    ScopedCom &operator=(const ScopedCom &) = delete;

private:
    bool m_ownsCall;
};
QString knownFolder(REFKNOWNFOLDERID folder)
{
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &path))) {
        if (path)
            CoTaskMemFree(path);
        return {};
    }
    const auto result = QString::fromWCharArray(path);
    CoTaskMemFree(path);
    return result;
}
QString canonicalOrAbsolute(const QString &path)
{
    if (path.isEmpty())
        return {};
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}
bool samePath(const QString &left, const QString &right)
{
    const auto a = canonicalOrAbsolute(left);
    const auto b = canonicalOrAbsolute(right);
    return !a.isEmpty() && !b.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
}
bool sameExecutableName(const QString &target)
{
    if (target.isEmpty())
        return false;
    return QFileInfo(target).fileName().compare(
               QFileInfo(QCoreApplication::applicationFilePath()).fileName(),
               Qt::CaseInsensitive) == 0;
}
struct ShortcutInfo
{
    QString target;
    QString appUserModelId;
    bool hasAppUserModelId = false;
};
/// Reads the target and shell identity of an existing shortcut. The property
/// store is the same one Explorer uses for System.AppUserModel.ID.
bool readShortcut(const QString &shortcutPath, ShortcutInfo &info)
{
    ScopedCom com;
    const auto nativeShortcut = QDir::toNativeSeparators(shortcutPath).toStdWString();
    IShellLinkW *link = nullptr;
    if (FAILED(
            CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        return false;
    IPersistFile *file = nullptr;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
        link->Release();
        return false;
    }
    bool read = false;
    if (SUCCEEDED(file->Load(nativeShortcut.c_str(), STGM_READ))) {
        wchar_t target[32768]{};
        if (SUCCEEDED(link->GetPath(target, 32768, nullptr, SLGP_RAWPATH))) {
            info.target = QString::fromWCharArray(target);
            IPropertyStore *store = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value))) {
                    PWSTR text = nullptr;
                    if (SUCCEEDED(PropVariantToStringAlloc(value, &text)) && text) {
                        info.appUserModelId = QString::fromWCharArray(text);
                        info.hasAppUserModelId = true;
                    }
                    if (text)
                        CoTaskMemFree(text);
                }
                PropVariantClear(&value);
                store->Release();
            }
            read = true;
        }
    }
    file->Release();
    link->Release();
    return read;
}
/// Changes only System.AppUserModel.ID, preserving the shortcut's target,
/// arguments, icon and description. Used for shortcuts the user may have
/// customised (desktop and taskbar pins).
bool setShortcutAppUserModelId(const QString &shortcutPath, const QString &appUserModelId)
{
    ScopedCom com;
    const auto nativeShortcut = QDir::toNativeSeparators(shortcutPath).toStdWString();
    const auto nativeAumid = appUserModelId.toStdWString();
    IShellLinkW *link = nullptr;
    if (FAILED(
            CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        return false;
    IPersistFile *file = nullptr;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
        link->Release();
        return false;
    }
    bool written = false;
    IPropertyStore *store = nullptr;
    if (SUCCEEDED(file->Load(nativeShortcut.c_str(), STGM_READWRITE)) &&
        SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(InitPropVariantFromString(nativeAumid.c_str(), &value))) {
            written = SUCCEEDED(store->SetValue(PKEY_AppUserModel_ID, value)) &&
                      SUCCEEDED(store->Commit()) &&
                      SUCCEEDED(file->Save(nativeShortcut.c_str(), TRUE));
            PropVariantClear(&value);
        }
        store->Release();
    }
    file->Release();
    link->Release();
    if (written)
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, nativeShortcut.c_str(), nullptr);
    return written;
}
bool repairExistingShortcut(const QString &shortcutPath)
{
    ShortcutInfo info;
    if (!readShortcut(shortcutPath, info) || !sameExecutableName(info.target))
        return false;
    if (info.hasAppUserModelId && info.appUserModelId == WindowsAppIdentity::appUserModelId())
        return true;
    return setShortcutAppUserModelId(shortcutPath, WindowsAppIdentity::appUserModelId());
}
/// Ensures the per-user Start Menu entry exists and points at this executable.
/// A stale target is replaced; an unchanged target keeps all other fields and
/// only receives the missing shell id.
bool ensureStartMenuShortcutFile(const QString &shortcutPath, const QString &targetPath)
{
    if (QFileInfo::exists(shortcutPath)) {
        ShortcutInfo info;
        if (!readShortcut(shortcutPath, info))
            return false;
        if (!samePath(info.target, targetPath))
            return WindowsAppIdentity::writeShortcut(shortcutPath, targetPath,
                                                     WindowsAppIdentity::appUserModelId());
        if (info.hasAppUserModelId && info.appUserModelId == WindowsAppIdentity::appUserModelId())
            return true;
        return setShortcutAppUserModelId(shortcutPath, WindowsAppIdentity::appUserModelId());
    }
    if (!QDir().mkpath(QFileInfo(shortcutPath).absolutePath()))
        return false;
    return WindowsAppIdentity::writeShortcut(shortcutPath, targetPath,
                                             WindowsAppIdentity::appUserModelId());
}
QStringList taskbarPinnedShortcuts()
{
    QStringList result;
    const auto roaming = knownFolder(FOLDERID_RoamingAppData);
    if (roaming.isEmpty())
        return result;
    // Same directory Explorer uses for User Pinned\TaskBar shortcuts.
    const QDir directory(roaming +
                         QStringLiteral("/Microsoft/Internet Explorer/Quick Launch/User Pinned/"
                                        "TaskBar"));
    const auto entries = directory.entryList({QStringLiteral("*.lnk")}, QDir::Files);
    for (const auto &entry : entries.mid(0, 512))
        result.append(directory.filePath(entry));
    return result;
}
bool isAllUsersStartMenuShortcutCurrent(const QString &targetPath)
{
    const auto programs = knownFolder(FOLDERID_CommonPrograms);
    if (programs.isEmpty())
        return false;
    const auto shortcut =
        QDir(programs).filePath(QStringLiteral("EchoMusicNext/EchoMusicNext.lnk"));
    if (!QFileInfo::exists(shortcut))
        return false;
    ShortcutInfo info;
    if (!readShortcut(shortcut, info) || !samePath(info.target, targetPath))
        return false;
    if (info.hasAppUserModelId && info.appUserModelId == WindowsAppIdentity::appUserModelId())
        return true;
    // A per-machine install can usually only be repaired by an elevated
    // installer. If this process happens to be elevated, fix it here; otherwise
    // leave the all-users entry alone and fall back to the per-user entry.
    return setShortcutAppUserModelId(shortcut, WindowsAppIdentity::appUserModelId());
}
} // namespace
#endif
bool WindowsAppIdentity::ensureShortcuts()
{
#ifdef Q_OS_WIN
    const auto target = QCoreApplication::applicationFilePath();
    if (target.isEmpty())
        return false;
    bool verified = false;
    // New installs get a stamped per-machine entry from the installer. Avoid
    // adding a duplicate per-user entry when that one is already correct.
    const bool allUsersShortcutCurrent = isAllUsersStartMenuShortcutCurrent(target);
    const auto programs = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if (!programs.isEmpty()) {
        const auto folder = QDir(programs).filePath(QStringLiteral("EchoMusicNext"));
        const auto shortcut = QDir(folder).filePath(QStringLiteral("EchoMusicNext.lnk"));
        if (allUsersShortcutCurrent) {
            // Repair an older per-user copy so it cannot start the player with
            // the implicit shell identity, but do not create a duplicate entry.
            if (QFileInfo::exists(shortcut))
                verified = repairExistingShortcut(shortcut) || verified;
            verified = true;
        } else {
            verified = ensureStartMenuShortcutFile(shortcut, target) || verified;
        }
    }
    const auto desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (!desktop.isEmpty()) {
        const auto shortcut = QDir(desktop).filePath(QStringLiteral("EchoMusicNext.lnk"));
        if (QFileInfo::exists(shortcut))
            verified = repairExistingShortcut(shortcut) || verified;
    }
    const auto publicDesktop = knownFolder(FOLDERID_PublicDesktop);
    if (!publicDesktop.isEmpty()) {
        const auto shortcut = QDir(publicDesktop).filePath(QStringLiteral("EchoMusicNext.lnk"));
        if (QFileInfo::exists(shortcut))
            verified = repairExistingShortcut(shortcut) || verified;
    }
    bool taskbarChanged = false;
    for (const auto &shortcut : taskbarPinnedShortcuts()) {
        ShortcutInfo info;
        if (!readShortcut(shortcut, info) || !sameExecutableName(info.target))
            continue;
        if (info.hasAppUserModelId && info.appUserModelId == appUserModelId()) {
            verified = true;
            continue;
        }
        if (setShortcutAppUserModelId(shortcut, appUserModelId())) {
            taskbarChanged = true;
            verified = true;
        }
    }
    if (taskbarChanged) {
        // SHCNE_UPDATEITEM alone does not make the pinned button re-read its
        // identity; broadcast an association change as the icon service does.
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    }
    return verified;
#else
    return false;
#endif
}
bool WindowsAppIdentity::stampShortcut(const QString &shortcutPath)
{
#ifdef Q_OS_WIN
    return setShortcutAppUserModelId(shortcutPath, appUserModelId());
#else
    Q_UNUSED(shortcutPath);
    return false;
#endif
}
bool WindowsAppIdentity::writeShortcut(const QString &shortcutPath, const QString &targetPath,
                                       const QString &appUserModelId)
{
#ifdef Q_OS_WIN
    const auto nativeShortcut = QDir::toNativeSeparators(shortcutPath).toStdWString();
    const auto nativeTarget = QDir::toNativeSeparators(targetPath).toStdWString();
    const auto nativeWorkingDirectory =
        QDir::toNativeSeparators(QFileInfo(targetPath).absolutePath()).toStdWString();
    const auto nativeAumid = appUserModelId.toStdWString();
    ScopedCom com;
    IShellLinkW *link = nullptr;
    if (FAILED(
            CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
        return false;
    link->SetPath(nativeTarget.c_str());
    link->SetWorkingDirectory(nativeWorkingDirectory.c_str());
    link->SetIconLocation(nativeTarget.c_str(), 0);
    link->SetDescription(L"EchoMusicNext");
    bool written = false;
    IPropertyStore *store = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(InitPropVariantFromString(nativeAumid.c_str(), &value))) {
            written = SUCCEEDED(store->SetValue(PKEY_AppUserModel_ID, value)) &&
                      SUCCEEDED(store->Commit());
            PropVariantClear(&value);
        }
        store->Release();
    }
    IPersistFile *file = nullptr;
    if (written && SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
        written = SUCCEEDED(file->Save(nativeShortcut.c_str(), TRUE));
        file->Release();
    } else {
        written = false;
    }
    link->Release();
    if (written)
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, nativeShortcut.c_str(), nullptr);
    return written;
#else
    Q_UNUSED(shortcutPath);
    Q_UNUSED(targetPath);
    Q_UNUSED(appUserModelId);
    return false;
#endif
}
} // namespace EchoMusic
