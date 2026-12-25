#pragma once
#include <QFileInfo>
#include <QTemporaryFile>
namespace EchoMusic
{
struct PluginFileFailure
{
    QString code, message;
};
inline void commitNewPluginFile(QTemporaryFile &temporary, const QString &destination)
{
    // close() can retain the Windows handle. Let the owning file engine perform
    // the no-overwrite rename, then disarm cleanup only for the committed file.
    if (!temporary.rename(destination)) {
        if (QFileInfo::exists(destination))
            throw PluginFileFailure{"AlreadyExists", "The destination changed before commit"};
        throw PluginFileFailure{"WriteError", temporary.errorString()};
    }
    temporary.setAutoRemove(false);
}
} // namespace EchoMusic
