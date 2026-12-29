#include "PlaybackRepository_p.h"
#include "SongIdentity.h"
#include "SongMetadataService.h"
#include "DatabaseRecovery.h"
#include "EmbeddedCoverPresentation.h"
#include "ArtistCoverPresentation.h"
#include "SqlDiagnostics.h"
#include "SongPresentation.h"
#include <QDir>
#include <QFileInfo>
#include <QSqlQuery>
#include <QSqlError>
#include <QUuid>
#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QJsonDocument>
#include <utility>
#include <QPointer>
namespace EchoMusic
{
namespace
{
// The history ledger follows the same public version as recent-history deletion.
// Queue and resume identities still belong to the selected source.
QString historyKey(const PlaybackTrack &track, const QString &catalogId)
{
    return catalogId.isEmpty() ? track.stableKey() : QStringLiteral("catalog:") + catalogId;
}

QJsonObject historyProjection(const QJsonObject &snapshot)
{
    auto track = PlaybackTrack::fromSnapshot(snapshot);
    auto presentation = SongPresentation::value(track.toCatalog());
    auto song = presentation.value("song").toObject();
    auto metadata = song.value("metadata").toObject();
    metadata.remove("plugin_data");
    song.insert("metadata", metadata);
    presentation.insert("song", song);
    track.catalogMetadata = PlaybackTrack::publicMetadata(track.catalogMetadata);
    track.catalogMetadata.remove("plugin_data");
    auto projected = track.toDomain();
    projected.insert("_presentation", presentation);
    return projected;
}
} // namespace
PlaybackPayloadSnapshot::~PlaybackPayloadSnapshot()
{
    if (!m_retirement)
        return;
    // Disarming under the same lock keeps a last release on another thread
    // from posting to a storage worker that is already being destroyed.
    const std::lock_guard guard(m_retirement->mutex);
    if (m_retirement->notify)
        m_retirement->notify();
}
PlaybackStorageWorker::PlaybackStorageWorker(QObject *parent,
                                             std::shared_ptr<DatabaseRecovery> recovery)
    : QObject(parent),
      m_recovery(recovery ? std::move(recovery) : std::make_shared<DatabaseRecovery>()),
      m_queueRetirement(std::make_shared<PlaybackPayloadSnapshot::Retirement>()),
      m_retirement(std::make_shared<HistoryPayloadSnapshot::Retirement>())
{
    m_historyCollection.setSingleShot(true);
    m_historyCollection.setInterval(25);
    connect(&m_historyCollection, &QTimer::timeout, this,
            &PlaybackStorageWorker::collectHistoryPayloads);
    m_queueCollection.setSingleShot(true);
    m_queueCollection.setInterval(25);
    connect(&m_queueCollection, &QTimer::timeout, this,
            &PlaybackStorageWorker::collectQueuePayloads);
    m_retirement->notify = [this] {
        QMetaObject::invokeMethod(
            this, [this] { scheduleHistoryCollection(); }, Qt::QueuedConnection);
    };
    m_queueRetirement->notify = [this] {
        QMetaObject::invokeMethod(
            this, [this] { scheduleQueueCollection(); }, Qt::QueuedConnection);
    };
}
DatabaseSchema PlaybackStorageWorker::schema(const QString &path)
{
    return {path, CurrentSchemaVersion, tr("播放数据库")};
}
void PlaybackStorageWorker::acknowledgeRecovery()
{
    m_recovery->acknowledge();
}
PlaybackStorageWorker::~PlaybackStorageWorker()
{
    for (const auto &retirement : {m_retirement, m_queueRetirement}) {
        const std::lock_guard guard(retirement->mutex);
        retirement->notify = {};
    }
    const auto name = m_database.connectionName();
    m_database.close();
    m_database = {};
    if (!name.isEmpty())
        QSqlDatabase::removeDatabase(name);
}
void PlaybackStorageWorker::initialize(const QString &path)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        emit failed(tr("无法创建播放数据目录"));
        return;
    }
    const auto prepared = m_recovery->prepare(
        [this](const QString &message) { emit preparationProgress(message); }, schema(path));
    if (!prepared.error.isEmpty()) {
        emit failed(prepared.error);
        return;
    }
    emit recovered(prepared.notice);
    m_database = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    m_database.setDatabaseName(path);
    m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
    if (!m_database.open()) {
        emit failed(SqlDiagnostics::failure(m_database, "open", m_database.lastError()));
        return;
    }
    QSqlQuery q(m_database);
    // Reading can fail before a version is available (WAL/SHM, I/O, locks).
    // Never classify those failures as an unsupported schema.
    if (!q.exec("PRAGMA user_version") || !q.next()) {
        emit failed(
            tr("无法读取播放数据库版本：%1")
                .arg(SqlDiagnostics::failure(m_database, "read_user_version", q.lastError())));
        return;
    }
    const auto schemaVersion = q.value(0).toInt();
    q.finish();
    if (schemaVersion > CurrentSchemaVersion) {
        SqlDiagnostics::unsupportedVersion(m_database, schemaVersion, CurrentSchemaVersion);
        emit failed(tr("播放数据由较新版本的应用创建或升级，当前版本无法读取（实际版本 %1，"
                       "当前支持至 %2）。请使用新版应用，或恢复升级前的数据备份。")
                        .arg(schemaVersion)
                        .arg(CurrentSchemaVersion));
        return;
    }
    if (!m_database.transaction()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "initialize.begin", m_database.lastError()));
        return;
    }
    for (const auto *sql :
         {"CREATE TABLE IF NOT EXISTS playback_accounts(account_id TEXT PRIMARY KEY,active_queue "
          "TEXT NOT NULL)",
          "CREATE TABLE IF NOT EXISTS playback_queues(account_id TEXT NOT NULL,queue_key TEXT NOT "
          "NULL,title TEXT NOT NULL,current_row INTEGER NOT NULL,ordinal INTEGER NOT NULL,PRIMARY "
          "KEY(account_id,queue_key))",
          "CREATE TABLE IF NOT EXISTS playback_tracks(account_id TEXT NOT NULL,queue_key TEXT NOT "
          "NULL,ordinal INTEGER NOT NULL,catalog_id TEXT NOT NULL,hash TEXT NOT NULL,title TEXT "
          "NOT NULL,artist TEXT NOT NULL,album TEXT NOT NULL,cover TEXT NOT NULL,local_path TEXT "
          "NOT NULL,album_id TEXT NOT NULL,song_id TEXT NOT NULL,duration_ms INTEGER NOT "
          "NULL,next_rank INTEGER NOT NULL,PRIMARY KEY(account_id,queue_key,ordinal),FOREIGN "
          "KEY(account_id,queue_key) REFERENCES playback_queues(account_id,queue_key) ON DELETE "
          "CASCADE)",
          "CREATE TABLE IF NOT EXISTS playback_history(account_id TEXT NOT NULL,track_key TEXT NOT "
          "NULL,catalog_id TEXT NOT NULL,hash TEXT NOT NULL,title TEXT NOT NULL,artist TEXT NOT "
          "NULL,cover TEXT NOT NULL,played_at INTEGER NOT NULL,listened_ms INTEGER NOT "
          "NULL,play_count INTEGER NOT NULL,PRIMARY KEY(account_id,track_key))",
          "CREATE TABLE IF NOT EXISTS listen_room_index(account_id TEXT NOT NULL,room_id TEXT NOT "
          "NULL,snapshot TEXT NOT NULL,ordinal INTEGER NOT NULL,PRIMARY KEY(account_id,room_id))",
          "CREATE TABLE IF NOT EXISTS listen_room_dissolved(account_id TEXT NOT NULL,room_id TEXT "
          "NOT NULL,ordinal INTEGER NOT NULL,PRIMARY KEY(account_id,room_id))",
          "SELECT 1"})
        if (!q.exec(QString::fromLatin1(sql))) {
            const auto message =
                SqlDiagnostics::failure(m_database, "initialize.create_schema", q.lastError());
            m_database.rollback();
            emit failed(message);
            return;
        }
    // Upgrade only this application's schemas. External stores and signed
    // streaming URLs are not imported.
    if (schemaVersion < 2) {
        for (const auto *sql :
             {"ALTER TABLE playback_tracks ADD COLUMN catalog_metadata TEXT NOT NULL DEFAULT '{}'",
              "ALTER TABLE playback_tracks ADD COLUMN catalog_privilege INTEGER NOT NULL DEFAULT 0",
              "ALTER TABLE playback_history ADD COLUMN track_snapshot TEXT NOT NULL DEFAULT '{}'",
              "PRAGMA user_version=2"}) {
            if (!q.exec(QString::fromLatin1(sql))) {
                const auto message =
                    SqlDiagnostics::failure(m_database, "initialize.upgrade_v2", q.lastError());
                m_database.rollback();
                emit failed(message);
                return;
            }
        }
    }
    if (schemaVersion < 3) {
        if (!q.exec("ALTER TABLE playback_accounts ADD COLUMN last_local_queue TEXT NOT NULL "
                    "DEFAULT 'default'") ||
            !q.exec("PRAGMA user_version=3")) {
            const auto message =
                SqlDiagnostics::failure(m_database, "initialize.upgrade_v3", q.lastError());
            m_database.rollback();
            emit failed(message);
            return;
        }
    }
    if (schemaVersion < 4) {
        if (!q.exec(
                "ALTER TABLE playback_queues ADD COLUMN last_used INTEGER NOT NULL DEFAULT 0") ||
            !q.exec("PRAGMA user_version=4")) {
            const auto message =
                SqlDiagnostics::failure(m_database, "initialize.upgrade_v4", q.lastError());
            m_database.rollback();
            emit failed(message);
            return;
        }
    }
    if (schemaVersion < 5 && !q.exec("PRAGMA user_version=5")) {
        const auto message =
            SqlDiagnostics::failure(m_database, "initialize.upgrade_v5", q.lastError());
        m_database.rollback();
        emit failed(message);
        return;
    }
    if (!q.exec("CREATE TABLE IF NOT EXISTS playback_song_payloads(payload_key TEXT PRIMARY "
                "KEY,metadata TEXT NOT NULL)")) {
        m_database.rollback();
        emit failed(
            SqlDiagnostics::failure(m_database, "initialize.payload_schema", q.lastError()));
        return;
    }
    if (schemaVersion < 6) {
        bool columnExists = false;
        if (q.exec("PRAGMA table_info(playback_tracks)"))
            while (q.next())
                columnExists |= q.value(1).toString() == "payload_key";
        q.finish();
        if (!columnExists &&
            !q.exec(
                "ALTER TABLE playback_tracks ADD COLUMN payload_key TEXT NOT NULL DEFAULT ''")) {
            m_database.rollback();
            emit failed(
                SqlDiagnostics::failure(m_database, "initialize.upgrade_v6", q.lastError()));
            return;
        }
        QSqlQuery rows(m_database), insert(m_database), update(m_database);
        if (!rows.exec("SELECT rowid,catalog_metadata FROM playback_tracks")) {
            m_database.rollback();
            emit failed(SqlDiagnostics::failure(m_database, "initialize.upgrade_v6.read",
                                                rows.lastError()));
            return;
        }
        insert.prepare("INSERT INTO playback_song_payloads(payload_key,metadata) VALUES(?,?)");
        update.prepare("UPDATE playback_tracks SET catalog_metadata=?,payload_key=? WHERE rowid=?");
        while (rows.next()) {
            const auto bytes = rows.value(1).toByteArray();
            QJsonParseError error;
            const auto metadata = QJsonDocument::fromJson(bytes, &error);
            if (error.error != QJsonParseError::NoError || !metadata.isObject()) {
                m_database.rollback();
                emit failed(tr("播放队列的曲目资料已损坏"));
                return;
            }
            const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
            insert.bindValue(0, key);
            insert.bindValue(1, bytes);
            update.bindValue(0, QJsonDocument(PlaybackTrack::publicMetadata(metadata.object()))
                                    .toJson(QJsonDocument::Compact));
            update.bindValue(1, key);
            update.bindValue(2, rows.value(0));
            if (!insert.exec() || !update.exec()) {
                m_database.rollback();
                emit failed(tr("升级播放队列资料失败"));
                return;
            }
        }
        if (rows.lastError().isValid() || !q.exec("PRAGMA user_version=6")) {
            m_database.rollback();
            emit failed(tr("升级播放队列资料失败"));
            return;
        }
    }
    if (!q.exec("CREATE TABLE IF NOT EXISTS playback_history_payloads(account_id TEXT NOT "
                "NULL,payload_key TEXT PRIMARY KEY,snapshot TEXT NOT NULL)")) {
        m_database.rollback();
        emit failed(tr("创建历史歌曲资料表失败"));
        return;
    }
    bool historyPayloadColumn = false;
    if (q.exec("PRAGMA table_info(playback_history)"))
        while (q.next())
            historyPayloadColumn |= q.value(1).toString() == "payload_key";
    q.finish();
    if (!historyPayloadColumn) {
        if (!q.exec(
                "ALTER TABLE playback_history ADD COLUMN payload_key TEXT NOT NULL DEFAULT ''")) {
            m_database.rollback();
            emit failed(tr("升级历史歌曲资料失败"));
            return;
        }
        QSqlQuery rows(m_database), insert(m_database), update(m_database);
        if (!rows.exec("SELECT rowid,account_id,track_snapshot FROM playback_history")) {
            m_database.rollback();
            emit failed(tr("读取历史歌曲资料失败"));
            return;
        }
        insert.prepare(
            "INSERT INTO playback_history_payloads(account_id,payload_key,snapshot) VALUES(?,?,?)");
        update.prepare("UPDATE playback_history SET track_snapshot=?,payload_key=? WHERE rowid=?");
        while (rows.next()) {
            const auto bytes = rows.value(2).toByteArray();
            const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
            const auto document = QJsonDocument::fromJson(bytes);
            // Preserve corrupt source bytes for diagnosis; a bad history row
            // reports a history read failure, never blocks unrelated queue startup.
            const auto projected = document.isObject() ? historyProjection(document.object())
                                                       : QJsonObject{{"_invalid", true}};
            insert.bindValue(0, rows.value(1));
            insert.bindValue(1, key);
            insert.bindValue(2, bytes);
            update.bindValue(0, QJsonDocument(projected).toJson(QJsonDocument::Compact));
            update.bindValue(1, key);
            update.bindValue(2, rows.value(0));
            if (!insert.exec() || !update.exec()) {
                m_database.rollback();
                emit failed(tr("升级历史歌曲资料失败"));
                return;
            }
        }
        if (rows.lastError().isValid()) {
            m_database.rollback();
            emit failed(tr("升级历史歌曲资料失败"));
            return;
        }
    }
    if (schemaVersion < 7 &&
        (!q.exec(
             "ALTER TABLE playback_accounts ADD COLUMN position_ms INTEGER NOT NULL DEFAULT 0") ||
         !q.exec("PRAGMA user_version=7"))) {
        const auto error = q.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "initialize.playback_position", error));
        return;
    }
    // Legacy shared queues have no trustworthy listening account. Leave their
    // usage empty until an account explicitly plays them; never infer ownership.
    if (!q.exec("CREATE TABLE IF NOT EXISTS playback_queue_usage(scope_id TEXT NOT NULL,"
                "queue_key TEXT NOT NULL,account_id TEXT NOT NULL,last_used INTEGER NOT NULL,"
                "PRIMARY KEY(scope_id,queue_key,account_id),FOREIGN KEY(scope_id,queue_key) "
                "REFERENCES playback_queues(account_id,queue_key) ON DELETE CASCADE)") ||
        !q.exec("PRAGMA user_version=8")) {
        const auto error = q.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "initialize.queue_usage", error));
        return;
    }
    if (schemaVersion < 9 &&
        !q.exec("ALTER TABLE playback_history ADD COLUMN source INTEGER NOT NULL DEFAULT 0")) {
        const auto message =
            SqlDiagnostics::failure(m_database, "initialize.fm_history_source", q.lastError());
        m_database.rollback();
        emit failed(message);
        return;
    }
    for (const auto *sql :
         {"CREATE TABLE IF NOT EXISTS playback_fm_profile(account_id TEXT PRIMARY KEY,fetched_at "
          "INTEGER NOT NULL,playlists TEXT NOT NULL)",
          "CREATE TABLE IF NOT EXISTS playback_fm_garbage(account_id TEXT NOT NULL,hash TEXT NOT "
          "NULL,mixsong_id TEXT NOT NULL,removed_at INTEGER NOT NULL,PRIMARY KEY(account_id,hash))",
          "CREATE TABLE IF NOT EXISTS playback_resume(account_id TEXT NOT NULL,scope TEXT NOT NULL,"
          "kind TEXT NOT NULL,updated INTEGER NOT NULL,record TEXT NOT NULL,PRIMARY "
          "KEY(account_id,scope))",
          "CREATE INDEX IF NOT EXISTS resume_recency ON playback_resume(account_id,kind,updated "
          "DESC)",
          "PRAGMA user_version=10"}) {
        if (!q.exec(QString::fromLatin1(sql))) {
            const auto message =
                SqlDiagnostics::failure(m_database, "initialize.fm_profile", q.lastError());
            m_database.rollback();
            emit failed(message);
            return;
        }
    }
    if (!m_database.commit()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "initialize.commit", m_database.lastError()));
        return;
    }
    // Queue restore and history reads scan many pages once. Keep a small
    // connection-local working set for later checkpoints and payload lookups.
    for (const auto *sql : {"PRAGMA foreign_keys=ON", "PRAGMA journal_mode=WAL",
                            "PRAGMA synchronous=NORMAL", "PRAGMA cache_size=-512",
                            "CREATE INDEX IF NOT EXISTS playback_history_payload_ref ON "
                            "playback_history(payload_key)",
                            "CREATE INDEX IF NOT EXISTS playback_queue_payload_ref ON "
                            "playback_tracks(payload_key)"})
        if (!q.exec(QString::fromLatin1(sql))) {
            emit failed(
                SqlDiagnostics::failure(m_database, "initialize.configure_wal", q.lastError()));
            return;
        }
    m_valid = true;
    collectPayloads();
}
void PlaybackStorageWorker::load(quint64 account, quint64 revision, bool projectionsOnly)
{
    if (!m_valid)
        return;
    const QString user = QString::number(account);
    PlaybackQueueStates states;
    QString active, lastLocal = "default";
    qint64 positionMs = 0;
    QSqlQuery q(m_database);
    q.prepare("SELECT active_queue,last_local_queue,position_ms FROM playback_accounts WHERE "
              "account_id=?");
    q.addBindValue(user);
    if (!q.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_queues", q.lastError()));
        return;
    }
    if (q.next()) {
        active = q.value(0).toString();
        lastLocal = q.value(1).toString();
        positionMs = qMax<qint64>(0, q.value(2).toLongLong());
    }
    if (q.lastError().isValid()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_queues.fetch_active", q.lastError()));
        return;
    }
    q.finish();
    q.prepare("SELECT queue_key,title,current_row,last_used FROM playback_queues WHERE "
              "account_id=? ORDER BY "
              "ordinal LIMIT 4");
    q.addBindValue(user);
    if (!q.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_queues", q.lastError()));
        return;
    }
    while (q.next()) {
        PlaybackQueueState state{
            q.value(0).toString(), q.value(1).toString(), {}, q.value(2).toInt(), {}};
        state.lastUsed = q.value(3).toULongLong();
        QSqlQuery usage(m_database);
        usage.prepare("SELECT account_id,last_used FROM playback_queue_usage WHERE scope_id=? "
                      "AND queue_key=?");
        usage.addBindValue(user);
        usage.addBindValue(state.key);
        if (!usage.exec()) {
            emit failed(SqlDiagnostics::failure(m_database, "load_queue_usage", usage.lastError()));
            return;
        }
        while (usage.next())
            state.usageByAccount.insert(usage.value(0).toULongLong(), usage.value(1).toULongLong());
        if (usage.lastError().isValid()) {
            emit failed(
                SqlDiagnostics::failure(m_database, "load_queue_usage.fetch", usage.lastError()));
            return;
        }
        QSqlQuery tracks(m_database);
        tracks.setForwardOnly(true);
        tracks.prepare(
            "SELECT "
            "catalog_id,hash,title,artist,album,cover,local_path,album_id,song_id,duration_ms,next_"
            "rank,catalog_metadata,catalog_privilege,payload_key FROM playback_tracks WHERE "
            "account_id=? AND "
            "queue_key=? ORDER BY ordinal");
        tracks.addBindValue(user);
        tracks.addBindValue(state.key);
        if (!tracks.exec()) {
            emit failed(SqlDiagnostics::failure(m_database, "load_queues", tracks.lastError()));
            return;
        }
        QMap<int, QString> next;
        while (tracks.next()) {
            PlaybackTrack t;
            t.id = tracks.value(0).toString();
            t.hash = tracks.value(1).toString();
            t.title = tracks.value(2).toString();
            t.artist = tracks.value(3).toString();
            t.album = tracks.value(4).toString();
            t.cover = tracks.value(5).toString();
            t.localPath = tracks.value(6).toString();
            t.albumId = tracks.value(7).toString().toULongLong();
            t.songId = tracks.value(8).toString().toULongLong();
            t.durationMs = tracks.value(9).toULongLong();
            QJsonParseError metadataError;
            const auto metadata =
                QJsonDocument::fromJson(tracks.value(11).toByteArray(), &metadataError);
            if (metadataError.error != QJsonParseError::NoError || !metadata.isObject()) {
                emit failed(tr("播放队列的曲目资料已损坏"));
                return;
            }
            t.catalogMetadata = metadata.object();
            t.catalogPrivilege = tracks.value(12).toUInt();
            t.payloadKey = tracks.value(13).toString();
            t.payloadLoaded = false;
            if (!projectionsOnly) {
                auto result = hydrate(t);
                if (!result.second.isEmpty()) {
                    emit failed(result.second);
                    return;
                }
                t = std::move(result.first);
            }
            if (tracks.value(10).toInt() >= 0)
                next.insert(tracks.value(10).toInt(), t.key());
            state.tracks.append(std::move(t));
        }
        state.next = next.values();
        if (tracks.lastError().isValid()) {
            emit failed(SqlDiagnostics::failure(m_database, "load_queues.fetch_tracks",
                                                tracks.lastError()));
            return;
        }
        states.append(std::move(state));
    }
    if (q.lastError().isValid()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_queues.fetch", q.lastError()));
        return;
    }
    QStringList keys;
    for (const auto &state : std::as_const(states))
        for (const auto &track : state.tracks)
            if (!track.payloadLoaded)
                keys.append(track.payloadKey);
    if (!keys.isEmpty()) {
        const auto lease = queueLease(keys);
        for (auto &state : states)
            for (auto &track : state.tracks)
                if (!track.payloadLoaded)
                    track.payloadLease = lease;
    }
    emit loaded(account, revision, states, active, lastLocal, positionMs);
}
void PlaybackStorageWorker::savePosition(quint64 account, const QString &queueKey, int currentRow,
                                         const QString &trackKey, qint64 positionMs)
{
    if (!m_valid)
        return;
    QSqlQuery query(m_database);
    query.prepare(
        "UPDATE playback_accounts SET position_ms=? WHERE account_id=? AND "
        "active_queue=? AND position_ms<>? AND EXISTS(SELECT 1 FROM playback_queues q "
        "JOIN playback_tracks t ON t.account_id=q.account_id AND t.queue_key=q.queue_key "
        "AND t.ordinal=q.current_row WHERE q.account_id=playback_accounts.account_id "
        "AND q.queue_key=playback_accounts.active_queue AND q.current_row=? AND "
        "CASE WHEN t.local_path<>'' THEN t.local_path ELSE t.catalog_id||'/'||t.hash END=?)");
    const auto position = qMax<qint64>(0, positionMs);
    query.addBindValue(position);
    query.addBindValue(QString::number(account));
    query.addBindValue(queueKey);
    query.addBindValue(position);
    query.addBindValue(currentRow);
    query.addBindValue(trackKey);
    if (!query.exec())
        emit failed(SqlDiagnostics::failure(m_database, "save_position", query.lastError()));
}

