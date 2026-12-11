#include "WindowsAppIdentity.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>
#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shobjidl.h>
#endif
namespace
{
#ifdef Q_OS_WIN
QString shortcutAumid(const QString &path)
{
    const auto initialized =
        SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    QString result;
    IShellLinkW *link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&link)))) {
        IPersistFile *file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
            if (SUCCEEDED(file->Load(native.c_str(), STGM_READ))) {
                IPropertyStore *store = nullptr;
                if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
                    PROPVARIANT value;
                    PropVariantInit(&value);
                    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value))) {
                        PWSTR text = nullptr;
                        if (SUCCEEDED(PropVariantToStringAlloc(value, &text)) && text) {
                            result = QString::fromWCharArray(text);
                            CoTaskMemFree(text);
                        }
                    }
                    PropVariantClear(&value);
                    store->Release();
                }
            }
            file->Release();
        }
        link->Release();
    }
    if (initialized)
        CoUninitialize();
    return result;
}
bool writeRawShortcut(const QString &path, const QString &target)
{
    const auto initialized =
        SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    const auto nativeTarget = QDir::toNativeSeparators(target).toStdWString();
    const auto nativeWorkingDirectory =
        QDir::toNativeSeparators(QFileInfo(target).absolutePath()).toStdWString();
    bool written = false;
    IShellLinkW *link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&link)))) {
        link->SetPath(nativeTarget.c_str());
        link->SetWorkingDirectory(nativeWorkingDirectory.c_str());
        IPersistFile *file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
            written = SUCCEEDED(file->Save(nativePath.c_str(), TRUE));
            file->Release();
        }
        link->Release();
    }
    if (initialized)
        CoUninitialize();
    return written;
}
#endif
} // namespace
class WindowsAppIdentityTest final : public QObject
{
    Q_OBJECT
private slots:
#ifdef Q_OS_WIN
    void writesShortcutWithStableAppUserModelId();
    void stampsExistingShortcut();
#endif
};
void WindowsAppIdentityTest::writesShortcutWithStableAppUserModelId()
{
#ifdef Q_OS_WIN
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto shortcut = directory.filePath(QStringLiteral("EchoMusicNext.lnk"));
    const auto expected = EchoMusic::WindowsAppIdentity::appUserModelId();
    QVERIFY(!expected.isEmpty());
    QVERIFY(EchoMusic::WindowsAppIdentity::writeShortcut(
        shortcut, QCoreApplication::applicationFilePath(), expected));
    QVERIFY(QFileInfo::exists(shortcut));
    QCOMPARE(shortcutAumid(shortcut), expected);
#endif
}
void WindowsAppIdentityTest::stampsExistingShortcut()
{
#ifdef Q_OS_WIN
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto shortcut = directory.filePath(QStringLiteral("EchoMusicNext.lnk"));
    const auto target = QCoreApplication::applicationFilePath();
    QVERIFY(writeRawShortcut(shortcut, target));
    QCOMPARE(shortcutAumid(shortcut), QString());
    QVERIFY(EchoMusic::WindowsAppIdentity::stampShortcut(shortcut));
    QCOMPARE(shortcutAumid(shortcut), EchoMusic::WindowsAppIdentity::appUserModelId());
#endif
}
QTEST_GUILESS_MAIN(WindowsAppIdentityTest)
#include "WindowsAppIdentityTest.moc"
