#include "PluginFileCapture_p.h"
#include "PluginImportResult_p.h"
#include <QBuffer>
#include <QFile>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrentRun>
#include <QtTest>
#include <stdexcept>
#ifdef Q_OS_MACOS
#include <libproc.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <unistd.h>
#endif

using namespace EchoMusic;
class ReportedSizeBuffer : public QBuffer
{
public:
    qint64 reported = 0;
    qint64 size() const override
    {
        return reported;
    }
};
class FailedRead : public QIODevice
{
public:
    int reads = 0;
    qint64 size() const override
    {
        return 1;
    }

protected:
    qint64 readData(char *, qint64) override
    {
        ++reads;
        setErrorString("read failure");
        return -1;
    }
    qint64 writeData(const char *, qint64) override
    {
        return -1;
    }
};
class PluginImportCaptureTest : public QObject
{
    Q_OBJECT
private slots:
    void installedDirectoryImportMemory()
    {
        const auto source = qEnvironmentVariable("ECHO_PLUGIN_CAPTURE_DIRECTORY");
        if (source.isEmpty())
            QSKIP("Set ECHO_PLUGIN_CAPTURE_DIRECTORY to profile an installed package without user "
                  "data");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto report = [](const QString &phase, qint64 elapsed, const QString &hash) {
            QJsonObject values{{"phase", phase},
                               {"elapsedNs", elapsed},
                               {"hash", hash},
                               {"instrumented", qEnvironmentVariableIsSet("MallocStackLogging")}};
#ifdef Q_OS_MACOS
            task_vm_info_data_t vm{};
            mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
            if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm),
                          &count) == KERN_SUCCESS) {
                values["footprintBytes"] = qint64(vm.phys_footprint);
                values["rssBytes"] = qint64(vm.resident_size);
            }
            rusage_info_v4 usage{};
            if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4,
                                reinterpret_cast<rusage_info_t *>(&usage)) == 0)
                values["peakFootprintBytes"] = qint64(usage.ri_lifetime_max_phys_footprint);
            malloc_statistics_t statistics{};
            malloc_zone_statistics(nullptr, &statistics);
            values["mallocLiveBytes"] = qint64(statistics.size_in_use);