void PlaybackStorageWorker::save(quint64 account, const PlaybackQueueStates &states,
                                 const QString &active, const QString &lastLocal, qint64 positionMs)
{
    if (!m_valid || states.size() > 4)
        return;
    if (!m_database.transaction()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "save_queues.begin", m_database.lastError()));
        return;
    }
    const QString user = QString::number(account);
    QSqlQuery q(m_database);
    bool ok = true;
    q.prepare("DELETE FROM playback_queues WHERE account_id=?");
    q.addBindValue(user);
    ok = q.exec();
    QSqlError writeError = q.lastError();
    const char *operation = "save_queues.delete";
    QSqlQuery queues(m_database), tracks(m_database), usage(m_database);
    usage.prepare("INSERT INTO playback_queue_usage(scope_id,queue_key,account_id,last_used) "
                  "VALUES(?,?,?,?)");
    queues.prepare("INSERT INTO playback_queues VALUES(?,?,?,?,?,?)");
    tracks.prepare("INSERT INTO "
                   "playback_tracks(account_id,queue_key,ordinal,catalog_id,hash,title,artist,"
                   "album,cover,local_path,album_id,song_id,duration_ms,next_rank,catalog_metadata,"
                   "catalog_privilege,payload_key) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    QSqlQuery payloads(m_database), exists(m_database);
    payloads.prepare("INSERT INTO playback_song_payloads(payload_key,metadata) VALUES(?,?) ON "
                     "CONFLICT(payload_key) DO NOTHING");
    exists.prepare("SELECT 1 FROM playback_song_payloads WHERE payload_key=?");
    QStringList storedKeys;
    for (int i = 0; ok && i < states.size(); ++i) {
        const auto &s = states[i];
        queues.bindValue(0, user);
        queues.bindValue(1, s.key);
        queues.bindValue(2, s.title);
        queues.bindValue(3, s.current);
        queues.bindValue(4, i);
        queues.bindValue(5, qint64(s.lastUsed));
        ok = queues.exec();
        if (!ok) {
            writeError = queues.lastError();
            operation = "save_queues.insert_queue";
        }
        for (auto it = s.usageByAccount.cbegin(); ok && it != s.usageByAccount.cend(); ++it) {
            usage.bindValue(0, user);
            usage.bindValue(1, s.key);
            usage.bindValue(2, QString::number(it.key()));
            usage.bindValue(3, qint64(it.value()));
            ok = usage.exec();
            if (!ok) {
                writeError = usage.lastError();
                operation = "save_queues.insert_usage";
            }
        }
        for (int row = 0; ok && row < s.tracks.size(); ++row) {
            const auto &t = s.tracks[row];
            const auto clean = [](const QString &v) { return v.isNull() ? QStringLiteral("") : v; };
            auto metadata = t.catalogMetadata;
            const auto payloadKey = t.payloadKey.isEmpty()
                                        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                                        : t.payloadKey;
            metadata.remove("embedded_cover_url");
            metadata.remove("artist_cover_url");
            if (t.payloadLoaded) {
                payloads.bindValue(0, payloadKey);
                payloads.bindValue(1, QJsonDocument(metadata).toJson(QJsonDocument::Compact));
                ok = payloads.exec();
                if (!ok) {
                    writeError = payloads.lastError();
                    operation = "save_queues.payload";
                    break;
                }
            } else {
                exists.bindValue(0, payloadKey);
                if (!exists.exec() || !exists.next()) {
                    ok = false;
                    writeError = exists.lastError();
                    operation = "save_queues.missing_payload";
                    break;
                }
                exists.finish();
            }
            storedKeys.append(payloadKey);
            metadata = PlaybackTrack::publicMetadata(metadata);
            const QVariantList values{user,
                                      s.key,
                                      row,
                                      clean(t.id),
                                      clean(t.hash),
                                      clean(t.title),
                                      clean(t.artist),
                                      clean(t.album),
                                      clean(hasEmbeddedCover(t.catalogMetadata, t.cover) ||
                                                    hasArtistCover(t.catalogMetadata, t.cover)
                                                ? QString()
                                                : t.cover),
                                      clean(t.localPath),
                                      QString::number(t.albumId),
                                      QString::number(t.songId),
                                      qint64(t.durationMs),
                                      int(s.next.indexOf(t.key())),
                                      QJsonDocument(metadata).toJson(QJsonDocument::Compact),
                                      t.catalogPrivilege,
                                      payloadKey};
            for (int v = 0; v < values.size(); ++v)
                tracks.bindValue(v, values[v]);
            ok = tracks.exec();
            if (!ok) {
                writeError = tracks.lastError();
                operation = "save_queues.insert_track";
            }
        }
    }
    if (ok) {
        q.prepare(
            "INSERT INTO playback_accounts(account_id,active_queue,last_local_queue,position_ms) "
            "VALUES(?,?,?,?) ON CONFLICT(account_id) DO UPDATE SET "
            "active_queue=excluded.active_queue,last_local_queue=excluded.last_local_queue,"
            "position_ms=excluded.position_ms");
        q.addBindValue(user);
        q.addBindValue(active);
        q.addBindValue(lastLocal.isEmpty()
                           ? (active.startsWith("fm/") ? QString("default") : active)
                           : lastLocal);
        q.addBindValue(qMax<qint64>(0, positionMs));
        ok = q.exec();
        if (!ok) {
            writeError = q.lastError();
            operation = "save_queues.select_active";
        }
    }
    if (!ok) {
        SqlDiagnostics::failure(m_database, operation, writeError);
        m_database.rollback();
        emit failed(tr("保存播放队列失败"));
    } else if (!m_database.commit()) {
        const auto error = m_database.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "save_queues.commit", error));
    } else {
        emit saved(storedKeys, queueLease(storedKeys));
        scheduleQueueCollection();
    }
}
std::pair<PlaybackTrack, QString> PlaybackStorageWorker::hydrate(PlaybackTrack track)
{
    if (track.payloadLoaded)
        return {std::move(track), {}};
    if (!m_valid)
        return {{}, tr("播放队列存储不可用")};
    QSqlQuery query(m_database);
    query.prepare("SELECT metadata FROM playback_song_payloads WHERE payload_key=?");
    query.addBindValue(track.payloadKey);
    if (!query.exec())
        return {{}, SqlDiagnostics::failure(m_database, "read_queue_payload", query.lastError())};
    if (!query.next())
        return {{}, tr("播放队列的曲目资料已失效")};
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(query.value(0).toByteArray(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return {{}, tr("播放队列的曲目资料已损坏")};
    auto metadata = document.object();
    const auto previous = PlaybackTrack::publicMetadata(metadata);
    for (auto it = previous.begin(); it != previous.end(); ++it)
        if (!track.catalogMetadata.contains(it.key()))
            metadata.remove(it.key());
    for (auto it = track.catalogMetadata.begin(); it != track.catalogMetadata.end(); ++it)
        metadata.insert(it.key(), it.value());
    track.catalogMetadata = std::move(metadata);
    track.payloadLoaded = true;
    track.payloadLease.reset();
    return {std::move(track), {}};
}
PlaybackPayloadLease PlaybackStorageWorker::queueLease(const QStringList &keys)
{
    auto lease = std::shared_ptr<PlaybackPayloadSnapshot>(new PlaybackPayloadSnapshot);
    lease->m_keys = keys;
    lease->m_retirement = m_queueRetirement;
    m_queueLeases.append(lease);
    return lease;
}
void PlaybackStorageWorker::scheduleQueueCollection()
{
    if (!m_valid)
        return;
    m_queueCollectionCursor = 0;
    if (!m_queueCollection.isActive())
        m_queueCollection.start();
}
void PlaybackStorageWorker::collectQueuePayloads()
{
    if (!m_valid)
        return;
    QSet<QString> pinned;
    QList<PlaybackPayloadLease> leases;
    for (auto it = m_queueLeases.begin(); it != m_queueLeases.end();) {
        if (auto lease = it->lock()) {
            for (const auto &key : lease->m_keys)
                pinned.insert(key);
            leases.append(std::move(lease));
            ++it;
        } else
            it = m_queueLeases.erase(it);
    }
    // Bound scanned rows as well as deletes, including when all old records
    // are pinned. The reference index avoids rescanning every live queue.
    QSqlQuery query(m_database);
    query.prepare("SELECT p.rowid,p.payload_key,EXISTS(SELECT 1 FROM playback_tracks t WHERE "
                  "t.payload_key=p.payload_key) FROM playback_song_payloads p WHERE p.rowid>? "
                  "ORDER BY p.rowid LIMIT 256");
    query.addBindValue(m_queueCollectionCursor);
    if (!query.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "collect_queue.select", query.lastError()));
        return;
    }
    int scanned = 0;
    auto cursor = m_queueCollectionCursor;
    QStringList retired;
    while (query.next()) {
        ++scanned;
        cursor = query.value(0).toLongLong();
        const auto key = query.value(1).toString();
        if (!query.value(2).toBool() && !pinned.contains(key))
            retired.append(key);
    }
    if (query.lastError().isValid()) {
        emit failed(SqlDiagnostics::failure(m_database, "collect_queue.fetch", query.lastError()));
        return;
    }
    query.finish();
    if (!retired.isEmpty()) {
        if (!m_database.transaction()) {
            emit failed(
                SqlDiagnostics::failure(m_database, "collect_queue.begin", m_database.lastError()));
            return;
        }
        query.prepare("DELETE FROM playback_song_payloads WHERE payload_key=?");
        for (const auto &key : retired) {
            query.bindValue(0, key);
            if (!query.exec()) {
                const auto error = query.lastError();
                m_database.rollback();
                emit failed(SqlDiagnostics::failure(m_database, "collect_queue.delete", error));
                return;
            }
        }
        if (!m_database.commit()) {
            const auto error = m_database.lastError();
            m_database.rollback();
            emit failed(SqlDiagnostics::failure(m_database, "collect_queue.commit", error));
            return;
        }
    }
    m_queueCollectionCursor = cursor;
    if (scanned == 256)
        m_queueCollection.start();
}
void PlaybackStorageWorker::collectPayloads()
{
    if (!m_valid)
        return;
    QSqlQuery query(m_database);
    if (!query.exec("DELETE FROM playback_song_payloads WHERE payload_key NOT IN (SELECT "
                    "payload_key FROM playback_tracks)"))
        emit failed(
            SqlDiagnostics::failure(m_database, "retire_queue_payloads", query.lastError()));
    if (!query.exec("DELETE FROM playback_history_payloads WHERE payload_key NOT IN (SELECT "
                    "payload_key FROM playback_history)"))
        emit failed(
            SqlDiagnostics::failure(m_database, "retire_history_payloads", query.lastError()));
}
void PlaybackStorageWorker::scheduleHistoryCollection()
{
    if (m_valid && !m_historyCollection.isActive())
        m_historyCollection.start();
}
void PlaybackStorageWorker::collectHistoryPayloads()
{
    if (!m_valid)
        return;
    QSet<QString> pinned;
    QList<HistoryPayloadLease> leases;
    for (auto it = m_historyLeases.begin(); it != m_historyLeases.end();) {
        if (auto lease = it->lock()) {
            for (const auto &key : lease->m_keys)
                pinned.insert(key);
            leases.append(std::move(lease));
            ++it;
        } else
            it = m_historyLeases.erase(it);
    }
    QSqlQuery query(m_database);
    if (!query.exec("SELECT payload_key FROM playback_history_payloads WHERE payload_key NOT IN "
                    "(SELECT payload_key FROM playback_history)")) {
        emit failed(
            SqlDiagnostics::failure(m_database, "collect_history.select", query.lastError()));
        return;
    }
    QStringList retired;
    while (retired.size() < 256 && query.next()) {
        const auto key = query.value(0).toString();
        if (!pinned.contains(key))
            retired.append(key);
    }
    if (query.lastError().isValid()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "collect_history.fetch", query.lastError()));
        return;
    }
    query.finish();
    if (retired.isEmpty())
        return;
    if (!m_database.transaction()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "collect_history.begin", m_database.lastError()));
        return;
    }
    query.prepare("DELETE FROM playback_history_payloads WHERE payload_key=?");
    for (const auto &key : retired) {
        query.bindValue(0, key);
        if (!query.exec()) {
            const auto error = query.lastError();
            m_database.rollback();
            emit failed(SqlDiagnostics::failure(m_database, "collect_history.delete", error));
            return;
        }
    }
    if (!m_database.commit()) {
        const auto error = m_database.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "collect_history.commit", error));
    } else if (retired.size() == 256)
        scheduleHistoryCollection();
}
void PlaybackStorageWorker::record(quint64 account, const PlaybackTrack &track, qint64 listenedMs,
                                   quint32 source)
{
    if (!m_valid || !track.playable() || listenedMs < 0)
        return;
    if (!m_database.transaction()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "record_history.begin", m_database.lastError()));
        return;
    }
    const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto snapshot = track.toDomain();
    const auto catalogId = SongMetadataService::completionId(snapshot);
    QSqlQuery payload(m_database);
    payload.prepare(
        "INSERT INTO playback_history_payloads(account_id,payload_key,snapshot) VALUES(?,?,?)");
    payload.addBindValue(QString::number(account));
    payload.addBindValue(key);
    payload.addBindValue(QJsonDocument(snapshot).toJson(QJsonDocument::Compact));
    QSqlQuery q(m_database);
    q.prepare("INSERT INTO "
              "playback_history(account_id,track_key,catalog_id,hash,title,artist,cover,played_at,"
              "listened_ms,play_count,track_snapshot,payload_key,source) "
              "VALUES(?,?,?,?,?,?,?,?,?,1,?,?,?) "
              "ON CONFLICT(account_id,track_key) DO UPDATE SET "
              "catalog_id=excluded.catalog_id,hash=excluded.hash,"
              "played_at=excluded.played_at,listened_ms=playback_history.listened_ms+excluded."
              "listened_ms,play_count=playback_history.play_count+1,track_snapshot=excluded.track_"
              "snapshot,payload_key=excluded.payload_key,title=excluded.title,artist=excluded."
              "artist,cover=excluded.cover,source=excluded.source");
    const auto clean = [](const QString &value) {
        return value.isNull() ? QStringLiteral("") : value;
    };
    for (const auto &value :
         QVariantList{QString::number(account), historyKey(track, catalogId), clean(catalogId),
                      clean(track.hash), clean(track.title), clean(track.artist),
                      clean(hasEmbeddedCover(track.catalogMetadata, track.cover) ||
                                    hasArtistCover(track.catalogMetadata, track.cover)
                                ? QString()
                                : track.cover),
                      QDateTime::currentMSecsSinceEpoch(), listenedMs,
                      QJsonDocument(historyProjection(snapshot)).toJson(QJsonDocument::Compact),
                      key, qint64(source)})
        q.addBindValue(value);
    if (!payload.exec() || !q.exec() || !m_database.commit()) {
        const auto error = payload.lastError().isValid() ? payload.lastError()
                           : q.lastError().isValid()     ? q.lastError()
                                                         : m_database.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "record_history", error));
    } else {
        scheduleHistoryCollection();
        emit historyChanged(account);
    }
}

