#include "SongCatalogModel.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSocketNotifier>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTextStream>
#include <cstdio>
#include <QElapsedTimer>
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <libproc.h>
#include <unistd.h>
#endif
using namespace EchoMusic;
namespace EchoMusic
{
class SongCatalogStorageTestAccess
{
public:
    static bool idle(const SongCatalogModel &model)
    {
        return !model.m_store || (!model.m_writing && !model.m_presentationWriting &&
                                  model.m_dirtyPresentations.isEmpty() &&
                                  model.m_writeCursor == model.m_entries.size());
    }
    static int residentPayloads(const SongCatalogModel &model)
    {
        int count = 0;
        for (const auto &entry : model.m_entries)
            count += entry.record == 0;
        return count;
    }
    static int residentPresentations(const SongCatalogModel &model)
    {
        int count = 0;
        for (int i = 0; i < model.totalCount(); ++i)
            count += bool(model.viewFor(i));
        return count;
    }
};
} // namespace EchoMusic
/// Controlled, paged replay of a local domain corpus. No API, images, audio or
/// QObject inspection is injected into the user's running application.
namespace
{
QJsonObject memorySnapshot()
{
    QJsonObject result;
#ifdef Q_OS_MACOS
    task_vm_info_data_t vm{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm), &count) ==
        KERN_SUCCESS) {
        result["footprint_bytes"] = qint64(vm.phys_footprint);
        result["rss_bytes"] = qint64(vm.resident_size);
    }
    malloc_statistics_t statistics{};
    malloc_zone_statistics(nullptr, &statistics);
    result["malloc_live_bytes"] = qint64(statistics.size_in_use);
    rusage_info_v4 usage{};
    if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t *>(&usage)) == 0)
        result["peak_footprint_bytes"] = qint64(usage.ri_lifetime_max_phys_footprint);
#endif
    return result;
}
} // namespace
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 3 || (args[1] != "dense" && args[1] != "sqlite" && args[1] != "display"))
        return 2;
    QFile input(args[2]);
    if (!input.open(QIODevice::ReadOnly))
        return 3;
    const auto repeats = args.size() >= 4 ? args[3].toInt() : 1;
    if (repeats < 1)
        return 2;
    QTemporaryDir directory;
    SessionDatabase database(directory.path());
    SongCatalogModel model;
    if (args[1] != "dense")
        model.enableSessionStorage(database);
    const int maximumRows = args.size() >= 5 ? args[4].toInt() : 0;
    QJsonObject baseline;
    int parsedRows = 0;
    QTimer feed, settle;
    feed.setSingleShot(true);
    settle.setSingleShot(true);
    int repetition = 0, exitCode = 0;
    qint64 sourceBytes = 0;
    bool finished = false, announced = false, windowRequested = false;
    const auto fail = [&] {
        exitCode = 4;
        feed.stop();
        settle.stop();
        database.shutdown();
    };
    QObject::connect(&model, &SongCatalogModel::readFailed, &app, fail);
    QObject::connect(&database, &SessionDatabase::closed, &app, [&] { app.exit(exitCode); });
    QObject::connect(&feed, &QTimer::timeout, &app, [&] {
        if (announced || !SongCatalogStorageTestAccess::idle(model))
            return;
        if (finished) {
            if (!settle.isActive())
                settle.start(1000);
            return;
        }
        QJsonArray rows;
        while (rows.size() < 100) {
            if (maximumRows > 0 && parsedRows >= maximumRows) {
                finished = true;
                break;
            }
            const auto line = input.readLine();
            if (line.isEmpty() && input.atEnd()) {
                if (++repetition == repeats) {
                    finished = true;
                    break;
                }
                if (!input.seek(0)) {
                    fail();
                    return;
                }
                continue;
            }
            QJsonParseError error;
            const auto value = QJsonDocument::fromJson(line, &error);
            if (error.error != QJsonParseError::NoError || !value.isObject()) {
                fail();
                return;
            }
            sourceBytes += line.size();
            rows.append(value.object());
            ++parsedRows;
        }
        if (!rows.isEmpty())
            model.appendSongs(rows);
        if (SongCatalogStorageTestAccess::idle(model))
            feed.start();
    });
    QObject::connect(&database, &SessionDatabase::capacityAvailable, &app, [&] {
        if (!announced && !settle.isActive())
            feed.start();
    });
    QObject::connect(&settle, &QTimer::timeout, &app, [&] {
        if (!SongCatalogStorageTestAccess::idle(model) || database.pendingJobs()) {
            feed.start();
            return;
        }
        if (!windowRequested) {
            windowRequested = true;
            model.setPresentationWindow(&app, std::max(0, model.count() - 32), model.count() - 1);
            feed.start();
            return;
        }
        if (args[1] != "dense" &&
            (!SongCatalogStorageTestAccess::idle(model) || database.pendingJobs())) {
            feed.start();
            return;
        }
        announced = true;
        QDir root(directory.path());
        qint64 cacheBytes = 0;
        for (const auto &name : root.entryList({"run-*"}, QDir::Dirs | QDir::NoDotAndDotDot))
            cacheBytes += QFileInfo(root.filePath(name + "/session.sqlite")).size();
        const QJsonObject result{
            {"mode", args[1]},
            {"rows", model.totalCount()},
            {"source_utf8_bytes", sourceBytes},
            {"cache_file_bytes", cacheBytes},
            {"resident_payloads", SongCatalogStorageTestAccess::residentPayloads(model)},
            {"resident_presentations", SongCatalogStorageTestAccess::residentPresentations(model)},
            {"display_architecture", "source-resident"},
            {"baseline_memory", baseline},
            {"final_memory", memorySnapshot()}};
        QTextStream output(stdout);
        output << QJsonDocument(result).toJson(QJsonDocument::Compact) << Qt::endl;
    });
    QSocketNotifier stop(fileno(stdin), QSocketNotifier::Read);
    QObject::connect(&stop, &QSocketNotifier::activated, &app, [&] {
        stop.setEnabled(false);
        feed.stop();
        settle.stop();
        database.shutdown();
    });
    // Both modes warm the same driver/worker. The SQLite mode's data/cache
    // costs remain part of the result rather than being subtracted away.
    if (!database.submit(
            &app,
            [](QSqlDatabase &db, const QString &error) {
                QSqlQuery query(db);
                return error.isEmpty() && query.exec("SELECT 1") && query.next();
            },
            [&](bool ok) {
                if (ok) {
                    baseline = memorySnapshot();
                    feed.start();
                } else
                    fail();
            }))
        return 5;
    return app.exec();
}