#endif
            qInfo().noquote() << "import-memory"
                              << QJsonDocument(values).toJson(QJsonDocument::Compact);
        };
        report("before", 0, {});
        QString hash;
        for (int pass = 0; pass < 4; ++pass) {
            QElapsedTimer timer;
            timer.start();
            const auto package =
                PluginPackage::importDirectory(source, root.filePath("images"), "memory-probe");
            const auto elapsed = timer.nsecsElapsed();
            QVERIFY2(package.error.isEmpty(), qPrintable(package.error));
            if (pass == 0)
                hash = package.contentHash;
            QCOMPARE(package.contentHash, hash);
            report(pass == 0 ? "cold" : QString("warm-%1").arg(pass), elapsed, hash);
        }
    }
    void actualArchiveCapturePreservesContentHash()
    {
        const auto archive = qEnvironmentVariable("ECHO_PLUGIN_CAPTURE_ARCHIVE");
        if (archive.isEmpty())
            QSKIP("Set ECHO_PLUGIN_CAPTURE_ARCHIVE to check an actual published package");
        QTemporaryDir root;
        const auto source = root.filePath("source");
        QVERIFY2(PluginPackage::extractArchive(archive, source).isEmpty(), qPrintable(archive));
        qint64 bytes = 0;
        int count = 0;
        QDirIterator files(source, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            bytes += files.fileInfo().size();
            ++count;
        }
        const auto imported =
            PluginPackage::importDirectory(source, root.filePath("images"), "capture-test");
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
        const auto expected = qEnvironmentVariable("ECHO_PLUGIN_CAPTURE_HASH");
        if (!expected.isEmpty())
            QCOMPARE(imported.contentHash, expected);
        qInfo() << "Actual import files" << count << "bytes" << bytes << "hash"
                << imported.contentHash;
    }
    void streamingCacheRepairPreservesLeasedImageAndExecutableIdentity()
    {
        QTemporaryDir root;
        const auto source = root.filePath("source");
        QVERIFY(QDir().mkpath(source));
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(put(
            source + "/manifest.json",
            R"({"format":"echomod","schemaVersion":1,"id":"stream-test","name":"stream","version":"1.0.0","kind":"qml-js","entry":"entry.mjs","requires":{"hostVersion":">=0.1.0","sdkVersion":">=1.0.0","features":[]},"capabilities":[],"contexts":["main"]})"));
        QVERIFY(put(source + "/entry.mjs", "export function activate() {}"));
        QVERIFY(put(source + "/large.bin", QByteArray(2 * 1024 * 1024 + 17, 'x')));
        const auto images = root.filePath("images");
        const auto first = PluginPackage::importDirectory(source, images, "test");
        QVERIFY2(first.error.isEmpty(), qPrintable(first.error));
        const auto warm = PluginPackage::importDirectory(source, images, "test");
        QVERIFY2(warm.error.isEmpty(), qPrintable(warm.error));
        QCOMPARE(warm.root, first.root);
        const auto cached = first.root + "/large.bin";
        QVERIFY(QFile::setPermissions(cached, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(put(cached, "corrupted"));
        const auto repaired = PluginPackage::importDirectory(source, images, "test");
        QVERIFY2(repaired.error.isEmpty(), qPrintable(repaired.error));
        QCOMPARE(repaired.contentHash, first.contentHash);
        QVERIFY(repaired.root != first.root);
        QFile old(cached);
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), QByteArray("corrupted"));
        QFile copy(repaired.root + "/large.bin");
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), QByteArray(2 * 1024 * 1024 + 17, 'x'));
#ifndef Q_OS_WIN
        const auto asset = source + "/large.bin";
        QVERIFY(
            QFile::setPermissions(asset, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto executable = PluginPackage::importDirectory(source, images, "test");
        QVERIFY2(executable.error.isEmpty(), qPrintable(executable.error));
        QVERIFY(executable.contentHash != first.contentHash);
        QVERIFY(QFileInfo(executable.root + "/large.bin").permission(QFile::ExeOwner));
        QVERIFY(QFile::remove(executable.root + "/large.bin"));
        QVERIFY(QFile::link(asset, executable.root + "/large.bin"));
        const auto unlink = PluginPackage::importDirectory(source, images, "test");
        QVERIFY2(unlink.error.isEmpty(), qPrintable(unlink.error));
        QVERIFY(unlink.root != executable.root);
        QVERIFY(!QFileInfo(unlink.root + "/large.bin").isSymLink());
#endif
    }
    void manySmallFilesRetainOnlyTheirActualBytes()
    {
        QTemporaryDir root;
        QList<QByteArray> retained;
        qint64 capacity = 0;
        for (int i = 0; i < 256; ++i) {
            QFile file(root.filePath(QString::number(i)));
            QVERIFY(file.open(QIODevice::ReadWrite));
            const auto expected = QByteArray::number(i) + QByteArray(32, 'x');
            QCOMPARE(file.write(expected), expected.size());
            QVERIFY(file.seek(0));
            auto capture = PluginPackageDetail::captureFile(file, 128ll * 1024 * 1024);
            QVERIFY2(capture.error.isEmpty(), qPrintable(capture.error));
            QCOMPARE(capture.bytes, expected);
            capacity += capture.bytes.capacity();
            retained.append(capture.bytes);
        }
        QVERIFY2(capacity < 1024 * 1024, qPrintable(QString::number(capacity)));
        QCOMPARE(retained.size(), 256);
    }
    void changedAndUnreadableFilesFailBeforePublishing()
    {
        ReportedSizeBuffer file;
        file.setData("abc");
        file.reported = 2;
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(PluginPackageDetail::captureFile(file, 10).error.contains("changed"));
        QVERIFY(file.seek(0));
        file.reported = 4;
        QVERIFY(PluginPackageDetail::captureFile(file, 10).error.contains("truncated"));
        QVERIFY(file.seek(0));
        file.reported = 1000000000;
        QVERIFY(PluginPackageDetail::captureFile(file, 10).error.contains("byte limit"));
        QCOMPARE(file.pos(), 0);
        FailedRead broken;
        QVERIFY(broken.open(QIODevice::ReadOnly));
        QVERIFY(!PluginPackageDetail::captureFile(broken, 10).error.isEmpty());
        QVERIFY(broken.reads > 0);
        QBuffer empty;
        QVERIFY(empty.open(QIODevice::ReadOnly));
        const auto captured = PluginPackageDetail::captureFile(empty, 0);
        QVERIFY(captured.error.isEmpty());
        QVERIFY(captured.bytes.isEmpty());
    }
    void workerAndFutureExceptionsBecomeInstallationFailures()
    {
        auto failed = PluginRuntimeDetail::importedPackage(
            "test-plugin", "import worker",
            []() -> PluginPackage { throw std::runtime_error("controlled import failure"); });
        QCOMPARE(failed.id, "test-plugin");
        QVERIFY(failed.error.contains("controlled import failure"));
        auto future = QtConcurrent::run(
            []() -> PluginPackage { throw std::runtime_error("future import failure"); });
        const auto forwarded = PluginRuntimeDetail::importedPackage(
            "test-plugin", "import completion", [&] { return future.result(); });
        QVERIFY(forwarded.error.contains("future import failure"));
        const auto retried =
            PluginRuntimeDetail::importedPackage("test-plugin", "import retry", [] {
                PluginPackage package;
                package.id = "test-plugin";
                return package;
            });
        QVERIFY(retried.error.isEmpty());
    }
};
QTEST_GUILESS_MAIN(PluginImportCaptureTest)
#include "PluginImportCaptureTest.moc"