void PlaybackStorageWorker::addHistoryTime(quint64 account, const PlaybackTrack &track,
                                           qint64 listenedMs)
{
    if (!m_valid || !track.playable() || listenedMs <= 0)
        return;
    QSqlQuery q(m_database);
    q.prepare("UPDATE playback_history SET listened_ms=listened_ms+? "
              "WHERE account_id=? AND track_key=?");
    q.addBindValue(listenedMs);
    q.addBindValue(QString::number(account));
    q.addBindValue(historyKey(track, SongMetadataService::completionId(track.toDomain())));
    if (!q.exec())
        emit failed(SqlDiagnostics::failure(m_database, "add_history_time", q.lastError()));
    else
        emit fmProfileChanged(account);
}
void PlaybackStorageWorker::loadHistory(quint64 account, quint64 revision, bool projectionsOnly)
{
    if (!m_valid) {
        emit historyFailed(tr("播放历史存储不可用"), account, revision);
        return;
    }
    // Only the parsed snapshots need to live past each row. Avoid retaining a
    // second result set with every serialized snapshot in the SQL driver.
    QSqlQuery q(m_database);
    q.setForwardOnly(true);
    q.prepare(
        QString(
            "SELECT h.track_key,h.played_at,h.listened_ms,h.play_count,%1,h.rowid,h.payload_key "
            "FROM playback_history h LEFT JOIN playback_history_payloads p ON "
            "p.payload_key=h.payload_key AND p.account_id=h.account_id WHERE h.account_id=? ORDER "
            "BY h.played_at DESC,h.rowid DESC LIMIT 1000")
            .arg(projectionsOnly ? "h.track_snapshot" : "p.snapshot"));
    q.addBindValue(QString::number(account));
    if (!q.exec()) {
        emit historyFailed(SqlDiagnostics::failure(m_database, "load_history", q.lastError()),
                           account, revision);
        return;
    }
    // Rows recorded under a superseded identity (view id changes) may share
    // one hash. Merge those unmatched-upload rows into the newest one so
    // repeats count on a single line; catalog rows never merge.
    struct Row
    {
        QString key, rowid, payloadKey;
        qint64 playedAt = 0, listenedMs = 0, playCount = 0;
    };
    QList<Row> rows;
    QList<QJsonObject> snapshots;
    QHash<QString, int> canonical;
    QSet<int> mergedRows;
    QStringList dropRowids;
    while (q.next()) {
        QJsonParseError error;
        const auto snapshot = QJsonDocument::fromJson(q.value(4).toByteArray(), &error);
        if (error.error != QJsonParseError::NoError || !snapshot.isObject() ||
            snapshot.object().value("_invalid").toBool()) {
            emit historyFailed(tr("播放历史的曲目资料已损坏"), account, revision);
            return;
        }
        Row row{q.value(0).toString(),   q.value(5).toString(),   q.value(6).toString(),
                q.value(1).toLongLong(), q.value(2).toLongLong(), q.value(3).toLongLong()};
        const auto object = snapshot.object();
        const auto hash = object.value("hash").toString().toLower();
        const auto mergeable = !hash.isEmpty() && !songVersionId(object) &&
                               object.value("local_path").toString().isEmpty();
        const auto known = mergeable ? canonical.constFind(hash) : canonical.cend();
        if (known == canonical.cend()) {
            if (mergeable)
                canonical.insert(hash, int(rows.size()));
            rows.append(row);
            snapshots.append(object);
            continue;
        }
        // Older duplicate: disappear, and hand its totals to the newest row.
        auto &first = rows[*known];
        first.listenedMs += row.listenedMs;
        first.playCount += row.playCount;
        mergedRows.insert(*known);
        dropRowids.append(row.rowid);
    }
    if (q.lastError().isValid()) {
        emit historyFailed(SqlDiagnostics::failure(m_database, "load_history.fetch", q.lastError()),
                           account, revision);
        return;
    }
    if (!dropRowids.isEmpty()) {
        // The kept row must carry the merged totals before the duplicates are
        // removed; otherwise a restart would silently drop their plays. Both
        // writes stay in one transaction so a failed delete cannot leave the
        // totals counted twice.
        bool ok = m_database.transaction();
        QSqlError mergeError = m_database.lastError();
        const char *operation = "merge_history.begin";
        if (ok) {
            QSqlQuery update(m_database);
            update.prepare("UPDATE playback_history SET listened_ms=?,play_count=? "
                           "WHERE account_id=? AND rowid=?");
            for (const auto index : std::as_const(mergedRows)) {
                update.bindValue(0, rows[index].listenedMs);
                update.bindValue(1, rows[index].playCount);
                update.bindValue(2, QString::number(account));
                update.bindValue(3, rows[index].rowid);
                ok = update.exec();
                if (!ok) {
                    mergeError = update.lastError();
                    operation = "merge_history.update";
                    break;
                }
                update.finish();
            }
            QSqlQuery cleanup(m_database);
            cleanup.prepare(QStringLiteral("DELETE FROM playback_history WHERE account_id=? AND "
                                           "rowid IN (%1)")
                                .arg(dropRowids.join(u',')));
            cleanup.addBindValue(QString::number(account));
            if (ok && !cleanup.exec()) {
                ok = false;
                mergeError = cleanup.lastError();
                operation = "merge_history.delete";
            }
            if (ok && !m_database.commit()) {
                ok = false;
                mergeError = m_database.lastError();
                operation = "merge_history.commit";
            }
            if (!ok) {
                m_database.rollback();
            }
        }
        if (!ok)
            emit failed(SqlDiagnostics::failure(m_database, operation, mergeError));
    }
    QJsonArray entries;
    for (int i = 0; i < rows.size(); ++i)
        entries.append(QJsonObject{{"key", rows[i].key},
                                   {"played_at", rows[i].playedAt},
                                   {"listened_ms", rows[i].listenedMs},
                                   {"play_count", rows[i].playCount},
                                   {"track", snapshots[i]},
                                   {"payload_key", rows[i].payloadKey}});
    auto lease = std::shared_ptr<HistoryPayloadSnapshot>(new HistoryPayloadSnapshot);
    lease->m_retirement = m_retirement;
    for (const auto &row : rows)
        lease->m_keys.append(row.payloadKey);
    m_historyLeases.append(lease);
    emit historyLoaded(account, revision, entries, std::move(lease));
    scheduleHistoryCollection();
}
std::pair<QList<QJsonObject>, QString> PlaybackStorageWorker::historyTracks(quint64 account,
                                                                            const QStringList &keys)
{
    if (!m_valid)
        return {{}, tr("播放历史存储不可用")};
    if (keys.size() > 128)
        return {{}, tr("播放历史读取数量无效")};
    QList<QJsonObject> values;
    qint64 bytes = 0;
    QSqlQuery query(m_database);
    query.prepare(
        "SELECT snapshot FROM playback_history_payloads WHERE account_id=? AND payload_key=?");
    for (const auto &key : keys) {
        query.bindValue(0, QString::number(account));
        query.bindValue(1, key);
        if (!query.exec() || !query.next())
            return {{}, tr("历史歌曲资料已失效，请重试")};
        const auto payload = query.value(0).toByteArray();
        if (!values.isEmpty() && payload.size() > 2 * 1024 * 1024 - bytes)
            break;
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(payload, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return {{}, tr("播放历史的曲目资料已损坏")};
        values.append(document.object());
        bytes += payload.size();
    }
    return {std::move(values), {}};
}
void PlaybackStorageWorker::removeHistory(quint64 account, const QStringList &keys)
{
    if (!m_valid)
        return;
    if (keys.isEmpty() || keys.size() > 1000) {
        emit historyChanged(account);
        return;
    }
    QStringList marks;
    for (int i = 0; i < keys.size(); ++i)
        marks.append(QStringLiteral("?"));
    QSqlQuery q(m_database);
    q.prepare(
        QStringLiteral("DELETE FROM playback_history WHERE account_id=? AND track_key IN (%1)")
            .arg(marks.join(',')));
    q.addBindValue(QString::number(account));
    for (const auto &key : keys)
        q.addBindValue(key);
    if (!q.exec()) {
        emit historyFailed(SqlDiagnostics::failure(m_database, "remove_history", q.lastError()),
                           account, 0);
        return;
    }
    scheduleHistoryCollection();
    emit historyChanged(account);
}
QString PlaybackStorageWorker::removeHistoryRecords(quint64 account,
                                                    const QHash<QString, qint64> &records)
{
    if (!m_valid)
        return tr("本机播放历史暂不可用");
    if (!m_database.transaction())
        return SqlDiagnostics::failure(m_database, "remove_history", m_database.lastError());
    QSqlQuery query(m_database);
    query.prepare(
        "DELETE FROM playback_history WHERE account_id=? AND track_key=? AND played_at<=?");
    for (auto it = records.cbegin(); it != records.cend(); ++it) {
        query.bindValue(0, QString::number(account));
        query.bindValue(1, it.key());
        query.bindValue(2, it.value());
        if (!query.exec()) {
            const auto error =
                SqlDiagnostics::failure(m_database, "remove_history", query.lastError());
            m_database.rollback();
            return error;
        }
    }
    if (!m_database.commit()) {
        const auto error =
            SqlDiagnostics::failure(m_database, "remove_history", m_database.lastError());
        m_database.rollback();
        return error;
    }
    scheduleHistoryCollection();
    emit historyChanged(account);
    return {};
}
void PlaybackStorageWorker::clearHistory(quint64 account)
{
    if (!m_valid)
        return;
    QSqlQuery q(m_database);
    q.prepare("DELETE FROM playback_history WHERE account_id=?");
    q.addBindValue(QString::number(account));
    if (!q.exec()) {
        emit historyFailed(SqlDiagnostics::failure(m_database, "clear_history", q.lastError()),
                           account, 0);
        return;
    }
    scheduleHistoryCollection();
    emit historyChanged(account);
}
void PlaybackStorageWorker::close()
{
    m_queueCollection.stop();
    m_historyCollection.stop();
    for (const auto &retirement : {m_retirement, m_queueRetirement}) {
        const std::lock_guard guard(retirement->mutex);
        retirement->notify = {};
    }
    collectPayloads();
    m_valid = false;
    m_database.close();
    emit drained();
}
void PlaybackStorageWorker::loadResume(quint64 account, quint64 generation)
{
    if (!m_valid)
        return;
    QSqlQuery q(m_database);
    // Legacy per-song bookmarks are left on disk but never become candidates.
    q.prepare("SELECT record FROM playback_resume WHERE account_id=? "
              "AND (kind!='single' OR scope='single') ORDER BY updated DESC,rowid DESC");
    q.addBindValue(QString::number(account));
    if (!q.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "resume.read", q.lastError()));
        return;
    }
    QJsonArray rows;
    while (q.next()) {
        auto row = QJsonDocument::fromJson(q.value(0).toByteArray()).object();
        if (!row.isEmpty())
            rows.append(row);
    }
    emit resumeLoaded(account, generation, rows);
}
void PlaybackStorageWorker::updateResume(quint64 account, const QString &key,
                                         const QJsonObject &record)
{
    if (!m_valid || key.isEmpty())
        return;
    QSqlQuery q(m_database);
    const auto user = QString::number(account);
    if (record.isEmpty()) {
        q.prepare("DELETE FROM playback_resume WHERE account_id=? AND scope=?");
        q.addBindValue(user);
        q.addBindValue(key);
        if (!q.exec())
            emit failed(SqlDiagnostics::failure(m_database, "resume.remove", q.lastError()));
        return;
    }
    const auto kind = record["kind"].toString();
    if (!m_database.transaction()) {
        emit failed(SqlDiagnostics::failure(m_database, "resume.begin", m_database.lastError()));
        return;
    }
    q.prepare("INSERT OR REPLACE INTO playback_resume(account_id,scope,kind,updated,record) "
              "VALUES(?,?,?,?,?)");
    q.addBindValue(user);
    q.addBindValue(key);
    q.addBindValue(kind);
    q.addBindValue(record["updated"].toInteger());
    q.addBindValue(QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)));
    bool ok = q.exec();
    if (ok && kind != "single") {
        q.prepare(
            "DELETE FROM playback_resume WHERE rowid IN (SELECT rowid FROM playback_resume "
            "WHERE account_id=? AND kind=? ORDER BY updated DESC,rowid DESC LIMIT -1 OFFSET 1000)");
        q.addBindValue(user);
        q.addBindValue(kind);
        ok = q.exec();
    }
    if (!ok || !m_database.commit()) {
        const auto error = ok ? m_database.lastError() : q.lastError();
        m_database.rollback();
        emit failed(SqlDiagnostics::failure(m_database, "resume.update", error));
    }
}
void PlaybackStorageWorker::loadRooms(quint64 account, quint64 revision)
{
    if (!m_valid)
        return;
    QSqlQuery query(m_database);
    query.prepare("SELECT snapshot FROM listen_room_index WHERE account_id=? ORDER BY ordinal");
    query.addBindValue(QString::number(account));
    if (!query.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_rooms", query.lastError()));
        return;
    }
    QJsonArray rooms;
    while (query.next()) {
        const auto value = QJsonDocument::fromJson(query.value(0).toByteArray());
        if (value.isObject())
            rooms.append(value.object());
    }
    if (query.lastError().isValid()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_rooms.fetch", query.lastError()));
        return;
    }
    query.finish();
    query.prepare(
        "SELECT room_id FROM listen_room_dissolved WHERE account_id=? ORDER BY ordinal LIMIT 200");
    query.addBindValue(QString::number(account));
    if (!query.exec()) {
        emit failed(SqlDiagnostics::failure(m_database, "load_rooms", query.lastError()));
        return;
    }
    QStringList dissolved;
    while (query.next())
        dissolved.append(query.value(0).toString());
    if (query.lastError().isValid()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "load_rooms.fetch_dissolved", query.lastError()));
        return;
    }
    emit roomsLoaded(account, revision, rooms, dissolved);
}
void PlaybackStorageWorker::saveRooms(quint64 account, const QJsonArray &rooms,
                                      const QStringList &dissolved)
{
    if (!m_valid || !account)
        return;
    if (!m_database.transaction()) {
        emit failed(
            SqlDiagnostics::failure(m_database, "save_rooms.begin", m_database.lastError()));
        return;
    }
    QSqlQuery query(m_database);
    const auto fail = [this, &query] {
        const auto message =
            SqlDiagnostics::failure(m_database, "save_rooms.write", query.lastError());
        m_database.rollback();
        emit failed(message);
    };
    for (const auto &table :
         {QStringLiteral("listen_room_index"), QStringLiteral("listen_room_dissolved")}) {
        query.prepare("DELETE FROM " + table + " WHERE account_id=?");
        query.addBindValue(QString::number(account));
        if (!query.exec()) {
            fail();
            return;
        }
    }
    for (int row = 0; row < rooms.size(); ++row) {
        const auto room = rooms[row].toObject();
        const auto id = room.value("id").toString();
        if (id.isEmpty())
            continue;
        query.prepare(
            "INSERT INTO listen_room_index(account_id,room_id,snapshot,ordinal) VALUES(?,?,?,?)");
        query.addBindValue(QString::number(account));
        query.addBindValue(id);
        query.addBindValue(QJsonDocument(room).toJson(QJsonDocument::Compact));
        query.addBindValue(row);
        if (!query.exec()) {
            fail();
            return;
        }
    }
    for (int row = 0; row < qMin(200, dissolved.size()); ++row) {
        query.prepare(
            "INSERT INTO listen_room_dissolved(account_id,room_id,ordinal) VALUES(?,?,?)");
        query.addBindValue(QString::number(account));
        query.addBindValue(dissolved[row]);
        query.addBindValue(row);
        if (!query.exec()) {
            fail();
            return;
        }
    }
    if (!m_database.commit())
        emit failed(
            SqlDiagnostics::failure(m_database, "save_rooms.commit", m_database.lastError()));
}
PlaybackRepository::PlaybackRepository(const QString &path, QObject *parent,
                                       std::shared_ptr<DatabaseRecovery> recovery)
    : QObject(parent),
      m_recovery(recovery
                     ? std::move(recovery)
                     : std::make_shared<DatabaseRecovery>(QList<DatabaseSchema>{schema(path)})),
      m_worker(new PlaybackStorageWorker(nullptr, m_recovery))
{
    qRegisterMetaType<PlaybackQueueStates>();
    qRegisterMetaType<HistoryPayloadLease>();
    qRegisterMetaType<PlaybackPayloadLease>();
    m_worker->moveToThread(&m_thread);
    m_thread.setObjectName("echo-playback-storage");
    connect(m_worker, &PlaybackStorageWorker::preparationProgress, this,
            &PlaybackRepository::preparationProgress);
    connect(m_worker, &PlaybackStorageWorker::recovered, this, &PlaybackRepository::recovered);
    connect(m_worker, &PlaybackStorageWorker::loaded, this, &PlaybackRepository::loaded);
    connect(m_worker, &PlaybackStorageWorker::saved, this, &PlaybackRepository::saved);
    connect(m_worker, &PlaybackStorageWorker::historyLoaded, this,
            &PlaybackRepository::historyLoaded);
    connect(m_worker, &PlaybackStorageWorker::historyFailed, this,
            &PlaybackRepository::historyFailed);
    connect(m_worker, &PlaybackStorageWorker::roomsLoaded, this, &PlaybackRepository::roomsLoaded);
    connect(m_worker, &PlaybackStorageWorker::historyChanged, this,
            &PlaybackRepository::historyChanged);
    connect(m_worker, &PlaybackStorageWorker::fmProfileChanged, this,
            &PlaybackRepository::fmProfileChanged);
    connect(m_worker, &PlaybackStorageWorker::failed, this, &PlaybackRepository::failed);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &PlaybackStorageWorker::drained, &m_thread, &QThread::quit,
            Qt::DirectConnection);
    connect(&m_thread, &QThread::finished, this, &PlaybackRepository::closed);
    m_thread.start();
    connect(m_worker, &PlaybackStorageWorker::resumeLoaded, this,
            &PlaybackRepository::resumeLoaded);
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, path] { worker->initialize(path); });
}
PlaybackRepository::~PlaybackRepository()
{
    shutdown();
    m_thread.wait();
}
DatabaseSchema PlaybackRepository::schema(const QString &path)
{
    return PlaybackStorageWorker::schema(path);
}
void PlaybackRepository::acknowledgeRecovery()
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, &PlaybackStorageWorker::acknowledgeRecovery);
}
void PlaybackRepository::load(quint64 a, quint64 r, bool projectionsOnly)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, a, r, projectionsOnly] {
            worker->load(a, r, projectionsOnly);
        });
}
void PlaybackRepository::requestTrack(PlaybackTrack track, QObject *consumer,
                                      std::function<void(PlaybackTrack, QString)> done)
{
    if (m_closing || !consumer)
        return;
    const QPointer<QObject> guard(consumer);
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, guard, track = std::move(track),
                                         done = std::move(done)]() mutable {
        auto result = worker->hydrate(std::move(track));
        QMetaObject::invokeMethod(
            this, [guard, result = std::move(result), done = std::move(done)]() mutable {
                if (guard)
                    done(std::move(result.first), std::move(result.second));
            });
    });
}
void PlaybackRepository::save(quint64 a, const PlaybackQueueStates &s, const QString &key,
                              const QString &lastLocal, qint64 positionMs)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, a, s, key, lastLocal, positionMs] {
            worker->save(a, s, key, lastLocal, positionMs);
        });
}
void PlaybackRepository::savePosition(quint64 account, const QString &queueKey, int currentRow,
                                      const QString &trackKey, qint64 positionMs)
{
    if (!m_closing)
        QMetaObject::invokeMethod(
            m_worker, [worker = m_worker, account, queueKey, currentRow, trackKey, positionMs] {
                worker->savePosition(account, queueKey, currentRow, trackKey, positionMs);
            });
}

