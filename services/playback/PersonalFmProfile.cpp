#include "PersonalFmProfile.h"
#include "PersonalFmClientPlaylist.h"
#include "UserPlaylistModel.h"
#include "FavoriteSongIndex.h"
#include "PlaylistMutationService.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QTimer>
#include <QScopeGuard>
#include <algorithm>

namespace EchoMusic
{
namespace
{
constexpr qint64 ProfileTtl = 12 * 60 * 60 * 1000;
std::optional<QJsonArray> liveLikes(UserPlaylistModel &library,
                                    const QSet<QString> &relatedHashes = {},
                                    qsizetype recentLimit = 600)
{
    const auto rows = library.favoriteSongs()->fmProfileTracks(relatedHashes, recentLimit);
    if (!rows)
        return std::nullopt;
    QJsonArray result;
    for (const auto &row : *rows) {
        const auto fact = PersonalFmClientPlaylist::collectFact(row.toObject());
        if (!fact.isEmpty())
            result.append(fact);
    }
    return result;
}
} // namespace
PersonalFmProfile::PersonalFmProfile(ApiClient &api, UserPlaylistModel &library,
                                     PlaylistMutationService &mutations,
                                     PlaybackRepository &repository, QObject *parent)
    : QObject(parent), m_api(api), m_library(library), m_repository(repository)
{
    connect(&api, &ApiClient::sessionChanged, this, &PersonalFmProfile::reset);
    connect(&api, &ApiClient::closed, this, &PersonalFmProfile::shutdown);
    connect(&api, &ApiClient::succeeded, this, &PersonalFmProfile::succeed);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &) { fail(id); });
    connect(&library, &UserPlaylistModel::changed, this, &PersonalFmProfile::libraryChanged);
    connect(library.favoriteSongs(), &FavoriteSongIndex::changed, this, [this] {
        readSnapshot();
        if (m_refreshing)
            advance();
    });
    const auto invalidate = [this] {
        cancelRefresh();
        m_fetchedAt = 0;
        m_dirty = true;
        m_attempted = false;
        m_retryAfter.invalidate();
        ensure();
    };
    connect(&mutations, &PlaylistMutationService::tracksInvalidated, this,
            [invalidate](quint64) { invalidate(); });
    connect(&mutations, &PlaylistMutationService::libraryInvalidated, this, invalidate);
    connect(&mutations, &PlaylistMutationService::libraryReconciled, this,
            [this, invalidate](const QJsonObject &, quint64 session) {
                if (session == m_api.sessionRevision())
                    invalidate();
            });
    const auto changed = [this](quint64 account) {
        if (account == m_api.currentAccountUserId())
            readSnapshot();
    };
    connect(&repository, &PlaybackRepository::historyChanged, this, changed);
    connect(&repository, &PlaybackRepository::fmProfileChanged, this, changed);
    QTimer::singleShot(0, this, &PersonalFmProfile::reset);
}
PersonalFmProfile::~PersonalFmProfile()
{
    shutdown();
}
void PersonalFmProfile::cancelRefresh()
{
    const auto requests = m_requests.keys();
    m_requests.clear();
    for (auto id : requests)
        m_api.cancel(id);
    ++m_refreshSerial;
    m_jobs.clear();
    m_refreshing = false;
    m_saving = false;
    m_totalFacts = 0;
}
void PersonalFmProfile::reset()
{
    if (m_closed)
        return;
    cancelRefresh();
    ++m_epoch;
    m_scopeSession = m_api.sessionRevision();
    m_items = {};
    m_fetchedAt = 0;
    m_loaded = m_reading = m_readAgain = m_attempted = m_dirty = false;
    m_retryAfter.invalidate();
    emit changed();
    ensure();
}
void PersonalFmProfile::ensure(bool explicitSession)
{
    if (m_closed || m_scopeSession != m_api.sessionRevision() || !m_api.currentAccountUserId())
        return;
    readSnapshot();
    const bool fresh =
        m_fetchedAt > 0 && QDateTime::currentMSecsSinceEpoch() - m_fetchedAt < ProfileTtl;
    if (!m_loaded || fresh || m_refreshing || (m_attempted && !explicitSession) ||
        (m_retryAfter.isValid() && m_retryAfter.elapsed() < 5000))
        return;
    m_refreshing = true;
    m_attempted = true;
    m_totalFacts = 0;
    if (explicitSession && !m_library.favoriteSongs()->loading() &&
        !m_library.favoriteSongs()->errorMessage().isEmpty())
        m_library.favoriteSongs()->ensureLoaded(true);
    libraryChanged();
}
void PersonalFmProfile::readSnapshot(const QSet<QString> &relatedHashes)
{
    if (m_closed || !m_api.currentAccountUserId())
        return;
    if (m_reading) {
        m_readAgain = true;
        return;
    }
    m_reading = true;
    auto related = relatedHashes;
    if (related.isEmpty())
        for (const auto &value : m_items) {
            const auto row = value.toObject();
            if (row.value("A").toInt() == 1)
                related.insert(row.value("h").toString());
        }
    const auto likes = liveLikes(m_library, related);
    QSet<QString> suppliedLikes;
    if (likes)
        for (const auto &value : *likes)
            suppliedLikes.insert(value.toObject().value("hash").toString());
    const auto epoch = m_epoch, session = m_api.sessionRevision();
    m_repository.requestFmProfile(
        m_api.currentAccountUserId(), likes, this,
        [this, epoch, session, suppliedLikes,
         hasLikes = likes.has_value()](QJsonArray items, qint64 fetchedAt, QString error) {
            if (m_closed || epoch != m_epoch || session != m_api.sessionRevision())
                return;
            m_reading = false;
            m_loaded = true;
            if (error.isEmpty()) {
                m_fetchedAt = m_dirty ? 0 : fetchedAt;
                QSet<QString> candidates;
                bool missingLike = false;
                for (const auto &value : items) {
                    const auto row = value.toObject();
                    if (row.value("A").toInt() != 1)
                        continue;
                    const auto hash = row.value("h").toString();
                    candidates.insert(hash);
                    if (hasLikes && !suppliedLikes.contains(hash) &&
                        m_library.favoriteSongs()->committedContains({{}, hash, 0}))
                        missingLike = true;
                }
                if (missingLike) {
                    // Resolve membership before publishing; retain the last accepted
                    // snapshot while the same SQL worker merges these compact facts.
                    readSnapshot(candidates);
                    return;
                }
                m_items = std::move(items);
                emit changed();
            } else
                qWarning().noquote() << "FM profile snapshot failed:" << error;
            if (m_readAgain) {
                m_readAgain = false;
                readSnapshot();
            }
            if (!m_attempted && (m_fetchedAt <= 0 ||
                                 QDateTime::currentMSecsSinceEpoch() - m_fetchedAt >= ProfileTtl))
                ensure();
        });
}
void PersonalFmProfile::libraryChanged()
{
    if (m_closed || !m_api.currentAccountUserId())
        return;
    if (!m_refreshing) {
        if (!m_loaded)
            ensure();
        return;
    }
    if (!m_jobs.isEmpty() || m_saving)
        return;
    using State = UserPlaylistModel::State;
    if (m_library.state() == State::Loading)
        return;
    if (m_library.state() == State::Error || m_library.state() == State::RestartRequired) {
        cancelRefresh();
        m_retryAfter.start();
        return;
    }
    if (m_library.rowCount() < 10000 && m_library.canFetchMore({})) {
        m_library.fetchMore({});
        return;
    }
    if (m_library.state() != State::Ready)
        return;
    const auto canonicalLiked = m_library.likedRow();
    for (int row = 0; row < m_library.rowCount(); ++row) {
        const auto index = m_library.index(row);
        const auto key = m_library.data(index, UserPlaylistModel::CloudListIdRole).toULongLong();
        const auto kind = m_library.data(index, UserPlaylistModel::KindRole).toString();
        const auto source = m_library.data(index, UserPlaylistModel::SourceCodeRole).toUInt();
        const auto title = m_library.data(index, UserPlaylistModel::TitleRole).toString();
        if (!key || source == 2 || (kind != "owned" && kind != "collected") ||
            title.startsWith(QStringLiteral("每日歌曲推荐")))
            continue;
        Job job;
        job.key = QString::number(key);
        job.updated = m_library.data(index, UserPlaylistModel::UpdatedAtRole).toLongLong();
        job.liked = row == canonicalLiked ||
                    m_library.data(index, UserPlaylistModel::DefaultKindRole).toUInt() == 2;
        job.canonicalLiked = row == canonicalLiked;
        job.cloud = m_library.cloudIdAt(row).has_value();
        job.pageSize = job.cloud ? 300 : 200;
        m_jobs.append(job);
    }
    std::stable_sort(m_jobs.begin(), m_jobs.end(),
                     [](const auto &a, const auto &b) { return a.updated > b.updated; });
    if (m_jobs.size() > PersonalFmClientPlaylist::PlaylistLimit)
        m_jobs.resize(PersonalFmClientPlaylist::PlaylistLimit);
    advance();
}
int PersonalFmProfile::rowFor(const QString &key) const
{
    for (int row = 0; row < m_library.rowCount(); ++row)
        if (QString::number(m_library.data(m_library.index(row), UserPlaylistModel::CloudListIdRole)
                                .toULongLong()) == key)
            return row;
    return -1;
}
void PersonalFmProfile::advance()
{
    if (m_closed || !m_refreshing || m_saving)
        return;
    if (m_advancing) {
        if (!m_advanceQueued) {
            m_advanceQueued = true;
            QTimer::singleShot(0, this, [this] {
                m_advanceQueued = false;
                advance();
            });
        }
        return;
    }
    m_advancing = true;
    const auto leave = qScopeGuard([this] { m_advancing = false; });
    for (int index = 0; index < m_jobs.size(); ++index) {
        auto &job = m_jobs[index];
        if (job.done || job.busy)
            continue;
        if (m_totalFacts >= PersonalFmClientPlaylist::TotalTrackLimit) {
            job.done = true;
            continue;
        }
        if (job.canonicalLiked) {
            if (const auto likes =
                    liveLikes(m_library, {}, PersonalFmClientPlaylist::PlaylistTrackLimit)) {
                for (const auto &fact : *likes) {
                    if (m_totalFacts >= PersonalFmClientPlaylist::TotalTrackLimit)
                        break;
                    job.tracks.append(fact);
                    ++m_totalFacts;
                }
                job.done = true;
                continue;
            }
            auto *favorites = m_library.favoriteSongs();
            if (!favorites->errorMessage().isEmpty()) {
                job.failed = job.done = true;
                continue;
            }
            favorites->ensureLoaded();
            if (favorites->loading())
                continue;
            job.failed = job.done = true;
            continue;
        }
        if (m_requests.size() >= 3)
            break;
        const auto row = rowFor(job.key);
        const auto id = row < 0 ? 0 : m_library.requestTracksAt(row, job.page, job.pageSize);
        if (!id) {
            job.done = job.failed = true;
            continue;
        }
        job.busy = true;
        m_requests.insert(id, index);
    }
    if (m_requests.isEmpty() &&
        std::all_of(m_jobs.cbegin(), m_jobs.cend(), [](const auto &job) { return job.done; }))
        finish();
}
void PersonalFmProfile::succeed(quint64 id, const QByteArray &bytes)
{
    if (!m_requests.contains(id))
        return;
    auto &job = m_jobs[m_requests.take(id)];
    job.busy = false;
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto page = job.cloud ? root.value("page").toObject() : root;
    const auto version = root.value("revision");
    if (job.cloud && version.isDouble()) {
        const auto current = quint64(qMax<qint64>(0, version.toInteger()));
        if (job.revision && *job.revision != current) {
            job.done = job.failed = true;
            advance();
            return;
        }
        job.revision = current;
    }
    const auto rows = page.value("items").toArray();
    job.received += quint64(rows.size());
    for (const auto &row : rows) {
        if (job.tracks.size() >= PersonalFmClientPlaylist::PlaylistTrackLimit ||
            m_totalFacts >= PersonalFmClientPlaylist::TotalTrackLimit)
            break;
        const auto fact = PersonalFmClientPlaylist::collectFact(row.toObject());
        if (!fact.isEmpty()) {
            job.tracks.append(fact);
            ++m_totalFacts;
        }
    }
    const auto total = page.value("total").toInteger(-1);
    job.done = rows.isEmpty() || rows.size() < job.pageSize ||
               (total >= 0 && job.received >= quint64(total)) ||
               job.received >= PersonalFmClientPlaylist::PlaylistTrackLimit ||
               job.tracks.size() >= PersonalFmClientPlaylist::PlaylistTrackLimit ||
               m_totalFacts >= PersonalFmClientPlaylist::TotalTrackLimit;
    if (!job.done)
        ++job.page;
    advance();
}
void PersonalFmProfile::fail(quint64 id)
{
    if (!m_requests.contains(id))
        return;
    auto &job = m_jobs[m_requests.take(id)];
    job.busy = false;
    job.done = job.failed = true;
    advance();
}
void PersonalFmProfile::finish()
{
    const auto failed =
        std::count_if(m_jobs.cbegin(), m_jobs.cend(), [](const auto &job) { return job.failed; });
    if (!m_jobs.isEmpty() && failed == m_jobs.size()) {
        cancelRefresh();
        m_retryAfter.start();
        return;
    }
    QJsonArray lists;
    for (const auto &job : m_jobs) {
        QJsonObject row{{"key", job.key}, {"liked", job.liked}};
        if (!job.failed)
            row.insert("tracks", job.tracks);
        lists.append(row);
    }
    m_saving = true;
    const auto epoch = m_epoch, serial = m_refreshSerial;
    m_repository.saveFmProfile(m_api.currentAccountUserId(), lists,
                               failed ? 0 : QDateTime::currentMSecsSinceEpoch(), this,
                               [this, epoch, serial, failed](QString error) {
                                   if (m_closed || epoch != m_epoch || serial != m_refreshSerial)
                                       return;
                                   m_refreshing = m_saving = false;
                                   m_jobs.clear();
                                   m_retryAfter.start();
                                   if (error.isEmpty() && !failed)
                                       m_dirty = false;
                                   if (!error.isEmpty())
                                       qWarning().noquote() << "FM profile save failed:" << error;
                                   readSnapshot();
                                   emit changed();
                               });
}
void PersonalFmProfile::shutdown()
{
    if (m_closed)
        return;
    m_closed = true;
    cancelRefresh();
    ++m_epoch;
    m_items = {};
}
} // namespace EchoMusic
