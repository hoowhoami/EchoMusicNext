#include "PluginFileCommit_p.h"
#include <QDir>
#include <QTemporaryDir>
using namespace EchoMusic;
namespace
{
QString commit(const QString &root, const QString &destination, const QByteArray &data)
{
    QTemporaryFile file(root + "/.echo-file-XXXXXX");
    if (!file.open() || file.write(data) != data.size() || !file.flush())
        qFatal("Cannot create staging file");
    file.close();
    try {
        commitNewPluginFile(file, destination);
    } catch (const PluginFileFailure &failure) {
        return failure.code;
    }
    return {};
}
} // namespace
int main()
{
    QTemporaryDir dir;
    if (!dir.isValid())
        qFatal("Cannot create test directory");
    const auto target = dir.filePath("session.json");
    // Exercise the final rename directly, bypassing the earlier conflict check.
    if (!commit(dir.path(), target, "first").isEmpty())
        qFatal("First commit failed");
    if (commit(dir.path(), target, "other") != "AlreadyExists")
        qFatal("A concurrent destination must not be replaced");
    if (commit(dir.path(), dir.filePath("absent/file"), "other") != "WriteError")
        qFatal("Missing parent misreported as a conflict");
    QFile saved(target);
    if (!saved.open(QIODevice::ReadOnly) || saved.readAll() != "first")
        qFatal("Committed data missing or overwritten");
    saved.close();
    if (QDir(dir.path()).entryList(QDir::Files | QDir::Hidden) != QStringList{"session.json"})
        qFatal("Unexpected staging files");
    qInfo("Qt %s: first commit, no-overwrite, error classification and cleanup passed", qVersion());
    return 0;
}
