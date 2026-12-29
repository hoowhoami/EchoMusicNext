#include "HistoryService.h"
#include "PlaybackService.h"
#include "SongPresentation.h"
#include <QDate>
#include <QDateTime>
#include <QLocale>
#include <QQmlEngine>
#include <QSet>
#include <algorithm>

namespace EchoMusic
{
namespace
{
QJsonObject historyTrackSong(const QJsonObject &track)
{
    auto metadata = track["metadata"].toObject();
    QJsonArray artists;
    if (metadata["artist_refs"].isArray()) {
        artists = metadata["artist_refs"].toArray();
    } else if (!track["artist"].toString().isEmpty()) {
        artists.append(QJsonObject{{"name", track["artist"]}});
    }
    return {{"id", track["id"]},
            {"song_id", track["song_id"]},
            {"hash", track["hash"]},
            {"local_path", track["local_path"]},
            {"title", track["title"]},
            {"artists", artists},
            {"album_id", track["album_id"]},
            {"album_title", track["album"]},
            {"duration_ms", track["duration_ms"]},
            {"cover_url", track["cover"]},
            {"privilege", track["privilege"]},
            {"metadata", metadata}};
}
QJsonObject historySong(const QJsonObject &entry)
{
    auto song = historyTrackSong(entry["track"].toObject());
    auto metadata = song["metadata"].toObject();
    for (const auto &key : {"played_at", "play_count", "listened_ms"})
        metadata[key] = entry[key];
    metadata["history_key"] = entry["key"];
    song["metadata"] = metadata;
    return song;
}
// A plugin may use one source ID for several releases. Resolve collisions before
// publishing even the first window so playback, statistics and removal agree.
QSet<QString> repeatedSourceIds(const QJsonArray &entries)
{
    QSet<QString> seen, repeated;
    for (const auto &entry : entries) {
        const auto id = entry.toObject().value("track").toObject().value("id").toString();
        if (seen.contains(id))
            repeated.insert(id);
        else
            seen.insert(id);
    }
    return repeated;
}
QJsonObject normalizeHistoryEntry(QJsonObject entry, const QSet<QString> &repeated)
{
    auto track = entry["track"].toObject();
    const auto id = track.value("id").toString();
    const auto version = SongMetadataService::completionId(track);
    QString canonical;
    if (!version.isEmpty()) {
        if (!repeated.contains(id) && !id.toULongLong())
            return entry;
        canonical = version;
    } else {
        const auto hash = track["hash"].toString().trimmed().toLower();
        if (hash.isEmpty() || !track["local_path"].toString().isEmpty() ||
            !track["metadata"].toObject()["plugin_source"].toString().isEmpty())
            return entry;
        canonical = QStringLiteral("cloud:%1").arg(hash);
    }
    if (id == canonical)
        return entry;
    track["id"] = canonical;
    entry["track"] = track;
    return entry;
}
QString compact(qint64 value)
{
    return QLocale(QLocale::Chinese, QLocale::China).toString(value);
}
QString listenDuration(qint64 seconds)
{
    if (seconds <= 0)
        return QObject::tr("0 分钟");
    const auto minutes = std::max<qint64>(1, qRound64(seconds / 60.0));
    if (minutes < 60)
        return QObject::tr("%1 分钟").arg(minutes);
    const double hours = seconds / 3600.0;
    if (hours < 100)
        return hours >= 10 ? QObject::tr("%1 小时").arg(QString::number(hours, 'f', 0))
                           : QObject::tr("%1 小时").arg(QString::number(hours, 'f', 1));
    const double days = hours / 24.0;
    return days >= 10 ? QObject::tr("%1 天").arg(QString::number(days, 'f', 0))
                      : QObject::tr("%1 天").arg(QString::number(days, 'f', 1));
}
QString playDate(const QDateTime &at)
{
    return at.isValid() ? QObject::tr("%1月%2日 %3:%4")
                              .arg(at.date().month())
                              .arg(at.date().day())
                              .arg(at.time().hour(), 2, 10, QChar('0'))
                              .arg(at.time().minute(), 2, 10, QChar('0'))
                        : QObject::tr("未知");
}
QStringList artistNames(const QJsonObject &track)
{
    QStringList names;
    const auto refs = track["metadata"].toObject()["artist_refs"].toArray();
    for (const auto &value : refs) {
        const auto name = value.toObject()["name"].toString().trimmed();
        if (!name.isEmpty())
            names.append(name);
    }
    if (!names.isEmpty())
        return names;
    auto text = track["artist"].toString();
    text.replace(QRegularExpression(QStringLiteral("\\s*(?:,|，|、|/|&| feat\\.?| ft\\.?)\\s*"),
                                    QRegularExpression::CaseInsensitiveOption),
                 QStringLiteral("\n"));
    for (const auto &name : text.split('\n', Qt::SkipEmptyParts))
        if (!name.trimmed().isEmpty())
            names.append(name.trimmed());
    if (names.isEmpty())
        names.append(QObject::tr("未知歌手"));
    return names;
}
QVariantMap buildStats(const QJsonArray &entries)
{
    struct Artist
    {
        QString name;
        qint64 plays = 0, songs = 0;
    };
    struct Album
    {
        QString name, cover;
        qint64 coverPlays = -1;
        qint64 plays = 0, songs = 0;
    };
    struct Song
    {
        QString key, id, title, artist, cover;
        qint64 plays = 0;
        QDateTime at;
    };
    qint64 totalPlays = 0, listenedMs = 0, replayed = 0;
    QDateTime latest, oldest;
    QMap<QString, Artist> artists;
    QMap<QString, Album> albums;
    QList<Song> songs;
    QList<QDateTime> playedAts;
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        const auto track = entry["track"].toObject();
        const auto plays = std::max<qint64>(1, entry["play_count"].toInteger());
        const auto timestamp = entry["played_at"].toInteger();
        const auto at = timestamp > 0 ? QDateTime::fromMSecsSinceEpoch(timestamp) : QDateTime{};
        totalPlays += plays;
        // This is the settled listening ledger, not duration multiplied by plays.
        listenedMs += std::max<qint64>(0, entry["listened_ms"].toInteger());
        if (plays > 1)
            ++replayed;
        if (at.isValid()) {
            playedAts.append(at);
            if (!latest.isValid() || at > latest)
                latest = at;
            if (!oldest.isValid() || at < oldest)
                oldest = at;
        }
        for (const auto &name : artistNames(track)) {
            auto &artist = artists[name];
            artist.name = name;
            artist.plays += plays;
            artist.songs += 1;
        }
        const auto albumName = !track["album"].toString().trimmed().isEmpty()
                                   ? track["album"].toString().trimmed()
                                   : QObject::tr("未知专辑");
        auto &album = albums[albumName];
        album.name = albumName;
        album.plays += plays;
        album.songs += 1;
        const auto cover = track["cover"].toString();
        if (!cover.isEmpty() && plays > album.coverPlays) {
            album.cover = cover;
            album.coverPlays = plays;
        }
        songs.append(Song{entry["key"].toString(), track["id"].toString(),
                          track["title"].toString(), track["artist"].toString(),
                          track["cover"].toString(), plays, at});
    }
    const auto totalSongs = entries.size();
    const auto replayPercent = totalSongs > 0 ? qRound(replayed * 100.0 / totalSongs) : 0;
    QVariantList cards{QVariantMap{{"label", QObject::tr("听过的歌曲")},
                                   {"value", compact(totalSongs)},
                                   {"unit", QObject::tr("首")},
                                   {"caption", QObject::tr("每首歌，都是一次相遇")},
                                   {"icon", "music"}},
                       QVariantMap{{"label", QObject::tr("已记录时长")},
                                   {"value", listenDuration(listenedMs / 1000)},
                                   {"unit", ""},
                                   {"caption", QObject::tr("来自已结算的收听记录")},
                                   {"icon", "clock"}},
                       QVariantMap{{"label", QObject::tr("常听歌手")},
                                   {"value", compact(artists.size())},
                                   {"unit", QObject::tr("位")},
                                   {"caption", QObject::tr("不同的声音，同样的喜欢")},
                                   {"icon", "microphone"}},
                       QVariantMap{{"label", QObject::tr("复听歌曲占比")},
                                   {"value", QString::number(replayPercent)},
                                   {"unit", "%"},
                                   {"caption", QObject::tr("%1 首歌曲不止听过一次").arg(replayed)},
                                   {"icon", "repeat"}}};
    QList<Artist> artistList;
    for (const auto &artist : std::as_const(artists))
        artistList.append(artist);
    std::sort(artistList.begin(), artistList.end(), [](const auto &a, const auto &b) {
        return a.plays != b.plays   ? a.plays > b.plays
               : a.songs != b.songs ? a.songs > b.songs
                                    : a.name < b.name;
    });
    QVariantList topArtists;
    const auto maxArtistPlays = artistList.isEmpty() ? 1 : artistList.first().plays;
    for (int i = 0; i < artistList.size() && i < 12; ++i)
        topArtists.append(
            QVariantMap{{"name", artistList[i].name},
                        {"songs", artistList[i].songs},
                        {"plays", artistList[i].plays},
                        {"ratio", double(artistList[i].plays) / double(maxArtistPlays)}});
    std::sort(songs.begin(), songs.end(), [](const auto &a, const auto &b) {
        return a.plays != b.plays ? a.plays > b.plays : a.at > b.at;
    });
    QList<Album> albumList;
    for (const auto &album : std::as_const(albums))
        albumList.append(album);
    std::sort(albumList.begin(), albumList.end(), [](const auto &a, const auto &b) {
        return a.plays != b.plays   ? a.plays > b.plays
               : a.songs != b.songs ? a.songs > b.songs
                                    : a.name < b.name;
    });
    const auto topAlbum = albumList.isEmpty() ? QVariantMap{}
                                              : QVariantMap{{"name", albumList.first().name},
                                                            {"cover", albumList.first().cover},
                                                            {"plays", albumList.first().plays},
                                                            {"songs", albumList.first().songs}};
    QVariantList topSongs;
    for (int i = 0; i < songs.size() && i < 6; ++i)
        topSongs.append(QVariantMap{{"key", songs[i].key},
                                    {"id", songs[i].id},
                                    {"title", songs[i].title},
                                    {"artist", songs[i].artist},
                                    {"cover", songs[i].cover},
                                    {"plays", songs[i].plays},
                                    {"lastPlayedLabel", playDate(songs[i].at)}});
    // Only a track's latest date/hour is retained by the repository. These
    // bounded views show that footprint, never a fabricated event timeline.
    QHash<QDate, int> dateCounts;
    QList<int> hourCounts(24, 0);
    for (const auto &at : std::as_const(playedAts)) {
        ++dateCounts[at.date()];
        ++hourCounts[at.time().hour()];
    }
    const auto today = QDate::currentDate();
    const auto calendarEnd = today.addDays(7 - today.dayOfWeek());
    const auto calendarStart = calendarEnd.addDays(-34);
    int calendarMax = 1, calendarSongs = 0, maxHour = 1, peakHour = -1;
    for (int i = 0; i < 35; ++i)
        calendarMax = std::max(calendarMax, dateCounts.value(calendarStart.addDays(i)));
    for (int i = 0; i < 24; ++i) {
        if (hourCounts[i] > (peakHour < 0 ? 0 : hourCounts[peakHour]))
            peakHour = i;
        maxHour = std::max(maxHour, hourCounts[i]);
    }
    QVariantList calendar, hours;
    for (int i = 0; i < 35; ++i) {
        const auto date = calendarStart.addDays(i);
        const auto count = dateCounts.value(date);
        calendarSongs += count;
        calendar.append(QVariantMap{{"day", date.day()},
                                    {"date", date.toString("yyyy-MM-dd")},
                                    {"count", count},
                                    {"ratio", double(count) / calendarMax},
                                    {"today", date == today},
                                    {"future", date > today}});
    }
    for (int i = 0; i < 24; ++i)
        hours.append(QVariantMap{
            {"hour", i}, {"count", hourCounts[i]}, {"ratio", double(hourCounts[i]) / maxHour}});
    return {
        {"totalSongs", totalSongs},
        {"totalPlays", totalPlays},
        {"totalPlaysLabel", compact(totalPlays)},
        {"calendarDays", calendar},
        {"calendarSongs", calendarSongs},
        {"calendarLabel",
         calendarStart.toString("MM.dd") + QStringLiteral(" — ") + today.toString("MM.dd")},
        {"hourlyFootprint", hours},
        {"peakHourLabel", peakHour < 0 ? QStringLiteral("—")
                                       : QStringLiteral("%1:00").arg(peakHour, 2, 10, QChar('0'))},
        {"listenedMs", listenedMs},
        {"datedSongs", playedAts.size()},
        {"replayPercent", replayPercent},
        {"dateRangeLabel",
         oldest.isValid()
             ? oldest.toString("yyyy.MM.dd") + QStringLiteral(" — ") + latest.toString("yyyy.MM.dd")
             : QString{}},
        {"latestPlayedLabel", playDate(latest)},
        {"statCards", cards},
        {"topArtists", topArtists},
        {"topAlbum", topAlbum},
        {"topSongs", topSongs}};
}
} // namespace
HistoryService::HistoryService(ApiClient &api, PlaybackService &playback,
                               SongMetadataService &metadata, RouteController &router, bool network,
                               QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_metadata(metadata),
      m_cloudHistory(api, playback, metadata, -1, network, this),
      m_weekRank(api, playback, metadata, 0, network, this),
      m_allRank(api, playback, metadata, 1, network, this),
      m_recent(api, playback, metadata, m_cloudHistory, network, this),
      m_actions(m_songs, playback, this), m_statsShare(*this, playback, this), m_network(network)
{
    m_songs.attachMetadata(&metadata);
    const auto invalidateLocal = [this] {
        if (m_closed)
            return;
        if (m_followLocal)
            requestLocalHistory();
        else
            m_localDirty = true;
    };
    if (auto *database = metadata.sessionDatabase()) {
        m_cache = std::make_unique<SongSourceCache>(*database, this);
        m_songs.enableSessionStorage(*database);
        connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, invalidateLocal);
        connect(this, &HistoryService::changed, this, [this] {
            if (!loading() || !m_error.isEmpty())
                m_songs.finishCacheRecovery();
        });
        connect(&m_songs, &SongCatalogModel::storageFailed, this, &HistoryService::fail);
        connect(&m_songs, &SongCatalogModel::presentationsApplied, this,
                &HistoryService::refreshStatsPresentations);
    }
    m_songs.setMetadataActive(false);
    m_songs.setPresentationWindow(&m_recent, -1, -1);
    for (auto *model : {&m_songs, m_recent.songs()})
        connect(model, &SongCatalogModel::trackReadsFinished, this,
                &HistoryService::releaseLocalHistory);
    connect(&m_recent, &HistoryRecentSource::refreshRequested, this, invalidateLocal);
    connect(&m_recent, &HistoryRecentSource::notice, this, &HistoryService::notice);
    connect(m_recent.songs(), &SongCatalogModel::storageFailed, this, &HistoryService::fail);
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    connect(&api, &ApiClient::sessionChanged, &m_statsShare, &HistoryStatsShare::cancel);
    m_actions.setQueueContext(tr("播放历史"), "queue:history");
    connect(&playback, &PlaybackService::historyChanged, this, invalidateLocal);
    // The sidebar, photo wall and room picker also request this manifest.
    // Their reads must not populate a hidden history page or rebuild its cache.
    connect(&playback, &PlaybackService::historyLoaded, this,
            [this](const QJsonArray &entries, HistoryPayloadLease lease) {
                if (m_load == Load::Reading)
                    accept(entries, std::move(lease));
            });
    connect(&playback, &PlaybackService::historyFailed, this, [this](const QString &message) {
        if (m_followLocal)
            fail(message);
    });
    connect(&metadata, &SongMetadataService::completed, this, &HistoryService::acceptMetadata);
    connect(&playback, &PlaybackService::trackFactsApplied, this,
            &HistoryService::applyPlaybackFacts);
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        m_songs.finishCacheRecovery();
        ++m_sourceEpoch;
        m_ingestion.reset();
        cancelMetadata();
        m_entries = {};
        m_historyKeys.clear();
        m_songs.clear();
        m_stats.clear();
        m_error.clear();
        m_load = Load::Idle;
        m_followLocal = m_localDirty = m_releasePending = false;
        if (m_active)
            refresh();
        else
            emit changed();
    });
    connect(&api, &ApiClient::closed, this, &HistoryService::shutdown);
    connect(&router, &RouteController::pageActivated, this, [this](RouteContext *context) {
        if (m_closed)
            return;
        const bool historyPage = context && context->name() == "history";
        if (historyPage)
            m_releasePending = false;
        const bool resumeTab =
            context && QStringList{"album", "audiobook", "artist", "playlist"}.contains(
                           context->query().value("tab").toString());
        if (!resumeTab && historyPage) {
            const bool replaced =
                !m_routeInstance.isEmpty() && m_routeInstance != context->instanceId();
            m_routeInstance = context->instanceId();
            if (replaced) {
                const auto query = context->query();
                if (query.value("tab").toString() == "rank")
                    (query.value("period").toString() == "all" ? m_allRank : m_weekRank).refresh();
                else {
                    refresh();
                    if (query.value("tab").toString() != "stats") {
                        m_cloudHistory.refresh();
                        m_cloudHistory.setActive(true);
                    }
                }
            }
        }
        const bool active =
            !resumeTab && historyPage && context->query().value("tab").toString() != "rank";
        m_recent.setActive(active && context->query().value("tab").toString() != "stats");
        m_songs.setMetadataActive(active && m_network);
        if (!active || context->query().value("tab").toString() != "stats")
            m_statsShare.cancel();
        if (!historyPage &&
            (m_active || m_followLocal || localLoaded() || m_recent.songs()->totalCount())) {
            m_active = m_followLocal = false;
            ++m_sourceEpoch;
            m_ingestion.reset();
            cancelMetadata();
            m_load = Load::Idle;
            m_releasePending = true;
            releaseLocalHistory();
            return;
        }
        if (m_active == active)
            return;
        m_active = active;
        m_followLocal = active;
        if (active) {
            // An accepted (even empty) local snapshot has a statistics map.
            // Reuse it when changing tabs within this route.
            if (m_localDirty)
                requestLocalHistory();
            else if (m_stats.isEmpty())
                refresh();
            completeSongs();
        } else {
            cancelMetadata();
            if (loading()) {
                ++m_sourceEpoch;
                m_ingestion.reset();
                m_load = Load::Idle;
                m_localDirty = true;
                emit changed();
            }
        }
    });
}
HistoryService::~HistoryService()
{
    shutdown();
}
void HistoryService::releaseLocalHistory()
{
    if (!m_releasePending || m_closed || m_songs.hasPendingTrackReads() ||
        m_recent.songs()->hasPendingTrackReads())
        return;
    m_releasePending = false;
    m_entries = {};
    m_historyKeys = {};
    m_stats.clear();
    m_error.clear();
    m_recent.releaseRows();
    // Retire the source and payload leases, keeping query and sort controls.
    m_songs.replaceSongs({});
    emit changed();
}
void HistoryService::refresh()
{
    if (m_closed || loading())
        return;
    if (m_songs.retryStorage()) {
        m_error.clear();
        emit changed();
        return;
    }
    requestLocalHistory();
}
void HistoryService::requestLocalHistory()
{
    // A committed write may supersede an in-flight SQL ingest. Retire its
    // publication before scheduling the newer read, even while loading.
    ++m_sourceEpoch;
    m_ingestion.reset();
    cancelMetadata();
    m_releasePending = false;
    m_followLocal = true;
    m_localDirty = false;
    m_load = Load::Reading;
    m_error.clear();
    m_playback.requestHistory();
    emit changed();
}
void HistoryService::remove(const QString &id)
{
    removeMany({id});
}
void HistoryService::removeMany(const QStringList &ids)
{
    if (m_closed)
        return;
    QStringList keys;
    QSet<QString> seen;
    for (const auto &id : ids) {
        const auto track = m_songs.trackProjection(id);
        if (!track)
            continue;
        const auto key = m_cache ? m_historyKeys.value(id)
                                 : track->catalogMetadata.value("history_key").toString();
        if (!key.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            keys.append(key);
        }
    }
    if (keys.isEmpty())
        return;
    cancelMetadata();
    m_playback.removeHistory(keys);
    emit notice(keys.size() == 1 ? tr("已从播放历史移除")
                                 : tr("已从播放历史移除 %1 首").arg(keys.size()));
}
void HistoryService::accept(const QJsonArray &entries, HistoryPayloadLease lease)
{
    if (m_closed)
        return;
    const auto repeated = repeatedSourceIds(entries);
    if (m_cache) {
        cancelMetadata();
        const auto epoch = ++m_sourceEpoch, session = m_api.sessionRevision();
        m_load = Load::Ingesting;
        QJsonArray songs, statistics;
        QList<QJsonObject> views;
        for (const auto &value : entries) {
            auto entry = normalizeHistoryEntry(value.toObject(), repeated);
            auto track = entry.value("track").toObject();
            auto view = track.take("_presentation").toObject();
            entry.insert("track", track);
            auto song = historySong(entry);
            if (view.isEmpty())
                view = SongPresentation::value(song);
            auto projectedSong = view.value("song").toObject();
            projectedSong.insert("id", song.value("id"));
            // Older persisted presentations omitted the version held by their snapshot.
            projectedSong.insert("song_id", song.value("song_id"));
            auto metadata = projectedSong.value("metadata").toObject();
            const auto history = song.value("metadata").toObject();
            for (const auto *key : {"history_key", "played_at", "play_count", "listened_ms"})
                metadata.insert(key, history.value(key));
            projectedSong.insert("metadata", metadata);
            view.insert("song", projectedSong);
            views.append(view);
            auto placeholder = SongPresentation::projection(song);
            auto placeholderMetadata = placeholder.value("metadata").toObject();
            placeholderMetadata.remove("plugin_data");
            for (const auto *key : {"history_key", "played_at", "play_count", "listened_ms"})
                placeholderMetadata.insert(key, history.value(key));
            placeholder.insert("metadata", placeholderMetadata);
            placeholder.insert("_history_payload_key", entry.value("payload_key"));
            songs.append(std::move(placeholder));
            // Statistics need names, artwork and ledger counters, never source
            // resources, rights or plugin data for every retained history row.
            QJsonObject statsMetadata;
            if (track.value("metadata").toObject().contains("artist_refs"))
                statsMetadata.insert("artist_refs",
                                     track.value("metadata").toObject().value("artist_refs"));
            track.insert("metadata", statsMetadata);
            entry.insert("track", track);
            entry.remove("payload_key");
            statistics.append(entry);
        }
        const auto previous = m_entries.isEmpty() ? QJsonObject{} : m_entries.first().toObject();
        const auto latest = statistics.isEmpty() ? QJsonObject{} : statistics.first().toObject();
        const bool promoted =
            !previous.isEmpty() && !latest.isEmpty() &&
            (latest.value("played_at").toInteger() > previous.value("played_at").toInteger() ||
             (latest.value("key") == previous.value("key") &&
              latest.value("play_count").toInteger() > previous.value("play_count").toInteger()));
        const QPointer<HistoryService> owner(this);
        SongDatasetStore::Loader loader = [owner, session, lease = std::move(lease)](
                                              auto placeholders, QObject *consumer, auto done) {
            if (!owner || owner->m_closed || session != owner->m_api.sessionRevision()) {
                done({}, tr("播放历史已失效"));
                return;
            }
            owner->m_playback.requestHistoryTracks(std::move(placeholders), consumer,
                                                   std::move(done));
        };
        // Retiring this consumer also stops the next 128-row write from
        // starting when the route closes during ingestion.
        m_ingestion = std::make_unique<QObject>();
        m_cache->cache(
            std::move(songs), m_ingestion.get(),
            [this, epoch, statistics, promoted](auto rows, auto error) {
                if (m_closed || epoch != m_sourceEpoch)
                    return;
                if (!error.isEmpty()) {
                    fail(error);
                    return;
                }
                m_entries = statistics;
                m_historyKeys.clear();
                for (const auto &value : m_entries) {
                    const auto entry = value.toObject();
                    m_historyKeys.insert(entry.value("track").toObject().value("id").toString(),
                                         entry.value("key").toString());
                }
                m_stats = buildStats(m_entries);
                m_songs.replaceCachedRows(rows, true);
                m_recent.setLocal(rows, statistics);
                m_load = Load::Idle;
                m_error.clear();
                reapplyPlaybackFacts();
                emit changed();
                if (promoted)
                    emit recordPromoted();
            },
            std::move(loader), std::move(views),
            [this, epoch, statistics](const auto &rows) {
                if (!m_closed && epoch == m_sourceEpoch && m_entries.isEmpty()) {
                    QJsonArray window;
                    for (qsizetype i = 0; i < rows.size(); ++i)
                        window.append(statistics[i]);
                    m_recent.setLocal(rows, window);
                }
            });
        emit changed();
        return;
    }
    cancelMetadata();
    const auto previous = m_entries.isEmpty() ? QJsonObject{} : m_entries.first().toObject();
    const auto latest = entries.isEmpty() ? QJsonObject{} : entries.first().toObject();
    const bool promoted = !previous.isEmpty() && !latest.isEmpty() &&
                          (latest["played_at"].toInteger() > previous["played_at"].toInteger() ||
                           (latest["key"] == previous["key"] &&
                            latest["play_count"].toInteger() > previous["play_count"].toInteger()));
    m_entries = entries;
    QJsonArray songs;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        const auto entry = normalizeHistoryEntry(m_entries[i].toObject(), repeated);
        m_entries[i] = entry;
        songs.append(historySong(entry));
    }
    m_stats = buildStats(m_entries);
    m_songs.replaceSongs(songs, true);
    m_recent.setLocal({}, m_entries, songs);
    m_load = Load::Idle;
    m_error.clear();
    // A page load may arrive after its facts: replay session corrections
    // instead of letting the repository snapshot reset them.
    reapplyPlaybackFacts();
    completeSongs();
    emit changed();
    if (promoted)
        emit recordPromoted();
}
void HistoryService::completeSongs()
{
    if (m_cache)
        return;
    if (m_closed || !m_active || !m_network || !m_metadataRequests.isEmpty())
        return;
    // Local/offline history stays usable; only real remote IDs are accepted by
    // the shared completion service, with no extra request per rendered row.
    const auto ids = m_songs.incompletePresentationIds();
    if (const auto ticket = m_metadata.request(ids)) {
        m_metadataSession = m_api.sessionRevision();
        m_metadataRequests.insert(ticket, m_metadataGeneration);
    }
}
void HistoryService::acceptMetadata(quint64 ticket, const QJsonArray &values)
{
    if (!m_metadataRequests.contains(ticket))
        return;
    const auto generation = m_metadataRequests.take(ticket);
    if (m_closed || !m_active || generation != m_metadataGeneration ||
        m_metadataSession != m_api.sessionRevision())
        return;
    QHash<QString, QJsonObject> presentations;
    for (const auto &value : values) {
        const auto presentation = value.toObject();
        presentations.insert(presentation["id"].toString(), presentation);
    }
    bool changed = false;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        auto entry = m_entries[i].toObject();
        auto track = entry["track"].toObject();
        const auto found = presentations.constFind(track["id"].toString());
        if (found == presentations.cend())
            continue;
        const auto original = historyTrackSong(track);
        const auto completed = SongMetadataService::completeSong(original, *found);
        if (completed == original)
            continue;
        const auto presentation = PlaybackTrack::fromDomain(completed).toDomain();
        for (const auto &key : {"title", "artist", "album_id", "album", "cover", "metadata"})
            track[key] = presentation[key];
        entry["track"] = track;
        m_entries[i] = entry;
        changed = true;
    }
    m_songs.applyPresentations(values);
    m_recent.applyPresentations(values);
    if (changed) {
        // Presentation-only snapshot: never call record/remove or write SQL,
        // so completion cannot count a play, change dates or promote a row.
        m_stats = buildStats(m_entries);
        emit this->changed();
    }
}
void HistoryService::refreshStatsPresentations(const QStringList &rows)
{
    if (!m_cache || m_closed)
        return;
    const QSet<QString> wanted(rows.begin(), rows.end());
    bool changed = false;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        auto entry = m_entries[i].toObject();
        auto track = entry.value("track").toObject();
        if (!wanted.contains(track.value("id").toString()))
            continue;
        const auto original = historyTrackSong(track);
        const auto completed = m_metadata.replay(original);
        if (original == completed)
            continue;
        const auto snapshot = PlaybackTrack::fromDomain(completed).toDomain();
        for (const auto *key : {"title", "artist", "album_id", "album", "cover", "metadata"})
            track.insert(key, snapshot.value(key));
        entry.insert("track", track);
        m_entries[i] = entry;
        changed = true;
    }
    if (changed) {
        m_stats = buildStats(m_entries);
        emit this->changed();
    }
}
void HistoryService::cancelMetadata()
{
    ++m_metadataGeneration;
    const auto tickets = m_metadataRequests.keys();
    m_metadataRequests.clear();
    for (const auto ticket : tickets)
        m_metadata.cancel(ticket);
}
bool HistoryService::applyFactsToRow(const QJsonObject &facts, QJsonObject &track,
                                     QJsonArray &projected)
{
    auto presentation = QJsonObject{{"id", track["id"]},
                                    {"title", facts.value("title")},
                                    {"album_title", facts.value("album")},
                                    {"duration_ms", facts.value("duration_ms")}};
    const auto cover = facts.value("cover_url").toString().trimmed();
    if (!cover.isEmpty())
        presentation["cover_url"] = cover;
    const auto refs = SongMetadataService::artistRefs(facts.value("artist").toString());
    if (!refs.isEmpty())
        presentation["artists"] = refs;
    // Keep the source snapshot aligned for rebuilds and stats.
    const auto original = historyTrackSong(track);
    auto completed = SongMetadataService::completeSong(original, presentation);
    if (completed == original)
        return false;
    const auto song = PlaybackTrack::fromDomain(completed).toDomain();
    for (const auto &key : {"title", "artist", "album", "cover", "duration_ms", "metadata"})
        if (song.value(key) != QJsonValue::Undefined)
            track[key] = song.value(key);
    projected.append(presentation);
    return true;
}
void HistoryService::applyPlaybackFacts(const QJsonObject &facts)
{
    if (m_closed)
        return;
    const auto hash = facts.value("hash").toString().trimmed();
    if (hash.isEmpty())
        return;
    // Corrections live in the playback service's session memory; this only
    // refreshes the already-loaded rows (accept() replays via lookup).
    QJsonArray projected;
    bool touched = false;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        auto entry = m_entries[i].toObject();
        auto track = entry["track"].toObject();
        if (hash.compare(track["hash"].toString(), Qt::CaseInsensitive) != 0)
            continue;
        if (!applyFactsToRow(facts, track, projected))
            continue;
        entry["track"] = track;
        m_entries[i] = entry;
        touched = true;
    }
    if (projected.isEmpty())
        return;
    m_songs.applyPresentations(projected);
    m_recent.applyPresentations(projected);
    if (touched) {
        m_stats = buildStats(m_entries);
        emit this->changed();
    }
}
void HistoryService::reapplyPlaybackFacts()
{
    if (m_closed || m_entries.isEmpty())
        return;
    QJsonArray projected;
    bool touched = false;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        auto entry = m_entries[i].toObject();
        auto track = entry["track"].toObject();
        const auto found = m_playback.playbackFacts(track["hash"].toString());
        if (found.isEmpty())
            continue;
        if (!applyFactsToRow(found, track, projected))
            continue;
        entry["track"] = track;
        m_entries[i] = entry;
        touched = true;
    }
    if (projected.isEmpty())
        return;
    m_songs.applyPresentations(projected);
    m_recent.applyPresentations(projected);
    if (touched) {
        m_stats = buildStats(m_entries);
        emit this->changed();
    }
}
void HistoryService::fail(const QString &message)
{
    if (m_closed)
        return;
    if (loading()) {
        ++m_sourceEpoch;
        m_ingestion.reset();
        m_localDirty = true;
        m_load = Load::Idle;
    }
    m_error = message;
    emit changed();
}
void HistoryService::shutdown()
{
    m_songs.setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    m_recent.shutdown();
    m_cloudHistory.shutdown();
    m_weekRank.shutdown();
    m_allRank.shutdown();
    ++m_sourceEpoch;
    m_ingestion.reset();
    m_statsShare.cancel();
    cancelMetadata();
    disconnect(&m_playback, nullptr, this, nullptr);
    emit changed();
}
} // namespace EchoMusic

namespace EchoMusic
{
void HistoryService::registerRoutes(RouteController &router)
{
    router.registerPage({"history",
                         "/main/history",
                         QUrl("qrc:/qt/qml/EchoMusic/History/HistoryPage.qml"),
                         {"tab", "source", "period"},
                         true,
                         true,
                         false,
                         {{"service", QVariant::fromValue(this)}},
                         false,
                         QUrl("qrc:/qt/qml/EchoMusic/History/HistoryRouteLoading.qml")});
}
} // namespace EchoMusic