void PlaybackRepository::record(quint64 a, const PlaybackTrack &t, qint64 ms, quint32 source)
{
    if (!m_closing)
        QMetaObject::invokeMethod(
            m_worker, [worker = m_worker, a, t, ms, source] { worker->record(a, t, ms, source); });
}
void PlaybackRepository::addHistoryTime(quint64 a, const PlaybackTrack &t, qint64 ms)
{
    if (!m_closing)
        QMetaObject::invokeMethod(
            m_worker, [worker = m_worker, a, t, ms] { worker->addHistoryTime(a, t, ms); });
}
void PlaybackRepository::loadHistory(quint64 a, quint64 r, bool projectionsOnly)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, a, r, projectionsOnly] {
            worker->loadHistory(a, r, projectionsOnly);
        });
}
void PlaybackRepository::requestHistoryTracks(quint64 account, QStringList keys, QObject *consumer,
                                              std::function<void(QList<QJsonObject>, QString)> done)
{
    if (m_closing || !consumer)
        return;
    const QPointer<QObject> guard(consumer);
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, account, keys = std::move(keys),
                                         guard, done = std::move(done)]() mutable {
        auto result = worker->historyTracks(account, keys);
        QMetaObject::invokeMethod(
            this, [guard, result = std::move(result), done = std::move(done)]() mutable {
                if (guard)
                    done(std::move(result.first), std::move(result.second));
            });
    });
}
void PlaybackRepository::removeHistory(quint64 a, const QStringList &keys)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker,
                                  [worker = m_worker, a, keys] { worker->removeHistory(a, keys); });
}
void PlaybackRepository::removeHistoryRecords(quint64 account, QHash<QString, qint64> records,
                                              QObject *consumer, std::function<void(QString)> done)
{
    if (m_closing || !consumer)
        return;
    const QPointer<QObject> guard(consumer);
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, account,
                                         records = std::move(records), guard,
                                         done = std::move(done)]() mutable {
        auto error = worker->removeHistoryRecords(account, records);
        QMetaObject::invokeMethod(
            this, [guard, error = std::move(error), done = std::move(done)]() mutable {
                if (guard)
                    done(std::move(error));
            });
    });
}
void PlaybackRepository::clearHistory(quint64 a)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, a] { worker->clearHistory(a); });
}
void PlaybackRepository::loadResume(quint64 account, quint64 generation)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, account, generation] {
            worker->loadResume(account, generation);
        });
}
void PlaybackRepository::updateResume(quint64 account, const QString &key,
                                      const QJsonObject &record)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, account, key, record] {
            worker->updateResume(account, key, record);
        });
}
void PlaybackRepository::loadRooms(quint64 account, quint64 revision)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, account, revision] {
            worker->loadRooms(account, revision);
        });
}
void PlaybackRepository::saveRooms(quint64 account, const QJsonArray &rooms,
                                   const QStringList &dissolved)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, account, rooms, dissolved] {
            worker->saveRooms(account, rooms, dissolved);
        });
}
void PlaybackRepository::shutdown()
{
    if (std::exchange(m_closing, true))
        return;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->close(); });
}
} // namespace EchoMusic
