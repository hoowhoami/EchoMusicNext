#include "FavoriteSongIndex.h"
#include "PlaylistMutationService.h"
#include "UserPlaylistModel.h"
#include "SongMetadataService.h"
#include <QJsonDocument>
#include <algorithm>
#include <utility>
#include <QTimer>
#include <QUrl>
#include <QDateTime>
#include <QMultiMap>

namespace EchoMusic
{
std::optional<QJsonArray> FavoriteSongIndex::fmProfileTracks(const QSet<QString> &relatedHashes,
                                                             qsizetype recentLimit) const
{
    if (!m_complete || m_pending)
        return std::nullopt;
    recentLimit = qBound(qsizetype(0), recentLimit, qsizetype(1000));
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto timestamp = [now](const QJsonObject &row) {
        auto time = row.value("collected_at_seconds").toInteger();
        return time <= 0 ? now : time < 1000000000000LL ? time * 1000 : time;
    };
    const auto hashOf = [](const QJsonObject &row) {
        return row.value("song").toObject().value("hash").toString().trimmed().toLower();
    };
    // Select distinct hashes before applying the wire budget. Different catalog
    // rows for one audio file must not evict other favorite songs.
    QMultiMap<qint64, QString> order;
    QHash<QString, qint64> recent;
    for (const auto &value : m_rows) {
        const auto row = value.toObject();
        const auto hash = hashOf(row);
        if (hash.isEmpty() || !recentLimit)
            continue;
        const auto time = timestamp(row);
        const auto found = recent.constFind(hash);
        if (found != recent.cend()) {
            if (time <= *found)
                continue;
            order.remove(*found, hash);
        } else if (recent.size() >= recentLimit && time <= order.firstKey())
            continue;
        recent.insert(hash, time);
        order.insert(time, hash);
        if (recent.size() > recentLimit) {
            recent.remove(order.first());
            order.erase(order.begin());
        }
    }
    QSet<QString> selected;
    for (auto it = recent.cbegin(); it != recent.cend(); ++it)
        selected.insert(it.key());
    qsizetype related = 0;
    for (const auto &hash : relatedHashes) {
        if (related++ >= 600)
            break;
        selected.insert(hash.trimmed().toLower());
    }
    // Reuse the existing owner, projecting only the bounded selected hashes.
    // Older favorites can still supply f/C/m for a recently edited ordinary list.
    QHash<QString, QJsonObject> facts;
    QStringList firstSeen;
    for (const auto &value : m_rows) {
        const auto row = value.toObject();
        const auto hash = hashOf(row);
        if (hash.isEmpty() || !selected.contains(hash))
            continue;
        const auto id = row.value("song").toObject().value("id");
        if (!facts.contains(hash)) {
            facts.insert(hash,
                         QJsonObject{{"song", QJsonObject{{"hash", hash}, {"id", id}}},
                                     {"collected_at_seconds", row.value("collected_at_seconds")}});
            firstSeen.append(hash);
            continue;
        }
        auto &fact = facts[hash];
        if (timestamp(row) > timestamp(fact))
            fact.insert("collected_at_seconds", row.value("collected_at_seconds"));
        auto song = fact.value("song").toObject();
        const auto oldId = song.value("id");
        if ((oldId.isString() ? oldId.toString().toLongLong() : oldId.toInteger()) <= 0) {
            song.insert("id", id);
            fact.insert("song", song);
        }
    }
    QJsonArray result;
    for (auto it = order.cend(); it != order.cbegin();)
        result.append(facts.value((--it).value()));
    for (const auto &hash : firstSeen)
        if (!recent.contains(hash))
            result.append(facts.value(hash));
    return result;
}
FavoriteSongIndex::FavoriteSongIndex(ApiClient &api, UserPlaylistModel &library)
    : QObject(&library), m_api(api), m_library(library), m_session(api.sessionRevision())
{
    connect(&api, &ApiClient::sessionChanged, this, &FavoriteSongIndex::reset);
    connect(&api, &ApiClient::closed, this, [this] {
        m_closed = true;
        reset();
    });
    connect(&api, &ApiClient::succeeded, this, &FavoriteSongIndex::accept);
    connect(&api, &ApiClient::failed, this, [this](quint64 id, int, const QByteArray &bytes) {
        if (id && id == m_request && m_session == m_api.sessionRevision()) {
            m_request = 0;
            fail(ApiClient::errorMessage(bytes, tr("收藏歌曲加载失败")));
        }
    });
    connect(&library, &UserPlaylistModel::changed, this, [this] {
        if (!m_waitingLibrary)
            return;
        if (m_library.cloudIdAt(m_library.likedRow())) {
            m_waitingLibrary = false;
            ensureLoaded();
        } else if (m_library.state() != UserPlaylistModel::State::Loading) {
            if (m_library.state() == UserPlaylistModel::State::Ready && m_library.canFetchMore({}))
                m_library.fetchMore({});
            else
                fail(m_library.errorMessage().isEmpty() ? tr("未找到收藏歌单，请刷新歌单后重试")
                                                        : m_library.errorMessage());
        }
    });
}
FavoriteSongIndex::~FavoriteSongIndex()
{
    if (m_request)
        m_api.cancel(m_request);
}
void FavoriteSongIndex::enableSessionStorage(SessionDatabase &database)
{
    if (!m_cache) {
        Q_ASSERT(m_base.isEmpty());
        m_cache = std::make_unique<SongSourceCache>(database, this);
        connect(&database, &SessionDatabase::invalidated, this, [this] {
            if (m_closed || (!m_hasSnapshot && !m_reading))
                return;
            const auto request = std::exchange(m_request, 0);
            if (request)
                m_api.cancel(request);
            ++m_generation;
            m_records.clear();
            // Keep the thin relationship rows with their position indices until
            // replacement pages arrive. Their retired payload leases are never read.
            m_readRows = {};
            m_complete = m_hadComplete = m_hasSnapshot = m_reading = false;
            // Keep confirmed relationship guards; stale payload references must
            // not override freshly fetched rows with recycled SQLite keys.
            for (auto &change : m_changes) {
                QJsonArray adds;
                for (const auto &value : change.adds) {
                    auto row = value.toObject();
                    row.remove("cache_record");
                    adds.append(row);
                }
                change.adds = adds;
            }
            ensureLoaded(true);
        });
    }
}
bool FavoriteSongIndex::cached() const
{
    if (!m_cache)
        return false;
    for (const auto &row : m_rows)
        if (!m_records.contains(row.toObject().value("cache_record").toInteger()))
            return false;
    return true;
}
QList<SongDatasetStore::CachedRow> FavoriteSongIndex::cachedRows() const
{
    QList<SongDatasetStore::CachedRow> result;
    for (const auto &row : m_rows)
        result.append(m_records.value(row.toObject().value("cache_record").toInteger()));
    return result;
}
void FavoriteSongIndex::cacheRows(QJsonArray rows, std::function<void(QJsonArray)> done,
                                  bool bindRead)
{
    if (!m_cache || rows.isEmpty()) {
        done(std::move(rows));
        return;
    }
    QJsonArray songs;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        auto song = row.value("song").toObject();
        if (row.contains("metadata"))
            song.insert("metadata", row.value("metadata"));
        auto source = row;
        source.remove("song");
        source.remove("metadata");
        song.insert("_source_row", source);
        songs.append(song);
    }
    const auto session = m_session, generation = m_generation;
    m_cache->cache(
        std::move(songs), this,
        [this, rows = std::move(rows), session, generation, bindRead,
         done = std::move(done)](auto cached, auto error) mutable {
            if (session != m_session || (bindRead && generation != m_generation))
                return;
            if (!error.isEmpty()) {
                m_error = error;
                done(std::move(rows));
                return;
            }
            QJsonArray thin;
            for (int i = 0; i < rows.size(); ++i) {
                const auto original = rows[i].toObject();
                const auto &record = cached[i];
                const auto song = original.value("song").toObject();
                thin.append(QJsonObject{
                    {"song", QJsonObject{{"id", song.value("id")}, {"hash", song.value("hash")}}},
                    {"file_id", original.value("file_id")},
                    {"sort_index", original.value("sort_index")},
                    {"collected_at_seconds", original.value("collected_at_seconds")},
                    {"cache_record", record.reference.record}});
                m_records.insert(record.reference.record, record);
            }
            done(std::move(thin));
            pruneRecords();
        });
}
void FavoriteSongIndex::pruneRecords()
{
    QSet<qint64> retained;
    const auto keep = [&](const QJsonArray &rows) {
        for (const auto &row : rows)
            retained.insert(row.toObject().value("cache_record").toInteger());
    };
    keep(m_base);
    keep(m_rows);
    keep(m_readRows);
    for (const auto &change : m_changes)
        keep(change.adds);
    if (m_pending)
        keep(m_pending->adds);
    m_records.removeIf([&](auto it) { return !retained.contains(it.key()); });
}
void FavoriteSongIndex::requestSongs(qsizetype first, qsizetype count, QObject *consumer,
                                     std::function<void(QList<QJsonObject>, QString)> done)
{
    if (!consumer || first < 0 || count < 1 || count > 64 || first >= m_rows.size()) {
        done({}, {});
        return;
    }
    struct Slice
    {
        SongDatasetStore::Snapshot snapshot;
        QList<QJsonObject> songs;
        QList<qsizetype> positions;
    };
    auto slice = std::make_shared<Slice>();
    const auto end = qMin(first + count, m_rows.size());
    for (auto i = first; i < end; ++i) {
        const auto row = m_rows.at(i).toObject();
        const auto it = m_records.constFind(row.value("cache_record").toInteger());
        if (m_cache && it != m_records.cend()) {
            auto ref = it->reference;
            ref.source = it->generation;
            if (!slice->snapshot.generation)
                slice->snapshot.generation = it->generation;
            slice->snapshot.rows.append(ref);
            slice->positions.append(i - first);
        }
        auto song = row.value("song").toObject();
        if (row.contains("metadata"))
            song.insert("metadata", row.value("metadata"));
        slice->songs.append(song);
    }
    if (slice->positions.isEmpty()) {
        done(std::move(slice->songs), {});
        return;
    }
    const QPointer<FavoriteSongIndex> owner(this);
    auto step = std::make_shared<std::function<void(qsizetype)>>();
    std::weak_ptr<std::function<void(qsizetype)>> weak = step;
    *step = [owner, slice, consumer, done, weak](qsizetype offset) {
        if (!owner)
            return;
        if (offset == slice->positions.size()) {
            done(std::move(slice->songs), {});
            return;
        }
        if (!owner->m_cache->store().read(slice->snapshot, offset, consumer,
                                          [slice, offset, done, step = weak.lock()](auto result) {
                                              if (!result.error.isEmpty()) {
                                                  done({}, result.error);
                                                  return;
                                              }
                                              for (int i = 0; i < result.values.size(); ++i)
                                                  slice->songs[slice->positions.at(offset + i)] =
                                                      result.values.at(i);
                                              (*step)(result.next);
                                          }))
            done({}, tr("读取收藏歌曲失败，请重试"));
    };
    (*step)(0);
}
void FavoriteSongIndex::requestCover(QObject *consumer, std::function<void(QString)> done)
{
    if (!m_cache || !cached())
        return;
    struct Request
    {
        SongDatasetStore::Snapshot snapshot;
        qsizetype cursor = 0;
        std::function<void(QString)> done;
    };
    auto state = std::make_shared<Request>();
    QList<QJsonObject> ordered;
    for (const auto &row : m_rows)
        ordered.append(row.toObject());
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) {
        const auto left = a.value("sort_index"), right = b.value("sort_index");
        return left.isDouble() && (!right.isDouble() || left.toInteger() < right.toInteger());
    });
    for (const auto &value : ordered) {
        const auto row = m_records.value(value.value("cache_record").toInteger());
        auto ref = row.reference;
        ref.source = row.generation;
        if (!state->snapshot.generation)
            state->snapshot.generation = row.generation;
        state->snapshot.rows.append(std::move(ref));
    }
    state->done = std::move(done);
    if (state->snapshot.rows.isEmpty()) {
        state->done({});
        return;
    }
    auto *request = new QObject(this);
    connect(consumer, &QObject::destroyed, request, &QObject::deleteLater);
    connect(&m_cache->database(), &SessionDatabase::aboutToInvalidate, request,
            &QObject::deleteLater);
    const QPointer<QObject> guard(consumer), lifetime(request);
    auto step = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> weak = step;
    *step = [this, state, guard, lifetime, weak] {
        if (!lifetime)
            return;
        if (!guard) {
            lifetime->deleteLater();
            return;
        }
        if (!m_cache->store().readPresentations(
                state->snapshot, state->cursor, lifetime,
                [this, state, lifetime, guard, step = weak.lock()](auto result) {
                    if (!lifetime || !guard)
                        return;
                    if (!result.error.isEmpty()) {
                        lifetime->deleteLater();
                        m_error = result.error;
                        emit changed();
                        return;
                    }
                    for (const auto &value : result.values) {
                        const auto cover =
                            value.value("song").toObject().value("cover_url").toString();
                        const QUrl url(cover);
                        if (url.isValid() && (url.scheme() == "https" || url.scheme() == "http")) {
                            lifetime->deleteLater();
                            state->done(cover);
                            return;
                        }
                    }
                    state->cursor = result.next;
                    if (state->cursor == state->snapshot.rows.size()) {
                        lifetime->deleteLater();
                        state->done({});
                        return;
                    }
                    (*step)();
                }))
            QTimer::singleShot(10, lifetime, [step = weak.lock()] { (*step)(); });
    };
    (*step)();
}
void FavoriteSongIndex::attachMutations(PlaylistMutationService &writer)
{
    if (m_mutations == &writer)
        return;
    Q_ASSERT(!m_mutations);
    m_mutations = &writer;
    connect(&writer, &PlaylistMutationService::trackPageReconciled, this,
            &FavoriteSongIndex::acceptReadback);
    connect(&writer, &PlaylistMutationService::trackFilesRemoved, this,
            &FavoriteSongIndex::removeFiles);
    connect(&writer, &QObject::destroyed, this, [this] { m_mutations = nullptr; });
}
FavoriteSongIndex::Identity FavoriteSongIndex::identity(const QJsonObject &song)
{
    const auto id = song.value("id").toString().trimmed();
    return {id, song.value("hash").toString(), id.toULongLong()};
}
QStringList FavoriteSongIndex::keys(const Identity &song)
{
    QStringList result;
    if (song.songId)
        result.append("mx:" + QString::number(song.songId));
    const auto hash = song.hash.trimmed().toLower();
    if (!hash.isEmpty())
        result.append("hash:" + hash);
    const auto id = song.id.trimmed();
    if (result.isEmpty() && !id.isEmpty() && id != "0")
        result.append("id:" + id);
    return result;
}
QStringList FavoriteSongIndex::rowKeys(const QJsonObject &row) const
{
    const auto song = identity(row.value("song").toObject());
    auto result = keys(song);
    for (auto id : m_aliases.value(song.hash.trimmed().toLower()))
        result.append("mx:" + QString::number(id));
    return result;
}
bool FavoriteSongIndex::intersects(const QStringList &keys, const QSet<QString> &other)
{
    return std::any_of(keys.cbegin(), keys.cend(),
                       [&](const auto &key) { return other.contains(key); });
}
bool FavoriteSongIndex::contains(const Identity &song) const
{
    if (m_pending && intersects(keys(song), m_pending->keys))
        return !m_pending->adds.isEmpty();
    for (const auto &key : keys(song))
        if (m_index.contains(key))
            return true;
    return false;
}
bool FavoriteSongIndex::committedContains(const Identity &song) const
{
    for (const auto &key : keys(song))
        if (m_committedIndex.contains(key))
            return true;
    return false;
}
quint64 FavoriteSongIndex::fileId(const Identity &song) const
{
    for (const auto &key : keys(song)) {
        const auto it = m_index.constFind(key);
        if (it != m_index.cend()) {
            const auto file = m_rows[*it].toObject().value("file_id").toInteger();
            if (file > 0)
                return quint64(file);
        }
    }
    return 0;
}
void FavoriteSongIndex::enrichIdentity(const Identity &song)
{
    const auto hash = song.hash.trimmed().toLower();
    if (!song.songId || hash.isEmpty() || !m_index.contains("hash:" + hash) ||
        m_aliases.value(hash).contains(song.songId))
        return;
    m_aliases[hash].insert(song.songId);
    publish();
}
void FavoriteSongIndex::reset()
{
    const auto request = std::exchange(m_request, 0);
    m_session = m_api.sessionRevision();
    ++m_generation;
    m_publication.reset();
    m_listId = m_seen = 0;
    m_page = 1;
    m_version.reset();
    m_snapshotVersion.reset();
    m_base = m_rows = m_readRows = {};
    m_records.clear();
    m_index.clear();
    m_committedIndex.clear();
    m_aliases.clear();
    m_changes.clear();
    m_pending.reset();
    m_complete = m_hadComplete = m_hasSnapshot = m_waitingLibrary = m_reading = false;
    m_consistent = true;
    m_error.clear();
    if (request)
        m_api.cancel(request);
    emit snapshotChanged();
    emit changed();
}
void FavoriteSongIndex::start(quint64 listId)
{
    if (m_request)
        m_api.cancel(std::exchange(m_request, 0));
    if (m_listId && m_listId != listId)
        reset();
    m_listId = listId;
    m_session = m_api.sessionRevision();
    ++m_generation;
    m_hadComplete = m_complete || m_hadComplete;
    m_publishToken = m_publication.begin(m_session, QString::number(listId), m_hadComplete).token;
    m_publication.observeVersion(m_snapshotVersion);
    m_complete = false;
    m_reading = true;
    m_page = 1;
    m_seen = 0;
    m_readRows = {};
    m_version.reset();
    m_consistent = true;
    m_waitingLibrary = false;
    m_error.clear();
}
void FavoriteSongIndex::ensureLoaded(bool force)
{
    if (m_closed || !m_api.currentAccountUserId() || (!force && (m_reading || m_complete)))
        return;
    const auto list = m_library.cloudIdAt(m_library.likedRow());
    if (!list) {
        // An explicit retry can rediscover a missing liked playlist even
        // after the last page. reload() may synchronously publish Idle.
        if (force && m_library.state() == UserPlaylistModel::State::Ready &&
            !m_library.canFetchMore({})) {
            m_library.reload();
        }
        m_waitingLibrary = true;
        m_error.clear();
        if (m_library.canFetchMore({}))
            m_library.fetchMore({});
        else if (m_library.state() != UserPlaylistModel::State::Loading)
            fail(tr("未找到收藏歌单，请刷新歌单后重试"));
        emit changed();
        return;
    }
    start(list->value);
    readPage();
}
void FavoriteSongIndex::refresh()
{
    ensureLoaded(true);
}
void FavoriteSongIndex::readPage()
{
    m_request = m_api.cloudPlaylistTracks({m_listId}, m_page, 300);
    if (!m_request)
        fail(tr("无法加载收藏歌曲"));
    emit changed();
}
void FavoriteSongIndex::accept(quint64 id, const QByteArray &bytes)
{
    if (!id || id != m_request || m_session != m_api.sessionRevision())
        return;
    m_request = 0;
    acceptPage(QJsonDocument::fromJson(bytes).object());
}
void FavoriteSongIndex::acceptReadback(const QJsonObject &root, quint64 session)
{
    const auto list = m_library.cloudIdAt(m_library.likedRow());
    if (session != m_api.sessionRevision() || !list ||
        quint64(root.value("cloud_list_id").toInteger()) != list->value)
        return;
    const auto version = root.value("revision").toInteger(-1);
    if (version >= 0 && m_snapshotVersion && quint64(version) < *m_snapshotVersion)
        return;
    // Retain successful changes while a replica/read started before the ACK
    // catches up. This read is synchronization, never a second write verdict.
    start(list->value);
    acceptPage(root);
}
void FavoriteSongIndex::acceptPage(const QJsonObject &root)
{
    cacheRows(root.value("page").toObject().value("items").toArray(),
              [this, root](QJsonArray rows) mutable {
                  auto accepted = root;
                  auto page = accepted.value("page").toObject();
                  page.insert("items", rows);
                  accepted.insert("page", page);
                  if (m_cache)
                      for (const auto &row : rows)
                          if (!row.toObject().contains("cache_record")) {
                              fail(m_error);
                              return;
                          }
                  acceptCachedPage(accepted);
              });
}
void FavoriteSongIndex::acceptCachedPage(const QJsonObject &root)
{
    const auto version = root.value("revision").toInteger(-1);
    if (version >= 0 && m_version && *m_version != quint64(version)) {
        fail(tr("收藏列表已改变，请刷新后重试"));
        return;
    }
    if (version < 0 || (m_version && *m_version != quint64(version)))
        m_consistent = false;
    if (version >= 0 && !m_version)
        m_version = quint64(version);
    const auto page = root.value("page").toObject();
    const auto items = page.value("items").toArray();
    for (const auto &row : items)
        m_readRows.append(row);
    m_seen += quint64(items.size());
    const auto total = page.value("total").toInteger(-1);
    const bool more =
        !items.isEmpty() && (total >= 0 ? m_seen < quint64(total) : items.size() >= 300);
    // Bound broken pagination without using deduplicated membership as progress.
    // Duplicate/hashless pages still advance by their original row count.
    if (more && m_page >= 50) {
        fail(tr("收藏歌曲尚未加载完整，请刷新后重试"));
        return;
    }
    const auto publication = m_publication.publish(
        m_publishToken, m_readRows, !more, m_consistent ? m_version : std::nullopt,
        [](const auto &row) {
            return QString::number(row.toObject().value("file_id").toInteger());
        },
        [this, more](const QJsonArray &readRows) {
            QList<QJsonObject> ordered;
            for (const auto &row : readRows)
                ordered.append(row.toObject());
            std::stable_sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) {
                const auto left = a.value("sort_index"), right = b.value("sort_index");
                return left.isDouble() &&
                       (!right.isDouble() || left.toInteger() < right.toInteger());
            });
            QJsonArray rows;
            QSet<QString> seen;
            for (const auto &row : ordered) {
                const auto identities = keys(identity(row.value("song").toObject()));
                // EchoMusic deduplicates the display snapshot by its primary song
                // identity. Raw received counts above still drive pagination.
                const auto key = identities.value(0);
                if (!key.isEmpty() && seen.contains(key))
                    continue;
                if (!key.isEmpty())
                    seen.insert(key);
                rows.append(row);
            }
            if (!more && m_consistent) {
                // Retire the journal once a complete server snapshot reflects it;
                // stale replicas retain the corresponding delta until they catch up.
                QHash<QString, quint64> filesByKey;
                QSet<quint64> files;
                for (const auto &value : rows) {
                    const auto row = value.toObject();
                    const auto file = quint64(qMax<qint64>(0, row.value("file_id").toInteger()));
                    if (file)
                        files.insert(file);
                    for (const auto &key : rowKeys(row))
                        filesByKey.insert(key, file);
                }
                for (auto it = m_changes.begin(); it != m_changes.end();) {
                    bool confirmed = true;
                    for (const auto &key : it->keys)
                        confirmed &= !filesByKey.contains(key);
                    for (auto file : it->files)
                        confirmed &= !files.contains(file);
                    for (const auto &value : it->adds) {
                        const auto added = value.toObject();
                        const auto file = added.value("file_id").toInteger();
                        bool found = false;
                        for (const auto &key : rowKeys(added))
                            found |= filesByKey.contains(key) && filesByKey.value(key) > 0 &&
                                     (file <= 0 || filesByKey.value(key) == quint64(file));
                        confirmed &= found;
                    }
                    if (confirmed)
                        it = m_changes.erase(it);
                    else
                        ++it;
                }
            }
            m_base = applyChanges(rows);
            m_snapshotVersion = m_version;
            m_hasSnapshot = true;
        });
    if (publication == SnapshotRefresh::Result::Outdated) {
        fail(tr("收藏列表已改变，请刷新后重试"));
        return;
    }
    m_complete = !more;
    m_reading = more;
    m_error.clear();
    ++m_page;
    if (!more)
        m_readRows = {};
    publish();
    if (more)
        readPage();
}
void FavoriteSongIndex::fail(const QString &message)
{
    m_publication.cancel();
    m_waitingLibrary = false;
    m_reading = false;
    m_complete = m_hadComplete;
    m_readRows = {};
    m_error = message;
    publish();
}
QJsonArray FavoriteSongIndex::applyChanges(QJsonArray rows) const
{
    QSet<QString> removedKeys;
    QSet<quint64> removedFiles;
    QJsonArray adds;
    QList<Change> changes = m_changes.values();
    std::stable_sort(changes.begin(), changes.end(), [](const auto &left, const auto &right) {
        return left.sequence > right.sequence;
    });
    for (const auto &change : changes) {
        removedKeys.unite(change.keys);
        removedFiles.unite(change.files);
        for (const auto &entry : change.adds)
            adds.append(entry);
    }
    QJsonArray result;
    QHash<QString, qsizetype> lookup;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        const auto keys = rowKeys(row);
        if (removedFiles.contains(quint64(row.value("file_id").toInteger())) ||
            intersects(keys, removedKeys))
            continue;
        for (const auto &key : keys)
            lookup.insert(key, result.size());
        result.append(row);
    }
    const auto previousSize = result.size();
    for (const auto &value : adds) {
        auto row = value.toObject();
        const auto keys = rowKeys(row);
        std::optional<qsizetype> found;
        for (const auto &key : keys)
            if (lookup.contains(key)) {
                found = lookup.value(key);
                break;
            }
        if (found) {
            // Preserve original playlist identities and metadata on idempotent adds.
            auto existing = result[*found].toObject();
            if (row.contains("cache_record") && !existing.contains("cache_record"))
                existing = row;
            if (row.value("file_id").toInteger() > 0)
                existing.insert("file_id", row.value("file_id"));
            result[*found] = existing;
        } else {
            for (const auto &key : keys)
                lookup.insert(key, result.size());
            result.append(row);
        }
    }
    // New likes are at the front until the canonical server sort is read.
    if (result.size() > previousSize) {
        QJsonArray reordered;
        for (qsizetype i = previousSize; i < result.size(); ++i)
            reordered.append(result[i]);
        for (qsizetype i = 0; i < previousSize; ++i)
            reordered.append(result[i]);
        return reordered;
    }
    return result;
}
void FavoriteSongIndex::publish()
{
    m_rows = m_base;
    if (m_pending) {
        QJsonArray rows;
        for (const auto &value : m_rows)
            if (!intersects(rowKeys(value.toObject()), m_pending->keys))
                rows.append(value);
        for (const auto &row : m_pending->adds)
            rows.prepend(row);
        m_rows = rows;
    }
    const auto indexRows = [this](const QJsonArray &rows, auto &index) {
        index.clear();
        for (qsizetype i = 0; i < rows.size(); ++i)
            for (const auto &key : rowKeys(rows[i].toObject()))
                if (!index.contains(key) ||
                    rows[index.value(key)].toObject().value("file_id").toInteger() <= 0)
                    index.insert(key, i);
    };
    indexRows(m_base, m_committedIndex);
    if (m_pending)
        indexRows(m_rows, m_index);
    else
        m_index = m_committedIndex;
    QSet<QString> hashes;
    const auto retainHashes = [&](const QJsonArray &rows) {
        for (const auto &row : rows)
            hashes.insert(
                identity(row.toObject().value("song").toObject()).hash.trimmed().toLower());
    };
    retainHashes(m_base);
    retainHashes(m_readRows);
    if (m_pending)
        retainHashes(m_pending->adds);
    for (auto it = m_aliases.begin(); it != m_aliases.end();)
        if (!hashes.contains(it.key()))
            it = m_aliases.erase(it);
        else
            ++it;
    pruneRecords();
    emit snapshotChanged();
    emit changed();
}
void FavoriteSongIndex::beginPending(const Identity &song, const QJsonObject &domain, bool liked)
{
    Change change;
    const auto identities = keys(song);
    change.keys = QSet<QString>(identities.begin(), identities.end());
    if (liked) {
        auto presentation = domain;
        const auto metadata = presentation.take("metadata");
        change.adds.append(QJsonObject{{"song", presentation}, {"metadata", metadata}});
        if (song.songId && !song.hash.trimmed().isEmpty())
            m_aliases[song.hash.trimmed().toLower()].insert(song.songId);
    }
    m_pending = change;
    if (m_cache && liked) {
        const auto sequence = ++m_changeSequence;
        m_pending->sequence = sequence;
        cacheRows(
            change.adds,
            [this, sequence](QJsonArray rows) {
                bool updated = false;
                if (m_pending && m_pending->sequence == sequence) {
                    m_pending->adds = rows;
                    updated = true;
                }
                // A fast ACK can finish before SQLite delivers this lease.
                // Complete that same ingestion against the committed journal.
                for (auto &change : m_changes) {
                    if (change.sequence != sequence || change.adds.size() != rows.size())
                        continue;
                    for (qsizetype i = 0; i < rows.size(); ++i) {
                        auto cached = rows[i].toObject();
                        const auto committed = change.adds[i].toObject();
                        for (const auto *field : {"file_id", "sort_index"})
                            if (committed.contains(field))
                                cached.insert(field, committed.value(field));
                        change.adds[i] = cached;
                    }
                    m_base = applyChanges(m_base);
                    updated = true;
                    break;
                }
                if (updated)
                    publish();
            },
            false);
        emit changed();
    } else
        publish();
}
void FavoriteSongIndex::finishPending()
{
    if (!m_pending)
        return;
    m_pending.reset();
    publish();
}
void FavoriteSongIndex::add(QJsonArray entries, const QList<Identity> &identities)
{
    if (m_cache) {
        if (m_pending && m_pending->sequence && m_pending->adds.size() == 1 &&
            entries.size() == 1 && !m_pending->adds.first().toObject().contains("cache_record") &&
            intersects(rowKeys(entries.first().toObject()), m_pending->keys)) {
            applyAdds(entries, identities, m_pending->sequence);
            return;
        }
        // An ACK changes membership, not the song payload. Reuse the pending
        // lease so completing a heart never falls back to an uncached row.
        for (qsizetype i = 0; i < entries.size(); ++i) {
            auto row = entries[i].toObject();
            if (row.contains("cache_record"))
                continue;
            const auto identities = rowKeys(row);
            const auto reuse = [&](const QJsonArray &known) {
                for (const auto &value : known) {
                    auto cached = value.toObject();
                    const auto keys = rowKeys(cached);
                    if (!m_records.contains(cached.value("cache_record").toInteger()) ||
                        !intersects(keys, QSet<QString>(identities.begin(), identities.end())))
                        continue;
                    if (row.value("file_id").toInteger() > 0)
                        cached.insert("file_id", row.value("file_id"));
                    entries[i] = cached;
                    return true;
                }
                return false;
            };
            if (!m_pending || !reuse(m_pending->adds))
                reuse(m_base);
        }
        bool stored = true;
        for (const auto &row : entries)
            stored &= row.toObject().contains("cache_record");
        if (!stored) {
            applyAdds(entries, identities);
            QHash<QString, quint64> sequences;
            for (const auto &row : entries) {
                const auto key = rowKeys(row.toObject()).value(0);
                sequences.insert(key, m_changes.value(key).sequence);
            }
            cacheRows(
                entries,
                [this, identities, sequences](QJsonArray rows) {
                    QJsonArray current;
                    for (const auto &row : rows) {
                        const auto key = rowKeys(row.toObject()).value(0);
                        const auto found = m_changes.constFind(key);
                        if (found != m_changes.cend() && found->sequence == sequences.value(key) &&
                            row.toObject().contains("cache_record"))
                            current.append(row);
                    }
                    if (!current.isEmpty())
                        add(current, identities);
                    else
                        emit changed();
                },
                false);
            return;
        }
    }
    applyAdds(entries, identities);
}
void FavoriteSongIndex::applyAdds(const QJsonArray &entries, const QList<Identity> &identities,
                                  quint64 sequence)
{
    for (const auto &song : identities)
        if (song.songId && !song.hash.trimmed().isEmpty())
            m_aliases[song.hash.trimmed().toLower()].insert(song.songId);
    for (const auto &value : entries) {
        auto row = value.toObject();
        auto song = row.value("song").toObject();
        if (!row.contains("metadata") && song.contains("metadata")) {
            row.insert("metadata", song.take("metadata"));
            row.insert("song", song);
        }
        const auto keys = rowKeys(row);
        if (keys.isEmpty())
            continue;
        const QSet<QString> keySet(keys.begin(), keys.end());
        for (auto it = m_changes.begin(); it != m_changes.end();) {
            if (intersects(keys, it->keys) ||
                it->files.contains(quint64(row.value("file_id").toInteger())))
                it = m_changes.erase(it);
            else
                ++it;
        }
        for (const auto &key : keySet)
            m_changes.remove(key);
        m_changes.insert(keys.first(),
                         Change{{row}, {}, {}, sequence ? sequence : ++m_changeSequence});
    }
    m_base = applyChanges(m_base);
    m_hasSnapshot = true;
    publish();
}
void FavoriteSongIndex::removeFiles(quint64 listId, const QList<quint64> &files, quint64 session)
{
    const auto list = m_library.cloudIdAt(m_library.likedRow());
    if (session != m_api.sessionRevision() || !list || listId != list->value)
        return;
    QJsonArray removed;
    const QSet<quint64> fileSet(files.begin(), files.end());
    for (const auto &value : m_base) {
        const auto row = value.toObject();
        if (!fileSet.contains(quint64(row.value("file_id").toInteger())))
            continue;
        removed.append(row);
        const auto keys = rowKeys(row);
        for (auto it = m_changes.begin(); it != m_changes.end();) {
            bool matches = false;
            for (const auto &added : it->adds)
                matches |=
                    intersects(rowKeys(added.toObject()), QSet<QString>(keys.begin(), keys.end()));
            if (matches)
                it = m_changes.erase(it);
            else
                ++it;
        }
        m_changes.insert("file:" + QString::number(row.value("file_id").toInteger()),
                         Change{{},
                                QSet<QString>(keys.begin(), keys.end()),
                                {quint64(row.value("file_id").toInteger())}});
    }
    for (auto file : files)
        if (!m_changes.contains("file:" + QString::number(file)))
            m_changes.insert("file:" + QString::number(file), Change{{}, {}, {file}});
    m_base = applyChanges(m_base);
    publish();
    emit filesRemoved(removed);
}
void FavoriteSongIndex::applyPresentations(const QJsonArray &values)
{
    if (m_cache)
        return;
    QHash<QString, QJsonObject> presentations;
    for (const auto &value : values)
        presentations.insert(value.toObject().value("id").toString(), value.toObject());
    const auto update = [&](QJsonArray &rows) {
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toObject();
            auto song = row.value("song").toObject();
            const auto found = presentations.constFind(song.value("id").toString());
            if (found == presentations.cend())
                continue;
            song.insert("metadata", row.value("metadata"));
            auto completed = SongMetadataService::completeSong(song, *found);
            row.insert("metadata", completed.take("metadata"));
            row.insert("song", completed);
            rows[i] = row;
        }
    };
    update(m_base);
    update(m_readRows);
    for (auto &change : m_changes)
        update(change.adds);
    publish();
}
} // namespace EchoMusic
