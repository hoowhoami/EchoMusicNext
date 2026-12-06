#include "PlaybackRepository_p.h"
#include "PersonalFmClientPlaylist.h"
#include "SqlDiagnostics.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QPointer>
#include <QSqlError>
#include <QSqlQuery>
#include <QHash>

namespace EchoMusic
{
PlaybackStorageWorker::FmSnapshot
PlaybackStorageWorker::fmProfile(quint64 account, const std::optional<QJsonArray> &likedTracks)
{
    FmSnapshot result;
    if (!m_valid) {
        result.error = tr("播放存储不可用");
        return result;
    }
    const auto fail = [&](const QSqlQuery &query) {
        result.error = SqlDiagnostics::failure(m_database, "fm_profile.read", query.lastError());
    };
    QJsonArray playlists, history, garbage;
    QSqlQuery query(m_database);
    query.prepare("SELECT fetched_at,playlists FROM playback_fm_profile WHERE account_id=?");
    query.addBindValue(QString::number(account));
    if (!query.exec()) {
        fail(query);
        return result;
    }
    if (query.next()) {
        const auto document = QJsonDocument::fromJson(query.value(1).toByteArray());
        if (document.isArray()) {
            result.fetchedAt = query.value(0).toLongLong();
            playlists = document.array();
        }
    }
    query.finish();
    // Read only the small projected facts, never hydrate 500 full song payloads.
    query.prepare("SELECT hash,catalog_id,played_at,listened_ms,play_count,source,"
                  "json_extract(track_snapshot,'$.duration_ms') FROM playback_history "
                  "WHERE account_id=? AND hash<>'' AND "
                  "COALESCE(json_extract(track_snapshot,'$.local_path'),'')='' AND "
                  "COALESCE(json_extract(track_snapshot,'$.metadata.plugin_source'),'')='' "
                  "ORDER BY played_at DESC,rowid DESC LIMIT 500");
    query.addBindValue(QString::number(account));
    if (!query.exec()) {
        fail(query);
        return result;
    }
    while (query.next()) {
        history.append(QJsonObject{{"hash", query.value(0).toString()},
                                   {"mixsong_id", query.value(1).toString().toLongLong()},
                                   {"played_at", query.value(2).toLongLong()},
                                   {"listened_ms", query.value(3).toLongLong()},
                                   {"play_count", query.value(4).toLongLong()},
                                   {"source", query.value(5).toLongLong()},
                                   {"duration_ms", query.value(6).toLongLong()}});
    }
    if (query.lastError().isValid()) {
        fail(query);
        return result;
    }
    query.finish();
    query.prepare("SELECT hash,mixsong_id,removed_at FROM playback_fm_garbage "
                  "WHERE account_id=? ORDER BY removed_at DESC,rowid DESC LIMIT 100");
    query.addBindValue(QString::number(account));
    if (!query.exec()) {
        fail(query);
        return result;
    }
    while (query.next())
        garbage.append(QJsonObject{{"hash", query.value(0).toString()},
                                   {"mixsong_id", query.value(1).toString().toLongLong()},
                                   {"removed_at_ms", query.value(2).toLongLong()}});
    if (query.lastError().isValid()) {
        fail(query);
        return result;
    }
    result.items = PersonalFmClientPlaylist::build(
        playlists, history, garbage, QDateTime::currentMSecsSinceEpoch(), likedTracks);
    return result;
}
QString PlaybackStorageWorker::saveFmProfile(quint64 account, const QJsonArray &playlists,
                                             qint64 fetchedAt)
{
    if (!m_valid)
        return tr("播放存储不可用");
    QSqlQuery query(m_database);
    query.prepare("SELECT playlists FROM playback_fm_profile WHERE account_id=?");
    query.addBindValue(QString::number(account));
    if (!query.exec())
        return SqlDiagnostics::failure(m_database, "fm_profile.previous", query.lastError());
    QHash<QString, QJsonObject> previous;
    if (query.next())
        for (const auto &value : QJsonDocument::fromJson(query.value(0).toByteArray()).array()) {
            const auto row = value.toObject();
            previous.insert(row.value("key").toString(), row);
        }
    query.finish();
    QJsonArray merged;
    int remaining = PersonalFmClientPlaylist::TotalTrackLimit;
    for (const auto &value : playlists) {
        if (merged.size() >= PersonalFmClientPlaylist::PlaylistLimit)
            break;
        auto row = value.toObject();
        if (!row.contains("tracks")) {
            const auto old = previous.value(row.value("key").toString());
            row.insert("tracks", old.value("tracks").toArray());
        }
        QJsonArray tracks;
        for (const auto &fact : row.value("tracks").toArray()) {
            if (remaining <= 0 || tracks.size() >= PersonalFmClientPlaylist::PlaylistTrackLimit)
                break;
            tracks.append(fact);
            --remaining;
        }
        row.insert("tracks", tracks);
        merged.append(row);
    }
    const auto bytes = QJsonDocument(merged).toJson(QJsonDocument::Compact);
    if (bytes.size() > 2 * 1024 * 1024)
        return tr("FM 推荐资料超过存储预算");
    query.prepare("INSERT INTO playback_fm_profile(account_id,fetched_at,playlists) VALUES(?,?,?) "
                  "ON CONFLICT(account_id) DO UPDATE SET "
                  "fetched_at=excluded.fetched_at,playlists=excluded.playlists");
    query.addBindValue(QString::number(account));
    query.addBindValue(fetchedAt);
    query.addBindValue(bytes);
    if (!query.exec())
        return SqlDiagnostics::failure(m_database, "fm_profile.save", query.lastError());
    emit fmProfileChanged(account);
    return {};
}
void PlaybackStorageWorker::setFmGarbage(quint64 account, const PlaybackTrack &track, bool remove)
{
    if (!m_valid || !account || !track.localPath.isEmpty() ||
        !track.catalogMetadata.value("plugin_source").toString().isEmpty())
        return;
    const auto hash = track.hash.trimmed().toLower();
    if (hash.isEmpty())
        return;
    if (!m_database.transaction()) {
        SqlDiagnostics::failure(m_database, "fm_garbage.begin", m_database.lastError());
        return;
    }
    QSqlQuery query(m_database);
    query.prepare(remove ? "DELETE FROM playback_fm_garbage WHERE account_id=? AND hash=?"
                         : "INSERT INTO playback_fm_garbage(account_id,hash,mixsong_id,removed_at) "
                           "VALUES(?,?,?,?) "
                           "ON CONFLICT(account_id,hash) DO UPDATE SET "
                           "mixsong_id=excluded.mixsong_id,removed_at=excluded.removed_at");
    query.addBindValue(QString::number(account));
    query.addBindValue(hash);
    if (!remove) {
        query.addBindValue(QString::number(track.id.toULongLong()));
        query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    }
    bool ok = query.exec();
    if (ok) {
        query.prepare("DELETE FROM playback_fm_garbage WHERE account_id=? AND rowid NOT IN "
                      "(SELECT rowid FROM playback_fm_garbage WHERE account_id=? ORDER BY "
                      "removed_at DESC,rowid DESC LIMIT 100)");
        query.addBindValue(QString::number(account));
        query.addBindValue(QString::number(account));
        ok = query.exec();
    }
    if (!ok || !m_database.commit()) {
        SqlDiagnostics::failure(m_database, "fm_garbage.save", query.lastError());
        m_database.rollback();
        return;
    }
    emit fmProfileChanged(account);
}
void PlaybackRepository::requestFmProfile(quint64 account, std::optional<QJsonArray> liked,
                                          QObject *consumer,
                                          std::function<void(QJsonArray, qint64, QString)> done)
{
    if (m_closing || !consumer)
        return;
    const QPointer<QObject> guard(consumer);
    const QPointer<PlaybackRepository> owner(this);
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, owner, guard, account,
                                         liked = std::move(liked), done = std::move(done)] {
        auto result = worker->fmProfile(account, liked);
        if (owner)
            QMetaObject::invokeMethod(owner, [guard, result = std::move(result), done]() mutable {
                if (guard)
                    done(std::move(result.items), result.fetchedAt, std::move(result.error));
            });
    });
}
void PlaybackRepository::saveFmProfile(quint64 account, QJsonArray playlists, qint64 fetchedAt,
                                       QObject *consumer, std::function<void(QString)> done)
{
    if (m_closing || !consumer)
        return;
    const QPointer<QObject> guard(consumer);
    const QPointer<PlaybackRepository> owner(this);
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, owner, guard, account,
                                         playlists = std::move(playlists), fetchedAt,
                                         done = std::move(done)] {
        auto error = worker->saveFmProfile(account, playlists, fetchedAt);
        if (owner)
            QMetaObject::invokeMethod(owner, [guard, error = std::move(error), done]() mutable {
                if (guard)
                    done(std::move(error));
            });
    });
}
void PlaybackRepository::setFmGarbage(quint64 account, const PlaybackTrack &track, bool remove)
{
    if (!m_closing)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, account, track, remove] {
            worker->setFmGarbage(account, track, remove);
        });
}
} // namespace EchoMusic
