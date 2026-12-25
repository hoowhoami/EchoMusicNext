#include "AppConstants.h"
#include "SettingsKeys.h"
#include "LogService.h"
#include "CrashDiagnostics.h"
#include "DiagnosticRecords.h"
#include "LogRedaction.h"
#include "LogFiles.h"
#include "QtLogContext.h"
#include "echo_ffi.h"
#include <QStandardPaths>
#include <QDebug>
#include <QScopedValueRollback>
#include <QLoggingCategory>
#include <QMutex>
#include <QWaitCondition>
#include <QThread>
#include <QFile>
#include <QDir>
#include <QDateTime>
#include <QTimeZone>
#include <QLockFile>
#include <QRegularExpression>
#include <QSet>
#include <QCoreApplication>
#include <QDesktopServices>
#include <atomic>
#include <deque>
#include <cstdio>
#include <utility>
#include <QFileInfo>

namespace EchoMusic
{
Q_LOGGING_CATEGORY(loggingLog, "echo.logging")
namespace
{
constexpr size_t capacity = 512;
constexpr qint64 fileLimit = 5 * 1024 * 1024;
constexpr int retainedFiles = 7;
const QStringList levels{QStringLiteral("error"), QStringLiteral("warn"), QStringLiteral("info"),
                         QStringLiteral("debug"), QStringLiteral("verbose")};
std::unique_ptr<EchoMusic::SettingsStore> accessor(const EchoMusic::SettingsStore &settings)
{
    // A new backend retries transient filesystem errors without sharing a thread-bound object.
    return std::make_unique<EchoMusic::SettingsStore>(settings.fileName());
}
uint32_t logLevel(QtMsgType type)
{
    return type == QtDebugMsg                              ? 3
           : type == QtWarningMsg                          ? 1
           : (type == QtCriticalMsg || type == QtFatalMsg) ? 0
                                                           : 2;
}
const char *levelName(uint32_t level, bool fatal)
{
    return fatal        ? "FATAL"
           : level == 0 ? "ERROR"
           : level == 1 ? "WARN"
           : level == 3 ? "DEBUG"
                        : "INFO";
}
QString singleLine(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (const auto c : text) {
        const auto value = c.unicode();
        if (c == u'\n')
            result += QStringLiteral("\\n");
        else if (c == u'\r')
            result += QStringLiteral("\\r");
        else if (c == u'\t')
            result += QStringLiteral("\\t");
        else if (value < 0x20 || (value >= 0x7f && value <= 0x9f) || value == 0x2028 ||
                 value == 0x2029)
            result += QStringLiteral("\\u%1").arg(quint32(value), 4, 16, QLatin1Char('0'));
        else
            result += c;
    }
    return result;
}
struct Record
{
    qint64 time;
    uint32_t level;
    QString target;
    QString message;
    bool fatal = false;
    QString details = {};
};
} // namespace
// The QThread object is host-owned, not used as a worker QObject. Only run()
// touches QFile/console; producers use a bounded try-lock queue and wake it.
class LogSink final : public QThread
{
public:
    LogSink(QString directory, int level, bool console, int retentionDays)
        : m_directory(std::move(directory)), m_level(level), m_console(console),
          m_retentionDays(retentionDays)
    {
    }
    // The export worker waits for accepted records, never the GUI thread.
    bool snapshotForDiagnostics(const QString &directory, const std::atomic_bool &cancel)
    {
        QMutexLocker lock(&m_mutex);
        const auto ticket = ++m_flushRequested;
        m_snapshotDirectory = directory;
        m_snapshotCancel = &cancel;
        m_ready.wakeOne();
        // The borrowed cancel flag stays valid until the writer finishes copying.
        while (m_flushed < ticket && !m_stopping)
            m_flushedReady.wait(&m_mutex, 50);
        return m_flushed >= ticket && m_fileAvailable;
    }
    void setLevel(int level, qint64 diagnosticUntil)
    {
        m_diagnosticUntil.store(diagnosticUntil, std::memory_order_relaxed);
        m_level.store(level, std::memory_order_relaxed);
    }
    void enqueue(uint32_t level, const QString &target, const QString &message, qint64 time = 0,
                 bool fatal = false, const QString &details = {})
    {
        if (!accepts(level))
            return;
        auto metadata = details;
        if (!metadata.isEmpty()) {
            const auto budget = qMax(qsizetype(0), 8192 - message.toUtf8().size());
            while (metadata.toUtf8().size() > budget)
                metadata.truncate(metadata.size() / 2);
        }
        Record record{time ? time : QDateTime::currentMSecsSinceEpoch(),
                      level,
                      target.left(80),
                      message.size() > 8192 ? QStringLiteral("[oversized log omitted]") : message,
                      fatal,
                      std::move(metadata)};
        // Qt producers are control/UI threads; realtime audio emits no Qt logs.
        // Only swap/push state is locked, never formatting or file I/O. A normal
        // writer wakeup must not randomly lose an operation's terminal record.
        const QMutexLocker lock(&m_mutex);
        if (!m_stopping && m_queue.size() < capacity) {
            m_queue.push_back(std::move(record));
            m_ready.wakeOne();
        } else {
            m_dropped.fetch_add(1);
        }
    }
    void enqueueQt(QtMsgType type, const QMessageLogContext &context, const QString &message,
                   qint64 time)
    {
        if (accepts(logLevel(type)))
            enqueue(logLevel(type), QString::fromLatin1(context.category ? context.category : "qt"),
                    message, time, type == QtFatalMsg,
                    m_qtContext.describe(type, context, message));
    }
    void finish()
    {
        {
            QMutexLocker lock(&m_mutex);
            m_stopping = true;
            m_ready.wakeOne();
        }
        wait(); // only after the application event loop/services have stopped
    }

protected:
    void run() override
    {
        QDir directory(m_directory);
        bool fileAlive = directory.mkpath(QStringLiteral("."));
        const auto path = directory.filePath(sessionLogFileName());
        QLockFile active(path + QStringLiteral(".lock"));
        active.setStaleLockTime(0);
        fileAlive = fileAlive && active.tryLock(0);
        int removed = 0, cleanupFailures = 0;
        QLockFile cleanupGate(directory.filePath("crashes/diagnostics.lock"));
        cleanupGate.setStaleLockTime(0);
        const bool hasCrashDirectory = QFileInfo::exists(directory.filePath("crashes"));
        const bool mayClean = !hasCrashDirectory || cleanupGate.tryLock(0);
        if (fileAlive && mayClean) {
            QSet<QString> crashLogStems;
            const std::atomic_bool notCancelled{false};
            for (const auto &record : DiagnosticRecords::scan(m_directory, notCancelled).records)
                if (!record.runLog.isEmpty())
                    crashLogStems.insert(record.runLog.chopped(4));
            // Releases using PID-only filenames have a crash-session lease but
            // no log lease. Read it without acquiring/removing crash artifacts.
            QSet<qint64> livePids;
            const QDir crashes(directory.filePath("crashes"));
            for (const auto &name : crashes.entryList({"*.running"}, QDir::Files)) {
                QLockFile lease(crashes.filePath(name));
                qint64 pid = 0;
                QString host, application;
                if (lease.getLockInfo(&pid, &host, &application))
                    livePids.insert(pid);
            }
            // Only this logger's top-level files, including old PID filenames
            // and rotated segments. A session lease protects every segment of
            // another live process even if it has been quiet past the cutoff.
            const QRegularExpression owned(
                R"(^(echomusicnext-(?:\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2}-\d{3}-)?(\d+))(?:\.\d+)?\.log$)");
            const auto cutoff = QDateTime::currentDateTime().addDays(-m_retentionDays);
            const auto files = directory.entryInfoList({QStringLiteral("echomusicnext-*.log")},
                                                       QDir::Files | QDir::NoSymLinks);
            for (const auto &file : files) {
                const auto match = owned.match(file.fileName());
                if (!match.hasMatch() || file.lastModified() >= cutoff ||
                    livePids.contains(match.captured(2).toLongLong()) ||
                    crashLogStems.contains(match.captured(1)))
                    continue;
                QLockFile lease(directory.filePath(match.captured(1) + ".log.lock"));
                lease.setStaleLockTime(0);
                if (!lease.tryLock(0))
                    continue;
                if (QFile::remove(file.absoluteFilePath()))
                    ++removed;
                else if (QFile::exists(file.absoluteFilePath()))
                    ++cleanupFailures;
            }
        }
        if (cleanupGate.isLocked())
            cleanupGate.unlock();
        QFile file(path);
        fileAlive = fileAlive && file.open(QIODevice::WriteOnly | QIODevice::Append);
        bool consoleAlive = m_console;
        const auto failure = [&](const char *text) {
            if (consoleAlive) {
                if (std::fputs(text, stderr) < 0)
                    consoleAlive = false;
                std::fflush(stderr);
            }
        };
        if (!fileAlive)
            failure("EchoMusicNext: log file unavailable; console logging continues\n");
        const auto write = [&](const Record &record) {
            const auto stamp = QDateTime::fromMSecsSinceEpoch(record.time)
                                   .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
            // One physical UTF-8 line in both destinations. Redact before escaping
            // control characters so multiline messages cannot forge log records
            // or inject terminal escape sequences.
            auto bytes =
                (stamp + ' ' +
                 QString::fromLatin1(levelName(record.level, record.fatal)).leftJustified(5) +
                 " [" + singleLine(record.target) + "] " +
                 singleLine(safeLogMessage(record.message)) + singleLine(record.details))
                    .toUtf8();
            bytes.append('\n');
            if (fileAlive && file.size() > 0 && file.size() + bytes.size() > fileLimit) {
                file.flush();
                // Backups are closed. Copy/truncate the active file on this
                // thread rather than rename an open handle on Windows.
                const auto segment = [&](int n) {
                    return path.left(path.size() - 4) + QStringLiteral(".%1.log").arg(n);
                };
                QFile::remove(segment(retainedFiles - 1));
                for (int n = retainedFiles - 2; n >= 1; --n) {
                    if (QFile::exists(segment(n)) && !QFile::rename(segment(n), segment(n + 1)))
                        fileAlive = false;
                }
                if (fileAlive &&
                    (!QFile::copy(path, segment(1)) || !file.resize(0) || !file.seek(0)))
                    fileAlive = false;
                if (!fileAlive)
                    failure("EchoMusicNext: log rotation failed; console logging continues\n");
            }
            if (fileAlive && file.write(bytes) != bytes.size()) {
                fileAlive = false;
                failure("EchoMusicNext: log write failed; console logging continues\n");
            }
            if (consoleAlive && std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stderr) !=
                                    size_t(bytes.size()))
                consoleAlive = false;
            if (consoleAlive)
                std::fflush(stderr);
        };
        if (removed && accepts(2))
            write({QDateTime::currentMSecsSinceEpoch(), 2, QStringLiteral("echo.logging"),
                   QStringLiteral("Removed %1 expired log files (retention_days=%2)")
                       .arg(removed)
                       .arg(m_retentionDays)});
        if (cleanupFailures && accepts(1))
            write({QDateTime::currentMSecsSinceEpoch(), 1, QStringLiteral("echo.logging"),
                   QStringLiteral("Unable to remove %1 expired log files").arg(cleanupFailures)});
        for (;;) {
            std::deque<Record> batch;
            bool stopping;
            quint64 flushTicket;
            QString snapshotDirectory;
            const std::atomic_bool *snapshotCancel = nullptr;
            {
                QMutexLocker lock(&m_mutex);
                if (m_queue.empty() && !m_stopping && m_flushed == m_flushRequested)
                    m_ready.wait(&m_mutex, 100);
                batch.swap(m_queue);
                stopping = m_stopping;
                flushTicket = m_flushRequested;
                snapshotDirectory = std::exchange(m_snapshotDirectory, {});
                snapshotCancel = std::exchange(m_snapshotCancel, nullptr);
            }
            const auto dropped = m_dropped.exchange(0);
            if (dropped)
                write({QDateTime::currentMSecsSinceEpoch(), 1, QStringLiteral("echo.logging"),
                       QStringLiteral("Dropped %1 log entries (queue capacity)").arg(dropped)});
            for (const auto &record : batch)
                write(record);
            if (fileAlive)
                file.flush();
            bool snapshotOk = fileAlive;
            if (!snapshotDirectory.isEmpty()) {
                // The same writer owns rotation and this snapshot. Producers keep
                // using the bounded queue; no GUI/disk lock is held during copy.
                const auto stem = sessionLogFileName().chopped(4);
                for (int segment = 0; segment < retainedFiles; ++segment) {
                    if (*snapshotCancel) {
                        snapshotOk = false;
                        break;
                    }
                    const auto name = segment == 0 ? sessionLogFileName()
                                                   : stem + QStringLiteral(".%1.log").arg(segment);
                    if (segment && !QFileInfo::exists(directory.filePath(name)))
                        continue;
                    QFile input(directory.filePath(name));
                    QFile output(QDir(snapshotDirectory).filePath(name));
                    if (!input.open(QIODevice::ReadOnly) ||
                        !output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                        snapshotOk = false;
                        continue;
                    }
                    output.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
                    bool complete = true;
                    while (!input.atEnd()) {
                        const auto bytes = input.read(65536);
                        if (*snapshotCancel || bytes.isEmpty() ||
                            output.write(bytes) != bytes.size()) {
                            complete = false;
                            break;
                        }
                    }
                    if (!output.flush())
                        complete = false;
                    output.close();
                    if (!complete) {
                        QFile::remove(output.fileName());
                        snapshotOk = false;
                    }
                }
            }
            {
                QMutexLocker lock(&m_mutex);
                if (!snapshotDirectory.isEmpty())
                    m_fileAvailable = snapshotOk;
                m_flushed = flushTicket;
                m_flushedReady.wakeAll();
            }
            if (stopping)
                break;
        }
    }

private:
    bool accepts(uint32_t level) const
    {
        // Enforce the diagnostic deadline here even while the GUI timer is busy.
        const auto base = m_level.load(std::memory_order_relaxed);
        const auto threshold =
            QDateTime::currentMSecsSinceEpoch() < m_diagnosticUntil.load(std::memory_order_relaxed)
                ? qMax(3, base)
                : base;
        return int(level) <= threshold;
    }
    QString m_directory;
    QtLogContext m_qtContext;
    std::atomic_int m_level;
    std::atomic<qint64> m_diagnosticUntil{0};
    bool m_console;
    int m_retentionDays;
    QMutex m_mutex;
    QWaitCondition m_ready;
    std::deque<Record> m_queue;
    std::atomic<quint64> m_dropped{0};
    QString m_snapshotDirectory;
    const std::atomic_bool *m_snapshotCancel = nullptr;
    QWaitCondition m_flushedReady;
    quint64 m_flushRequested = 0, m_flushed = 0;
    bool m_fileAvailable = false;
    bool m_stopping = false;
};
namespace
{
thread_local qint64 rustEmissionTime = 0;
QMutex sinkMutex;
std::shared_ptr<LogSink> sink;
void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    thread_local bool handling = false;
    if (handling)
        return;
    const QScopedValueRollback guard(handling, true);
    if (type == QtFatalMsg)
        CrashDiagnostics::recordQtFatal(message);
    std::shared_ptr<LogSink> writer;
    {
        const QMutexLocker lock(&sinkMutex);
        writer = sink;
    }
    if (writer)
        writer->enqueueQt(type, context, message, rustEmissionTime);
}
void rustRecord(void *, const EchoLogEntry *entry)
{
    const auto target =
        QByteArray(reinterpret_cast<const char *>(entry->target), qsizetype(entry->target_len));
    const auto message = QString::fromUtf8(reinterpret_cast<const char *>(entry->message),
                                           qsizetype(entry->message_len));
    // Enter Qt's category/message-handler path, never from a Rust producer.
    // Keep the Rust emission time; GUI polling must not shift the recorded
    // event time when the window is busy. No pointer/context survives this call.
    QScopedValueRollback<qint64> emission(rustEmissionTime, qint64(entry->timestamp_ms));
    QLoggingCategory category(target.constData());
    switch (entry->level) {
    case 0:
        qCCritical(category).noquote() << message;
        break;
    case 1:
        qCWarning(category).noquote() << message;
        break;
    case 3:
    case 4:
        qCDebug(category).noquote() << message;
        break;
    default:
        qCInfo(category).noquote() << message;
        break;
    }
}
} // namespace
LogService::LogService(const QString &directory, int level, bool console,
                       EchoMusic::SettingsStore *preferences, bool commandLineLevel)
    : m_directory(directory.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
                            '/' + AppConstants::Paths::logs
                      : directory)
{
    m_level = qBound(0, level, 4);
    int retentionDays = 7;
    if (preferences) {
        m_preferences = accessor(*preferences);
        const auto savedLevel = levels.indexOf(
            m_preferences->value(EchoMusic::SettingsKeys::Logging::Level, "info").toString());
        if (!commandLineLevel && savedLevel >= 0)
            m_level = savedLevel;
        m_responseBody =
            m_preferences->value(EchoMusic::SettingsKeys::Logging::ApiResponseBody, false).toBool();
        bool validRetention = false;
        const auto savedRetention =
            m_preferences->value(EchoMusic::SettingsKeys::Logging::RetentionDays, 7)
                .toInt(&validRetention);
        if (validRetention && savedRetention >= 1 && savedRetention <= 365)
            retentionDays = savedRetention;
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto savedUntil =
            m_preferences->value(EchoMusic::SettingsKeys::Logging::DiagnosticUntil, 0).toLongLong();
        if (savedUntil > now)
            m_diagnosticUntil = qMin(savedUntil, now + 10 * 60000);
    }
    const auto effective = diagnosticActive() ? qMax(3, m_level) : m_level;
    if (!echo_log_start(uint32_t(effective))) {
        qWarning("Unable to start EchoMusicNext logging");
        return;
    }
    m_sink = std::make_shared<LogSink>(m_directory, m_level, console, retentionDays);
    m_sink->setLevel(m_level, m_diagnosticUntil);
    {
        QMutexLocker lock(&sinkMutex);
        sink = m_sink;
    }
    m_sink->start();
    m_diagnosticService = std::make_unique<DiagnosticService>(
        m_directory, [writer = m_sink](const QString &directory, const std::atomic_bool &cancel) {
            return writer->snapshotForDiagnostics(directory, cancel);
        });
    m_previous = qInstallMessageHandler(messageHandler);
    m_active = true;
    echo_log_api_responses(m_responseBody);
    QLoggingCategory::setFilterRules(
        QStringLiteral("echo.*.debug=true\nqml.debug=true\nqml.*.debug=true"));
    connect(&m_poll, &QTimer::timeout, this, [] { echo_log_drain(rustRecord, nullptr); });
    m_poll.start(50);
    m_diagnostics.setInterval(1000);
    connect(&m_diagnostics, &QTimer::timeout, this, [this] {
        if (!diagnosticActive()) {
            m_diagnosticUntil = 0;
            persist(EchoMusic::SettingsKeys::Logging::DiagnosticUntil, 0);
            m_diagnostics.stop();
            applyThreshold();
        }
        emit changed();
    });
    if (diagnosticActive())
        m_diagnostics.start();
    qCInfo(loggingLog).noquote().nospace()
        << "Logging started pid=" << QCoreApplication::applicationPid()
        << " level=" << this->level() << " timezone=" << QTimeZone::systemTimeZoneId()
        << " retention_days=" << retentionDays
        << " file=" << QDir(m_directory).absoluteFilePath(sessionLogFileName());
    qCInfo(loggingLog).noquote() << "Session build:" << CrashDiagnostics::buildDescription();
}
QString LogService::level() const
{
    return levels.at(m_level);
}
bool LogService::diagnosticActive() const
{
    return m_diagnosticUntil > QDateTime::currentMSecsSinceEpoch();
}
int LogService::diagnosticMinutes() const
{
    return int(qMax<qint64>(0, m_diagnosticUntil - QDateTime::currentMSecsSinceEpoch() + 59999) /
               60000);
}
bool LogService::persist(const QString &key, const QVariant &value)
{
    if (!m_preferences)
        return true;
    auto writer = accessor(*m_preferences);
    const auto previous = writer->value(key);
    writer->setValue(key, value);
    writer->sync();
    if (writer->status() == EchoMusic::SettingsStore::NoError)
        return true;
    if (previous.isValid())
        writer->setValue(key, previous);
    else
        writer->remove(key);
    writer->sync();
    emit notice(tr("日志偏好保存失败"));
    return false;
}
void LogService::applyThreshold()
{
    const auto effective = diagnosticActive() ? qMax(3, m_level) : m_level;
    if (m_sink)
        m_sink->setLevel(m_level, m_diagnosticUntil);
    echo_log_set_level(uint32_t(effective));
    echo_log_api_responses(m_responseBody);
}
void LogService::setLevel(const QString &value)
{
    const auto next = levels.indexOf(value);
    if (next < 0 || next == m_level || !persist(EchoMusic::SettingsKeys::Logging::Level, value))
        return;
    m_level = next;
    applyThreshold();
    emit changed();
}
void LogService::setApiResponseBody(bool enabled)
{
    if (enabled == m_responseBody ||
        !persist(EchoMusic::SettingsKeys::Logging::ApiResponseBody, enabled))
        return;
    m_responseBody = enabled;
    applyThreshold();
    emit changed();
}
bool LogService::enableTemporaryDiagnostics()
{
    const auto until = QDateTime::currentMSecsSinceEpoch() + 10 * 60000;
    if (!persist(EchoMusic::SettingsKeys::Logging::DiagnosticUntil, until))
        return false;
    m_diagnosticUntil = until;
    m_diagnostics.start();
    applyThreshold();
    emit changed();
    return true;
}
void LogService::disableTemporaryDiagnostics()
{
    if (!persist(EchoMusic::SettingsKeys::Logging::DiagnosticUntil, 0))
        return;
    m_diagnosticUntil = 0;
    m_diagnostics.stop();
    applyThreshold();
    emit changed();
}
bool LogService::openDirectory()
{
    const bool opened =
        QDir().mkpath(m_directory) && QDesktopServices::openUrl(QUrl::fromLocalFile(m_directory));
    if (!opened)
        emit notice(tr("无法打开运行日志目录"));
    return opened;
}
LogService::~LogService()
{
    m_diagnosticService.reset();
    if (!m_active)
        return;
    m_poll.stop();
    m_diagnostics.stop();
    echo_log_api_responses(false);
    while (echo_log_drain(rustRecord, nullptr) > 0) {
    }
    echo_log_stop();
    qCInfo(loggingLog, "Logging stopped; draining accepted entries");
    qInstallMessageHandler(m_previous);
    {
        QMutexLocker lock(&sinkMutex);
        sink.reset();
    }
    m_sink->finish();
}
} // namespace EchoMusic
